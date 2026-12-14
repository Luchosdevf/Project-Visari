/* Isolated RADV replay. One invocation owns 128 GPRs and a private 256 KiB LS. */
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "spu_recomp.h"
#include "spu_helpers.h"
#include "upsample.h"
#ifdef SCENE_BATCH
#include "tile.h"
enum { IN = 352 * 32, OUT = 640 * 60 };
#endif

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #x); exit(1); } } while (0)
#define VK(x) CHECK((x) == VK_SUCCESS)
enum { STATE_BYTES = 128 * 16 + 262144 };

int main(int argc, char** argv)
{
#ifdef SCENE_BATCH
    CHECK(argc == 2);
    uint32_t count = 96;
    size_t bytes = (IN+OUT)*count;
#else
    CHECK(argc >= 3 && argc <= 130);
    uint32_t count = argc - 2;
    size_t bytes = STATE_BYTES * count;
    const char* rows = getenv("K3_REPLAY_ITERATIONS");
    if (rows) CHECK((count == 1 || getenv("K3_REPLAY_GRID")) && atoi(rows) > 0 && atoi(rows) <= 4096);
#endif
    VkInstance instance;
    VkInstanceCreateInfo ici = {VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    VK(vkCreateInstance(&ici, NULL, &instance));
    VkPhysicalDevice devices[16], gpu = VK_NULL_HANDLE;
    uint32_t n = 16, family = 0;
    VK(vkEnumeratePhysicalDevices(instance, &n, devices));
    for (uint32_t i = 0; i < n && !gpu; ++i) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devices[i], &p);
        if (p.vendorID != 0x1002) continue;
        VkQueueFamilyProperties queues[32];
        uint32_t nq = 32;
        vkGetPhysicalDeviceQueueFamilyProperties(devices[i], &nq, queues);
        for (uint32_t j = 0; j < nq; ++j)
            if (queues[j].queueFlags & VK_QUEUE_COMPUTE_BIT) {
#ifdef SCENE_BATCH
                if (queues[j].queueFlags & VK_QUEUE_GRAPHICS_BIT) continue;
#endif
                gpu = devices[i]; family = j;
                printf("%s: ", p.deviceName);
                break;
            }
    }
    CHECK(gpu);
    float priority = 1;
    VkDeviceQueueCreateInfo qi = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = family, .queueCount = 1, .pQueuePriorities = &priority };
    VkDeviceCreateInfo di = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
#ifdef POST_FP
    VkPhysicalDeviceFeatures features = {.shaderInt64 = VK_TRUE};
    di.pEnabledFeatures = &features;
#endif
    VkDevice dev;
    VK(vkCreateDevice(gpu, &di, NULL, &dev));
    VkQueue queue;
    vkGetDeviceQueue(dev, family, 0, &queue);
    VkBuffer buf;
    VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = bytes, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT };
#ifndef SCENE_BATCH
    if (rows) bi.size *= 2;
#endif
    VK(vkCreateBuffer(dev, &bi, NULL, &buf));
    VkMemoryRequirements req;
    VkPhysicalDeviceMemoryProperties props;
    vkGetBufferMemoryRequirements(dev, buf, &req);
    vkGetPhysicalDeviceMemoryProperties(gpu, &props);
    uint32_t flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
#ifdef SCENE_BATCH
    flags |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
#else
    if (getenv("K3_REPLAY_GRID")) flags |= VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
#endif
    uint32_t type = 0;
    while (type < props.memoryTypeCount && (!(req.memoryTypeBits & (1u << type)) ||
           (props.memoryTypes[type].propertyFlags & flags) != flags)) ++type;
    CHECK(type < props.memoryTypeCount);
    VkMemoryAllocateInfo alloc = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size, .memoryTypeIndex = type };
    VkDeviceMemory mem;
    VK(vkAllocateMemory(dev, &alloc, NULL, &mem));
    VK(vkBindBufferMemory(dev, buf, mem, 0));
    void* mapped;
    VK(vkMapMemory(dev, mem, 0, bi.size, 0, &mapped));
    uint8_t *expected = malloc(bytes), *before = malloc(bytes);
    CHECK(expected && before);
#ifdef SCENE_BATCH
    for (size_t i=0; i<IN*count; ++i) before[i] = rand();
#else
    for (uint32_t i = 0; i < count; ++i) {
        FILE* f = fopen(argv[i+2], "rb");
        CHECK(f && fread(before + i * STATE_BYTES, STATE_BYTES, 1, f) == 1);
        CHECK(fread(expected + i * STATE_BYTES, STATE_BYTES, 1, f) == 1 && fgetc(f) == EOF);
        fclose(f);
    }
#endif
    VkDescriptorSetLayoutBinding binding = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo li = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1, .pBindings = &binding };
    VkDescriptorSetLayout layout;
    VK(vkCreateDescriptorSetLayout(dev, &li, NULL, &layout));
    VkDescriptorPoolSize size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
    VkDescriptorPoolCreateInfo pi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &size };
    VkDescriptorPool pool;
    VK(vkCreateDescriptorPool(dev, &pi, NULL, &pool));
    VkDescriptorSetAllocateInfo si = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &layout };
    VkDescriptorSet set;
    VK(vkAllocateDescriptorSets(dev, &si, &set));
    VkDescriptorBufferInfo db = {buf, 0, bi.size};
    VkWriteDescriptorSet write = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = set, .descriptorCount = 1, .descriptorType = binding.descriptorType, .pBufferInfo = &db };
    vkUpdateDescriptorSets(dev, 1, &write, 0, NULL);
#ifdef SCENE_BATCH
    uint32_t args[] = {80,30,88,92,1,IN*count/4};
#else
    uint32_t args[] = {rows ? (uint32_t)atoi(rows) : count};
#endif
    VkPushConstantRange range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof args};
    VkPipelineLayoutCreateInfo pli = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &range };
    VkPipelineLayout pl;
    VK(vkCreatePipelineLayout(dev, &pli, NULL, &pl));
    FILE* f = fopen(argv[1], "rb");
    CHECK(f && !fseek(f, 0, SEEK_END));
    long len = ftell(f);
    CHECK(len > 0 && len <= 1<<24 && !(len & 3));
    rewind(f);
    uint32_t* code = malloc(len);
    CHECK(code && fread(code, len, 1, f) == 1);
    fclose(f);
    VkShaderModuleCreateInfo mi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = len, .pCode = code };
    VkShaderModule shader;
    VK(vkCreateShaderModule(dev, &mi, NULL, &shader));
    VkComputePipelineCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = shader, .pName = "main" }, .layout = pl };
#ifndef SCENE_BATCH
    char path[4096];
    int length = snprintf(path, sizeof path, "%s", argv[1]);
    CHECK(length > 4 && length + 1 < sizeof path);
    strcpy(path + length - 4, ".spec");
    FILE* spec_file = fopen(path, "rb");
    CHECK(spec_file);
    uint32_t constants[64];
    size_t entries = fread(constants, sizeof(uint32_t), 64, spec_file);
    CHECK(fgetc(spec_file) == EOF && !ferror(spec_file));
    fclose(spec_file);
    VkSpecializationMapEntry map[64];
    for (uint32_t i = 0; i < entries; ++i)
        map[i] = (VkSpecializationMapEntry){i, 4*i, 4};
    VkSpecializationInfo spec = {entries, map, entries*4, constants};
    if (entries) ci.stage.pSpecializationInfo = &spec;
#endif
    VkPipeline pipe;
    VK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &ci, NULL, &pipe));
    VkCommandPoolCreateInfo cpi = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .queueFamilyIndex = family };
    VkCommandPool cp;
    VK(vkCreateCommandPool(dev, &cpi, NULL, &cp));
    VkCommandBufferAllocateInfo cai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = cp, .commandBufferCount = 1 };
    VkCommandBuffer cb;
    VK(vkAllocateCommandBuffers(dev, &cai, &cb));
    VkCommandBufferBeginInfo begin = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK(vkBeginCommandBuffer(cb, &begin));
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof args, args);
#ifdef SCENE_BATCH
    vkCmdDispatch(cb, 10, 4, count);
#else
    vkCmdDispatch(cb, rows ? (args[0]+63)/64 : (count + 7)/8, rows ? count : 1, 1);
#endif
    VkMemoryBarrier barrier = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                         0, 1, &barrier, 0, NULL, 0, NULL);
    VK(vkEndCommandBuffer(cb));
    VkSubmitInfo submit = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb };
#ifdef SCENE_BATCH
    uint8_t* cpu = malloc(OUT*count);
    CHECK(cpu);
    double avx = 0, total = 0, dispatch = 0;
    for (unsigned pass=0; pass<=100; ++pass) {
        struct timespec a,b,c,d,e;
        for (unsigned i=0; i<count; ++i)
            before[i*IN+352+16+4*(pass%80)] ^= 255;
        clock_gettime(CLOCK_MONOTONIC,&a);
        for (unsigned i=0; i<count; ++i)
            tile_rgba8(before+i*IN+352+16, expected+i*OUT, 30);
        clock_gettime(CLOCK_MONOTONIC,&b);
        if (pass) avx += (b.tv_sec-a.tv_sec)*1e6+(b.tv_nsec-a.tv_nsec)/1e3;
        clock_gettime(CLOCK_MONOTONIC,&b);
        memcpy(mapped,before,IN*count);
        clock_gettime(CLOCK_MONOTONIC,&c);
        VK(vkQueueSubmit(queue,1,&submit,VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(queue));
        clock_gettime(CLOCK_MONOTONIC,&d);
        memcpy(cpu,(uint8_t*)mapped+IN*count,OUT*count);
        clock_gettime(CLOCK_MONOTONIC,&e);
        CHECK(!memcmp(cpu,expected,OUT*count));
        if (pass) {
            total += (e.tv_sec-b.tv_sec)*1e6+(e.tv_nsec-b.tv_nsec)/1e3;
            dispatch += (d.tv_sec-c.tv_sec)*1e6+(d.tv_nsec-c.tv_nsec)/1e3;
        }
    }
    printf("96 tiles, 100 batches: AVX2 %.2f us, GPU+sync %.2f us, GPU+sync+copies %.2f us\n",
           avx/100,dispatch/100,total/100);
#else
    const char* name = strrchr(argv[1], '/');
    void (*native)(u128*, uint8_t*) = select_loop(name ? name+1 : argv[1]);
    uint8_t* cpu = malloc(bytes);
    CHECK(native && cpu);
    double us = 0, cpu_us = 0;
    int resident = rows && getenv("K3_REPLAY_GRID");
    struct { unsigned write, start, size; } spans[128][16];
    unsigned ranges = 0;
    if (resident && getenv("K3_REPLAY_SPANS")) {
        FILE* f = fopen(getenv("K3_REPLAY_SPANS"),"r");
        CHECK(f && fscanf(f,"%u",&ranges)==1 && ranges && ranges<=16);
        for (unsigned i=0;i<count;i++) for (unsigned j=0;j<ranges;j++) {
            CHECK(fscanf(f,"%u%u%u",&spans[i][j].write,&spans[i][j].start,&spans[i][j].size)==3);
            CHECK(spans[i][j].start<262144 && spans[i][j].size<=262144-spans[i][j].start);
        }
        fclose(f);
    }
    int passes = resident ? 100 : 10;
    for (int pass = 0; pass <= passes; ++pass) {
        struct timespec t0, t1;
        memcpy(cpu, before, bytes);
        clock_gettime(CLOCK_MONOTONIC, &t0);
        for (uint32_t i = 0; i < count; ++i) {
            uint8_t* state = cpu + i * STATE_BYTES;
            native((u128*)state, state + 128 * 16);
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        if (pass) cpu_us += (t1.tv_sec-t0.tv_sec)*1e6 + (t1.tv_nsec-t0.tv_nsec)/1e3;
        CHECK(!memcmp(cpu, expected, bytes));
        if (rows && (!resident || !pass)) {
            for (uint32_t i=0;i<count;i++) {
                uint8_t* pair=(uint8_t*)mapped+2*i*STATE_BYTES;
                memcpy(pair,before+i*STATE_BYTES,STATE_BYTES);
                memcpy(pair+STATE_BYTES,before+i*STATE_BYTES,STATE_BYTES);
            }
        } else if (!rows) memcpy(mapped,before,bytes);
        if (ranges) memcpy(cpu,before,bytes);
        clock_gettime(CLOCK_MONOTONIC, &t0);
        if (ranges) for (unsigned i=0;i<count;i++) {
            uint8_t* in=(uint8_t*)mapped+2*i*STATE_BYTES;
            const uint8_t* src=before+i*STATE_BYTES;
            memcpy(in,src,2048);
            memcpy(in+STATE_BYTES,src,2048);
            for (unsigned j=0;j<ranges;j++) if (!spans[i][j].write) {
                unsigned off=2048+spans[i][j].start;
                memcpy(in+off,src+off,spans[i][j].size);
            }
        }
        VK(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
        VK(vkQueueWaitIdle(queue));
        if (ranges) for (unsigned i=0;i<count;i++) {
            const uint8_t* out=(uint8_t*)mapped+(2*i+1)*STATE_BYTES;
            uint8_t* dst=cpu+i*STATE_BYTES;
            memcpy(dst,out,2048);
            for (unsigned j=0;j<ranges;j++) if (spans[i][j].write) {
                unsigned off=2048+spans[i][j].start;
                memcpy(dst+off,out+off,spans[i][j].size);
            }
        }
        clock_gettime(CLOCK_MONOTONIC, &t1);
        if (pass) us += (t1.tv_sec-t0.tv_sec)*1e6 + (t1.tv_nsec-t0.tv_nsec)/1e3;
        if (rows && !ranges) {
            for (uint32_t i=0;i<count;i++)
                memcpy(cpu+i*STATE_BYTES,(uint8_t*)mapped+(2*i+1)*STATE_BYTES,STATE_BYTES);
        } else if (!rows) memcpy(cpu,mapped,bytes);
        uint8_t* result=cpu;
        if (memcmp(result, expected, bytes))
            for (size_t j = 0; j < bytes; ++j)
                if (result[j] != expected[j]) {
                    fprintf(stderr, "%s mismatch at byte %zu (GPU %08x, CPU %08x)\n",
                            argv[2+j/STATE_BYTES], j%STATE_BYTES,
                            ((uint32_t*)result)[j/4], ((uint32_t*)expected)[j/4]);
                    return 2;
                }
    }
    printf("%u states, CPU %.1f us, GPU %.1f us/dispatch incl. synchronization, %s\n",
           count, cpu_us/passes, us/passes, ranges ? "including touched host ranges" :
           resident ? "resident inputs" : "excluding host copies");
#endif
    free(cpu);
    vkDestroyCommandPool(dev, cp, NULL);
    vkDestroyPipeline(dev, pipe, NULL);
    vkDestroyShaderModule(dev, shader, NULL);
    vkDestroyPipelineLayout(dev, pl, NULL);
    vkDestroyDescriptorPool(dev, pool, NULL);
    vkDestroyDescriptorSetLayout(dev, layout, NULL);
    vkUnmapMemory(dev, mem);
    vkDestroyBuffer(dev, buf, NULL);
    vkFreeMemory(dev, mem, NULL);
    vkDestroyDevice(dev, NULL);
    vkDestroyInstance(instance, NULL);
    free(code); free(expected); free(before);
}

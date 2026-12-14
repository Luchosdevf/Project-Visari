/* Private compute queue for a synchronous, guest-visible post tile. No
 * graphics command buffer or descriptor can be touched by an SPU worker. */
static pthread_mutex_t tile_lock = PTHREAD_MUTEX_INITIALIZER;
enum { BLUR_SLOTS = 12, BLUR_STATE = 2048+262144 };
enum { POST_GRID_ROWS = 16, POST_GRIDS = 3 };
typedef struct {
    unsigned lanes, count;
} post_grid;
typedef struct {
    VkCommandBuffer cb;
    VkFence fence;
    VkPipeline h, v;
    u32 ha, va, dst, pair;
    int pending, valid;
    u8 tables[176], params[96];
} blur_slot;
static struct {
    VkQueue queue;
    u32 family;
    VkCommandPool commands;
    VkCommandBuffer cb;
    VkDescriptorPool pool;
    VkDescriptorSetLayout bindings;
    VkDescriptorSet set;
    VkPipelineLayout layout;
    struct { const u32* code; VkPipeline pipeline; u32 masks[64]; } kernels[24];
    int int64;
    VkFence done;
    vk_buffer storage;
    int failed;
    blur_slot slots[BLUR_SLOTS];
    struct { VkPipeline pipeline; u32 lanes, stride; u8 tables[176], params[96]; } learned[16];
    u32 next, submitted, requests, reused;
    post_grid grids[POST_GRIDS];
} tile;

static void tile_shutdown(void)
{
    pthread_mutex_lock(&tile_lock);
    if (tile.queue) {
        if (tile.failed || tile.submitted) vk_device_idle();
        for (unsigned i=0;i<BLUR_SLOTS;i++)
            if (tile.slots[i].fence) pvkDestroyFence(s_vk.device,tile.slots[i].fence,NULL);
        if (tile.commands) pvkDestroyCommandPool(s_vk.device, tile.commands, NULL);
        if (tile.done) pvkDestroyFence(s_vk.device, tile.done, NULL);
        for (unsigned i = 0; i < 24; ++i)
            if (tile.kernels[i].pipeline)
                pvkDestroyPipeline(s_vk.device, tile.kernels[i].pipeline, NULL);
        if (tile.layout) pvkDestroyPipelineLayout(s_vk.device, tile.layout, NULL);
        if (tile.pool) pvkDestroyDescriptorPool(s_vk.device, tile.pool, NULL);
        if (tile.bindings) pvkDestroyDescriptorSetLayout(s_vk.device, tile.bindings, NULL);
        vk_destroy_buffer(&tile.storage);
        memset(&tile, 0, sizeof tile);
    }
    pthread_mutex_unlock(&tile_lock);
}

static int tile_create(void)
{
    const VkCommandPoolCreateInfo pool = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = tile.family };
    VK_CHECK(pvkCreateCommandPool(s_vk.device, &pool, NULL, &tile.commands), "tile commands");
    const VkCommandBufferAllocateInfo alloc = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = tile.commands, .commandBufferCount = 1 };
    VK_CHECK(pvkAllocateCommandBuffers(s_vk.device, &alloc, &tile.cb), "tile buffer");
    const VkFenceCreateInfo fence = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    VK_CHECK(pvkCreateFence(s_vk.device, &fence, NULL, &tile.done), "tile fence");
    const VkDescriptorSetLayoutBinding binding = {
        0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
    const VkDescriptorSetLayoutCreateInfo sl = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .bindingCount = 1, .pBindings = &binding };
    VK_CHECK(pvkCreateDescriptorSetLayout(s_vk.device, &sl, NULL, &tile.bindings), "tile set layout");
    const VkDescriptorPoolSize size = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1 };
    const VkDescriptorPoolCreateInfo dp = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &size };
    VK_CHECK(pvkCreateDescriptorPool(s_vk.device, &dp, NULL, &tile.pool), "tile descriptors");
    const VkDescriptorSetAllocateInfo ds = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .descriptorPool = tile.pool, .descriptorSetCount = 1, .pSetLayouts = &tile.bindings };
    VK_CHECK(pvkAllocateDescriptorSets(s_vk.device, &ds, &tile.set), "tile set");
    const char* cascade = getenv("PS3_K3_BLUR_CHAIN");
    unsigned slots = cascade && !strcmp(cascade,"1") ? BLUR_SLOTS : 0;
    const char* grid = getenv("PS3_K3_POST_GRID");
    const char* post = getenv("PS3_K3_POST_VK");
    if (post && !strcmp(post,"verify") && grid && !strcmp(grid,"1"))
        slots = POST_GRIDS*POST_GRID_ROWS;
    if (vk_create_host_buffer_with_preference(&tile.storage, (1+slots)*2u*BLUR_STATE,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_HOST_CACHED)) return -1;
    const VkDescriptorBufferInfo bi = {tile.storage.buf, 0, tile.storage.size};
    const VkWriteDescriptorSet write = { .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
        .dstSet = tile.set, .descriptorCount = 1, .descriptorType = binding.descriptorType,
        .pBufferInfo = &bi };
    pvkUpdateDescriptorSets(s_vk.device, 1, &write, 0, NULL);
    const VkPushConstantRange push = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 6 * sizeof(u32) };
    const VkPipelineLayoutCreateInfo pl = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &tile.bindings,
        .pushConstantRangeCount = 1, .pPushConstantRanges = &push };
    VK_CHECK(pvkCreatePipelineLayout(s_vk.device, &pl, NULL, &tile.layout), "tile layout");
    return 0;
}

static int tile_pipeline(const u32* code, size_t bytes, VkPipeline* pipeline,
                         const u8* indices, const void* regs)
{
    if (!tile.layout && tile_create()) return -1;
    unsigned i = 0;
    while (i < 24 && tile.kernels[i].code && tile.kernels[i].code != code) ++i;
    if (i == 24) return -1;
    unsigned count = indices ? indices[0] : 0;
    if (count > 16) return -1;
    VkSpecializationMapEntry entries[64];
    for (unsigned j = 0; j < count; ++j) {
        const u8* value = (const u8*)regs + indices[j+1]*16;
        u32* data = tile.kernels[i].masks + j*4;
        if (tile.kernels[i].code && memcmp(data, value, 16)) return 1;
        memcpy(data, value, 16);
    }
    if (tile.kernels[i].code) {
        *pipeline = tile.kernels[i].pipeline;
        return 0;
    }
    VkShaderModule shader;
    if (vk_create_shader(code, bytes, &shader)) return -1;
    for (unsigned j = 0; j < count*4; ++j)
        entries[j] = (VkSpecializationMapEntry){j, j*4, 4};
    const VkSpecializationInfo spec = {count*4, entries, count*16, tile.kernels[i].masks};
    const VkComputePipelineCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                   .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = shader, .pName = "main",
                   .pSpecializationInfo = count ? &spec : NULL },
        .layout = tile.layout };
    VkResult result = pvkCreateComputePipelines(s_vk.device, vk_pipeline_cache(), 1, &ci, NULL, pipeline);
    pvkDestroyShaderModule(s_vk.device, shader, NULL);
    VK_CHECK(result, "tile pipeline");
    tile.kernels[i].code = code;
    tile.kernels[i].pipeline = *pipeline;
    return 0;
}

#include "post_blur.h"

static int tile_dispatch(VkPipeline pipeline, const u32 args[6], u32 nx, u32 ny)
{
    const VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    VK_CHECK(pvkBeginCommandBuffer(tile.cb, &begin), "tile begin");
    pvkCmdBindPipeline(tile.cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    pvkCmdBindDescriptorSets(tile.cb, VK_PIPELINE_BIND_POINT_COMPUTE, tile.layout,
                             0, 1, &tile.set, 0, NULL);
    pvkCmdPushConstants(tile.cb, tile.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 6*sizeof(u32), args);
    pvkCmdDispatch(tile.cb, nx, ny, 1);
    const VkMemoryBarrier barrier = { .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT };
    pvkCmdPipelineBarrier(tile.cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                          0, 1, &barrier, 0, NULL, 0, NULL);
    VK_CHECK(pvkEndCommandBuffer(tile.cb), "tile end");
    const VkSubmitInfo submit = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1, .pCommandBuffers = &tile.cb };
    VK_CHECK(pvkResetFences(s_vk.device, 1, &tile.done), "tile reset");
    pthread_mutex_lock(&s_vk.queue_mu);
    VkResult result = pvkQueueSubmit(tile.queue, 1, &submit, tile.done);
    pthread_mutex_unlock(&s_vk.queue_mu);
    VK_CHECK(result, "tile submit");
    VK_CHECK(pvkWaitForFences(s_vk.device, 1, &tile.done, VK_TRUE, UINT64_MAX), "tile wait");
    return 0;
}

#include "post_grid.h"

/* Only commit after the fence. A busy queue always leaves the owner free
 * to run its existing native kernel. For verification the GPU output goes
 * to a separate buffer and never reaches guest memory. */
int rsx_vk_post_loop(const u32* code, size_t bytes, void* regs, void* ls, void* check,
                     const u8* indices, unsigned rows, const u32 ranges[][3], unsigned count,
                     unsigned height)
{
    if (height > 128 || (height && (!rows || rows > 4096))) return 0;
    if (pthread_mutex_trylock(&tile_lock)) return 0;
    int ok = 0;
    if (tile.queue && tile.int64 && !tile.failed) {
        VkPipeline pipeline;
        int result = tile_pipeline(code, bytes, &pipeline, indices, regs);
        if (result < 0) tile.failed = 1;
        if (!result) {
            u8* state = tile.storage.ptr;
            const u32 args[6] = {rows ? rows | (height << 16) : 1};
            const unsigned lanes = rows * (height ? height : 1);
            memcpy(state, regs, 2048);
            if (rows) {
                for (unsigned i = 0; i < count; ++i)
                    if (!ranges[i][2])
                        memcpy(state + 2048 + ranges[i][0], (u8*)ls + ranges[i][0], ranges[i][1]);
                state += 264192;
                memcpy(state, regs, 2048);
                if (check) memcpy(state + 2048, ls, 262144);
            } else memcpy(state + 2048, ls, 262144);
            if (tile_dispatch(pipeline, args, rows ? (lanes+63)/64 : 1, 1)) tile.failed = 1;
            else {
                if (check) memcpy(check, state, 2048 + 262144);
                else {
                    memcpy(regs, state, 2048);
                    for (unsigned i = 0; i < count; ++i)
                        if (ranges[i][2])
                            memcpy((u8*)ls + ranges[i][0], state + 2048 + ranges[i][0], ranges[i][1]);
                }
                ok = 1;
            }
        }
    }
    pthread_mutex_unlock(&tile_lock);
    return ok;
}

int rsx_vk_scene_chain(const u32* code, size_t bytes, const void* src, const void* layer,
                       u32 alpha, void* outputs)
{
    if (pthread_mutex_trylock(&tile_lock)) return 0;
    int ok = 0;
    if (tile.queue && !tile.failed) {
        VkPipeline pipeline;
        if (tile_pipeline(code, bytes, &pipeline, NULL, NULL)) tile.failed = 1;
        else {
            const u32 args[] = {80, 30, 88, 89, 1, 16384};
            u32* data = tile.storage.ptr;
            memcpy(data, src, 31*352 + 82*4);
            data[4095] = alpha;
            memcpy(data+4096, layer, 38400);
            if (tile_dispatch(pipeline, args, 10, 4)) tile.failed = 1;
            else {
                memcpy(outputs, data+16384, 2*38400);
                ok = 1;
            }
        }
    }
    pthread_mutex_unlock(&tile_lock);
    return ok;
}

int rsx_vk_upsample_tile(const u32* code, size_t bytes, const void* src, void* dst,
                         u32 width, u32 rows, u32 pitch, u32 bpp)
{
    if (!width || width > 4096 || !rows || rows > 4096 || (bpp != 4 && bpp != 8) ||
        pitch % 4 || pitch < (width+2)*bpp || (u64)(rows+1)*pitch + (width+2)*bpp > 262144 ||
        width*rows*4*bpp > 262144 || pthread_mutex_trylock(&tile_lock)) return 0;
    int ok = 0;
    if (tile.queue && !tile.failed) {
        VkPipeline pipeline;
        if (tile_pipeline(code, bytes, &pipeline, NULL, NULL)) tile.failed = 1;
        else {
            const u32 args[] = {width, rows, pitch/4, (pitch+bpp)/4, bpp/4, 65536};
            memcpy(tile.storage.ptr, src, (rows+1)*pitch + (width+2)*bpp);
            if (tile_dispatch(pipeline, args, (width+7)/8, (rows+7)/8)) tile.failed = 1;
            else {
                memcpy(dst, (const u8*)tile.storage.ptr + 262144, width*rows*4*bpp);
                ok = 1;
            }
        }
    }
    pthread_mutex_unlock(&tile_lock);
    return ok;
}

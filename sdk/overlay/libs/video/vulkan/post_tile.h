/* Private compute queue for a synchronous, guest-visible post tile. No
 * graphics command buffer or descriptor can be touched by an SPU worker. */
static pthread_mutex_t tile_lock = PTHREAD_MUTEX_INITIALIZER;
static struct {
    VkQueue queue;
    u32 family;
    VkCommandPool commands;
    VkCommandBuffer cb;
    VkDescriptorPool pool;
    VkDescriptorSetLayout bindings;
    VkDescriptorSet set;
    VkPipelineLayout layout;
    VkPipeline pipeline;
    VkFence done;
    vk_buffer storage;
    int failed;
} tile;

static void tile_shutdown(void)
{
    pthread_mutex_lock(&tile_lock);
    if (tile.queue) {
        if (tile.failed) vk_device_idle();
        if (tile.commands) pvkDestroyCommandPool(s_vk.device, tile.commands, NULL);
        if (tile.done) pvkDestroyFence(s_vk.device, tile.done, NULL);
        if (tile.pipeline) pvkDestroyPipeline(s_vk.device, tile.pipeline, NULL);
        if (tile.layout) pvkDestroyPipelineLayout(s_vk.device, tile.layout, NULL);
        if (tile.pool) pvkDestroyDescriptorPool(s_vk.device, tile.pool, NULL);
        if (tile.bindings) pvkDestroyDescriptorSetLayout(s_vk.device, tile.bindings, NULL);
        vk_destroy_buffer(&tile.storage);
        memset(&tile, 0, sizeof tile);
    }
    pthread_mutex_unlock(&tile_lock);
}

static int tile_create(const u32* code, size_t bytes)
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
    if (vk_create_host_buffer_with_preference(&tile.storage, 512u << 10,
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
    VkShaderModule shader;
    if (vk_create_shader(code, bytes, &shader)) return -1;
    const VkComputePipelineCreateInfo ci = { .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                   .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = shader, .pName = "main" },
        .layout = tile.layout };
    VkResult result = pvkCreateComputePipelines(s_vk.device, vk_pipeline_cache(), 1, &ci, NULL, &tile.pipeline);
    pvkDestroyShaderModule(s_vk.device, shader, NULL);
    VK_CHECK(result, "tile pipeline");
    return 0;
}

static int tile_run(const void* src, void* dst, u32 width, u32 rows, u32 pitch, u32 bpp)
{
    const u32 src_bytes = (rows+1)*pitch + (width+2)*bpp;
    const u32 args[] = {width, rows, pitch/4, (pitch+bpp)/4, bpp/4, 65536};
    memcpy(tile.storage.ptr, src, src_bytes);
    const VkCommandBufferBeginInfo begin = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    VK_CHECK(pvkBeginCommandBuffer(tile.cb, &begin), "tile begin");
    pvkCmdBindPipeline(tile.cb, VK_PIPELINE_BIND_POINT_COMPUTE, tile.pipeline);
    pvkCmdBindDescriptorSets(tile.cb, VK_PIPELINE_BIND_POINT_COMPUTE, tile.layout,
                             0, 1, &tile.set, 0, NULL);
    pvkCmdPushConstants(tile.cb, tile.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof args, args);
    pvkCmdDispatch(tile.cb, (width+7)/8, (rows+7)/8, 1);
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
    memcpy(dst, (const u8*)tile.storage.ptr + 262144, width*rows*4*bpp);
    return 0;
}

int rsx_vk_upsample_tile(const u32* code, size_t bytes, const void* src, void* dst,
                         u32 width, u32 rows, u32 pitch, u32 bpp)
{
    if (!width || width > 4096 || !rows || rows > 4096 || (bpp != 4 && bpp != 8) ||
        pitch % 4 || pitch < (width+2)*bpp || (u64)(rows+1)*pitch + (width+2)*bpp > 262144 ||
        width*rows*4*bpp > 262144 || pthread_mutex_trylock(&tile_lock)) return 0;
    int ok = 0;
    if (tile.queue && !tile.failed) {
        if ((!tile.pipeline && tile_create(code, bytes)) ||
            tile_run(src, dst, width, rows, pitch, bpp)) tile.failed = 1;
        else ok = 1;
    }
    pthread_mutex_unlock(&tile_lock);
    return ok;
}

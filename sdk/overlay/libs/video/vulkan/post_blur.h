/* Slot zero belongs to synchronous kernels. Each other slot contains a
 * private input/output pair. The vertical pass reads the horizontal
 * result in place after a device barrier; neither pass owns guest memory. */
static int blur_record(blur_slot* slot, VkPipeline h, VkPipeline v, u32 ha, u32 va)
{
    if (!slot->cb) {
        const VkCommandBufferAllocateInfo alloc = {
            .sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool=tile.commands,.commandBufferCount=1 };
        VK_CHECK(pvkAllocateCommandBuffers(s_vk.device,&alloc,&slot->cb),"blur commands");
        const VkFenceCreateInfo info = {.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VK_CHECK(pvkCreateFence(s_vk.device,&info,NULL,&slot->fence),"blur fence");
    }
    if (slot->h == h && slot->v == v && slot->ha == ha && slot->va == va) return 0;
    VkCommandBuffer cb = slot->cb;
    const VkCommandBufferBeginInfo begin = {.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    VK_CHECK(pvkBeginCommandBuffer(cb,&begin),"blur begin");
    pvkCmdBindDescriptorSets(cb,VK_PIPELINE_BIND_POINT_COMPUTE,tile.layout,0,1,&tile.set,0,NULL);
    for (unsigned i=0;i<2;i++) {
        const u32 arg = i ? va : ha;
        u32 rows = ((arg >> 16) & 255) - (i ? 8 : 0);
        pvkCmdBindPipeline(cb,VK_PIPELINE_BIND_POINT_COMPUTE,i ? v : h);
        pvkCmdPushConstants(cb,tile.layout,VK_SHADER_STAGE_COMPUTE_BIT,0,sizeof arg,&arg);
        pvkCmdDispatch(cb,(rows*(arg&65535)+63)/64,1,1);
        const VkMemoryBarrier barrier = {.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .srcAccessMask=VK_ACCESS_SHADER_WRITE_BIT,
            .dstAccessMask=i ? VK_ACCESS_HOST_READ_BIT : VK_ACCESS_SHADER_READ_BIT};
        pvkCmdPipelineBarrier(cb,VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            i ? VK_PIPELINE_STAGE_HOST_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0,1,&barrier,0,NULL,0,NULL);
    }
    VK_CHECK(pvkEndCommandBuffer(cb),"blur end");
    slot->h=h; slot->v=v; slot->ha=ha; slot->va=va;
    return 0;
}

static int blur_ready(blur_slot* slot)
{
    if (!slot->pending) return 1;
    VkResult result = pvkWaitForFences(s_vk.device,1,&slot->fence,VK_TRUE,0);
    if (result == VK_TIMEOUT) return 0;
    if (result != VK_SUCCESS) { tile.failed=1; return 0; }
    slot->pending=0;
    return 1;
}

static int blur_submit(blur_slot* slot)
{
    const VkSubmitInfo submit = {.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount=1,.pCommandBuffers=&slot->cb};
    VK_CHECK(pvkResetFences(s_vk.device,1,&slot->fence),"blur reset");
    if (pthread_mutex_trylock(&s_vk.queue_mu)) return 1;
    VkResult result = pvkQueueSubmit(tile.queue,1,&submit,slot->fence);
    pthread_mutex_unlock(&s_vk.queue_mu);
    VK_CHECK(result,"blur submit");
    slot->pending=slot->valid=1;
    tile.submitted++;
    return 0;
}

int rsx_vk_blur_chain(const u32* code, size_t bytes, const u8* masks, const void* regs,
                     const u8* ls, const u32 ranges[][3], u32 lanes, u32 height,
                     u32 pair, u32 vertical, u32 first, u32 stride, void* output)
{
    if (pair>=4 || height<=8 || height>128 || !lanes || lanes>4096 ||
        !stride || stride>4096 || height*stride>262144 ||
        first>262144-height*stride || pthread_mutex_trylock(&tile_lock)) return 0;
    int used=0;
    if (!tile.queue || tile.failed || !tile.int64) goto out;
    VkPipeline pipeline;
    int result=tile_pipeline(code,bytes,&pipeline,masks,regs);
    if (result<0) tile.failed=1;
    if (result || tile.storage.size < (1+BLUR_SLOTS)*2u*BLUR_STATE) goto out;
    const u8* params=(const u8*)regs+81*16;
    /* The halfword path changes width several times within each frame. */
    unsigned width = stride==640 ? 0 : stride==1280 ? 1 : stride==320 ? 2 : 3;
    if (width==3 && stride!=160) goto out;
    pair=pair*4+width;
    if (vertical) {
        /* Capture only invariant vertical inputs. Address lanes 81 and
         * 82 are relocated to the matching horizontal destination. */
        tile.learned[pair].pipeline=pipeline;
        tile.learned[pair].lanes=lanes;
        tile.learned[pair].stride=stride;
        memcpy(tile.learned[pair].params,params,96);
        memcpy(tile.learned[pair].tables,ls+0x5de0,176);
        for (u32 i=0;i<BLUR_SLOTS && !tile.failed;i++) {
            blur_slot* slot=&tile.slots[i];
            if (!slot->valid || slot->pair!=pair || slot->v!=pipeline ||
                (slot->va&0xffffff)!=(lanes|(height<<16)) ||
                /* r84 is the checked scalar trip count; r85 is height. */
                memcmp(slot->params+32,params+32,20) ||
                memcmp(slot->params+80,params+80,16) ||
                memcmp(slot->tables,ls+0x5de0,176) || !blur_ready(slot)) continue;
            const u8* data=(const u8*)tile.storage.ptr+(i+1)*2u*BLUR_STATE;
            if (memcmp(data+BLUR_STATE+2048+slot->dst,ls+first,height*stride)) continue;
            memcpy(output,data+2048+slot->dst+4*stride,(height-8)*stride);
            used=1;
            tile.reused++;
            break;
        }
        tile.requests++;
        if (!(tile.requests & (tile.requests-1)))
            VK_LOG("blur chain: %u/%u reused, %u submissions\n",tile.reused,tile.requests,tile.submitted);
    } else if (tile.learned[pair].pipeline && tile.learned[pair].stride==stride) {
        u32 i=tile.next;
        blur_slot* slot=&tile.slots[i];
        tile.next=(i+1)%BLUR_SLOTS;
        if (!blur_ready(slot)) goto out;
        const u32 key=((i+1)<<24)|(height<<16);
        slot->valid=0;
        if (blur_record(slot,pipeline,tile.learned[pair].pipeline,key|lanes,
                        key|0x80000000u|tile.learned[pair].lanes)) {
            tile.failed=1;
            goto out;
        }
        u8* data=(u8*)tile.storage.ptr+(i+1)*2u*BLUR_STATE;
        memcpy(data,regs,2048);
        for (unsigned k=0;k<2;k++)
            memcpy(data+2048+ranges[k][0],ls+ranges[k][0],ranges[k][1]);
        slot->dst=ranges[2][0];
        slot->pair=pair;
        memcpy(slot->tables,tile.learned[pair].tables,176);
        memcpy(slot->params,tile.learned[pair].params,96);
        u32 relocated=slot->dst+stride;
        memcpy(slot->params,&relocated,4);
        memcpy(slot->params+16,&relocated,4);
        memcpy(data+BLUR_STATE+81*16,slot->params,96);
        memcpy(data+BLUR_STATE+2048+0x5de0,slot->tables,176);
        if (blur_submit(slot)<0) tile.failed=1;
    }
out:
    pthread_mutex_unlock(&tile_lock);
    return used;
}

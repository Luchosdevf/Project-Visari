/* One differential dispatch per effect. Rows are independent snapshots,
 * not a claim that these jobs share a frame or can defer guest PUTs. */
int rsx_vk_post_grid(const u32* code, size_t bytes, const void* regs, const void* ls,
                     const u8* masks, unsigned lanes, unsigned id, const char* pc,
                     void (*reference)(void*,void*), void* opaque)
{
    if (id>=POST_GRIDS || !lanes || lanes>4096 || pthread_mutex_trylock(&tile_lock)) return 0;
    post_grid* grid=&tile.grids[id];
    int finished;
    if (!tile.queue || !tile.int64 || tile.failed || grid->count==POST_GRID_ROWS ||
        (grid->count && grid->lanes!=lanes)) goto out;
    VkPipeline pipeline;
    int rc=tile_pipeline(code,bytes,&pipeline,masks,regs);
    if (rc<0) tile.failed=1;
    const unsigned first=1+id*POST_GRID_ROWS;
    if (rc || tile.storage.size < (first+POST_GRID_ROWS)*2u*BLUR_STATE) goto out;
    u8* bank=(u8*)tile.storage.ptr+first*2u*BLUR_STATE;
    u8* input=bank+grid->count*2u*BLUR_STATE;
    memcpy(input,regs,2048);
    memcpy(input+2048,ls,262144);
    memcpy(input+BLUR_STATE,input,BLUR_STATE);
    grid->lanes=lanes;
    if (++grid->count==POST_GRID_ROWS) {
        const u32 args[6] = {(first<<16)|lanes};
        if (tile_dispatch(pipeline,args,(lanes+63)/64,POST_GRID_ROWS)) {
            tile.failed=1;
            goto out;
        }
        for (unsigned y=0;y<POST_GRID_ROWS;y++) {
            u8* state=bank+y*2u*BLUR_STATE;
            reference(opaque,state);
            if (memcmp(state,state+BLUR_STATE,BLUR_STATE)) {
                fprintf(stderr,"[post-vk] mismatch grid %s row=%u\n",pc,y);
                tile.failed=1;
                goto out;
            }
        }
        fprintf(stderr,"[post-vk] grid %s matched %u states x %u lanes\n",pc,POST_GRID_ROWS,lanes);
    }
out:
    finished=tile.failed || grid->count==POST_GRID_ROWS;
    pthread_mutex_unlock(&tile_lock);
    return finished;
}

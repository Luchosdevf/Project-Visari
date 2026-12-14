/* The lifted caller increments the row pointers before calling the inner
 * function. Reconstruct the next call's arguments, including unused lanes. */
static void blur_next(u128* r, unsigned vertical, unsigned counter)
{
    r[3] = r[81];
    r[4] = r[82];
    r[5] = r[83];
    if (vertical) r[6] = r[84];
    r[81] = spu_a(r[81], r[85+vertical]);
    r[82] = spu_a(r[82], r[vertical ? 83 : 86]);
    r[counter] = spu_ai(r[counter],1);
}

static int blur_batch(spu_context* ctx, const uint32_t* code, size_t bytes,
                      unsigned counter, unsigned step, unsigned count, const char* pc,
                      const post_span* spans, const uint8_t* masks, unsigned* hits,
                      void (*reference)(u128*, uint8_t*),
                      void (*prefix)(spu_context*, u128*),
                      unsigned vertical, unsigned link, unsigned outer)
{
    static SPU_THREAD_LOCAL int mode = -1;
    if (mode < 0) {
        const char* v = getenv("PS3_K3_POST_VK");
        const char* effect = getenv("PS3_K3_POST_EFFECT");
        mode = !v || (effect && strcmp(effect,K3_POST_EFFECT)) ? 0 :
               !strcmp(v,"verify-blur") ? 2 : !strcmp(v,"blur");
    }
    u128* r = ctx->gpr;
    if (!mode || r[0]._u32[0] != link || r[outer]._u32[0] != 1) return 0;
    unsigned done = __atomic_load_n(hits,__ATOMIC_RELAXED);
    if (done == UINT32_MAX) return 0;
    const unsigned height = r[84+vertical]._u32[0], stride = r[85+vertical]._u32[0];
    const unsigned n = r[counter]._u32[0], lanes = n/step;
    if (height < 2 || height > 128 || !lanes || lanes > 4096 || n%step ||
        n != r[83+vertical]._u32[0] || !stride || stride > 4096 || (stride & 15))
        return 0;
    const unsigned dst = r[81]._u32[0] - stride;
    if (dst < 0x6400 || (dst & 15) || dst >= SPU_LS_SIZE ||
        height*stride > SPU_LS_SIZE-dst) return 0;
    const unsigned pitch = r[vertical ? 83 : 86]._u32[0];
    if (pitch < stride || pitch > 4096 || (pitch & 15)) return 0;
    /* Include the prologue's left/right samples or three adjacent rows
     * on each side, plus the software pipeline's final read-ahead. */
    const unsigned first = r[82]._u32[0] - pitch;
    const unsigned halo = vertical ? 3*pitch : 32;
    if ((first & 15) || first < halo || first >= SPU_LS_SIZE) return 0;
    unsigned src = first-halo, end = first+stride+halo;
    uint32_t row[16][3];
    if (!post_independent(r,spans,count,lanes,row)) return 0;
    for (unsigned k=0;k<count;k++) {
        unsigned a = row[k][0], b = a+row[k][1];
        if (row[k][2]) {
            if (k+1 != count || a != dst || b-a != stride) return 0;
        } else {
            if (a < src) src = a;
            if (b > end) end = b;
        }
    }
    end += (height-1)*pitch;
    if (end > SPU_LS_SIZE || (src < dst+height*stride && dst < end)) return 0;
    const uint32_t ranges[][3] = {{src,end-src,0},{vertical ? 0x5de0 : 0x6350,0xb0,0},
                                  {dst,height*stride,1}};
    int verify = mode == 2 || done < 8;
    uint8_t* check = verify ? malloc(2048+SPU_LS_SIZE) : NULL;
    if (verify && !check) return 0;
    int used = rsx_vk_post_loop(code,bytes,r,ctx->ls,check,masks,lanes,ranges,3,height);
    if (used) {
        u128* gpu = verify ? (u128*)check : r;
        u128 rows = spu_splat_u32(height-1);
        gpu[81] = spu_a(gpu[81],spu__x8_st(_mm_mullo_epi32(spu__x8_ld(rows),spu__x8_ld(r[85+vertical]))));
        gpu[82] = spu_a(gpu[82],spu__x8_st(_mm_mullo_epi32(spu__x8_ld(rows),spu__x8_ld(r[vertical ? 83 : 86]))));
        gpu[outer] = spu_a(gpu[outer],rows);
    }
    if (used && verify) {
        for (unsigned y=0;y<height;y++) {
            if (y) {
                blur_next(r,vertical,outer);
                prefix(ctx,r);
            }
            reference(r,ctx->ls);
        }
        if (memcmp(check,r,2048) || memcmp(check+2048,ctx->ls,SPU_LS_SIZE)) {
            fprintf(stderr,"[blur-batch] mismatch %s %s\n",K3_POST_EFFECT,pc);
            __atomic_store_n(hits,UINT32_MAX,__ATOMIC_RELAXED);
        }
    }
    free(check);
    if (used && __atomic_compare_exchange_n(hits,&done,done+1,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED)
        && (done == 0 || done == 7 || done == 8 || !((done+1)&1023)))
        fprintf(stderr,"[blur-batch] %s %s %s count=%u rows=%u lanes=%u\n",
                K3_POST_EFFECT,pc,verify?"matched":"published",done+1,height,lanes);
    return used;
}

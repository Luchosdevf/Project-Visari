#if defined(K3_UPSAMPLE_SIMD) && defined(__AVX2__) && !defined(SPU_SCALAR_HELPERS)
static inline __m256i up_blend(__m256i a, __m256i b, int alpha)
{
    if (alpha) {
        __m256i k = _mm256_shuffle_epi8(a,_mm256_setr_epi8(
            0,0,0,0,4,4,4,4,8,8,8,8,12,12,12,12,
            0,0,0,0,4,4,4,4,8,8,8,8,12,12,12,12));
        __m256i zero = _mm256_setzero_si256(), scale = _mm256_set1_epi16(256);
        __m256i lo = _mm256_mullo_epi16(_mm256_unpacklo_epi8(b,zero),
            _mm256_sub_epi16(scale,_mm256_unpacklo_epi8(k,zero)));
        __m256i hi = _mm256_mullo_epi16(_mm256_unpackhi_epi8(b,zero),
            _mm256_sub_epi16(scale,_mm256_unpackhi_epi8(k,zero)));
        b = _mm256_packus_epi16(_mm256_srli_epi16(lo,8),_mm256_srli_epi16(hi,8));
    }
    return _mm256_adds_epu8(a,b);
}

/* At the back edge the prologue has already loaded both original inputs.
 * Preserve its non-loop outputs and replay the last two vector iterations
 * through the lifted prologue to reconstruct the pipeline and read-aheads. */
static int up_blend_prefix(spu_context* ctx, int alpha, void (*tail)(spu_context*))
{
    u128* r = ctx->gpr;
    unsigned n = r[5]._u32[0];
    if (n < 16 || n > 16384 || n%8 || !up_enabled(ctx)) return 0;
    static SPU_THREAD_LOCAL int enabled = -1;
    if (enabled < 0) {
        const char* opt = getenv("PS3_K3_BLEND_SIMD");
        enabled = opt && !strcmp(opt,"1");
    }
    if (!enabled) return 0;
    u128 dst = spu_ai(r[2],-16), src = spu_ai(r[12],alpha ? -16 : -32);
    unsigned d = dst._u32[0], s = src._u32[0], bytes = n*4;
    if ((d|s)&15 || d<0x6000 || s<0x6000 ||
        d>SPU_LS_SIZE-bytes-32 || s>SPU_LS_SIZE-bytes-32 ||
        (d<s+bytes+32 && s<d+bytes+32)) return 0;
    static const unsigned char masks[][16] = {
        {128,128,128,128,128,128,128,128,3,7,11,15,19,23,27,31},
        {128,128,128,12,128,128,128,13,128,128,128,14,128,128,128,15},
        {128,128,128,8,128,128,128,9,128,128,128,10,128,128,128,11},
        {128,128,128,4,128,128,128,5,128,128,128,6,128,128,128,7},
        {128,128,128,3,128,128,128,3,128,128,128,3,128,128,128,3},
        {128,128,128,0,128,128,128,1,128,128,128,2,128,128,128,3},
        {3,7,11,15,19,23,27,31,128,128,128,128,128,128,128,128}
    };
    if (memcmp(ctx->ls+0x5a70,masks,96) || memcmp(ctx->ls+0x5af0,masks[6],16)) return 0;
    static const unsigned char keep[2][11] = {
        {7,44,45,46,47,48,49,50,51,52,53},
        {62,64,67,69,70,71,72,74,75,76,77}
    };
    u128 saved[11], r66 = r[66];
    for (unsigned i=0;i<11;i++) saved[i]=r[keep[alpha][i]];
    for (unsigned i=0;i<bytes-32;i+=32) {
        __m256i a = _mm256_loadu_si256((const __m256i*)(ctx->ls+d+i));
        __m256i b = _mm256_loadu_si256((const __m256i*)(ctx->ls+s+i));
        _mm256_storeu_si256((__m256i*)(ctx->ls+d+i),up_blend(a,b,alpha));
    }
    r[3] = spu_a(dst,spu_splat_u32(bytes-32));
    r[4] = spu_a(src,spu_splat_u32(bytes-32));
    r[5] = spu_sf(spu_splat_u32(n-8),r[5]);
    tail(ctx);
    for (unsigned i=0;i<11;i++) r[keep[alpha][i]]=saved[i];
    if (!alpha) r[66]=r66;
    return 1;
}
#else
#define up_blend_prefix(ctx,alpha,tail) 0
#endif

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

#ifdef K3_CHAIN_COMPUTE
#include "k3_chain_spv.h"
int rsx_vk_scene_chain(const uint32_t*, size_t, const void*, const void*, uint32_t, void*);
enum { CHAIN_BYTES = 640*60 };
static SPU_THREAD_LOCAL struct {
    const spu_context* owner;
    unsigned dst, layer, publish;
    int alpha;
    unsigned char input[CHAIN_BYTES], output[2*CHAIN_BYTES];
} chain;
static unsigned chain_checks[2], chain_failed;

static int chain_begin(spu_context* ctx, unsigned src, unsigned dst, int publish)
{
    chain.owner = NULL;
    unsigned desc = ctx->gpr[86]._u32[0] & ~15u;
    unsigned flags = spu_ls_read32(ctx,desc+24) & 0x1800;
    unsigned layer = spu_ls_read32(ctx,ctx->gpr[1]._u32[0]+192);
    if (!flags || spu_ls_read32(ctx,desc+20) != 0x00a0003c ||
        layer < 0x6000 || layer > 0x3e000-CHAIN_BYTES || (layer & 15) ||
        (layer < dst+CHAIN_BYTES && dst < layer+CHAIN_BYTES) ||
        __atomic_load_n(&chain_failed,__ATOMIC_RELAXED)) return 0;
    int alpha = !!(flags & 0x800);
    memcpy(chain.input,ctx->ls+layer,CHAIN_BYTES);
    if (!rsx_vk_scene_chain(k3_chain_spv,sizeof k3_chain_spv,ctx->ls+src-356,
                            chain.input,alpha,chain.output)) return 0;
    chain.owner = ctx;
    chain.dst = dst;
    chain.layer = layer;
    chain.alpha = alpha;
    chain.publish = publish && __atomic_load_n(&chain_checks[alpha],__ATOMIC_RELAXED) >= 8;
    if (chain.publish) memcpy(ctx->ls+dst,chain.output,CHAIN_BYTES-1280);
    return chain.publish;
}

static int chain_blend(spu_context* ctx, unsigned d, unsigned s, unsigned bytes, int alpha)
{
    if (chain.owner != ctx || bytes != CHAIN_BYTES || d != chain.dst ||
        s != chain.layer || alpha != chain.alpha) return 0;
    chain.owner = NULL;
    if (__atomic_load_n(&chain_failed,__ATOMIC_RELAXED) ||
        memcmp(chain.input,ctx->ls+s,bytes)) return 0;
    unsigned char* result = chain.output+bytes;
    if (memcmp(chain.output,ctx->ls+d,bytes)) {
        fprintf(stderr,"[chain] intermediate mismatch or changed LS; disabling\n");
        __atomic_store_n(&chain_failed,1,__ATOMIC_RELAXED);
        return 0;
    }
    if (chain.publish) {
        // The lifted epilogue needs the original last two vectors.
        memcpy(ctx->ls+d,result,bytes-32);
    } else {
        for (unsigned i=0;i<bytes;i+=32) {
            __m256i a = _mm256_loadu_si256((const __m256i*)(ctx->ls+d+i));
            __m256i b = _mm256_loadu_si256((const __m256i*)(ctx->ls+s+i));
            __m256i expected = up_blend(a,b,alpha);
            if (memcmp(&expected,result+i,32)) {
                fprintf(stderr,"[chain] blend mismatch at %u; disabling\n",i);
                __atomic_store_n(&chain_failed,1,__ATOMIC_RELAXED);
                return 0;
            }
        }
    }
    unsigned n = __atomic_add_fetch(&chain_checks[alpha],1,__ATOMIC_RELAXED);
    if (!(n & (n-1)) || n == 9)
        fprintf(stderr,"[chain] %s alpha=%d count=%u\n",chain.publish?"published":"matched",alpha,n);
    return chain.publish;
}
#endif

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
#ifdef K3_CHAIN_COMPUTE
    int fused = chain_blend(ctx,d,s,bytes,alpha);
#else
    const int fused = 0;
#endif
    for (unsigned i=0;!fused && i<bytes-32;i+=32) {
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

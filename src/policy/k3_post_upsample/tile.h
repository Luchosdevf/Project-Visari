#include "blend.h"
#if defined(K3_UPSAMPLE_SIMD) && defined(__AVX2__) && !defined(SPU_SCALAR_HELPERS)
#ifdef K3_TILE_COMPUTE
#include "k3_tile_spv.h"
int rsx_vk_upsample_tile(const uint32_t*, size_t, const void*, void*,
                         uint32_t, uint32_t, uint32_t, uint32_t);
#endif

#ifdef K3_SCENE_COMPUTE
#include "scene.h"
#endif
typedef struct { unsigned dst, bytes, bpp, scene, src; } tile_check;
static SPU_THREAD_LOCAL unsigned char tile_expected[65536];

// Two pixels per half of a vector. Interleave the left/right results into
// contiguous destination pixels before narrowing to bytes.
static inline __m256i tile_bytes(const unsigned char* p)
{
    return _mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i*)p));
}
static inline __m256i tile_mix(__m256i a, __m256i b)
{
    return _mm256_add_epi16(_mm256_add_epi16(a, _mm256_slli_epi16(a, 1)), b);
}
static inline void tile_row(const unsigned char* p, __m256i* l, __m256i* r)
{
    __m256i a = tile_bytes(p);
    *l = tile_mix(a, tile_bytes(p-4));
    *r = tile_mix(a, tile_bytes(p+4));
}
static inline void tile_store(unsigned char* dst, __m256i l, __m256i r,
                              __m256i vl, __m256i vr)
{
    l = _mm256_srli_epi16(tile_mix(l, vl), 4);
    r = _mm256_srli_epi16(tile_mix(r, vr), 4);
    _mm256_storeu_si256((__m256i*)dst, _mm256_packus_epi16(
        _mm256_unpacklo_epi64(l,r), _mm256_unpackhi_epi64(l,r)));
}
static void tile_rgba8(const unsigned char* src, unsigned char* dst, unsigned rows)
{
    for (unsigned x = 0; x < 320; x += 16) {
        __m256i al, ar, ml, mr, bl, br;
        tile_row(src+x-352, &al, &ar);
        tile_row(src+x, &ml, &mr);
        for (unsigned y = 0; y < rows; ++y) {
            tile_row(src+x+(y+1)*352, &bl, &br);
            tile_store(dst+2*x+y*1280, ml, mr, al, ar);
            tile_store(dst+2*x+y*1280+640, ml, mr, bl, br);
            al = ml; ar = mr; ml = bl; mr = br;
        }
    }
}

static inline __m256i tile_half(const unsigned char* p)
{
    __m128i a = _mm_loadu_si128((const __m128i*)p);
    return _mm256_cvtepu16_epi32(_mm_or_si128(_mm_slli_epi16(a,8),_mm_srli_epi16(a,8)));
}
static inline __m256i tile_triple(__m256i v)
{
    v = _mm256_srai_epi32(_mm256_slli_epi32(v,16),16);
    return _mm256_add_epi32(v, _mm256_slli_epi32(v,1));
}
static inline void tile_half_row(const unsigned char* p, __m256i* l, __m256i* r)
{
    __m256i c = tile_triple(tile_half(p));
    *l = _mm256_add_epi32(c,tile_half(p-8));
    *r = _mm256_add_epi32(c,tile_half(p+8));
}
static inline void tile_half_store(unsigned char* dst, __m256i l, __m256i r)
{
    __m256i mask = _mm256_set1_epi32(65535);
    l = _mm256_and_si256(_mm256_srli_epi32(l,4),mask);
    r = _mm256_and_si256(_mm256_srli_epi32(r,4),mask);
    __m256i v = _mm256_packus_epi32(l,r);
    _mm256_storeu_si256((__m256i*)dst,_mm256_or_si256(_mm256_slli_epi16(v,8),_mm256_srli_epi16(v,8)));
}
static void tile_rgba16(const unsigned char* src, unsigned char* dst, unsigned rows)
{
    for (unsigned x = 0; x < 160; x += 16) {
        __m256i al, ar, ml, mr, bl, br;
        tile_half_row(src+x-224, &al, &ar);
        tile_half_row(src+x, &ml, &mr);
        for (unsigned y = 0; y < rows; ++y) {
            tile_half_row(src+x+(y+1)*224, &bl, &br);
            __m256i l = tile_triple(ml), r = tile_triple(mr);
            tile_half_store(dst+2*x+y*640, _mm256_add_epi32(l,al), _mm256_add_epi32(r,ar));
            tile_half_store(dst+2*x+y*640+320, _mm256_add_epi32(l,bl), _mm256_add_epi32(r,br));
            al = ml; ar = mr; ml = bl; mr = br;
        }
    }
}

static tile_check tile_begin(spu_context* ctx)
{
    static SPU_THREAD_LOCAL int mode = -1;
    if (mode < 0) {
        const char* v = getenv("PS3_K3_UPSAMPLE_VK");
        mode = !v ? 0 : !strcmp(v, "verify") ? 2 : !strcmp(v, "1");
#ifdef K3_CHAIN_COMPUTE
        const char* fuse = getenv("PS3_K3_CHAIN");
        if (mode && fuse && !strcmp(fuse,"1")) mode = mode == 1 ? 7 : 8;
#endif
        const char* cpu = getenv("PS3_K3_UPSAMPLE_TILE");
        if (!mode && cpu) mode = !strcmp(cpu, "verify") ? 4 : !strcmp(cpu, "1") ? 3 : 0;
#ifdef K3_SCENE_COMPUTE
        if (!mode && scene_enabled()) mode = 5;
#endif
    }
    const tile_check none = {0};
    if (!mode || !up_enabled(ctx)) return none;
    u128* r = ctx->gpr;
    unsigned bpp = r[5]._u32[0], pitch = r[83]._u32[0], stride = r[84]._u32[0];
    unsigned src = r[90]._u32[0], dst = r[89]._u32[0], pairs = r[88]._u32[0];
    // Restrict to the two observed padded layouts. Keep the final row pair
    // on the SPU: it defines all live-out scratch registers, including the
    // speculative read aheads. The outer counters advance in all four lanes.
    if (!((bpp == 4 && pitch == 352 && stride == 640) ||
          (bpp == 8 && pitch == 224 && stride == 320)) ||
        pairs < 2 || pairs > 32 || ((src | dst) & 15) ||
        src < 0x6000 + pitch + 16 || dst < 0x6000 ||
        src > 0x3e000 - pairs*pitch - stride/2 - 32 ||
        dst > 0x3e000 - pairs*2*stride ||
        (dst < src + pairs*pitch + stride/2 + 32 &&
         src - pitch - 16 < dst + pairs*2*stride) ||
        r[86]._u32[0] < 0x3e000 || r[86]._u32[0] > 0x3ffd0 ||
        r[1]._u32[0] < 0x3e000) return none;
    static const unsigned char masks[][16] = {
        {3,7,11,15,19,23,27,31,128,128,128,128,128,128,128,128},
        {128,128,128,12,128,128,128,13,128,128,128,14,128,128,128,15},
        {128,128,128,8,128,128,128,9,128,128,128,10,128,128,128,11},
        {128,128,128,4,128,128,128,5,128,128,128,6,128,128,128,7},
        {128,128,128,0,128,128,128,1,128,128,128,2,128,128,128,3},
        {128,128,128,128,128,128,128,128,3,7,11,15,19,23,27,31},
        {128,128,24,25,128,128,26,27,128,128,28,29,128,128,30,31},
        {128,128,16,17,128,128,18,19,128,128,20,21,128,128,22,23},
        {2,3,6,7,10,11,14,15,18,19,22,23,26,27,30,31}
    };
    static const unsigned offsets[] = {0x5af0,0x5a80,0x5a90,0x5aa0,0x5ac0,0x5a70,
                                       0x5ad0,0x5ae0,0x5b00};
    for (unsigned i = bpp == 4 ? 0 : 6; i < (bpp == 4 ? 6 : 9); ++i)
        if (memcmp(ctx->ls + offsets[i], masks[i], 16)) return none;
    unsigned rows = pairs - 1;
    int index = -1;
#ifdef K3_CHAIN_COMPUTE
    if (mode >= 7 && (bpp != 4 || pairs != 30 || !chain_begin(ctx,src,dst,mode == 7)))
        return none;
#endif
#ifdef K3_SCENE_COMPUTE
    if (mode == 5) {
        if (bpp != 4 || pairs != 30 || (index = scene_index(ctx)) < 0) return none;
    }
#endif
    unsigned char* target = !(mode & 1) ? tile_expected : ctx->ls + dst;
    if (mode == 7) {
        // The GPU already supplied the prefix; retain the lifted last pair.
    } else if (mode >= 3) {
        if (bpp == 4) tile_rgba8(ctx->ls + src, target, rows);
        else tile_rgba16(ctx->ls + src, target, rows);
    }
#ifdef K3_TILE_COMPUTE
    else if (!rsx_vk_upsample_tile(k3_tile_spv, sizeof k3_tile_spv,
            ctx->ls + src - pitch - bpp, target,
            stride/(2*bpp), rows, pitch, bpp)) return none;
#else
    else return none;
#endif
    if (!(mode & 1)) return (tile_check){dst, rows*2*stride, bpp, 0, 0};
    unsigned out = bpp == 4 ? 80 : 89, in = bpp == 4 ? 82 : 90;
    unsigned counter = bpp == 4 ? 81 : 91;
    for (unsigned i = 0; i < rows; ++i) {
        r[out] = spu_a(r[out], r[87]);
        r[in] = spu_a(r[in], r[83]);
        r[counter] = spu_ai(r[counter], 1);
    }
    return (tile_check){dst, 0, bpp, (unsigned)(index+1), src};
}

static void tile_verify(spu_context* ctx, tile_check check)
{
#ifdef K3_SCENE_COMPUTE
    if (check.scene) scene_publish(ctx,check.scene-1,check.src,check.dst);
#endif
    if (!check.bytes) return;
    static unsigned counts[2];
    unsigned n = __atomic_add_fetch(&counts[check.bpp == 8], 1, __ATOMIC_RELAXED);
    if (memcmp(ctx->ls + check.dst, tile_expected, check.bytes)) {
        unsigned i = 0;
        while (i < check.bytes && ctx->ls[check.dst+i] == tile_expected[i]) ++i;
        fprintf(stderr, "[tile] mismatch bpp=%u byte=%u SPU=%u tile=%u\n",
                check.bpp, i, ctx->ls[check.dst+i], tile_expected[i]);
        abort();
    }
    if (!(n & (n-1))) fprintf(stderr, "[tile] verified bpp=%u count=%u\n", check.bpp, n);
}
#else
#define tile_begin(ctx) 0
#define tile_verify(ctx, check) ((void)(check))
typedef int tile_check;
#endif

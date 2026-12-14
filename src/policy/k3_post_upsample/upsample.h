#pragma once
#if (defined(K3_UPSAMPLE_SIMD) || defined(K3_POST_KERNEL)) && !defined(SPU_SCALAR_HELPERS)
static inline __m128i up_endian(__m128i x)
{
    return _mm_shuffle_epi8(x, _mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12));
}

static inline __m128i up_read(const uint8_t* ls, uint32_t addr)
{
    return up_endian(_mm_loadu_si128((const __m128i*)(ls + (addr & (SPU_LS_MASK & ~15u)))));
}

static inline void up_write(uint8_t* ls, uint32_t addr, __m128i v)
{
    _mm_storeu_si128((__m128i*)(ls + (addr & (SPU_LS_MASK & ~15u))), up_endian(v));
}

static inline __m128i up_shuffle(__m128i a, __m128i b, __m128i mask)
{
    return spu__x8_ld(spu_shufb(spu__x8_st(a), spu__x8_st(b), spu__x8_st(mask)));
}

#ifdef K3_POST_KERNEL
#include "../fi_vector.h"
#include "../post_float.h"
#ifdef K3_POST_81E80
/* Signed SPU comparison key: flush exponent zero, retain exponent 255. */
static inline __m128i post_order_key(__m128i bits)
{
    __m128i mag = _mm_and_si128(bits, _mm_set1_epi32(INT32_MAX));
    return _mm_and_si128(_mm_cmpgt_epi32(mag, _mm_set1_epi32(0x007fffff)),
                         _mm_sign_epi32(mag, bits));
}
#endif
#ifdef K3_POST_5A60
/* CFLTS 173: truncate with no scale. CVTT returns INT_MIN on overflow
 * and on exponent 255. Flip that sentinel only for positive overflow;
 * SPU exponent 255 represents a finite magnitude, not NaN. */
static inline __m128i post_trunc_sat(__m128i bits)
{
    __m128i value = _mm_cvttps_epi32(_mm_castsi128_ps(bits));
    return _mm_xor_si128(value, _mm_cmpgt_epi32(bits, _mm_set1_epi32(0x4effffff)));
}
#endif
#ifdef K3_MLAA_KERNEL
static inline unsigned mlaa_kernel_mask(void)
{
    static SPU_THREAD_LOCAL int mask = -1;
    if (mask < 0) {
        const char* option = getenv("PS3_K3_MLAA_KERNEL");
        mask = option && *option >= '0' && *option <= '3' && !option[1] ? *option - '0' : 0;
    }
    return (unsigned)mask;
}

/* Two unsigned byte sums per word. Each maddubs pair fits in 9 bits,
 * and the four-component sum fits in 10, so no saturation can occur. */
static inline __m128i mlaa_sumb(__m128i a, __m128i b)
{
    const __m128i ones = _mm_set1_epi8(1);
    const __m128i sums = _mm_hadd_epi16(_mm_maddubs_epi16(a, ones), _mm_maddubs_epi16(b, ones));
    return _mm_unpacklo_epi16(sums, _mm_srli_si128(sums, 8));
}

/* Same source for both halves: PSHUFB already ignores selector bit 4.
 * The injected bytes for special selectors are invariant across the row. */
static inline __m128i mlaa_shuffle(__m128i v, __m128i mask)
{
    const __m128i zero = _mm_setzero_si128();
    const __m128i idx = _mm_xor_si128(mask, _mm_set1_epi8(3));
    return _mm_or_si128(_mm_shuffle_epi8(v, idx), up_shuffle(zero, zero, mask));
}
#endif
#include K3_POST_KERNEL
#define UP_DISPATCH(pc) up_##pc
#else
static inline int up_fixed_enabled(void)
{
    static SPU_THREAD_LOCAL int enabled = -1;
    if (enabled < 0) {
        const char* opt = getenv("PS3_K3_UPSAMPLE_FIXED");
        enabled = opt && !strcmp(opt, "1");
    }
    return enabled;
}
#include "k3_upsample.inc"
#define UP_DISPATCH(pc) select_##pc
#endif

#ifdef K3_DOF_KERNEL
/* Bit 0: final gather group. Bit 1: normalization and output conversion. */
static inline unsigned dof_kernel_mask(void)
{
    static SPU_THREAD_LOCAL int mask = -1;
    if (mask < 0) {
        const char* option = getenv("PS3_K3_DOF_KERNEL");
        mask = option && option[0] >= '0' && option[0] <= '3' && !option[1] ? option[0] - '0' : 0;
    }
    return (unsigned)mask;
}
#endif

static inline int up_enabled(const spu_context* ctx)
{
    static SPU_THREAD_LOCAL int enabled = -1;
    if (enabled < 0) {
#ifdef K3_DOF_KERNEL
        const char* option = getenv("PS3_K3_DOF_SIMD");
#elif defined(K3_MLAA_KERNEL)
        /* Each MLAA loop also checks its own bit, see MLAA_CONTINUE. */
#elif defined(K3_POST_5A60)
        const char* option = getenv("PS3_K3_POST_5A60");
#elif defined(K3_POST_81E80)
        const char* option = getenv("PS3_K3_POST_81E80");
#elif defined(K3_TRANSPOSE_KERNEL)
        const char* option = getenv("PS3_K3_TRANSPOSE_KERNEL");
#elif defined(K3_GEOMETRY_SIMD)
        const char* option = getenv("PS3_K3_GEOMETRY_KERNEL");
#elif defined(K3_POST_KERNEL)
        const char* option = getenv("PS3_K3_BLUR_SIMD");
#else
        const char* option = getenv("PS3_K3_UPSAMPLE_SIMD");
#endif
#ifdef K3_DOF_KERNEL
        enabled = (dof_kernel_mask() & 2) && (!option || !strcmp(option, "1"));
#elif defined(K3_MLAA_KERNEL)
        enabled = mlaa_kernel_mask() != 0;
#elif defined(K3_GEOMETRY_SIMD) || defined(K3_TRANSPOSE_KERNEL) || defined(K3_POST_5A60)
        enabled = option && !strcmp(option, "1");
#else
        enabled = !option || !strcmp(option, "1");
#endif
    }
    return enabled && ctx->ls == ctx->ls_store && !g_spu_ls_watch_n &&
           !g_spu_ls_probe && !g_spu_smc_watch && !(ctx->image_id == 2 && ctx->policy_mode);
}

/* Optional replay fixture. Only the owner of a private LS may snapshot it.
 * Record before and after the channel-free loop, never before DMA completion. */
static inline FILE* up_replay_begin(const char* pc, const spu_context* ctx, unsigned* count)
{
    static SPU_THREAD_LOCAL const char* directory;
    if (!directory) {
        directory = getenv("PS3_K3_CAPTURE_KERNELS");
        if (!directory) directory = "";
    }
    if (!*directory || __atomic_load_n(count, __ATOMIC_RELAXED) >= 8) return NULL;
    unsigned i = __atomic_fetch_add(count, 1, __ATOMIC_RELAXED);
    if (i >= 8) return NULL;
    char path[4096];
    int n = snprintf(path, sizeof path, "%s/%s-%u.ls", directory, pc, i);
    if (n < 0 || (size_t)n >= sizeof path) return NULL;
    FILE* f = fopen(path, "wbx");
    if (f) {
        fwrite(ctx->gpr, 1, sizeof ctx->gpr, f);
        fwrite(ctx->ls, 1, SPU_LS_SIZE, f);
    }
    return f;
}
#define UP_REPLAY_RUN(pc, exit_loop) do { if (up_enabled(ctx)) { \
    static unsigned captures; \
    FILE* fixture = up_replay_begin(#pc, ctx, &captures); \
    UP_DISPATCH(pc)(ctx->gpr, ctx->ls); \
    if (fixture) { \
        fwrite(ctx->gpr, 1, sizeof ctx->gpr, fixture); \
        fwrite(ctx->ls, 1, SPU_LS_SIZE, fixture); \
        fclose(fixture); \
    } \
    exit_loop; \
} } while (0)
#define UP_RUN(pc) UP_REPLAY_RUN(pc, SPU_RET(ctx))
#ifdef K3_POST_81E80
#define UP_CONTINUE(pc) UP_REPLAY_RUN(pc, goto after_##pc)
#else
#define UP_CONTINUE(pc) do { if (up_enabled(ctx)) { up_##pc(ctx->gpr, ctx->ls); goto after_##pc; } } while (0)
#endif
#define MLAA_CONTINUE(pc,bit) do { if (mlaa_kernel_mask() & (bit)) UP_CONTINUE(pc); } while (0)
#else
#define UP_RUN(pc) ((void)0)
#define UP_CONTINUE(pc) do { if (0) goto after_##pc; } while (0)
#define MLAA_CONTINUE(pc,bit) UP_CONTINUE(pc)
#endif

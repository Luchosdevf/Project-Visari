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

#endif
/* Same source for both halves: PSHUFB already ignores selector bit 4.
 * The injected bytes for special selectors can be hoisted for fixed masks. */
static inline __m128i up_shuffle_single(__m128i v, __m128i mask)
{
    const __m128i zero = _mm_setzero_si128();
    const __m128i idx = _mm_xor_si128(mask, _mm_set1_epi8(3));
    return _mm_or_si128(_mm_shuffle_epi8(v, idx), up_shuffle(zero, zero, mask));
}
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
#ifdef K3_POST_SPV
typedef struct { int write, a, b, bias, stride, width; } post_span;
#include K3_POST_SPV
int rsx_vk_post_loop(const uint32_t*, size_t, void*, void*, void*, const uint8_t*, unsigned,
                     const uint32_t (*)[3], unsigned, unsigned);
int rsx_vk_post_grid(const uint32_t*, size_t, const void*, const void*, const uint8_t*, unsigned,
                     unsigned, const char*,
                     void (*)(void*, void*), void*);
typedef struct {
    void (*run)(u128*, uint8_t*);
} post_reference;
static void post_grid_reference(void* opaque, void* state)
{
    ((post_reference*)opaque)->run(state, (uint8_t*)state+2048);
}

/* Each parallel lane reads the original LS. Reject wrap, read-after-write
 * dependencies, misaligned layouts and overlapping destination streams. */
static inline int post_independent(const u128* r, const post_span* spans, unsigned count,
                                   unsigned rows, uint32_t ranges[16][3])
{
    for (unsigned i = 0; i < count; ++i) {
        const post_span s = spans[i];
        unsigned addr = r[s.a]._u32[0] + s.bias;
        if (s.b < 128) addr += r[s.b]._u32[0];
        addr &= SPU_LS_MASK & ~15u;
        unsigned size = s.width + (rows-1)*s.stride;
        if (addr + size > SPU_LS_SIZE) return 0;
        ranges[i][0] = addr;
        ranges[i][1] = size;
        ranges[i][2] = s.write;
        if (!s.write) continue;
        for (unsigned j = 0; j < i; ++j) {
            unsigned start = ranges[j][0];
            if (addr >= start + ranges[j][1] || start >= addr + size) continue;
            // In-place MLAA reads ahead of its stores, never behind them.
            if (spans[j].write || spans[j].stride != s.stride || start < addr + s.stride)
                return 0;
        }
    }
    return 1;
}

static inline int post_gpu(spu_context* ctx, const uint32_t* code, size_t bytes,
                           unsigned counter, unsigned step, unsigned parallel, const char* pc,
                           const post_span* spans, const uint8_t* masks, unsigned* hits,
                           void (*reference)(u128*, uint8_t*), int grid)
{
    static SPU_THREAD_LOCAL int mode = -1;
    static SPU_THREAD_LOCAL unsigned minimum = 128;
    if (mode < 0) {
        const char* v = getenv("PS3_K3_POST_VK");
        const char* job = getenv("PS3_K3_POST_EFFECT");
        const char* threshold = getenv("PS3_K3_POST_MIN");
        if (threshold) minimum = strtoul(threshold, NULL, 10);
        mode = !v || (job && strcmp(job, K3_POST_EFFECT)) ? 0 :
               !strcmp(v, "verify") ? 2 : !strcmp(v, "1");
        /* The scene path owns Upsample, and the blur pair uses whole tiles.
         * Don't fall through to a second queue request on a failed batch. */
        if (v && !strcmp(v, "pipeline") && (!job || !strcmp(job, K3_POST_EFFECT)) &&
            (!strcmp(K3_POST_EFFECT, "motion_blur") ||
             !strcmp(K3_POST_EFFECT, "depth_of_field")))
            mode = 1;
        const char* batch = getenv("PS3_K3_POST_GRID");
        if (mode == 2 && batch && !strcmp(batch,"1")) mode = 3;
    }
    if (!mode) return 0;
    unsigned done = __atomic_load_n(hits, __ATOMIC_RELAXED);
    if (done == UINT32_MAX || (mode == 2 && done >= 8) || (mode == 3 && (grid < 0 || done))) return 0;
    const unsigned n = ctx->gpr[counter]._u32[0];
    if (!n || n % step || n / step > 4096) return 0;
    // Sequential kernels are differential oracles; per-row waits dwarf AVX2.
    if (mode == 1 && (!parallel || n / step < minimum)) return 0;
    uint32_t ranges[16][3];
    if (!post_independent(ctx->gpr, spans, parallel, n / step, ranges)) return 0;
    _Static_assert(sizeof ctx->gpr == 2048 && SPU_LS_SIZE == 262144, "post state layout");
    if (mode == 3) {
        post_reference ref = {reference};
        if (rsx_vk_post_grid(code,bytes,ctx->gpr,ctx->ls,masks,n/step,grid,pc,post_grid_reference,&ref))
            __atomic_store_n(hits,UINT32_MAX,__ATOMIC_RELAXED);
        return 0;
    }
    uint8_t* check = done < 8 ? malloc(2048 + SPU_LS_SIZE) : NULL;
    if (done < 8 && !check) return 0;
    if (!rsx_vk_post_loop(code, bytes, ctx->gpr, ctx->ls, check, masks, parallel ? n / step : 0,
                          ranges, parallel, 0)) {
        free(check);
        return 0;
    }
    if (check) {
        reference(ctx->gpr, ctx->ls);
        if (memcmp(check, ctx->gpr, 2048) || memcmp(check + 2048, ctx->ls, SPU_LS_SIZE)) {
            size_t i = 0;
            while (i < 2048 && check[i] == ((uint8_t*)ctx->gpr)[i]) ++i;
            size_t j = 0;
            while (j < SPU_LS_SIZE && check[2048+j] == ctx->ls[j]) ++j;
            fprintf(stderr, "[post-vk] mismatch %s:%s count=%u gpr-byte=%zu ls=%zx\n",
                    K3_POST_EFFECT, pc, n, i, j);
            free(check);
            __atomic_store_n(hits, UINT32_MAX, __ATOMIC_RELAXED);
            return 1;
        }
        free(check);
    }
    unsigned count = done + 1;
    if (!__atomic_compare_exchange_n(hits, &done, count, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
        return 1;
    if (count == 1 || count == 8 || count == 9 || !(count & 65535))
        fprintf(stderr, "[post-vk] %s:%s %s %u\n", K3_POST_EFFECT, pc,
                count <= 8 ? "matched" : "dispatched", count);
    return 1;
}
#ifdef K3_BLUR_BATCH
#include "blur_batch.h"
#define POST_BATCH(pc) blur_batch(ctx, vk_##pc, sizeof vk_##pc, VK_COUNT_##pc, #pc, \
    spans_##pc, masks_##pc, &batch_hits, UP_DISPATCH(pc), BATCH_##pc)
#else
#define POST_BATCH(pc) 0
#endif
#define POST_RUN(pc) do { \
    static unsigned batch_hits __attribute__((unused)); \
    static unsigned hits; \
    if (!POST_BATCH(pc) && !post_gpu(ctx, vk_##pc, sizeof vk_##pc, VK_COUNT_##pc, #pc, spans_##pc, masks_##pc, &hits, UP_DISPATCH(pc), grid_##pc)) \
        UP_DISPATCH(pc)(ctx->gpr, ctx->ls); \
} while (0)
#else
#define POST_RUN(pc) UP_DISPATCH(pc)(ctx->gpr, ctx->ls)
#endif
#define UP_REPLAY_RUN(pc, exit_loop) do { if (up_enabled(ctx)) { \
    static unsigned captures; \
    FILE* fixture = up_replay_begin(#pc, ctx, &captures); \
    POST_RUN(pc); \
    if (fixture) { \
        fwrite(ctx->gpr, 1, sizeof ctx->gpr, fixture); \
        fwrite(ctx->ls, 1, SPU_LS_SIZE, fixture); \
        fclose(fixture); \
    } \
    exit_loop; \
} } while (0)
#define UP_RUN(pc) UP_REPLAY_RUN(pc, SPU_RET(ctx))
#if defined(K3_POST_81E80) || defined(K3_POST_SPV)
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

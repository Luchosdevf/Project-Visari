#pragma once

/* Latch at job entry. Only the gather radius changes; the source alpha
 * remains available for the original normalization and composition. */
static SPU_THREAD_LOCAL unsigned dof_radius_shift;
static inline void dof_adjust_radius(u128* radius)
{
    if (dof_radius_shift)
        for (unsigned i = 0; i < 4; ++i)
            radius->_u32[i] >>= dof_radius_shift;
}

#if defined(__AVX2__) && !defined(SPU_SCALAR_HELPERS)
#include <immintrin.h>
#include "../fi_vector.h"

/* LS 0x5390: four independent RGBA accumulators, six taps per iteration.
 * Run the first five iterations here. The lifted sixth iteration materializes
 * all the guest temporaries, including those not live across the back edge. */
static inline __m128i dof_read(const uint8_t* ls, uint32_t address)
{
    const __m128i v = _mm_loadu_si128((const __m128i*)(ls + (address & 0x3fff0u)));
    return _mm_shuffle_epi8(v, _mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12));
}

static inline __m128i dof_high(__m128i a, __m128i scale)
{
    const __m128i high = _mm_mulhi_epi16(a, scale);
    return _mm_srai_epi32(_mm_slli_epi32(high, 16), 16);
}

static inline __m128i dof_madd(__m128i a, __m128i b, __m128i bias)
{
    return _mm_add_epi32(bias, _mm_madd_epi16(a, _mm_and_si128(b, _mm_set1_epi32(65535))));
}

static inline __m256i dof_pair(__m128i a, __m128i b)
{
    return _mm256_inserti128_si256(_mm256_castsi128_si256(a), b, 1);
}

typedef struct { __m256i ab, cd; } dof_pixels;

static inline dof_pixels dof_sample(const uint8_t* ls, uint32_t base, __m128i offsets)
{
    return (dof_pixels){
        dof_pair(dof_read(ls, base + _mm_extract_epi32(offsets, 0)),
                 dof_read(ls, base + _mm_extract_epi32(offsets, 1))),
        dof_pair(dof_read(ls, base + _mm_extract_epi32(offsets, 2)),
                 dof_read(ls, base + _mm_extract_epi32(offsets, 3)))
    };
}

static inline void dof_add(dof_pixels* sum, dof_pixels tap, __m256i* peak)
{
    *peak = _mm256_max_epu32(*peak, _mm256_max_epu32(tap.ab, tap.cd));
    /* Volatile asm keeps each addition inside the temporary MXCSR scope,
     * with the guest's rounding after every tap, even under inlining. */
    __asm__ volatile("vaddps %2, %1, %0" : "=x"(sum->ab) : "x"(sum->ab), "x"(tap.ab));
    __asm__ volatile("vaddps %2, %1, %0" : "=x"(sum->cd) : "x"(sum->cd), "x"(tap.cd));
}

static int dof_prefix(spu_context* ctx)
{
    u128* r = ctx->gpr;
    if (r[45]._u32[0] != 36 || ctx->ls != ctx->ls_store ||
        g_spu_ls_watch_n || g_spu_ls_probe || (ctx->image_id == 2 && ctx->policy_mode))
        return 0;
    const uint8_t* ls = ctx->ls;
    const uint32_t base = r[4]._u32[0];
#define V(i) spu__x8_ld(r[i])
    const __m128i scale = V(43), xstep = V(42), ystep = V(38), bias = V(37);
    __m128i x0 = V(58), x1 = V(60), x2 = V(53), x3 = V(52), x4 = V(49), x5 = V(61);
    __m128i y0 = V(19), y1 = V(47), y2 = V(55), y3 = V(57), y4 = V(56), y5 = V(23);
    __m128i next_x0 = V(48), next_x1 = V(50), next_y0 = V(20), next_y1 = V(51), next_y3 = V(13);
    __m128i off3 = V(54), off4b = V(76), bias3 = V(18);
    uint32_t xp = r[46]._u32[0], yp = r[67]._u32[0];
    dof_pixels sum = {dof_pair(V(41), V(40)), dof_pair(V(39), V(44))};
    dof_pixels tap5 = {dof_pair(V(66), V(68)), dof_pair(V(62), V(59))};
    __m128i a4 = V(73), c4 = V(75), d4 = V(74);
#undef V
    __m256i peak = _mm256_max_epu32(sum.ab, sum.cd);
    const unsigned csr = _mm_getcsr();
    _mm_setcsr(csr | _MM_ROUND_TOWARD_ZERO | _MM_FLUSH_ZERO_ON |
               _MM_DENORMALS_ZERO_ON | _MM_MASK_MASK);
    for (int group = 0; group < 5; ++group) {
        const __m128i off0 = dof_madd(y0, ystep, x0);
        const __m128i off1 = dof_madd(y1, ystep, x1);
        const __m128i off2 = dof_madd(y3, ystep, bias3);
        bias3 = dof_madd(dof_high(x3, scale), xstep, bias);
        const __m128i off5 = dof_madd(dof_high(y5, scale), ystep, dof_madd(x5, xstep, bias));
        const __m128i off4 = dof_madd(y4, ystep, dof_madd(dof_high(x4, scale), xstep, bias));
        const dof_pixels tap4 = {
            dof_pair(a4, dof_read(ls, base + _mm_cvtsi128_si32(off4b))), dof_pair(c4, d4)
        };
        dof_add(&sum, tap5, &peak);
        dof_add(&sum, tap4, &peak);
        dof_add(&sum, dof_sample(ls, base, off2), &peak);
        dof_add(&sum, dof_sample(ls, base, off3), &peak);
        dof_add(&sum, dof_sample(ls, base, off1), &peak);
        dof_add(&sum, dof_sample(ls, base, off0), &peak);
        off3 = dof_madd(y2, ystep, dof_madd(dof_high(x2, scale), xstep, bias));
        tap5 = dof_sample(ls, base, off5);
        a4 = dof_read(ls, base + _mm_extract_epi32(off4, 0));
        off4b = _mm_shuffle_epi32(off4, _MM_SHUFFLE(0,3,2,1));
        c4 = dof_read(ls, base + _mm_extract_epi32(off4, 2));
        d4 = dof_read(ls, base + _mm_extract_epi32(off4, 3));
        x0 = dof_madd(dof_high(next_x0, scale), xstep, bias);
        x1 = dof_madd(dof_high(next_x1, scale), xstep, bias);
        y0 = dof_high(next_y0, scale);
        y1 = dof_high(next_y1, scale);
        y3 = dof_high(next_y3, scale);
        xp += 96;
        next_x0 = dof_read(ls, xp - 96);
        next_x1 = dof_read(ls, xp - 80);
        x2 = dof_read(ls, xp - 64);
        x3 = dof_read(ls, xp - 48);
        x4 = dof_read(ls, xp - 32);
        x5 = dof_high(dof_read(ls, xp - 16), scale);
        next_y0 = dof_read(ls, yp - 96);
        next_y1 = dof_read(ls, yp - 80);
        y2 = dof_high(dof_read(ls, yp - 64), scale);
        next_y3 = dof_read(ls, yp - 48);
        y4 = dof_high(dof_read(ls, yp - 32), scale);
        y5 = dof_read(ls, yp - 16);
        yp += 96;
    }
    _mm_setcsr(csr);
    /* Unsigned bit order rejects negatives (also -0), extended SPU values
     * and magnitudes above 2^113. 31 such terms cannot overflow binary32.
     * No guest state has been modified if the whole loop needs replay. */
    const __m256i limit = _mm256_set1_epi32(0x78000000);
    if (_mm256_movemask_epi8(_mm256_cmpeq_epi32(_mm256_min_epu32(peak, limit), peak)) != -1)
        return 0;
#define PUT(i, v) r[i] = spu__x8_st(v)
    PUT(41, _mm256_castsi256_si128(sum.ab)); PUT(40, _mm256_extracti128_si256(sum.ab, 1));
    PUT(39, _mm256_castsi256_si128(sum.cd)); PUT(44, _mm256_extracti128_si256(sum.cd, 1));
    PUT(66, _mm256_castsi256_si128(tap5.ab)); PUT(68, _mm256_extracti128_si256(tap5.ab, 1));
    PUT(62, _mm256_castsi256_si128(tap5.cd)); PUT(59, _mm256_extracti128_si256(tap5.cd, 1));
    PUT(73, a4); PUT(76, off4b); PUT(75, c4); PUT(74, d4); PUT(54, off3); PUT(18, bias3);
    PUT(58, x0); PUT(60, x1); PUT(53, x2); PUT(52, x3); PUT(49, x4); PUT(61, x5);
    PUT(19, y0); PUT(47, y1); PUT(55, y2); PUT(57, y3); PUT(56, y4); PUT(23, y5);
    PUT(48, next_x0); PUT(50, next_x1); PUT(20, next_y0); PUT(51, next_y1); PUT(13, next_y3);
#undef PUT
    r[45] = spu_ai(r[45], -30);
    r[46] = spu_ai(r[46], 480);
    r[67] = spu_ai(r[67], 480);
    return 1;
}

static SPU_THREAD_LOCAL int dof_mode = -1;
static SPU_THREAD_LOCAL int dof_replay;

/* Only the last six taps remain after a successful prefix. Preserve the
 * lifted tail jump and all live-outs; the caller still performs the DMA. */
static inline int dof_finish(spu_context* ctx)
{
#if defined(K3_POST_KERNEL) && defined(K3_DOF_KERNEL)
    if ((dof_kernel_mask() & 1) && ctx->gpr[45]._u32[0] == 6) {
#ifdef K3_POST_SPV
        if (up_enabled(ctx)) POST_RUN(5390);
        else
#endif
            up_5390(ctx->gpr, ctx->ls);
        ctx->pc = 0x5570;
        g_spu_trampoline_fn = k3_post_depth_of_field_spu_func_00005570;
        return 1;
    }
#endif
    return 0;
}

static inline int dof_setting(void)
{
    if (dof_mode < 0) {
        const char* e = getenv("PS3_K3_DOF_SIMD");
        dof_mode = e && !strcmp(e, "verify") ? 2 : !e || !strcmp(e, "1");
    }
    return dof_mode;
}

/* LS 0x5668: FI interpolation. The hidden 1 is bit 32; an unsigned
 * borrow in the low word is exactly the normalization condition. */
static inline u128 dof_fi(u128 a, u128 estimate)
{
    const int mode = dof_setting();
    if (!mode) return spu_fi(a, estimate);
    u128 value = k3_fi_vector(a, estimate);
    if (mode == 2) {
        u128 ref = spu_fi(a, estimate);
        if (memcmp(&ref, &value, sizeof value)) {
            fprintf(stderr, "[dof] FI mismatch at LS 5668\n");
            abort();
        }
    }
    return value;
}

/* No stores or channel operations before the fixed tail jump at 0x5570. */
static __attribute__((noinline)) int dof_verify(spu_context* ctx)
{
    u128 before[128], expected[128];
    const uint32_t pc = ctx->pc;
    const unsigned csr = _mm_getcsr();
    memcpy(before, ctx->gpr, sizeof before);
    dof_replay = 1;
    k3_post_depth_of_field_spu_func_00005390(ctx);
    memcpy(expected, ctx->gpr, sizeof expected);
    memcpy(ctx->gpr, before, sizeof before);
    ctx->pc = pc;
    _mm_setcsr(csr);
    const int used = dof_prefix(ctx);
    if (csr != _mm_getcsr()) abort();
    if (!used || !dof_finish(ctx)) k3_post_depth_of_field_spu_func_00005390(ctx);
    dof_replay = 0;
    for (int i = 0; i < 128; ++i) {
        if (memcmp(&expected[i], &ctx->gpr[i], sizeof(u128))) {
            fprintf(stderr, "[dof] mismatch r%d at LS 5390, base=%x\n", i, before[4]._u32[0]);
            abort();
        }
    }
    static SPU_THREAD_LOCAL unsigned hits, calls;
    hits += used;
    if (!(++calls & 16383u))
        fprintf(stderr, "[dof] checked=%u native=%u\n", calls, hits);
    return 1;
}

static inline int dof_begin(spu_context* ctx)
{
    if (dof_replay) return 0;
    if (!dof_setting() || ctx->gpr[45]._u32[0] != 36 || ctx->ls != ctx->ls_store ||
        g_spu_ls_watch_n || g_spu_ls_probe || (ctx->image_id == 2 && ctx->policy_mode))
        return 0;
    if (dof_mode == 2) return dof_verify(ctx);
    return dof_prefix(ctx) && dof_finish(ctx);
}

static inline int dof_offsets_enabled(void)
{
    static SPU_THREAD_LOCAL int mode = -1;
    if (mode < 0) {
        const char* e = getenv("PS3_K3_DOF_OFFSETS");
        mode = e && !strcmp(e,"1");
    }
    return mode;
}

/* 5248 → 5390 → 5570. Retire whole quads without materializing the
 * software pipeline between them. Leave the last nonzero quad (and any
 * trailing zero-radius quads) to the SPU path for all temporary live-outs. */
static inline unsigned dof_quads(spu_context* ctx)
{
    u128* r = ctx->gpr;
    unsigned n = r[11]._u32[0];
    if (n < 8 || n > 4096 || n % 4 || ctx->ls != ctx->ls_store ||
        g_spu_ls_watch_n || g_spu_ls_probe || g_spu_smc_watch ||
        (ctx->image_id == 2 && ctx->policy_mode) || dof_setting() != 1) return 0;
    uint8_t* ls = ctx->ls;
    unsigned alpha = r[12]._u32[0], dst = r[10]._u32[0], src = r[4]._u32[0];
    if ((alpha | dst | src) & 15 || alpha > SPU_LS_SIZE-n*4 ||
        dst > SPU_LS_SIZE-n*16 || src > SPU_LS_SIZE-n*16 ||
        (dst < alpha+n*4 && alpha < dst+n*16)) return 0;
    unsigned last = n/4-1;
    const __m128i radius_bits = _mm_set1_epi32((int)(0xff000000u << dof_radius_shift));
    while (last && _mm_testz_si128(dof_read(ls, alpha+last*16), radius_bits))
        --last;
    if (!last) {
        if (!_mm_testz_si128(dof_read(ls,alpha),radius_bits)) return 0;
        /* A zero-only suffix changes no gather temporaries. Its last quad
         * is sufficient to reconstruct every register changed by 5558. */
        last = n/4-1;
    }
    const __m128i xs = spu__x8_ld(r[42]), ys = spu__x8_ld(r[38]), bias = spu__x8_ld(r[37]);
    const unsigned xt = r[9]._u32[0], yt = r[7]._u32[0];
    /* Only cache within this row. Reject wrapped, unaligned or writable
     * tables; even on a hit all 36 pixels are read again from current LS. */
    const int cache = dof_offsets_enabled() && !((xt|yt)&15) &&
        xt <= SPU_LS_SIZE-576 && yt <= SPU_LS_SIZE-576 &&
        (dst+16*n <= xt || xt+576 <= dst) && (dst+16*n <= yt || yt+576 <= dst);
    __m128i deltas[36], previous = _mm_setzero_si128();
    const unsigned csr = _mm_getcsr();
    _mm_setcsr(csr | _MM_ROUND_TOWARD_ZERO | _MM_FLUSH_ZERO_ON |
               _MM_DENORMALS_ZERO_ON | _MM_MASK_MASK);
    unsigned q = 0;
    for (; q < last; ++q) {
        const unsigned base = src+64*q;
        const __m128i scale = _mm_srl_epi32(dof_read(ls, alpha+16*q),
                                            _mm_cvtsi32_si128(24+dof_radius_shift));
        if (_mm_testz_si128(scale,scale)) {
            /* 5558 multiplies by the bit pattern 0x24, a denormal (SPU
             * zero), then adds the original pixel. Flush exponent zero
             * to +0, preserving even the extended exponent 255. */
            const __m256i exp = _mm256_set1_epi32(0x0000807f); /* big-endian LS */
            const __m256i zero = _mm256_setzero_si256();
            const __m256i a = _mm256_loadu_si256((const __m256i*)(ls+base));
            const __m256i b = _mm256_loadu_si256((const __m256i*)(ls+base+32));
            _mm256_storeu_si256((__m256i*)(ls+dst+64*q),
                _mm256_andnot_si256(_mm256_cmpeq_epi32(_mm256_and_si256(a,exp),zero),a));
            _mm256_storeu_si256((__m256i*)(ls+dst+64*q+32),
                _mm256_andnot_si256(_mm256_cmpeq_epi32(_mm256_and_si256(b,exp),zero),b));
            continue;
        }
        dof_pixels sum = {dof_pair(dof_read(ls,base),dof_read(ls,base+16)),
                          dof_pair(dof_read(ls,base+32),dof_read(ls,base+48))};
        __m256i peak = _mm256_max_epu32(sum.ab,sum.cd);
        if (cache && _mm_movemask_epi8(_mm_cmpeq_epi32(scale,previous)) == 65535) {
            for (unsigned i=0;i<36;i++)
                dof_add(&sum,dof_sample(ls,base,deltas[i]),&peak);
        } else for (unsigned group=0;group<36;group+=6) {
            for (int tap=5;tap>=0;--tap) {
                const unsigned offset = (group+tap)*16;
                __m128i x = dof_high(dof_read(ls,xt+offset),scale);
                __m128i y = dof_high(dof_read(ls,yt+offset),scale);
                __m128i delta = dof_madd(y,ys,dof_madd(x,xs,bias));
                if (cache) deltas[group+5-tap] = delta;
                dof_add(&sum,dof_sample(ls,base,delta),&peak);
            }
        }
        previous = scale;
        const __m256i limit = _mm256_set1_epi32(0x78000000);
        if (_mm256_movemask_epi8(_mm256_cmpeq_epi32(_mm256_min_epu32(peak,limit),peak)) != -1)
            break;
        const __m256i swap = _mm256_broadcastsi128_si256(
            _mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12));
        _mm256_storeu_si256((__m256i*)(ls+dst+64*q),_mm256_shuffle_epi8(sum.ab,swap));
        _mm256_storeu_si256((__m256i*)(ls+dst+64*q+32),_mm256_shuffle_epi8(sum.cd,swap));
    }
    _mm_setcsr(csr);
    r[4] = spu_ai(r[4],64*q);
    r[10] = spu_ai(r[10],64*q);
    r[11] = spu_ai(r[11],-4*(int)q);
    r[12] = spu_ai(r[12],16*q);
    return q;
}

static inline void dof_batch(spu_context* ctx)
{
    static SPU_THREAD_LOCAL int enabled = -1;
    if (enabled < 0) {
        const char* e = getenv("PS3_K3_DOF_BATCH");
        enabled = e && !strcmp(e,"1");
    }
    if (enabled) {
#if defined(K3_POST_KERNEL) && defined(K3_DOF_KERNEL)
        static unsigned captures;
        FILE* fixture = up_enabled(ctx) ? up_replay_begin("5248",ctx,&captures) : NULL;
        if (fixture) fclose(fixture); /* Input only: test_dof replays both paths. */
#endif
        dof_quads(ctx);
    }
}
#else
#define dof_batch(ctx) ((void)0)
static inline u128 dof_fi(u128 a, u128 estimate) { return spu_fi(a, estimate); }
static inline int dof_begin(spu_context* ctx) { (void)ctx; return 0; }
#endif

#pragma once

/* Only used inside the channel-free generated kernels. Round once per
 * SPU operation, flush denormal inputs and outputs and restore MXCSR on
 * exit. Explicit instructions keep arithmetic inside this thread's scope. */
static inline unsigned post_enter_rtz(void)
{
    unsigned saved = _mm_getcsr();
    _mm_setcsr(saved | _MM_ROUND_TOWARD_ZERO | _MM_DENORMALS_ZERO_ON |
               _MM_FLUSH_ZERO_ON | _MM_MASK_MASK);
    return saved;
}

/* SPU exponent 255 denotes finite numbers. On x86 those inputs propagate
 * infinity or NaN, and RTZ overflow saturates at FLT_MAX. Recompute these
 * rare vectors with the integer oracle; the SPU always returns +0. */
enum post_op { POST_ADD, POST_SUB, POST_MUL, POST_MADD };

#ifdef __AVX2__
static inline int geometry_fast_enabled(void)
{
    static SPU_THREAD_LOCAL int enabled = -1;
    if (enabled < 0) {
        const char* opt = getenv("PS3_K3_GEOMETRY_FAST");
        enabled = opt && !strcmp(opt, "1");
    }
    return enabled;
}

/* PSHUFB wraps selectors modulo 16; ignore all but the low nibble
 * before adding the byte offset in SPU (word-swapped) order. */
static inline __m128i geometry_rotate(__m128i x, __m128i count)
{
    const __m128i order = _mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    const __m128i offset = _mm_shuffle_epi8(_mm_and_si128(count, _mm_set1_epi32(15)),
                                             _mm_setzero_si128());
    return _mm_shuffle_epi8(x, _mm_xor_si128(_mm_add_epi8(order, offset), _mm_set1_epi8(3)));
}

static inline __m128i geometry_record_fast(__m128i value, __m128i* peak, int observable)
{
    /* Only -0 needs changing. Compare in parallel with the magnitude. */
    const __m128i negative_zero = _mm_cmpeq_epi32(value, _mm_set1_epi32(INT32_MIN));
    *peak = _mm_max_epi32(*peak, _mm_and_si128(value, _mm_set1_epi32(INT32_MAX)));
    return observable ? _mm_andnot_si128(negative_zero, value) : value;
}

static inline int geometry_batch_enabled(void)
{
    static SPU_THREAD_LOCAL int enabled = -1;
    if (enabled < 0) {
        const char* opt = getenv("PS3_K3_GEOMETRY_BATCH");
        enabled = opt && !strcmp(opt, "1");
    }
    return enabled;
}

/* Same RTZ instructions as post_f*, with one exceptional-range test
 * before the first LS store. Integer maxima also catch NaNs and infinity.
 * Canonicalize signed zero immediately: shuffles consume the raw bits. */
static inline __m128i geometry_record(__m128i value, __m128i* peak)
{
    const __m128i mag = _mm_and_si128(value, _mm_set1_epi32(INT32_MAX));
    *peak = _mm_max_epi32(*peak, mag);
    return _mm_andnot_si128(_mm_cmpeq_epi32(mag, _mm_setzero_si128()), value);
}

static inline int skin_convert_enabled(void)
{
    static SPU_THREAD_LOCAL int enabled = -1;
    if (enabled < 0) {
        const char* opt = getenv("PS3_K3_SKIN_CONVERT");
        enabled = opt && !strcmp(opt, "1");
    }
    return enabled;
}

static inline int post_convert_enabled(void)
{
    static SPU_THREAD_LOCAL int enabled = -1;
    if (enabled < 0) {
        const char* opt = getenv("PS3_K3_POST_CONVERT");
        enabled = opt && !strcmp(opt,"1");
    }
    return enabled;
}

/* RTZ makes discarding bit 0 exact for words >= 2^31: binary32 cannot
 * retain that bit. Restore the factor of two with the scale adjustment. */
static inline __m128i post_uint(__m128i x, int shift)
{
    const __m128i high = _mm_srai_epi32(x,31);
    const __m128i folded = _mm_blendv_epi8(x,_mm_srli_epi32(x,1),high);
    __m128i bits;
    __asm__ volatile("vcvtdq2ps %1, %0" : "=x"(bits) : "x"(folded));
    const __m128i scale = _mm_add_epi32(_mm_set1_epi32(shift << 23),
                                         _mm_slli_epi32(high,23));
    return _mm_max_epi32(_mm_sub_epi32(bits,scale),_mm_setzero_si128());
}

/* CSFLT 155, only inside the RTZ scope. Keep the conversion between
 * MXCSR changes, even if its input is loop invariant. */
static inline __m128i post_sint(__m128i x)
{
    __m128i bits;
    __asm__ volatile("vcvtdq2ps %1, %0" : "=x"(bits) : "x"(x));
    return bits;
}

/* CFLTS 142: truncate x * 2^31. Clamp the magnitude to one before
 * raising the exponent, including SPU exponent 255. Exponent-zero
 * inputs remain below one. CVTT returns INT_MIN at both boundaries;
 * only positive saturation needs that sentinel inverted. */
static inline __m128i post_q31(__m128i x)
{
    const __m128i sign = _mm_set1_epi32(INT32_MIN);
    const __m128i mag = _mm_min_epi32(_mm_andnot_si128(sign, x), _mm_set1_epi32(0x3f800000));
    const __m128i scaled = _mm_or_si128(_mm_and_si128(sign, x),
                                         _mm_add_epi32(mag, _mm_set1_epi32(31 << 23)));
    return _mm_xor_si128(_mm_cvttps_epi32(_mm_castsi128_ps(scaled)),
                         _mm_cmpgt_epi32(x, _mm_set1_epi32(0x3f7fffff)));
}

static inline __m128i post_recip_est(__m128i x)
{
    const __m128i index = _mm_and_si128(_mm_srli_epi32(x,18),_mm_set1_epi32(31));
    const __m128i frac = _mm_i32gather_epi32((const int*)spu_frest_fraction_lut,index,4);
    const __m128i exp = _mm_and_si128(_mm_srli_epi32(x,23),_mm_set1_epi32(255));
    __m128i inv = _mm_max_epi32(_mm_sub_epi32(_mm_set1_epi32(253),exp),_mm_setzero_si128());
    inv = _mm_sub_epi32(inv,_mm_slli_epi32(_mm_cmpeq_epi32(exp,_mm_setzero_si128()),1));
    return _mm_or_si128(_mm_and_si128(x,_mm_set1_epi32(INT32_MIN)),
                         _mm_or_si128(frac,_mm_slli_epi32(inv,23)));
}
#endif

static __attribute__((cold,noinline,unused)) __m128i
post_extended(enum post_op op, __m128i a, __m128i b, __m128i c)
{
    u128 x = spu__x8_st(a), y = spu__x8_st(b), z = spu__x8_st(c), out;
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t p = x._u32[i], q = y._u32[i];
        if (op == POST_MADD) out._u32[i] = spu__fma_lane(p, q, z._u32[i], 0, 0);
        else if (op == POST_MUL) out._u32[i] = spu__fm_lane(p, q);
        else out._u32[i] = spu__fa_lane(p, q ^ (op == POST_SUB ? 0x80000000u : 0));
    }
    return spu__x8_ld(out);
}

static inline __m128i post_finish(enum post_op op, __m128i result, __m128i a, __m128i b, __m128i c)
{
    const __m128i mag = _mm_and_si128(result, _mm_set1_epi32(INT32_MAX));
    const __m128i exceptional = _mm_cmpgt_epi32(mag, _mm_set1_epi32(0x7f7ffffe));
    if (__builtin_expect(_mm_movemask_epi8(exceptional) != 0, 0))
        return post_extended(op, a, b, c);
    return _mm_andnot_si128(_mm_cmpeq_epi32(mag, _mm_setzero_si128()), result);
}

static inline __m128i post_fa(__m128i a, __m128i b)
{
    __m128i r;
    __asm__ volatile("vaddps %2, %1, %0" : "=x"(r) : "x"(a), "x"(b));
    return post_finish(POST_ADD, r, a, b, _mm_setzero_si128());
}

static inline __m128i post_fs(__m128i a, __m128i b)
{
    __m128i r;
    __asm__ volatile("vsubps %2, %1, %0" : "=x"(r) : "x"(a), "x"(b));
    return post_finish(POST_SUB, r, a, b, _mm_setzero_si128());
}

static inline __m128i post_fm(__m128i a, __m128i b)
{
    __m128i r;
    __asm__ volatile("vmulps %2, %1, %0" : "=x"(r) : "x"(a), "x"(b));
    return post_finish(POST_MUL, r, a, b, _mm_setzero_si128());
}

static inline __m128i post_fma(__m128i a, __m128i b, __m128i c)
{
    __m128i r = c;
    __asm__ volatile("vfmadd231ps %2, %1, %0" : "+x"(r) : "x"(a), "x"(b));
    return post_finish(POST_MADD, r, a, b, c);
}

#pragma once

/* SPU FI: the hidden 1 is bit 32; an unsigned borrow in the low word
 * is exactly the normalization condition. Preserve exponent-zero flushing. */
static inline u128 k3_fi_vector(u128 a, u128 estimate)
{
    const __m128i e = spu__x8_ld(estimate);
    const __m128i base = _mm_slli_epi32(_mm_srli_epi32(e, 10), 19);
    const __m128i step = _mm_and_si128(e, _mm_set1_epi32(1023));
    const __m128i y = _mm_and_si128(spu__x8_ld(a), _mm_set1_epi32(0x7ffff));
    const __m128i product = _mm_mullo_epi32(step, y);
    const __m128i m = _mm_sub_epi32(base, product);
    const __m128i borrow = _mm_andnot_si128(
        _mm_cmpeq_epi32(_mm_min_epu32(product, base), product), _mm_set1_epi32(1));
    const __m128i exp = _mm_sub_epi32(spu__x8_bexp(e), borrow);
    const __m128i frac = _mm_srli_epi32(_mm_sllv_epi32(m, borrow), 9);
    const __m128i bits = _mm_or_si128(_mm_and_si128(e, _mm_set1_epi32(INT32_MIN)),
                                      _mm_or_si128(_mm_slli_epi32(exp, 23), frac));
    return spu__x8_st(_mm_and_si128(bits, _mm_cmpgt_epi32(exp, _mm_setzero_si128())));
}

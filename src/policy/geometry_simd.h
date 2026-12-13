#pragma once

/* SPU byte i is at host index i^3. Construct pshufb selectors directly
 * in destination order. Negative or past-end source indices zero-fill. */
static inline u128 k3_byte_move(u128 a, int offset, int rotate)
{
    const __m128i order = _mm_setr_epi8(3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    __m128i src = _mm_add_epi8(order, _mm_set1_epi8((char)offset));
    if (!rotate)
        src = _mm_or_si128(src, _mm_cmpgt_epi8(src, _mm_set1_epi8(15)));
    return spu__x8_st(_mm_shuffle_epi8(spu__x8_ld(a), _mm_xor_si128(src, _mm_set1_epi8(3))));
}

static inline u128 k3_mpya(u128 a, u128 b, u128 c)
{
    /* Zeroing the high multiplier makes each signed pairwise dot product
     * the single low-halfword product needed by MPYA. */
    __m128i low = _mm_and_si128(spu__x8_ld(b), _mm_set1_epi32(65535));
    return spu__x8_st(_mm_add_epi32(_mm_madd_epi16(spu__x8_ld(a), low), spu__x8_ld(c)));
}

#define spu_rotqby(a,b) k3_byte_move((a), (b)._u32[0] & 15, 1)
#define spu_shlqby(a,b) k3_byte_move((a), (b)._u32[0] & 31, 0)
#define spu_rotqmby(a,b) k3_byte_move((a), -(int)((0u - (b)._u32[0]) & 31), 0)
#define spu_mpya k3_mpya
#define spu_fi k3_fi_vector

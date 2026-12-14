#pragma once
#include "spu_helpers.h"

/* PB.Geometry packs many unaligned descriptors. SPU byte n occupies host
 * byte n^3. ROTQBY wraps at 16 bytes, CWD selects one aligned word. */
#define PB_INDEX(n, i) (((((i) ^ 3) + (n)) & 15) ^ 3)
#define PB_GROUP(n, i) PB_INDEX(n,i), PB_INDEX(n,i+1), PB_INDEX(n,i+2), PB_INDEX(n,i+3)
#define PB_ROW(n) {PB_GROUP(n,0), PB_GROUP(n,4), PB_GROUP(n,8), PB_GROUP(n,12)}
static inline u128 pb_rotate(u128 a, u128 b)
{
    static const uint8_t masks[16][16] = {
        PB_ROW(0), PB_ROW(1), PB_ROW(2), PB_ROW(3),
        PB_ROW(4), PB_ROW(5), PB_ROW(6), PB_ROW(7),
        PB_ROW(8), PB_ROW(9), PB_ROW(10), PB_ROW(11),
        PB_ROW(12), PB_ROW(13), PB_ROW(14), PB_ROW(15)
    };
    const __m128i mask = _mm_loadu_si128((const __m128i*)masks[b._u32[0] & 15]);
    return spu__x8_st(_mm_shuffle_epi8(spu__x8_ld(a), mask));
}
#undef PB_ROW
#undef PB_GROUP
#undef PB_INDEX

static inline u128 pb_cwd(u128 a, int offset)
{
    static const uint32_t masks[4][4] = {
        {0x00010203, 0x14151617, 0x18191a1b, 0x1c1d1e1f},
        {0x10111213, 0x00010203, 0x18191a1b, 0x1c1d1e1f},
        {0x10111213, 0x14151617, 0x00010203, 0x1c1d1e1f},
        {0x10111213, 0x14151617, 0x18191a1b, 0x00010203}
    };
    unsigned lane = ((a._u32[0] + (unsigned)offset) >> 2) & 3;
    return spu__x8_st(_mm_loadu_si128((const __m128i*)masks[lane]));
}

#ifndef SPU_SCALAR_HELPERS
#define spu_rotqby pb_rotate
#define spu_cwd pb_cwd
#endif

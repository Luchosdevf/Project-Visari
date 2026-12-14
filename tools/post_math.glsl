// SPU singles: no subnormals, exponent 255 is finite, one truncation.
#extension GL_ARB_gpu_shader_int64 : require
int exponentOf(uint a) { return int(a >> 23 & 255u); }
uint mant(uint a) { return (a & 0x7fffffu) | 0x800000u; }
int topBit(uint64_t a) {
    uint hi = uint(a >> 32);
    return hi == 0 ? findMSB(uint(a)) : 32 + findMSB(hi);
}
uint encodeSF(uint s, uint64_t a, int e) {
    if (a == 0) return 0;
    int top = topBit(a), biased = e + top + 127;
    if (biased < 1) return 0;
    if (biased > 255) return s | 0x7fffffffu;
    uint m = top > 23 ? uint(a >> (top-23)) : uint(a) << (23-top);
    return s | (uint(biased) << 23) | (m & 0x7fffffu);
}
// Product of two normalized 24-bit significands has its top bit at
// 46 or 47. Keep the upper 24 bits, with no intermediate rounding.
uint mulSF(uint x, uint y) {
    int ex = exponentOf(x), ey = exponentOf(y);
    if (ex == 0 || ey == 0) return 0u;
    uint high, low;
    umulExtended(mant(x), mant(y), high, low);
    uint carry = high >> 15;
    int e = ex + ey - 127 + int(carry);
    uint s = (x ^ y) & 0x80000000u;
    if (e < 1) return 0u;
    if (e > 255) return s | 0x7fffffffu;
    uint m = (high << (9u-carry)) | (low >> (23u+carry));
    return s | (uint(e) << 23) | (m & 0x7fffffu);
}
uint maddSF(uint x, uint y, uint z) {
    int ex = exponentOf(x), ey = exponentOf(y), ez = exponentOf(z);
    if (ex == 0 || ey == 0) return ez == 0 ? 0u : z;
    uint64_t a = uint64_t(mant(x)) * mant(y);
    uint s = (x ^ y) & 0x80000000u;
    if (ez == 0) return encodeSF(s, a, ex + ey - 300);
    // Align the larger term at bit 61, keeping space for carry and
    // cancellation. The smaller term's discarded tail becomes a sticky bit.
    int top = topBit(a);
    int ep = ex + ey - 300 + top, ec = ez - 127;
    a <<= 61-top;
    uint64_t b = uint64_t(mant(z)) << 38;
    uint t = z & 0x80000000u;
    if (ep < ec || (ep == ec && a < b)) {
        uint64_t tmp = a; a = b; b = tmp;
        uint u = s; s = t; t = u;
    }
    int d = min(62, abs(ep-ec));
    uint64_t small = b >> d;
    if ((small << d) != b) small |= 1ul;
    return encodeSF(s, s == t ? a + small : a - small, max(ep,ec) - 61);
}
uint cfltu(uint a, int imm) {
    int shift = exponentOf(a) - 150 + 173 - imm;
    if (int(a) < 0 || shift < -23) return 0;
    if (shift > 8) return ~0u;
    return shift < 0 ? mant(a) >> -shift : mant(a) << shift;
}
uint cuflt(uint a, int imm) { return encodeSF(0, uint64_t(a), imm-155); }
int orderSF(uint x) {
    int m = exponentOf(x) == 0 ? 0 : int(x & 0x7fffffffu);
    return int(x) < 0 ? -m : m;
}
uint frest(uint a) {
    const uint lut[32] = uint[32](FREST_VALUES);
    int e = exponentOf(a);
    return (a & 0x80000000u) | (uint(e == 0 ? 255 : max(253-e,0)) << 23)
           | lut[(a >> 18) & 31u];
}
uint fi(uint a, uint b) {
    uint m = (b >> 10) << 19, p = (b & 1023u) * (a & 0x7ffffu);
    int borrow = int(m < p), e = exponentOf(b) - borrow;
    return e <= 0 ? 0u : (b & 0x80000000u) | (uint(e) << 23) | ((m-p) << borrow >> 9);
}

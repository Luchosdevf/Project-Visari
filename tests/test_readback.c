/* Exercise the SDK's actual row kernels without a device or game files. */
#include <assert.h>
#include <math.h>
#include "rsx_draw_engine.c"

int main(void)
{
    if (!__builtin_cpu_supports("avx2")) return 77;
    float depth[1281];
    u8 packed[1280 * 4 + 32], color[sizeof packed], ref[sizeof packed];
    u32 seed = 17;
    for (unsigned pass = 0; pass < 4; ++pass) {
        for (unsigned w = 1; w <= 1280; ++w) {
            for (unsigned i = 0; i < w; ++i) {
                seed = 1664525u * seed + 1013904223u;
                float d = (float)((seed >> 8) / 16777215.0);
                if (pass == 0) memcpy(&d, &seed, sizeof d);
                if (pass == 1) d = ((seed >> 16) + 0.5f) / 65535.f;
                if (pass == 2 && i < 8)
                    d = (float[]){NAN, INFINITY, -INFINITY, -0.f, 0.f, 1.f, .5f, 1.5f}[i];
                depth[i + 1] = d;
                memcpy(color + 4*i, &seed, 4);
            }
            for (unsigned bpp = 2; bpp <= 4; bpp += 2) {
                memset(packed, 0xa5, sizeof packed);
                memset(ref, 0xa5, sizeof ref);
                unsigned n = bpp == 2 ? eng_pack_z16(packed+1, depth+1, w)
                                      : eng_pack_z24(packed+1, depth+1, w);
                assert(n == w - w % (32 / bpp));
                for (unsigned i = 0; i < n; ++i) {
                    float d = depth[i + 1];
                    if (!(d > 0)) d = 0;
                    if (d > 1) d = 1;
                    u32 z = bpp == 2 ? (u32)(d * 65535.f + .5f)
                                     : (u32)((double)d * 16777215. + .5) << 8;
                    for (unsigned j = 0; j < bpp; ++j)
                        ref[1 + i*bpp + j] = z >> (8 * (bpp - 1 - j));
                }
                /* The scalar tail and unaligned guards must be untouched. */
                assert(!memcmp(packed, ref, sizeof ref));
            }
            memset(packed, 0xa5, sizeof packed);
            memset(ref, 0xa5, sizeof ref);
            memcpy(ref+1, color, 4*w);
            eng_row_convert(ref+1, ref+1, w, 0, 1);
            eng_row_convert(packed+1, color, w, 0, 1);
            assert(!memcmp(packed, ref, sizeof ref));
        }
    }
    return 0;
}

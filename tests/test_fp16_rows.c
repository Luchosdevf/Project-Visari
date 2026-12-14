#include "rsx_texture_layout.h"
#include <assert.h>
#include <string.h>

int main(void)
{
    static u8 source[3 * (1280 * 8 + 64)], actual[sizeof source], expected[sizeof source];
    for (unsigned i = 0; i < sizeof source; ++i)
        source[i] = (u8)(i * 73 + (i >> 8));
    for (unsigned bpp = 4; bpp <= 8; bpp += 4) {
        for (unsigned w = 1; w <= 1280; ++w) {
            const unsigned bytes = w * bpp;
            const unsigned sp = bytes + 16, dp = bytes + 13;
            const unsigned src_offset = w % 16, dst_offset = (w * 3 + 7) % 16;
            rsx_tex_layout layout;
            rsx_texture_layout_pitched(bpp == 4 ? 0xbf : 0xba, w, 3, sp, &layout);
            assert(!layout.swizzled && layout.row_bytes == sp);
            memset(actual, 0xa5, sizeof actual);
            memset(expected, 0xa5, sizeof expected);
            for (unsigned y = 0; y < 3; ++y)
                for (unsigned i = 0; i < bytes; ++i)
                    expected[dst_offset + y * dp + i] = source[src_offset + y * sp + (i ^ 1)];
            rsx_texture_decode(actual + dst_offset, dp, source + src_offset, w, 3, &layout, 0);
            assert(!memcmp(actual, expected, sizeof actual));
        }
    }
}

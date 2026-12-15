/* Exercise the actual draw sink with the SDK's in-memory backend. */
#define main sdk_draw_suite
#include "tests/test_rsx_draw_engine.c"
#undef main

int main(void)
{
    if (sdk_draw_suite()) return 1;
    vm_base = calloc(1, GUEST_BYTES);
    if (!vm_base) return 1;
    engine_up();
    draw_triangle();
    m(0x181c, 0x71000);
    m(0x1820, 0x10); /* LOCAL, U16 */
    const u8 stream[] = {0,1, 1,2, 0,3, 0xff,0xff, 0,3, 1,2, 0,1};
    memcpy(vm_base + GUEST_LOCAL_EA + 0x71000, stream, sizeof stream);
    const u32 expected[] = {0,1,2,2,1,0};
    for (unsigned restart = 0; restart < 2; ++restart) {
        m(0x1dac, restart);
        m(0x1db0, 65535);
        m(M_BEGIN_END, RSX_PRIMITIVE_TRIANGLES);
        m(0x1824, (2u + restart) << 24);
        m(0x1824, (2u << 24) | 4u);
        m(M_BEGIN_END, 0);
        CHECK(stub.draw_vertices == 3 && stub.draw_indices == 6 &&
              !memcmp(stub.captured_indices, expected, sizeof expected),
              "U16 occurrence order across batches (restart %u)", restart);
    }
    engine_down();
    free(vm_base);
    return !!g_failures;
}

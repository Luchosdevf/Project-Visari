/* Link against the standalone runtime, substituting its Vulkan TU. */
#include "rsx_vulkan_backend.c"
#include <assert.h>
uint8_t* vm_base;

typedef struct { float expected; unsigned count, seen; int fail; } depth_check;

static int consume_depth(void* context, const float* rows)
{
    depth_check* check = context;
    assert(!s_eng_readback.buf && !check->seen);
    for (unsigned i = 0; i < check->count; ++i) assert(rows[i] == check->expected);
    ++check->seen;
    return check->fail;
}

int main(void)
{
    assert(!rsx_vulkan_backend_init(32, 32, "K3 residency"));
    assert(s_vk.eng_active && s_vk.batch_clears);
    u8 src[1024] = {0}, dst[1024];
    vk_draw_slice ordinary = {VK_NULL_HANDLE, dst, 0}, slots[4];
    const u64 first = s_vk_batch_id;
    assert(first > s_vk_batch_completed);
    for (int i = 0; i < 4; ++i) {
        src[13] = i; /* deliberately outside the lookup samples */
        slots[i] = vk_mesh_upload(ordinary, src, sizeof src, 0);
        assert(slots[i].buffer && !memcmp(slots[i].ptr, src, sizeof src));
        assert(vk_mesh_upload(ordinary, src, sizeof src, 1).ptr == slots[i].ptr);
    }
    src[13] = 4;
    assert(vk_mesh_upload(ordinary, src, sizeof src, 0).ptr == dst);
    assert(!memcmp(src, dst, sizeof src));
    for (int i = 0; i < 4; ++i) assert(((u8*)slots[i].ptr)[13] == i);

    u32 color = vk_eng_color_target_create(NULL, RSX_BE_FMT_R8G8B8A8, 16, 16, NULL, 64);
    assert(color);
    /* A report must also retire the other lane's earlier submission. */
    const float blue[] = {0, 0, 1, 1};
    for (u32 i = 0; i <= s_vk.eng_batch_limit; ++i)
        vk_eng_clear_color(NULL, color, blue);
    assert(s_vk_batch_count && s_vk_batch_lanes[s_vk_batch_lane ^ 1].batch_id);
    const u64 before_report = s_vk_batch_id;
    assert(!rsx_vulkan_backend_finish_reports());
    assert(!s_vk_batch_count && s_vk_batch_completed == before_report);
    assert(!s_vk_batch_lanes[0].batch_id && !s_vk_batch_lanes[1].batch_id);
    vk_eng_readback(NULL, color, 0, 0, 16, 16, dst, 64);
    for (unsigned j = 0; j < sizeof dst; ++j)
        assert(dst[j] == (u8)(255 * blue[j % 4]));
    u32 prev = 0;
    assert(s_vk.join_feedback == !strcmp(getenv("PS3RECOMP_VK_BATCH_FEEDBACK"), "2"));
    if (s_vk.join_feedback) {
        /* Occupy one lane and all but one slot of the other. The snapshot
         * must wait even on a capacity boundary, and must not alias a later
         * write to the source. Exercise an empty producer too. */
        const float red[] = {1, 0, 0, 1}, green[] = {0, 1, 0, 1};
        for (u32 i = 1; i < 2 * s_vk.eng_batch_limit; ++i)
            vk_eng_clear_color(NULL, color, red);
        assert(s_vk_batch_count == s_vk.eng_batch_limit-1);
        assert(s_vk_batch_lanes[s_vk_batch_lane ^ 1].batch_id);
        const u64 producer = s_vk_batch_id;
        const u32 snap = vk_eng_color_snapshot(NULL, color);
        assert(snap && !s_vk_batch_count && s_vk_batch_completed == producer);
        assert(!s_vk_batch_lanes[0].batch_id && !s_vk_batch_lanes[1].batch_id);
        const u32 again = vk_eng_color_snapshot(NULL, color);
        assert(again && again != snap);
        vk_eng_clear_color(NULL, color, green);
        for (int i = 0; i < 2; ++i) {
            u32 handle = i ? again : snap;
            memset(dst, 0, sizeof dst);
            vk_eng_readback(NULL, handle, 0, 0, 16, 16, dst, 64);
            for (unsigned j = 0; j < sizeof dst; ++j)
                assert(dst[j] == (u8)(255 * red[j % 4]));
            vk_eng_release(NULL, handle);
        }
    }
    for (int i = 0; i < 100; ++i) {
        float rgba[] = {i & 1, (i >> 1) & 1, 0, 1};
        vk_eng_clear_color(NULL, color, rgba);
        u32 copy = vk_eng_color_snapshot(NULL, color);
        assert(copy && copy != prev);
        assert(vk_eng_surface_view(NULL, copy, 0xAAE4u, 0x85u));
        if (prev) vk_eng_release(NULL, prev);
        prev = copy;
        if (i % 25 == 24) {
            float black[] = {0, 0, 0, 0};
            vk_eng_clear_color(NULL, color, black);
            memset(dst, 0, sizeof dst);
            vk_eng_readback(NULL, copy, 0, 0, 16, 16, dst, 64);
            for (int j = 0; j < 1024; ++j)
                assert(dst[j] == (u8)(255 * rgba[j % 4]));
        }
    }
    assert(s_vk_batch_completed >= first);
    vk_draw_slice recycled = vk_mesh_upload(ordinary, src, sizeof src, 0);
    assert(recycled.ptr == slots[0].ptr && !memcmp(src, recycled.ptr, sizeof src));
    vk_eng_release(NULL, prev);
    vk_eng_release(NULL, color);
    /* Cross colour/depth reuse, growth, a nonzero origin and row padding. */
    u32 z = vk_eng_depth_target_create(NULL, 48, 32);
    assert(z);
    VkBuffer retained = VK_NULL_HANDLE;
    float rows[32][51];
    for (int pass = 0; pass < 8; ++pass) {
        const float value = pass * 0.125f;
        vk_eng_clear_depth_stencil(NULL, z, RSX_BE_CLEAR_DEPTH, value, 0);
        const unsigned w = pass ? 13 : 47;
        for (unsigned j=0; j<32; j++)
            for (unsigned k=0; k<51; k++) rows[j][k] = -1;
        assert(!vk_eng_depth_readback(NULL,z,1,1,w,31,&rows[0][0],sizeof rows[0]));
        depth_check check = {value, w * 31, 0, 0};
        assert(!vk_eng_depth_readback_mapped(NULL,z,1,1,w,31,consume_depth,&check));
        assert(check.seen == 1);
        for (unsigned j=0; j<32; j++)
            for (unsigned k=0; k<51; k++)
                assert(rows[j][k] == ((k<w && j<31) ? value : -1.f));
        if (s_eng_reuse_readback) {
            assert(s_eng_readback.buf && (!pass || retained == s_eng_readback.buf));
            retained = s_eng_readback.buf;
        } else assert(!s_eng_readback.buf);
    }
    depth_check reject = {0.875f, 13 * 31, 0, -1};
    assert(vk_eng_depth_readback_mapped(NULL,z,UINT32_MAX,1,13,31,consume_depth,&reject));
    assert(!reject.seen);
    assert(vk_eng_depth_readback_mapped(NULL,z,1,1,13,31,consume_depth,&reject));
    assert(reject.seen == 1 && !s_eng_readback.buf);
    vk_eng_release(NULL,z);
    rsx_vulkan_backend_shutdown();
    assert(!s_eng_readback.buf);
    puts("Mesh collisions, in-flight fallback, eviction and feedback readback passed");
}

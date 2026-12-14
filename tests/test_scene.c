/* Exercise the actual batch, texture pool, component conversion and GPU
 * readback. The synthetic oracle below uses independent scalar indexing. */
#include "rsx_vulkan_backend.c"
#include "k3_scene_spv.h"
#include "k3_scene_direct_spv.h"
const u32* k3_scene_direct_shader(size_t* bytes)
{
    *bytes = sizeof k3_scene_direct_spv;
    return k3_scene_direct_spv;
}
#include <assert.h>
uint8_t* vm_base;
static u8 inputs[96][32][88][4], pixels[720][1280][4];
static u32 flags[96];
static u8 layer[96][60][160][4];
static int available;
static void* writing;
const u32* k3_scene_snapshot(const void* src, void* dst, size_t* size)
{
    if (!available || src != pixels) return NULL;
    memcpy(dst, inputs, sizeof inputs);
    memcpy((u8*)dst+sizeof inputs,flags,sizeof flags);
    memcpy((u8*)dst+sizeof inputs+sizeof flags,layer,sizeof layer);
    *size = sizeof k3_scene_spv;
    return k3_scene_spv;
}
const u32* k3_scene_exchange(const void* src, void* next, size_t* size)
{
    if (!src) {
        writing = next;
        return NULL;
    }
    assert(writing && writing != next);
    const u32* code = k3_scene_snapshot(src,writing,size);
    if (code) writing = next;
    return code;
}
int main(void)
{
    assert(!rsx_vulkan_backend_init(32,32,"Upsample scene"));
    assert(s_scene_mode == 2);
    assert(s_scene_direct == atoi(getenv("PS3_K3_SCENE_DIRECT")));
    assert(s_scene_mapped == atoi(getenv("PS3_K3_SCENE_MAPPED")));
    rsx_tex_level levels[RSX_MAX_TEXTURE_LEVELS];
    assert(rsx_texture_mip_chain(0xa5,1280,720,1,5120,levels) == 1);
    for (int f=0; f<4; ++f) {
        for (size_t i=0; i<sizeof inputs; ++i) ((u8*)inputs)[i] = rand();
        for (size_t i=0; i<sizeof layer; ++i) ((u8*)layer)[i] = rand();
        for (int i=0;i<96;i++) flags[i] = ((f+i)%3)*2048;
        for (int y=0; y<720; ++y) for (int x=0; x<1280; ++x) {
            int t = y/60*8+x/160, a = y%60/2+1, b = x%160/2+4;
            int u = a + ((y&1) ? 1 : -1), v = b + ((x&1) ? 1 : -1);
            for (int k=0;k<4;++k)
                pixels[y][x][k] = (9*inputs[t][a][b][k]+3*inputs[t][a][v][k]+
                                   3*inputs[t][u][b][k]+inputs[t][u][v][k])/16;
            unsigned factor = flags[t]==2048 ? 256-pixels[y][x][0] : 256;
            if (flags[t]) for (int k=0;k<4;k++) {
                unsigned sum = pixels[y][x][k]+layer[t][y%60][x%160][k]*factor/256;
                pixels[y][x][k] = sum>255 ? 255 : sum;
            }
        }
        u32 h = vk_eng_texture_create(NULL,RSX_BE_FMT_R8G8B8A8,1280,720,1,1,0xaae4,0xa5);
        assert(h);
        available=0;
        assert(vk_eng_texture_upload_guest(NULL,h,0,0,pixels,levels) != 0);
        available=1;
        assert(!vk_eng_texture_upload_guest(NULL,h,0,0,pixels,levels));
        vk_eng_release(NULL,h);
    }
    rsx_vulkan_backend_shutdown();
    assert(!writing);
}

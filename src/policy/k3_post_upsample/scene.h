/* Publish a snapshot of each padded input only alongside the actual output
 * of its guest job. No scheduling assumption: a stale/mixed snapshot must
 * match every byte of the requested texture before the renderer uses it. */
#include "k3_scene_spv.h"
#include "k3_scene_direct_spv.h"
const uint32_t* k3_scene_direct_shader(size_t* bytes)
{
    *bytes = sizeof k3_scene_direct_spv;
    return k3_scene_direct_spv;
}
#include <pthread.h>
enum { SCENE_BASE = 0x12910400, SCENE_PITCH = 5120, SCENE_BLOCK = 352*32 };
static pthread_mutex_t scene_lock = PTHREAD_MUTEX_INITIALIZER;
typedef struct {
    unsigned char input[96][SCENE_BLOCK];
    uint32_t mix[96];
    unsigned char layer[96][640*60];
} scene_payload;
_Static_assert(sizeof(scene_payload)==4768128, "scene shader input layout");
static scene_payload local_scene, *writing = &local_scene;
static unsigned char scene_reference[720][SCENE_PITCH];
static unsigned char scene_valid[96];

static int scene_enabled(void)
{
    static SPU_THREAD_LOCAL int mode = -1;
    if (mode < 0) {
        const char* v = getenv("PS3_K3_SCENE_COMPUTE");
        mode = v && (!strcmp(v,"1") || !strcmp(v,"verify"));
    }
    return mode;
}

static int scene_index(const spu_context* ctx)
{
    unsigned desc = ctx->gpr[86]._u32[0] & 0x3fff0;
    unsigned offset = spu_ls_read32(ctx,desc+16) - SCENE_BASE;
    if (offset >= sizeof scene_reference || offset%SCENE_PITCH%640 ||
        offset/SCENE_PITCH%60 || spu_ls_read32(ctx,desc+20) != 0x00a0003c ||
        (spu_ls_read32(ctx,desc+24)>>16) != SCENE_PITCH) return -1;
    return (int)(offset/SCENE_PITCH/60*8 + offset%SCENE_PITCH/640);
}

static void scene_publish(spu_context* ctx, unsigned index, unsigned src, unsigned dst)
{
    unsigned desc = ctx->gpr[86]._u32[0] & 0x3fff0;
    unsigned flags = spu_ls_read32(ctx,desc+24) & 0x1800;
    /* r82 on entry to 4B88 points at the second layer. The prologue saves
     * it at old SP-48; the caller consumes it after the upsample returns. */
    unsigned layer = spu_ls_read32(ctx,ctx->gpr[1]._u32[0]+192);
    if (!layer) flags = 0;
    if (flags && ((layer&15) || layer > SPU_LS_SIZE-38400)) return;
    pthread_mutex_lock(&scene_lock);
    memcpy(writing->input[index],ctx->ls+src-352-16,SCENE_BLOCK);
    writing->mix[index] = flags;
    if (flags) memcpy(writing->layer[index],ctx->ls+layer,38400);
    for (unsigned y=0;y<60;++y) {
        unsigned char* out = scene_reference[index/8*60+y]+index%8*640;
        const unsigned char* row = ctx->ls+dst+y*640;
        if (!flags) memcpy(out,row,640);
        else for (unsigned x=0;x<640;x+=32) {
            __m256i a = _mm256_loadu_si256((const __m256i*)(row+x));
            __m256i b = _mm256_loadu_si256((const __m256i*)(ctx->ls+layer+640*y+x));
            _mm256_storeu_si256((__m256i*)(out+x),up_blend(a,b,flags & 0x800));
        }
    }
    scene_valid[index] = 1;
    pthread_mutex_unlock(&scene_lock);
}

/* The renderer supplies a fence-retired payload. On success the previous
 * mapping becomes immutable until its Vulkan batch retires. NULL pixels
 * attaches a fresh mapping or detaches workers before device shutdown. */
const uint32_t* k3_scene_exchange(const void* pixels, void* next, size_t* code_size)
{
    pthread_mutex_lock(&scene_lock);
    const uint32_t* code = NULL;
    if (!pixels) {
        if (next) memcpy(next,writing,sizeof *writing);
        writing = next ? next : &local_scene;
        if (!next) memset(scene_valid,0,sizeof scene_valid);
        pthread_mutex_unlock(&scene_lock);
        return NULL;
    }
    if (!memchr(scene_valid,0,sizeof scene_valid) &&
        !memcmp(scene_reference,pixels,sizeof scene_reference)) {
        if (writing == &local_scene) memcpy(next,writing,sizeof *writing);
        else writing = next;
        *code_size = sizeof k3_scene_spv;
        code = k3_scene_spv;
    } else {
        static unsigned misses;
        if (++misses <= 4) {
            unsigned n=0;
            for (unsigned i=0;i<96;++i) n+=scene_valid[i];
            unsigned i=0;
            while (i<sizeof scene_reference && ((const unsigned char*)pixels)[i]==((const unsigned char*)scene_reference)[i]) ++i;
            fprintf(stderr,"[scene] fallback: %u/96 blocks, flags=%x first difference=%u\n",n,writing->mix[0],i);
        }
    }
    memset(scene_valid,0,sizeof scene_valid);
    pthread_mutex_unlock(&scene_lock);
    return code;
}

const uint32_t* k3_scene_snapshot(const void* pixels, void* inputs, size_t* code_size)
{
    return scene_enabled() ? k3_scene_exchange(pixels,inputs,code_size) : NULL;
}

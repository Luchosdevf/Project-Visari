/* Publish a snapshot of each padded input only alongside the actual output
 * of its guest job. No scheduling assumption: a stale/mixed snapshot must
 * match every byte of the requested texture before the renderer uses it. */
#include "k3_scene_spv.h"
#include <pthread.h>
enum { SCENE_BASE = 0x12910400, SCENE_PITCH = 5120, SCENE_BLOCK = 352*32 };
static pthread_mutex_t scene_lock = PTHREAD_MUTEX_INITIALIZER;
static unsigned char scene_input[96][SCENE_BLOCK], scene_reference[720][SCENE_PITCH];
static unsigned char scene_layer[96][640*60];
static uint32_t scene_mix[96];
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
    memcpy(scene_input[index],ctx->ls+src-352-16,SCENE_BLOCK);
    scene_mix[index] = flags;
    if (flags) memcpy(scene_layer[index],ctx->ls+layer,38400);
    for (unsigned y=0;y<60;++y) {
        unsigned char* out = scene_reference[index/8*60+y]+index%8*640;
        const unsigned char* row = ctx->ls+dst+y*640;
        if (!flags) memcpy(out,row,640);
        else for (unsigned x=0;x<640;x+=32) {
            __m256i a = _mm256_loadu_si256((const __m256i*)(row+x));
            __m256i b = _mm256_loadu_si256((const __m256i*)(scene_layer[index]+640*y+x));
            _mm256_storeu_si256((__m256i*)(out+x),up_blend(a,b,flags & 0x800));
        }
    }
    scene_valid[index] = 1;
    pthread_mutex_unlock(&scene_lock);
}

const uint32_t* k3_scene_snapshot(const void* pixels, void* inputs, size_t* code_size)
{
    if (!scene_enabled()) return NULL;
    pthread_mutex_lock(&scene_lock);
    const uint32_t* code = NULL;
    if (!memchr(scene_valid,0,sizeof scene_valid) &&
        !memcmp(scene_reference,pixels,sizeof scene_reference)) {
        memcpy(inputs,scene_input,sizeof scene_input);
        unsigned char* mix = (unsigned char*)inputs + sizeof scene_input;
        memcpy(mix,scene_mix,sizeof scene_mix);
        memcpy(mix+sizeof scene_mix,scene_layer,sizeof scene_layer);
        *code_size = sizeof k3_scene_spv;
        code = k3_scene_spv;
    } else {
        static unsigned misses;
        if (++misses <= 4) {
            unsigned n=0;
            for (unsigned i=0;i<96;++i) n+=scene_valid[i];
            unsigned i=0;
            while (i<sizeof scene_reference && ((const unsigned char*)pixels)[i]==((const unsigned char*)scene_reference)[i]) ++i;
            fprintf(stderr,"[scene] fallback: %u/96 blocks, flags=%x first difference=%u\n",n,scene_mix[0],i);
        }
    }
    memset(scene_valid,0,sizeof scene_valid);
    pthread_mutex_unlock(&scene_lock);
    return code;
}

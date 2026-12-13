#ifndef PS3RECOMP_RSX_PROFILE_H
#define PS3RECOMP_RSX_PROFILE_H

#include "../../include/ps3emu/ps3_ftrace.h"

/* PS3_RSX_PROFILE=1 adds these stages to a PS3_FTRACE capture.
 * GPU duration is in who (nanoseconds) for GPU_BATCH; its span is the enclosing
 * host submission. For DRAIN_CPU, b is FIFO-thread CPU time in microseconds. */
enum rsx_profile_stage {
    RSX_PROFILE_FIFO_LOCK = 1,
    RSX_PROFILE_DRAIN_CPU,
    RSX_PROFILE_VERTEX_FETCH,
    RSX_PROFILE_STATE,
    RSX_PROFILE_PIPELINE_LOOKUP,
    RSX_PROFILE_TEXTURE_BIND,
    RSX_PROFILE_BACKEND_DRAW,
    RSX_PROFILE_SHADER_BUILD,
    RSX_PROFILE_PIPELINE_BUILD,
    RSX_PROFILE_QUEUE_LOCK,
    RSX_PROFILE_PRESENT_RECORD,
    RSX_PROFILE_PRESENT_FINISH,
    RSX_PROFILE_GPU_BATCH,
    RSX_PROFILE_TRANSFER,
    RSX_PROFILE_FIFO_HEADER_SAMPLE,
    RSX_PROFILE_FIFO_METHOD_SAMPLE,
    RSX_PROFILE_DISPATCH_SAMPLE,
    RSX_PROFILE_SWAPCHAIN_ACQUIRE,
    RSX_PROFILE_SWAPCHAIN_FENCE,
    RSX_PROFILE_SWAPCHAIN_PRESENT,
    RSX_PROFILE_SURFACE_VIEW,
    RSX_PROFILE_TEXTURE_CACHE,
    RSX_PROFILE_TEXTURE_FULL_HASH,
    RSX_PROFILE_TEXTURE_SPARSE_HASH,
    RSX_PROFILE_TEXTURE_UPLOAD,
    RSX_PROFILE_TEXTURE_CREATE,
    RSX_PROFILE_TEXTURE_DECODE,
    RSX_PROFILE_TEXTURE_STAGING,
    RSX_PROFILE_TEXTURE_TRANSFER,
    RSX_PROFILE_TEXTURE_R16_COMPUTE,
    RSX_PROFILE_FIFO_FAST_PACKET,
    RSX_PROFILE_TEXTURE_POOL_REUSE,
    RSX_PROFILE_FIFO_CUSTOM_PACKET,
    RSX_PROFILE_CUSTOM_TRANSFORM,
    RSX_PROFILE_CUSTOM_FETCH,
    RSX_PROFILE_CUSTOM_REGS,
    RSX_PROFILE_CUSTOM_EXEC,
    RSX_PROFILE_CUSTOM_MIRROR,
    RSX_PROFILE_REMAP_HASH,
    RSX_PROFILE_REMAP_DENSE,
    RSX_PROFILE_RESIDENT_VERTEX,
    RSX_PROFILE_RESIDENT_INDEX,
    RSX_PROFILE_SCENE_COMPUTE,
    RSX_PROFILE_COLOR_FEEDBACK,
    RSX_PROFILE_COLOR_READBACK,
    RSX_PROFILE_DEPTH_READBACK,
    RSX_PROFILE_DEPTH_PACK,
    RSX_PROFILE_READBACK_REUSE,
};

static inline int rsx_profile_enabled(void)
{
    static int enabled = -1;
    int value = __atomic_load_n(&enabled, __ATOMIC_RELAXED);
    if (value < 0) {
        const char* option = getenv("PS3_RSX_PROFILE");
        value = option && *option == '1';
        __atomic_store_n(&enabled, value, __ATOMIC_RELAXED);
    }
    return value;
}

static inline uint64_t rsx_profile_start(void)
{
    return rsx_profile_enabled() && PS3_FT_ON() ? ps3_ft_now() : 0;
}

static inline void rsx_profile_end(uint32_t stage, uint32_t detail, uint64_t start)
{
    if (start)
        ps3_ft_span(PS3_FT_RSX_STAGE, 0, stage, detail, start, ps3_ft_now());
}

static inline uint64_t rsx_profile_cpu_now(void)
{
#ifdef CLOCK_THREAD_CPUTIME_ID
    struct timespec ts;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts) == 0)
        return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
#endif
    return 0;
}

#endif

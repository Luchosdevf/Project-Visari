#pragma once
#include "rsx_dispatch.h"
#include <stddef.h>

/* Local Linux x86-64 diagnostic format. Omit the sink, including all host
 * pointers. Packet lengths are nonzero only on the first transform word. */
typedef struct { u32 method, arg, count, step; } k3_word;
typedef struct { u32 magic, version, state_size, words, checksum; } k3_header;
enum { K3_MAGIC = 0x31525356, K3_MAX_WORDS = 1048576 };
extern int k3_recording;
void k3_frame_boundary(const rsx_dispatch* bank);
void k3_packet(u32 count, u32 step);
void k3_record(u32 method, u32 arg);
typedef struct {
    u32 format, width, height, pitch, rgba, source_bytes, decoded_bytes, method_count;
} k3_texture;
void k3_record_texture(k3_texture info, const void* source, const void* decoded);
u32 k3_checksum(const void* data, size_t bytes, u32 hash);

/* Windows with no execution callbacks, vertex folding or upload cursors.
 * Never coalesce across a window boundary, even for a nominally unused
 * register. The caller retains the command mirror and FIFO order. */
static inline int k3_state_packet(u32 first, u32 last)
{
    return (first >= 0x200 && last < 0xa80) ||
           (first >= 0x1a00 && last < 0x1c00) ||
           (first >= 0x1c10 && last < 0x1d70);
}

/* Only non-executing transform windows are eligible. No write to another
 * register, draw, semaphore, or FIFO control method may cross this block. */
static inline int k3_transform_kind(u32 method, u32 count, u32 step)
{
    if (!count || count > 2047 || (step != 0 && step != 4) || (method & 3)) return 0;
    const uint64_t last = (uint64_t)method + (count-1)*step;
    if (method >= 0xb80 && last < 0xc00) return 1;
    if (method >= 0x1efc && last < 0x1f80) return 2;
    return 0;
}

static inline void k3_transform_word(rsx_dispatch* bank, u32 method, u32 arg, int kind)
{
    const u32 index = method >> 2, lane = index & 3;
    bank->regs[index] = arg;
    bank->seen[index]++;
    if (kind == 1) {
        u32* load = &bank->regs[0x1e9c >> 2];
        const u32 pos = *load * 4 + lane;
        if (pos < RSX_DSP_VP_WORDS) bank->vp[pos] = arg;
        if (lane == 3) ++*load;
    } else if (method != 0x1efc) {
        const u32 slot = bank->regs[0x1efc >> 2] + ((method - 0x1f00) >> 4);
        if (slot < RSX_DSP_NUM_CONSTANTS) bank->constants[slot][lane] = arg;
    }
}

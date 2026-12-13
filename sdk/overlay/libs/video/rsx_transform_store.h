#ifndef RSX_TRANSFORM_STORE_H
#define RSX_TRANSFORM_STORE_H
#include "rsx_commands.h"
#include <string.h>

/* The legacy backend uses a byte cursor, unlike the dispatcher's lane cursor. */
static inline void rsx_store_program_word(rsx_state* state, u32 data)
{
    const u32 w = state->vp_ucode_write;
    if (w > sizeof(state->vp_ucode) - 4) return;
    state->vp_ucode[w] = (u8)data;
    state->vp_ucode[w+1] = (u8)(data >> 8);
    state->vp_ucode[w+2] = (u8)(data >> 16);
    state->vp_ucode[w+3] = (u8)(data >> 24);
    state->vp_ucode_write = w + 4;
    if (w + 4 > state->vp_ucode_bytes) state->vp_ucode_bytes = w + 4;
    state->vp_dirty = 1;
}

static inline void rsx_store_constant_word(rsx_state* state, u32 slot, u32 lane, u32 data)
{
    if (slot >= RSX_MAX_VERTEX_CONSTANTS) return;
    memcpy(&state->vertex_constants[slot][lane], &data, 4);
    if (!state->vertex_constants_dirty) {
        state->vertex_constants_lo = state->vertex_constants_hi = slot;
        state->vertex_constants_dirty = 1;
    } else {
        if (slot < state->vertex_constants_lo) state->vertex_constants_lo = slot;
        if (slot > state->vertex_constants_hi) state->vertex_constants_hi = slot;
    }
}
#endif

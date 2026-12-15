#pragma once
#include "rsx_vertex_compact.h"
#include <stdlib.h>

/* Match the SDK sparse set without materializing duplicate rsx_vertex_refs.
 * The same base index must apply to all occurrences in this draw. */
static inline void k3_push_index(rsx_vertex_remap* map, rsx_vertex_ref* unique,
                                 u32* size, u32 occurrence, u16 id, u32 base)
{
    u32 slot = map->dense16[id];
    if (slot >= *size || unique[slot].vertex_id != id) {
        slot = (*size)++;
        map->dense16[id] = (u16)slot;
        unique[slot].vertex_id = id;
        unique[slot].base_index = base;
    }
    map->occurrence_to_unique[occurrence] = slot;
}

static inline int k3_reserve_indices(rsx_vertex_remap* map, rsx_vertex_ref** refs,
                                      u32* capacity, u32 count)
{
    if (!map->dense16) map->dense16 = (u16*)calloc(65536, sizeof(u16));
    if (!map->dense16) return 0;
    if (count > map->occurrence_capacity) {
        u32* p = (u32*)realloc(map->occurrence_to_unique, (size_t)count * sizeof(u32));
        if (!p) return 0;
        map->occurrence_to_unique = p;
        map->occurrence_capacity = count;
    }
    const u32 limit = count < 65536 ? count : 65536;
    if (limit > *capacity) {
        rsx_vertex_ref* p = (rsx_vertex_ref*)realloc(*refs, (size_t)limit * sizeof(*p));
        if (!p) return 0;
        *refs = p;
        *capacity = limit;
    }
    return 1;
}

void k3_record_indices(const rsx_vertex_ref* refs, u32 count);

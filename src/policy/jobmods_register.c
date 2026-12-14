#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "k3_post_depth_of_field/spu_recomp.h"
#include "k3_post_horizontal_blur/spu_recomp.h"
#include "k3_post_mlaa/spu_recomp.h"
#include "k3_post_motion_blur/spu_recomp.h"
#include "k3_post_transpose/spu_recomp.h"
#include "k3_post_upsample/spu_recomp.h"
#include "k3_post_vertical_blur/spu_recomp.h"
#include "k3_post_vignette/spu_recomp.h"
#include "k3_wws_01100f00/spu_recomp.h"
#include "gfx_lifts.h"
#include "wws_signatures.h"
#include "k3_wws_0111cc80/spu_recomp.h"
#include "k3_wws_0113af00/spu_recomp.h"
#include "k3_wws_01164a80/spu_recomp.h"
#include "k3_wws_01166900/spu_recomp.h"
#include "k3_wws_0116ba80/spu_recomp.h"
#include "k3_wws_0117eb00/spu_recomp.h"
#include "k3_wws_01181e80/spu_recomp.h"
#include "k3_wws_01184580/spu_recomp.h"
#include "k3_wws_01188280/spu_recomp.h"
#include "k3_wws_0118fb80/spu_recomp.h"
#include "k3_wws_01191280/spu_recomp.h"
#include "k3_wws_011a6d80/spu_recomp.h"
#include "k3_wws_011d8080/spu_recomp.h"
#include "k3_wws_011f1180/spu_recomp.h"
#include "k3_wws_01204800/spu_recomp.h"
#include "k3_wws_01258280/spu_recomp.h"
#include "k3_wws_0125f400/spu_recomp.h"
#include "k3_wws_01279b00/spu_recomp.h"
#include "k3_wws_01287f80/spu_recomp.h"
#include "k3_wws_01288f80/spu_recomp.h"
#include "k3_wws_0128a180/spu_recomp.h"
#include "k3_wws_0129f100/spu_recomp.h"
#include "k3_wws_012abd80/spu_recomp.h"
#include "k3_wws_skinning/spu_recomp.h"

#ifdef __linux__
#include <sys/mman.h>
#include <stdio.h>
#include <unistd.h>

/* Hot generated functions are contiguous before their registration routine
 * in the native build. Skip reordered or oversized regions. Never request
 * global mlockall or raise the caller's locked memory limit. */
static void pin_gfx_text(unsigned long mask)
{
    const char* opt = getenv("PS3_K3_PIN_GFX");
    if (!opt || strcmp(opt, "1")) return;
    const uintptr_t start[] = {
        (uintptr_t)k3_wws_01104a00_spu_func_00004000,
        (uintptr_t)k3_wws_011cc280_spu_func_00004000,
        (uintptr_t)k3_wws_01039000_spu_func_00004000,
    };
    const long page = sysconf(_SC_PAGESIZE);
    if (page <= 0) return;
    size_t locked = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (!(mask & (1u << i))) continue;
        const uintptr_t lo = start[i] - start[i] % page;
        const uintptr_t hi = (uintptr_t)gfx_lifts[i].reg;
        if (hi <= start[i] || hi - lo > (4u << 20)) continue;
        const size_t bytes = ((hi - lo + page - 1) / page) * page;
        if (locked + bytes > (7u << 20)) continue;
        if (!mlock((void*)lo, bytes)) locked += bytes;
    }
    fprintf(stderr, "[k3] jm_gfx resident text: %zu KiB\n", locked / 1024);
}
#endif

extern void spu_begin_image(int image_id);
extern void spu_overlay_register_sig_region(const uint8_t sig[16], uint32_t lsa,
                                            uint32_t span, int image_id);

__attribute__((constructor)) static void register_wws_overlays(void)
{
    // WWS jobs live at LS 0x4000. Amadeus also streams its effect modules
    // at LS 0x8000. Constant tables after the code remain guest data.
    static const struct {
        int image;
        uint32_t base, end;
        void (*register_functions)(void);
        uint8_t signature[16];
    } overlays[] = {
#include "wws_images.inc"
    };
    for (unsigned i = 0; i < sizeof overlays / sizeof overlays[0]; ++i) {
        spu_begin_image(overlays[i].image);
        overlays[i].register_functions();
        spu_overlay_register_sig_region(overlays[i].signature, overlays[i].base,
                                        overlays[i].end - overlays[i].base, overlays[i].image);
    }
    const char* kdtree = getenv("PS3_K3_KDTREE");
#ifdef __linux__
    /* Registered before main; an explicit 0 keeps the interpreted reference. */
    if (!kdtree) kdtree = "1";
#endif
    if (kdtree && strcmp(kdtree, "1") == 0) {
        const uint8_t* signature = k3_sig_kdtree;
        /* Gfx.Scene.KdTree from BCUS98234 1.00, EBOOT file offset 0x1196D80. */
        spu_begin_image(231);
        k3_wws_011a6d80_spu_recomp_register();
        spu_overlay_register_sig_region(signature, 0x4000, 0x6450, 231);
    }
    const char* geometry = getenv("PS3_K3_PB_GEOMETRY");
    if (!geometry || strcmp(geometry, "1") == 0) {
        const uint8_t* signature = k3_sig_geometry;
        /* Gfx.PB.Geometry from BCUS98234 1.00, EBOOT file offset 0x110CC80. */
        spu_begin_image(232);
        k3_wws_0111cc80_spu_recomp_register();
        spu_overlay_register_sig_region(signature, 0x4000, 0x135D8, 232);
    }
    /* BCUS98234 1.00 WWS. Each lift stops before its constant tables.
     * PS3_K3_GFX_LIFTS=0 keeps the interpreter for these overlays. */
    const char* gfx = getenv("PS3_K3_GFX_LIFTS");
    char* end = NULL;
    /* Runs before configure_k3_runtime(). Add 01191700 and 0104E880 to
     * the previous Linux set (783). Keep the interpreter selectable. */
#ifdef __linux__
    const unsigned default_mask = 7 | 8 | 16 | 256 | 512 | 1024;
#else
    const unsigned default_mask = 0;
#endif
    unsigned long mask = gfx ? strtoul(gfx, &end, 0) : default_mask;
    if (gfx && (*end || (mask >> (sizeof gfx_lifts / sizeof gfx_lifts[0])))) mask = 0;
#ifdef __linux__
    pin_gfx_text(mask);
#endif
    for (unsigned i = 0; i < sizeof gfx_lifts / sizeof gfx_lifts[0]; ++i) {
        if (!(mask & (1u << i))) continue;
        spu_begin_image(233 + i);
        gfx_lifts[i].reg();
        spu_overlay_register_sig_region(gfx_lifts[i].sig, 0x4000, gfx_lifts[i].end - 0x4000, 233 + i);
    }
    spu_begin_image(0);
}

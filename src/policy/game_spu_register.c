#include "spu_workload.h"
#include "edge_inflate/spu_recomp.h"
#include "havok_collide/spu_recomp.h"
#include "havok_collision_query/spu_recomp.h"
#include "havok_integrate/spu_recomp.h"
#include "havok_ray_cast/spu_recomp.h"

extern void spu_begin_image(int image_id);

__attribute__((constructor)) static void register_game_images(void)
{
    // Match the complete game ELF. The runtime loads its original data and
    // BSS even though only executable instruction ranges are recompiled.
    static const struct {
        uint64_t fingerprint;
        spu_lifted_entry_fn entry;
        void (*register_functions)(void);
        const char* name;
    } images[] = {
        {0x089D7CA6345D885FULL, k3_edge_spu_func_00003050, k3_edge_spu_recomp_register, "edge_inflate"},
        {0x437BE1CC9074A023ULL, k3_hkp10_spu_func_00003070, k3_hkp10_spu_recomp_register, "havok_integrate"},
        {0xC9FD903E1D7C454EULL, k3_hkp11_spu_func_00003070, k3_hkp11_spu_recomp_register, "havok_collide"},
        {0x6A6E7D52837D0F10ULL, k3_hkp12_spu_func_00003070, k3_hkp12_spu_recomp_register, "havok_collision_query"},
        {0xD340FCC64A327B1AULL, k3_hkp13_spu_func_00003070, k3_hkp13_spu_recomp_register, "havok_ray_cast"},
    };
    for (unsigned i = 0; i < sizeof(images) / sizeof(images[0]); ++i) {
        const int image_id = 2 + (int)i;  // the WWS policy module uses id 1
        spu_begin_image(image_id);
        images[i].register_functions();
        spu_workload_register_img(images[i].fingerprint, images[i].entry, image_id, images[i].name);
    }
    spu_begin_image(0);
}

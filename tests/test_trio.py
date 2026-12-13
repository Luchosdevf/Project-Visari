"""Compare the Zen 3 helpers and both private-LS loops to the lifted code."""
from pathlib import Path
import subprocess
import sys
import tempfile

port = Path(__file__).resolve().parents[1]
sdk = port / ".local/ps3recomp"
overlay = port / "generated/policy/k3_post_upsample"
source = (overlay / "spu_recomp.c").read_text()
sys.path.insert(0, str(overlay))
from kernel import UPSAMPLE_MASKS, vector
test = r'''
#include "spu_recomp.h"
#include "spu_helpers.h"
#include "upsample.h"
#include "../fi_vector.h"
#include <assert.h>
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
void spu_indirect_branch(spu_context* ctx) { abort(); }
void spu_ls_watch_slow(uint32_t a, int b, const uint8_t* c, uint32_t d, uint32_t e) { abort(); }
static unsigned seed = 0x135769u;
static unsigned rnd(void) {
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}
'''
for pc in ("5368", "5668"):
    start = source.index(f"void k3_post_upsample_spu_func_0000{pc}(")
    test += source[start:source.index("\n}", start) + 2] + "\n"
    test += f"static void masks_{pc}(u128* r) {{\n"
    for reg, mask in UPSAMPLE_MASKS[pc].items():
        test += f"r[{reg[1:]}] = spu__x8_st({vector(mask)});\n"
    test += "}\n"
test += r'''
#include "../geometry_simd.h"
static void same(u128 a, u128 b) { assert(!memcmp(&a, &b, sizeof a)); }
int main(void) {
    static spu_context ref, fast;
    ref.ls = ref.ls_store;
    ref.host_depth = 1;
    g_spu_ls_probe = g_spu_smc_watch = 0;
    setenv("PS3_K3_UPSAMPLE_SIMD", "0", 1);
    setenv("PS3_K3_UPSAMPLE_FIXED", "1", 1);
    assert(up_fixed_enabled());
    for (unsigned n = 0; n < 100000; n++) {
        u128 a,b,c;
        for (int i = 0; i < 4; i++) {
            a._u32[i] = rnd(); b._u32[i] = rnd(); c._u32[i] = rnd();
        }
        same(spu_mpya(a,b,c), spu_mpya_ref(a,b,c));
        same(spu_rotqby(a,b), spu_rotqby_ref(a,b));
        same(spu_shlqby(a,b), spu_shlqby_ref(a,b));
        same(spu_rotqmby(a,b), spu_rotqmby_ref(a,b));
    }
    for (int n = 0; n < 6144; ++n) {
        for (int i = 0; i < 128; ++i)
            for (int j = 0; j < 4; ++j) ref.gpr[i]._u32[j] = rnd();
        if (!(n % 32)) for (int i = 0; i < SPU_LS_SIZE; ++i) ref.ls[i] = rnd();
        ref.gpr[7]._u32[0] = (1 + rnd()%64) * 8;
        if (n & 2) ref.gpr[12]._u32[0] = ref.gpr[19]._u32[0] = 3;
        if (n & 4) ref.gpr[3] = ref.gpr[15];  /* overlap */
        if (n & 8) ref.gpr[15]._u32[0] = SPU_LS_SIZE - 16;
        if (n >= 2048) {
            if (n & 1) masks_5368(ref.gpr);
            else masks_5668(ref.gpr);
            if (n >= 4096) ref.gpr[9]._u8[(n >> 1) & 15] ^= 0x40;
        }
        memcpy(&fast, &ref, sizeof ref);
        fast.ls = fast.ls_store;
        if (n & 1) {
            k3_post_upsample_spu_func_00005368(&ref);
            select_5368(fast.gpr, fast.ls);
        } else {
            k3_post_upsample_spu_func_00005668(&ref);
            select_5668(fast.gpr, fast.ls);
        }
        assert(!memcmp(ref.gpr, fast.gpr, sizeof ref.gpr));
        assert(!memcmp(ref.ls, fast.ls, SPU_LS_SIZE));
    }
    puts("400000 geometry and 6144 Upsample GPR/LS comparisons passed (random, fixed, modified)");
}
'''
with tempfile.TemporaryDirectory(dir=port / "build") as tmp:
    exe = Path(tmp) / "test"
    subprocess.run([sys.executable, overlay / "kernel.py", overlay / "spu_recomp.c",
                    Path(tmp) / "k3_upsample.inc"], check=True)
    subprocess.run(["clang", "-x", "c", "-std=gnu17", "-O2", "-march=znver3", "-fwrapv",
                    "-ffp-contract=off", "-DK3_UPSAMPLE_SIMD", "-I", overlay, "-I", tmp,
                    "-I", sdk / "runtime/spu", "-I", sdk / "include", "-", "-o", exe, "-lm"],
                   input=test, text=True, check=True)
    subprocess.run([exe], check=True)

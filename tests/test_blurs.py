"""Check all live-outs and LS bytes of each Zen 3 post-processing loop."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

port = Path(__file__).resolve().parents[1]
sdk = port / ".local/ps3recomp"
policy = port / "generated/policy"
if "K3_REPLAY_ROWS" in os.environ:
    directory = Path(os.environ["K3_REPLAY_ROWS"])
    if not any((directory / f"{pc}-{n}.ls").is_file()
               for pc in ("4C68", "54C8") for n in range(8)):
        sys.exit("K3_REPLAY_ROWS contains no 01181E80 fixtures")
cases = {
    "mlaa": (13, {"7938": 4, "9340": 1, "96C8": 64, "9C80": 16}),
    "transpose": (21, {"6C30": 1, "6DA8": 64}),
    "depth_of_field": (11, {"5668": 4, "5830": 4}),
    "k3_wws_skinning": (9, {"53F8": 1, "5868": 1, "5D48": 1, "5F38": 1}),
    "k3_wws_01100f00": (22, {"4638": 1}),
    "k3_wws_01184580": (65, {"5A60": 1}),
    "k3_wws_01181e80": (39, {"4C68": 1, "54C8": 1}),
    "horizontal_blur": (5, {"52A0": 20, "5660": 20, "5AC8": 20, "5FB0": 10}),
    "vertical_blur": (6, {"5330": 4, "55C8": 4, "5880": 4, "5AA8": 4}),
    "motion_blur": (5, {"5258": 4, "5370": 8, "5700": 4}),
    "vignette": (5, {"53F0": 4}),
}
prelude = r'''
#include "spu_recomp.h"
#include "spu_helpers.h"
#include "../k3_post_upsample/upsample.h"
#include <assert.h>
#include <time.h>
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_ls_watch_n;
void spu_indirect_branch(spu_context* ctx) { abort(); }
void spu_ls_watch_slow(uint32_t a, int b, const uint8_t* c, uint32_t d, uint32_t e) { abort(); }
static unsigned seed = 0x435e7e02;
static unsigned rnd(void) {
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return seed;
}
static void check_fp(void) {
    const unsigned saved = post_enter_rtz();
#ifdef TEST_SKIN_CONVERT
    const uint32_t edges[] = {
        0, 0x80000000, 0x007fffff, 0x807fffff, 0x3f7fffff, 0x3f800000,
        0xbf7fffff, 0xbf800000, 0x7f800000, 0x7fffffff, 0xff800000, 0xffffffff,
        0x2fffffff, 0x30000000, 0xafffffff, 0xb0000000
    };
    for (unsigned n = 0; n < 250000; ++n) {
        u128 a;
        for (unsigned i = 0; i < 4; ++i)
            a._u32[i] = n < 4 ? edges[4*n+i] : rnd();
        __m128i x = spu__x8_ld(a);
        assert(_mm_movemask_epi8(_mm_cmpeq_epi32(post_q31(x), spu__x8_ld(spu_cflts(a,142)))) == 65535);
        assert(_mm_movemask_epi8(_mm_cmpeq_epi32(post_sint(x), spu__x8_ld(spu_csflt(a,155)))) == 65535);
        assert(_mm_movemask_epi8(_mm_cmpeq_epi32(post_uint(x,0), spu__x8_ld(spu_cuflt(a,155)))) == 65535);
    }
    _mm_setcsr(saved);
    puts("3000000 Skinning conversion lane comparisons passed");
#elif defined(K3_POST_5A60)
    static const uint32_t edges[] = {
        0, 0x80000000, 0x007fffff, 0x807fffff, 0x4effffff, 0x4f000000,
        0xceffffff, 0xcf000000, 0x7f800000, 0x7fffffff, 0xff800000, 0xffffffff
    };
    for (unsigned n = 0; n < 250000; ++n) {
        u128 input;
        for (unsigned i = 0; i < 4; ++i)
            input._u32[i] = n < 3 ? edges[4*n+i] : rnd();
        u128 expected = spu_cflts(input, 173);
        u128 actual = spu__x8_st(post_trunc_sat(spu__x8_ld(input)));
        assert(!memcmp(&expected, &actual, sizeof actual));
    }
    _mm_setcsr(saved);
    puts("1000000 CFLTS lane comparisons passed");
#else
    for (unsigned n = 0; n < 250000; ++n) {
        u128 a, b, c;
        for (int i = 0; i < 4; ++i) {
            a._u32[i] = rnd(); b._u32[i] = rnd(); c._u32[i] = rnd();
            if (n % 8 == 0) b._u32[i] = a._u32[i] ^ 0x80000000u;
            if (n % 8 == 1) a._u32[i] |= 0x7f800000u;
            if (n % 8 == 2) c._u32[i] &= 0x807fffffu;
        }
        __m128i x = spu__x8_ld(a), y = spu__x8_ld(b), z = spu__x8_ld(c);
        #define SAME(v, ref) assert(_mm_movemask_epi8(_mm_cmpeq_epi8((v), spu__x8_ld(ref))) == 65535)
        SAME(post_fa(x,y), spu_fa_ref(a,b));
        SAME(post_fs(x,y), spu_fs_ref(a,b));
        SAME(post_fm(x,y), spu_fm_ref(a,b));
        SAME(post_fma(x,y,z), spu_fma_ref(a,b,c));
        SAME(post_uint(x,4), spu_cuflt(a,151));
        SAME(post_uint(x,8), spu_cuflt(a,147));
        SAME(post_recip_est(x), spu_frest(a));
#ifdef K3_POST_81E80
        SAME(post_uint(x,0), spu_cuflt(a,155));
        SAME(_mm_cmpgt_epi32(post_order_key(x), post_order_key(y)), spu_fcgt_ref(a,b));
#endif
        #undef SAME
    }
    _mm_setcsr(saved);
#ifdef K3_POST_81E80
    puts("9000000 FP lane comparisons passed");
#else
    puts("7000000 FP lane comparisons passed");
#endif
#endif
}
static void check(void (*original)(spu_context*), void (*simd)(u128*,uint8_t*),
                   unsigned counter, unsigned step) {
    static spu_context a, b;
#ifdef K3_POST_81E80
    setenv("PS3_K3_POST_81E80", "0", 1);
#endif
#ifdef K3_POST_5A60
    setenv("PS3_K3_POST_5A60", "0", 1);
    struct timespec start, middle, finish;
    int64_t reference_ns = 0, native_ns = 0;
#endif
    a.ls = a.ls_store;
    a.host_depth = 1;
    g_spu_ls_probe = g_spu_smc_watch = 0;
    assert(!up_enabled(&a));
#ifdef K3_POST_81E80
    const char* fixtures = getenv("K3_REPLAY_ROWS");
    int replayed = 0;
#endif
    for (int n = 0; n < 512; ++n) {
        for (int i = 0; i < 128; ++i)
            for (int j = 0; j < 4; ++j) a.gpr[i]._u32[j] = rnd();
        if (!(n % 16)) for (unsigned i = 0; i < SPU_LS_SIZE; ++i) a.ls[i] = rnd();
#ifdef TEST_GEOMETRY_FAST
        // Exercise signed zero and cancellation without triggering overflow fallback.
        if (n % 16 == 15) {
            const uint32_t bits[] = {0, 0x80000000u, 0x3f800000u, 0xbf800000u};
            for (int i = 0; i < 128; ++i)
                for (int j = 0; j < 4; ++j) a.gpr[i]._u32[j] = bits[rnd() & 3];
            memset(a.ls, 0, SPU_LS_SIZE);
        }
#endif
        if (n & 1) a.gpr[3]._u32[0] = a.gpr[4]._u32[0] = SPU_LS_SIZE - 16;
        a.gpr[counter]._u32[0] = step * (1 + rnd() % 32);
#ifdef K3_POST_81E80
        a.gpr[counter == 39 ? 47 : 43]._u32[0] = a.gpr[counter]._u32[0];
        a.gpr[counter]._u32[0] = 0;
        if (n & 1) a.gpr[26]._u32[0] = SPU_LS_SIZE - 16;
        if (n & 2) a.gpr[46]._u32[0] = a.gpr[26]._u32[0];
#endif
        if (counter == 22) a.gpr[21]._u32[0] = 0;
        if (counter == 65) {
            // Five output vectors per iteration. Keep the LS loop bound
            // disjoint, including when the output wraps at the LS boundary.
            a.gpr[1]._u32[0] = 0x8000;
            a.gpr[40]._u32[0] = n & 1 ? SPU_LS_SIZE-32 : 0x10000;
            u128 bound = spu_splat_u32(a.gpr[65]._u32[0]);
            a.gpr[65]._u32[0] = 0;
            spu_ls_write128(&a, 0x8040, bound);
        }
#ifdef K3_POST_81E80
        FILE* input = NULL;
        if (fixtures && n < 8) {
            char path[4096];
            int len = snprintf(path, sizeof path, "%s/%s-%d.ls", fixtures,
                               counter == 39 ? "4C68" : "54C8", n);
            assert(len > 0 && (size_t)len < sizeof path);
            input = fopen(path, "rb");
            if (input) {
                assert(fread(a.gpr, sizeof a.gpr, 1, input) == 1);
                assert(fread(a.ls, SPU_LS_SIZE, 1, input) == 1);
            }
        }
#endif
        memcpy(&b, &a, sizeof a);
        b.ls = b.ls_store;
#ifdef K3_POST_5A60
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &start);
#endif
        original(&a);
#ifdef K3_POST_5A60
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &middle);
#endif
        const unsigned csr = _mm_getcsr();
        simd(b.gpr, b.ls);
#ifdef K3_POST_5A60
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &finish);
        reference_ns += (middle.tv_sec-start.tv_sec)*1000000000LL + middle.tv_nsec-start.tv_nsec;
        native_ns += (finish.tv_sec-middle.tv_sec)*1000000000LL + finish.tv_nsec-middle.tv_nsec;
#endif
        assert(csr == _mm_getcsr());
        assert(!memcmp(a.gpr, b.gpr, sizeof a.gpr));
        assert(!memcmp(a.ls, b.ls, SPU_LS_SIZE));
#ifdef K3_POST_81E80
        if (input) {
            assert(fread(b.gpr, sizeof b.gpr, 1, input) == 1);
            assert(fread(b.ls, SPU_LS_SIZE, 1, input) == 1);
            assert(fgetc(input) == EOF);
            fclose(input);
            assert(!memcmp(a.gpr, b.gpr, sizeof a.gpr));
            assert(!memcmp(a.ls, b.ls, SPU_LS_SIZE));
            ++replayed;
        }
#endif
    }
#ifdef K3_POST_81E80
    if (fixtures) printf("r%u: %d captured rows matched\n", counter, replayed);
#endif
#ifdef K3_POST_5A60
    printf("512 synthetic rows, thread CPU: lifted %.3f ms, SIMD %.3f ms\n",
           reference_ns / 1e6, native_ns / 1e6);
#endif
}
'''
for name, (counter, loops) in cases.items():
    if sys.argv[1:] and name not in sys.argv[1:]:
        continue
    folder = policy / (name if name.startswith("k3_wws") else "k3_post_" + name)
    source = (folder / "spu_recomp.c").read_text()
    if name == "depth_of_field":
        source = source.replace("dof_fi(", "spu_fi(")
    code = ("#define K3_MLAA_KERNEL\n" if name == "mlaa" else "") + prelude
    geometry = name in ("k3_wws_skinning", "k3_wws_01100f00")
    if geometry:
        code = "#define TEST_GEOMETRY_FAST\n" + code
    if name == "transpose":
        code = "#define K3_TRANSPOSE_KERNEL\n" + code
    if name == "k3_wws_01184580":
        code = "#define K3_POST_5A60\n" + code
    if name == "k3_wws_01181e80":
        code = "#define K3_POST_81E80\n" + code
    calls = ["check_fp();"] if name in ("motion_blur", "k3_wws_01184580", "k3_wws_01181e80") else []
    if name == "k3_wws_skinning":
        code = "#define TEST_SKIN_CONVERT\n" + code
        calls = ['setenv("PS3_K3_SKIN_CONVERT", "1", 1);', "check_fp();"]
    for pc, step in loops.items():
        function = f"{folder.name}_spu_func_0000{pc}"
        start = source.index(f"void {function}(")
        if pc in ("5A60", "4C68", "54C8"):
            begin = source.index(f"loc_0000{pc}:")
            code += f"void {function}(spu_context* ctx) {{\n"
            code += source[begin:source.index(f"after_{pc}:", begin)] + f"after_{pc}: return;\n}}\n"
        elif pc == "4638" or name == "mlaa":
            code += source[start:source.index(f"after_{pc}:", start)] + f"after_{pc}: return;\n}}\n"
        else:
            code += source[start:source.index("\n}", start) + 2] + "\n"
        reg = 6 if pc == "5830" else 7 if pc in ("5700", "5D48", "5F38") else counter
        if pc == "54C8":
            reg = 41
        if name == "mlaa":
            reg = {"7938": 13, "9340": 39, "96C8": 15, "9C80": 70}[pc]
        if name == "transpose" and pc == "6DA8":
            reg = 15
        calls.append(f"check({function}, up_{pc}, {reg}, {step});")
    code += 'int main(void) { setenv("PS3_K3_MLAA_KERNEL", "0", 1); setenv("PS3_K3_TRANSPOSE_KERNEL", "0", 1); setenv("PS3_K3_BLUR_SIMD", "0", 1); setenv("PS3_K3_POST_CONVERT", "1", 1);\n' + "\n".join(calls) + "\n}"
    with tempfile.TemporaryDirectory(dir=port / "build") as tmp:
        exe = Path(tmp) / "test"
        inc = Path(tmp) / "kernel.inc"
        subprocess.run([sys.executable, policy / "k3_post_upsample/kernel.py",
                        folder / "spu_recomp.c", inc], check=True)
        subprocess.run(["clang", "-x", "c", "-std=gnu17", "-O2", "-march=znver3", "-fwrapv",
                        "-ffp-contract=off", f'-DK3_POST_KERNEL="{inc}"', "-I", folder,
                        "-I", sdk / "runtime/spu", "-I", sdk / "include", "-", "-o", exe, "-lm"],
                       input=code, text=True, check=True)
        modes = ("00", "10", "11") if geometry else (None,)
        for mode in modes:
            env = os.environ.copy()
            if geometry:
                env.update(PS3_K3_GEOMETRY_BATCH=mode[0], PS3_K3_GEOMETRY_FAST=mode[1])
            subprocess.run([exe], check=True, timeout=60, env=env)
    print(name, len(loops) * 512 * len(modes), "GPR + LS comparisons passed")

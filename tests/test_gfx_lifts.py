"""Compare channel-free WWS leaf functions with the original SPU words."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from lift_gfx import jobs, port
from policies import JOBS

runtime = port / ".local/ps3recomp/runtime/spu"
image = Path(sys.argv[1]).read_bytes()
fixture = (runtime / "tests/spu_interp_diff_test.c").read_text()
stubs = fixture[fixture.index("static uint32_t g_ch_n"):fixture.index("enum { R_UNK")]
source = ['#include "spu_interp.c"\n#undef A\n#undef B\n#undef I\n#undef T\n', stubs,
          'void spu_indirect_branch(spu_context* ctx) { abort(); }']
cases = []
# KdTree predates the mask. Its last bi r0 ends before the constant table.
extra_wws = [(offset, end, None) for name, offset, base, end in JOBS
            if name in {"k3_wws_01164a80", "k3_wws_01166900", "k3_wws_0116ba80",
                        "k3_wws_0117eb00", "k3_wws_01181e80", "k3_wws_01188280",
                        "k3_wws_01204800", "k3_wws_0111cc80"}]
simd_jobs = {"k3_wws_01104a00", "k3_wws_011cc280"}
simd_source = ['#include "fi_vector.h"', '#include "geometry_simd.h"']
pb_source = ['#include "pb_selectors.h"']
for offset, end, _ in [*jobs, (0x1196d80, 0xa350, None), *extra_wws]:
    name = f"k3_wws_{offset+0x10000:08x}"
    text = (port / "generated/policy" / name / "spu_recomp.c").read_text()
    output = simd_source if name in simd_jobs else source
    if name == "k3_wws_0111cc80":
        output = pb_source
    for addr, body in re.findall(r"void \w+_func_([0-9A-F]+)\(spu_context\* ctx\) \{\n(.*?)\n\}", text, re.S):
        if not body.strip().endswith("SPU_RET(ctx);") or re.search(
                "goto|if |wrch|rdch|drain_call|trampoline|loc_|stop|rchcnt|indirect|k3_post_trace", body):
            continue
        pc = int(addr, 16)
        raw = image[offset+pc-0x4000:offset+end-0x4000]
        size = next((i+4 for i in range(0, min(len(raw), 512), 4)
                     if raw[i:i+4] in (b"\x35\0\0\0", b"\x35\x04\0\0", b"\x35\x08\0\0")), None)
        if not size:
            continue
        func = f"leaf{len(cases)}"
        output.append(f"static void {func}(spu_context* ctx) {{\n{body}\n}}")
        cases.append(f'{{{func}, "{name}", {pc}, {size}, {{{",".join(map(str,raw[:size]))}}}}}')
# Apply the geometry overrides once, after the interpreter and other leaves.
source.extend(simd_source)
source.extend(f"#undef spu_{op}" for op in ("rotqby", "shlqby", "rotqmby", "mpya", "fi"))
source.extend(pb_source)
source.extend(["#undef spu_rotqby", "#undef spu_cwd"])

source.append("""
static const struct {
    void (*fn)(spu_context*); const char *name; unsigned pc, size; uint8_t code[512];
} cases[] = {""" + ",\n".join(cases) + "};")
source.append(r"""
static spu_context ref, native;
static uint32_t seed = 321;
static uint32_t rnd(void) {
    seed ^= seed<<13; seed ^= seed>>17; seed ^= seed<<5; return seed;
}
int main(void) {
    for (unsigned i=0; i<16; ++i) {
        u128 a, b = {0};
        for (unsigned j=0; j<16; ++j) a._u8[j] = j;
        b._u32[0] = 0xfffffff0u | i;
        u128 actual = pb_rotate(a,b), expected = spu_rotqby_ref(a,b);
        if (memcmp(&actual,&expected,sizeof actual)) return 1;
        for (int offset=-64; offset<64; ++offset) {
            actual = pb_cwd(b,offset);
            expected = spu_cwd_ref(b,offset);
            if (memcmp(&actual,&expected,sizeof actual)) return 1;
        }
    }
    ref.ls = ref.ls_store;
    ref.host_depth = 1;
    for (unsigned i=0;i<SPU_LS_SIZE;i++) ref.ls[i] = rnd();
    unsigned checked = 0;
    for (unsigned k=0;k<sizeof cases/sizeof cases[0];k++) {
        const unsigned pc=cases[k].pc, size=cases[k].size;
        for (unsigned trial=0;trial<32;trial++) {
            for (unsigned r=0;r<128;r++)
                for (unsigned lane=0;lane<4;lane++) ref.gpr[r]._u32[lane]=rnd();
            ref.gpr[0]._u32[0]=0x32b0;
            ref.gpr[1]._u32[0]=0x38000;
            for (unsigned a=0x38000;a<0x3c000;a+=16)
                spu_ls_write32(&ref,a,0x32b0);
            ref.pc=pc;
            ref.int_enable=trial&1;
            memcpy(ref.ls+pc,cases[k].code,size);
            memcpy(&native,&ref,sizeof ref);
            native.ls=native.ls_store;
            for (unsigned off=0;off<size;off+=4)
                if (ref.pc!=pc+off || spu_step(&ref)) {
                    fprintf(stderr,"Unexpected branch %s %x+%x\n", cases[k].name,pc,off);
                    return 2;
                }
            cases[k].fn(&native);
            if (memcmp(ref.ls,native.ls,SPU_LS_SIZE) || memcmp(ref.gpr,native.gpr,sizeof ref.gpr)
                || ref.pc!=native.pc || ref.int_enable!=native.int_enable || g_ch_n) {
                fprintf(stderr,"Mismatch %s pc=%x trial=%u ret=%x/%x\n",
                        cases[k].name,pc,trial,ref.pc,native.pc);
                return 1;
            }
            checked++;
        }
    }
    printf("%u comparisons across %zu leaf entries\n",checked,sizeof cases/sizeof cases[0]);
    return checked ? 0 : 1;
}
""")
with tempfile.TemporaryDirectory() as tmp:
    c = Path(tmp) / "test.c"
    exe = c.with_suffix("")
    c.write_text("\n".join(source))
    subprocess.run(["clang", "-O2", "-march=native", "-ffp-contract=off", "-fwrapv",
                    "-fno-strict-aliasing", "-ffunction-sections", "-Wl,--gc-sections",
                    "-I", runtime, "-I", runtime.parents[1]/"include", "-I", port/"src/policy",
                    c, "-lm", "-o", exe], check=True)
    subprocess.run([exe], check=True)

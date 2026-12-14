"""Replay complete captured integer post loops on Vulkan, outside the game."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "generated/policy/k3_post_upsample"))
from kernel import LOOPS, emit

PRELUDE = """#version 450
layout(local_size_x = 8) in;
layout(std430, binding=0) buffer State { uvec4 words[]; };
layout(push_constant) uniform Count { uint cases; };
uvec4 swap32(uvec4 v) {
    return (v << 24) | (v >> 24) | ((v & 0xff00u) << 8) | ((v >> 8) & 0xff00u);
}
uvec4 product(uvec4 a, uvec4 b) {
    return uvec4((ivec4(a << 16) >> 16) * (ivec4(b << 16) >> 16));
}
uvec4 shuffleBytes(uvec4 a, uvec4 b, uvec4 mask) {
    uvec4 outv = uvec4(0);
    for (uint lane = 0; lane < 4; ++lane) {
        for (uint shift = 0; shift < 32; shift += 8) {
            uint s = (mask[lane] >> shift) & 255u;
            uint word = ((s & 16u) != 0 ? b : a)[(s >> 2) & 3u];
            uint v = s >= 224 ? 128u : s >= 192 ? 255u : s >= 128 ? 0u :
                     (word >> ((3u - (s & 3u)) * 8u)) & 255u;
            outv[lane] |= v << shift;
        }
    }
    return outv;
}
void main() {
    uint id = gl_GlobalInvocationID.x;
    if (id >= cases) return;
    uint base = id * (128u + 16384u);
"""


def addr(text):
    parts = []
    for x in text.split(" + "):
        if x.endswith("._u32[0]"):
            parts.append(x.split(".")[0] + ".x")
        else:
            parts.append(f"uint({int(x, 0)})")
    return "words[base + 128u + (((" + " + ".join(parts) + ") >> 4) & 16383u)]"


def shader(job, pc):
    source = (ROOT / f"generated/policy/k3_post_{job}/spu_recomp.c").read_text()
    list(emit(source, pc))  # check both copies and the control-flow contract
    body = source.split(f"loc_0000{pc}:\n")[1].split("        if (")[0]
    body = re.sub(r"ctx->gpr\[(\d+)\]", r"r\1", body)
    regs = sorted(set(re.findall(r"\br\d+", body)))
    ops = [PRELUDE] + [f"uvec4 {r} = words[base + {r[1:]}u];" for r in regs]
    ops.append("for (uint iteration=0; iteration<4096; iteration++) {")
    for line in body.splitlines():
        if "/*" in line:
            continue
        m = re.fullmatch(r"\s*(?:(r\d+) = )?spu_(\w+)\((.*)\);", line)
        if not m:
            raise ValueError(line)
        dst, op, args = m.groups()
        a, b, *tail = args.split(", ")
        if op == "ls_write128":
            ops.append(f"{addr(b)} = swap32({tail[0]});")
            continue
        if op == "ls_read128":
            expr = f"swap32({addr(b)})"
        elif op in ("mpy", "mpya"):
            expr = f"product({a}, {b})" + (f" + {tail[0]}" if tail else "")
        elif op == "ai":
            expr = f"{a} + uint({b})"
        elif op == "a":
            expr = f"{a} + {b}"
        elif op == "or":
            expr = f"{a} | {b}"
        elif op == "cgt":
            expr = f"mix(uvec4(0), uvec4(~0u), greaterThan(ivec4({a}), ivec4({b})))"
        elif op == "selb":
            expr = f"({a} & ~{tail[0]}) | ({b} & {tail[0]})"
        elif op == "rotmi":
            expr = f"{a} >> {-int(b)}"
        elif op == "rotqbii" and b == "0":
            expr = a
        elif op == "shufb":
            expr = f"shuffleBytes({args})"
        else:
            raise ValueError(line)
        ops.append(f"{dst} = {expr};")
    counter = {"horizontal_blur": 5, "vertical_blur": 6, "upsample": 7}[job]
    ops.append(f"if (r{counter}.x == 0u) break;\n}}")
    ops.extend(f"words[base + {r[1:]}u] = {r};" for r in regs)
    return "\n".join(ops + ["}"])


if __name__ == "__main__":
    directory = Path(sys.argv[1])
    count = 0
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        binary = Path(tmp) / "replay"
        cache = (ROOT / "build/CMakeCache.txt").read_text()
        include = re.search(r"^PS3RECOMP_VULKAN_INCLUDE_DIR:PATH=(.+)$", cache, re.M)
        headers = ["-I", include[1]] if include else []
        policy = ROOT / "generated/policy"
        sdk = ROOT / ".local/ps3recomp"
        kernels = Path(tmp) / "loops.inc"
        jobs = ("upsample", "horizontal_blur", "vertical_blur")
        with kernels.open("w") as out:
            for job in jobs:
                source = (policy / f"k3_post_{job}/spu_recomp.c").read_text()
                for pc in LOOPS[job]:
                    print(*emit(source, pc), sep="\n", file=out)
            print("static void (*select_loop(const char* pc))(u128*, uint8_t*) {", file=out)
            for job in jobs:
                for pc in LOOPS[job]:
                    print(f'if (!strncmp(pc, "{pc}", 4)) return up_{pc};', file=out)
            print("return NULL; }", file=out)
        subprocess.run(["clang", "-O2", "-march=znver3", "-ffp-contract=off", "-fwrapv",
                        "-I", policy / "k3_post_upsample", "-I", sdk / "runtime/spu",
                        "-I", sdk / "include", f'-DK3_POST_KERNEL="{kernels}"',
                        *headers, ROOT / "tests/compute_replay.c", "-lvulkan",
                        "-o", binary], check=True)
        for job in jobs:
            for pc in LOOPS[job]:
                comp = Path(tmp) / f"{pc}.comp"
                spv = comp.with_suffix(".spv")
                comp.write_text(shader(job, pc))
                subprocess.run(["glslangValidator", "-V", comp, "-o", spv], check=True)
                subprocess.run(["spirv-val", spv], check=True)
                fixtures = sorted(directory.glob(f"{pc}-*.ls"))
                if fixtures:
                    subprocess.run([binary, spv, *fixtures], check=True, timeout=60)
                    count += len(fixtures)
    if not count:
        sys.exit("No captured kernels")
    print(count, "complete GPU/CPU comparisons passed")

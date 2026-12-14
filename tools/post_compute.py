"""Generate private Vulkan post kernels from checked channel-free loops."""
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "generated/policy/k3_post_upsample"))
from kernel import LOOPS, emit

PRELUDE = """#version 450
// MATH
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
    // BEGIN_BYTE
        uvec4 s = (mask >> shift) & 255u;
        uvec4 idx = (s >> 2) & 7u;
        uvec4 word = a.xxxx;
        word = mix(word,a.yyyy,equal(idx,uvec4(1)));
        word = mix(word,a.zzzz,equal(idx,uvec4(2)));
        word = mix(word,a.wwww,equal(idx,uvec4(3)));
        word = mix(word,b.xxxx,equal(idx,uvec4(4)));
        word = mix(word,b.yyyy,equal(idx,uvec4(5)));
        word = mix(word,b.zzzz,equal(idx,uvec4(6)));
        word = mix(word,b.wwww,equal(idx,uvec4(7)));
        uvec4 v = (word >> ((3u - (s & 3u)) * 8u)) & 255u;
        v = mix(v,uvec4(0),greaterThanEqual(s,uvec4(128)));
        v = mix(v,uvec4(255),greaterThanEqual(s,uvec4(192)));
        v = mix(v,uvec4(128),greaterThanEqual(s,uvec4(224)));
        outv |= v << shift;
    // END_BYTE
    return outv;
}
uvec4 byteSum(uvec4 x) {
    uvec4 y = (x & 0xff00ffu) + ((x >> 8) & 0xff00ffu);
    return (y & 65535u) + (y >> 16);
}
void main() {
    uint id = gl_GlobalInvocationID.x;
    if (id >= cases) return;
    uint base = id * (128u + 16384u);
"""


# Emit literal offsets, so the driver never has to spill a nested loop
# inside a long-running SPU back edge.
before, block = PRELUDE.split("// BEGIN_BYTE")
block, after = block.split("// END_BYTE")
PRELUDE = before + "".join("{" + block.replace("shift", str(i)) + "}" for i in (0,8,16,24)) + after


def addr(text):
    parts = []
    for x in text.split(" + "):
        if x.endswith("._u32[0]"):
            parts.append(x.split(".")[0] + ".x")
        else:
            parts.append(f"uint({int(x, 0)})")
    return "words[base + 128u + (((" + " + ".join(parts) + ") >> 4) & 16383u)]"


def selectors(body):
    masks = sorted(set(re.findall(r"spu_shufb\(r\d+, r\d+, (r\d+)\)", body)))
    if set(masks) & set(re.findall(r"^\s*(r\d+) =", body, re.M)):
        raise ValueError("Changing shuffle selector")
    return masks


def independent(job, pc):
    return job in ("upsample", "horizontal_blur", "vertical_blur") or pc in ("7938","5258","5830")


def footprint(source, pc):
    """Collapse affine qword accesses into base registers, bias, stride and span."""
    loop = source.split("for (uint iteration")[1].split("if (r")[0].splitlines()[1:]
    steps = {r:int(n) for r,n in re.findall(r"(r\d+) = \1 \+ uint\((-?\d+)\);",source)}
    written = {l.split(" = ")[0] for l in loop if l.startswith("r")}
    affine = {f"r{i}":([i],0,steps.get(f"r{i}",0)) for i in range(128)
              if f"r{i}" not in written or f"r{i}" in steps}
    spans = {}
    for line in loop:
        dst, rhs = line[:-1].split(" = ")
        if "words[" in line:
            addr = line.split("(((")[1].split(") >>")[0]
            regs, bias, stride = [], 0, 0
            for term in addr.split(" + "):
                if term.startswith("uint("):
                    bias += int(term[5:-1])
                else:
                    rr, off, step = affine[term.removesuffix(".x")]
                    regs.extend(rr)
                    bias += off
                    stride += step
            if not 1 <= len(regs) <= 2 or stride <= 0 or (bias | stride) & 15:
                raise ValueError(f"Unsupported access at {pc}: {line}")
            key = (int(dst.startswith("words")),tuple(sorted(regs)),stride)
            spans.setdefault(key, []).append(bias)
        if dst.startswith("r"):
            if rhs in affine:
                affine[dst] = affine[rhs]
            elif dst in steps:
                affine[dst] = ([int(dst[1:])],steps[dst],steps[dst])
            else:
                affine.pop(dst,None)
    records = []
    for (write,regs,stride), offsets in sorted(spans.items()):
        width = max(offsets)-min(offsets)+16
        if write:
            if width != stride or sorted(offsets) != list(range(min(offsets), min(offsets)+stride, 16)):
                raise ValueError(f"Non-contiguous destination at {pc}")
        records.append([write, regs[0], regs[1] if len(regs)>1 else 128, min(offsets), stride, width])
    if not 1 <= len(records) <= 16:
        raise ValueError(f"Unsupported span count at {pc}")
    return records


def parallel_body(lines, counter):
    """Reconstruct software-pipelined live-ins from earlier immutable inputs."""
    inc = {}
    modified = set()
    for line in lines:
        dst, rhs = line[:-1].split(" = ")
        if not dst.startswith("r"):
            continue
        modified.add(dst)
        m = re.fullmatch(rf"{dst} \+ uint\((-?\d+)\)", rhs)
        if m:
            if dst in inc or sum(op.startswith(dst+" = ") for op in lines) != 1:
                raise ValueError(f"Ambiguous induction variable: {dst}")
            inc[dst] = int(m[1])
    if inc["r"+counter] >= 0:
        raise ValueError("Expected a decreasing trip counter")
    # Backward slice: stop at immutable inputs and induction variables.
    need = set(modified)
    stages = []
    while need:
        stage = []
        for line in reversed(lines):
            dst, rhs = line.split(" = ")
            if dst in need or (not stages and dst.startswith("words[")):
                need.discard(dst)
                need.update(re.findall(r"\br\d+", rhs))
                if dst.startswith("words["):
                    need.update(re.findall(r"\br\d+", dst))
                stage.append(line)
        stages.append(stage[::-1])
        need = (need & modified) - inc.keys()
        if len(stages) > 5:
            raise ValueError("Unbounded post dependency")
    out = []
    for depth in reversed(range(len(stages))):
        out.append(f"if (lane >= {depth}u) {{")
        for reg, step in inc.items():
            out.append(f"{reg} = words[base + {reg[1:]}u] + uint({step}) * (lane - {depth}u);")
        for line in stages[depth]:
            if line.startswith("words["):
                line = line.replace("words[base", "words[result", 1)
            out.append(line)
        out.append("}")
    out.append("if (lane + 1u != cases) return;")
    return out


GRID = {"7938": 0, "5258": 1, "5830": 2}


def shader(job, pc, sdk=None, parallel=False):
    source = (ROOT / f"generated/policy/k3_post_{job}/spu_recomp.c").read_text()
    list(emit(source, pc))  # check both copies and the control-flow contract
    body, branch = source.split(f"loc_0000{pc}:\n")[1].split("        if (", 1)
    counter = re.match(r"ctx->gpr\[(\d+)\]\._u32\[0\] != 0", branch)[1]
    body = body.replace("dof_fi(", "spu_fi(")
    body = re.sub(r"ctx->gpr\[(\d+)\]", r"r\1", body)
    regs = sorted(set(re.findall(r"\br\d+", body)))
    prelude = PRELUDE
    if job in ("depth_of_field", "motion_blur"):
        helpers = ((sdk or ROOT / ".local/ps3recomp") / "runtime/spu/spu_helpers.h").read_text()
        lut = helpers.split("spu_frest_fraction_lut[32] = {")[1].split("}")[0]
        math = Path(__file__).with_name("post_math.glsl").read_text()
        prelude = prelude.replace("// MATH", math.replace("FREST_VALUES", lut))
    masks = selectors(body)
    spec = [f"layout(constant_id={i*4+k}) const uint s{i}_{k} = 0u;"
            for i in range(len(masks)) for k in range(4)]
    prelude = prelude.replace("void main()", "\n".join(spec) + "\nvoid main()")
    if parallel:
        prelude = prelude.replace("local_size_x = 8", "local_size_x = 64").replace(
            "uint base = id * (128u + 16384u);", "uint lane = id, base = 0u, result = 16512u;")
        if pc in GRID:
            # Each y owns two private states. The high bits select a bank;
            # zero retains the original single-job ABI for isolated replay.
            prelude = prelude.replace("uint cases;", "uint packed;").replace(
                "if (id >= cases) return;", "uint cases = packed & 65535u;\n    if (id >= cases) return;").replace(
                "base = 0u, result = 16512u;",
                "base = ((packed >> 16) + gl_GlobalInvocationID.y)*33024u, result = base + 16512u;")
    ops = [prelude] + [f"uvec4 {r} = words[base + {r[1:]}u];" for r in regs if r not in masks]
    for i, r in enumerate(masks):
        ops.append(f"uvec4 {r} = uvec4(s{i}_0,s{i}_1,s{i}_2,s{i}_3);")
    if parallel and pc == "5258":
        # Interior iterations consume the previous load. The original
        # prologue owns lane zero; only the last lane exports live-outs.
        # An 8-bit channel times (16 + 8-bit gain) fits in 17 bits, hence
        # conversion and power-of-two scaling are exact even in binary32.
        byte_masks = (2, 6, 7, 11, 22, 8, 21, 18)
        guard = " && ".join(f"all(equal(r{i} & 0xffffff00u,uvec4(0x80808000u)))"
                            for i in byte_masks)
        ops.append(f"if (lane > 0u && lane+1u < cases && {guard}) {{")
        ops.append("uvec4 p = swap32(words[base+128u+(((r9.x-32u+lane*16u)>>4)&16383u)]);")
        for i, (color, gain) in enumerate(zip(byte_masks[:4], byte_masks[4:])):
            ops.append(f"uvec4 prod{i} = shuffleBytes(p,p,r{color}) * (16u+shuffleBytes(p,p,r{gain}));")
            ops.append(f"words[result+128u+(((r3.x+lane*64u+{16*i}u)>>4)&16383u)] = "
                       f"swap32(floatBitsToUint(vec4(prod{i})*(1.0/4096.0)));")
        ops.append("return;\n}")
    start = len(ops)
    ops.extend(translate(body, split_product=parallel and pc=="5830"))
    if parallel:
        ops[start:] = parallel_body(ops[start:], counter)
    else:
        ops.insert(start, "for (uint iteration=0; iteration<4096; iteration++) {")
        ops.append(f"if (r{counter}.x == 0u) break;\n}}")
    target = "result" if parallel else "base"
    ops.extend(f"words[{target} + {r[1:]}u] = {r};" for r in regs if r not in masks)
    return "\n".join(ops + ["}"])


def translate(body, split_product=False):
    ops = []
    for line in body.splitlines():
        if "/*" in line or not line.strip():
            continue
        m = re.fullmatch(r"\s*(?:(r\d+) = )?spu_(\w+)\((.*)\);", line)
        if not m:
            raise ValueError(line)
        dst, op, args = m.groups()
        operands = args.split(", ")
        a, b, *tail = operands + [None]
        if op == "ls_write128":
            ops.append(f"{addr(b)} = swap32({tail[0]});")
            continue
        if op == "ls_read128":
            expr = f"swap32({addr(b)})"
        elif op in ("mpy", "mpya"):
            expr = f"product({a}, {b})" + (f" + {tail[0]}" if op == "mpya" else "")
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
        elif op in ("rotqbii", "ori", "shlqbii") and b == "0":
            expr = a
        elif op == "mpyui":
            expr = f"({a} & 65535u) * {int(b) & 65535}u"
        elif op in ("il", "ila"):
            expr = f"uvec4({a})"
        elif op == "and":
            expr = f"{a} & {b}"
        elif op == "sf":
            expr = f"{b} - {a}"
        elif op == "shli":
            expr = f"{a} << {b}"
        elif op == "orx":
            expr = f"uvec4({a}.x | {a}.y | {a}.z | {a}.w,0,0,0)"
        elif op in ("shlqbyi", "rotqbyi"):
            n = int(b)//4
            expr = f"uvec4({a}.{'xyzw'[n:]}, " + (f"{a}.{'xyzw'[:n]}" if op == "rotqbyi" else ",".join(["0"]*n)) + ")"
        elif op == "mpys":
            expr = f"uvec4(ivec4(product({a},{b})) >> 16)"
        elif op == "mpyhh":
            expr = f"product({a} >> 16, {b} >> 16)"
        elif op in ("mpyu", "mpyhhu"):
            part = "& 65535u" if op == "mpyu" else ">> 16"
            expr = f"({a} {part}) * ({b} {part})"
        elif op == "sumb":
            expr = f"byteSum({a}) | (byteSum({b}) << 16)"
        elif op in ("ceq", "ceqi", "clgt", "ceqh", "clgtb", "clgth", "absdb"):
            bits = 8 if op in ("absdb","clgtb") else 16 if op in ("clgth","ceqh") else 32
            mask = f"{(1<<bits)-1}u"
            parts = []
            for shift in range(0,32,bits):
                x, y = [f"((uvec4({v}) >> {shift}) & {mask})" for v in (a,b)]
                cmp = "equal" if op.startswith("ceq") else "greaterThan"
                val = (f"max({x},{y})-min({x},{y})" if op == "absdb" else
                       f"mix(uvec4(0),uvec4({mask}),{cmp}({x},{y}))")
                parts.append(f"(({val}) << {shift})")
            expr = " | ".join(parts)
        elif op in ("fa","fm","fma","fcgt","cuflt","cfltu","frest","fi"):
            call = {"fa":"maddSF(A,0x3f800000u,B)", "fm":"mulSF(A,B)" if split_product else "maddSF(A,B,0u)",
                    "fma":"maddSF(A,B,C)", "fcgt":"(orderSF(A)>orderSF(B)?~0u:0u)",
                    "frest":"frest(A)"}.get(op, f"{op}(A,B)")
            lanes = []
            for lane in "xyzw":
                text = call
                for k,v in zip("ABC", operands):
                    text = text.replace(k, v+"."+lane if v.startswith("r") else v)
                lanes.append(text)
            expr = "uvec4(" + ",".join(lanes) + ")"
        elif op == "shufb":
            expr = f"shuffleBytes({args})"
        else:
            raise ValueError(line)
        ops.append(f"{dst} = {expr};")
    return ops


def blur_batch(job, pc, source):
    """Reconstruct scanline arguments from one shared LS and register snapshot."""
    lift = (ROOT / f"generated/policy/k3_post_{job}/spu_recomp.c").read_text()
    prefix = lift.split(f"UP_RUN({pc});")[0].rsplit("void ", 1)[1].split("{", 1)[1]
    loop = lift.split(f"loc_0000{pc}:\n")[1].split("        if (", 1)[0]
    vertical = int(job == "vertical_blur")
    written, live = set(), set()
    for line in (prefix + loop).splitlines():
        dst, sep, rhs = line.partition(" = ")
        live.update(set(map(int, re.findall(r"gpr\[(\d+)\]", rhs if sep else line))) - written)
        if sep:
            written.add(int(re.fullmatch(r"\s*ctx->gpr\[(\d+)\]", dst)[1]))
    if live != set(range(3, 6+vertical)) or min(written) < 2 or max(written) >= 80:
        raise ValueError(f"Unexpected cross-row dependence at {pc}")
    if not {17, 20, 21, 22} <= written:
        raise ValueError("Outer comparison register survives the row")
    if vertical:
        # The upper lanes of r84 carry changing job metadata. The row
        # copies them into r6, used only by its trip-counter decrement.
        uses = [line.strip() for line in (prefix+loop).splitlines() if "ctx->gpr[6]" in line]
        if len(uses) != 1 or not re.fullmatch(
                r"ctx->gpr\[6\] = spu_ai\(ctx->gpr\[6\], -\d+\);", uses[0]):
            raise ValueError(f"Vertical trip counter affects pixels at {pc}")
    for line in prefix.splitlines():
        if line.strip() and "/*" not in line and not re.fullmatch(
                r"\s*ctx->gpr\[\d+\] = spu_(ai|a|ila|mpy|mpya|mpyui|shufb|ls_read128)\(.*\);", line):
            raise ValueError(line)
    normalized = re.sub(r"ctx->gpr\[(\d+)\]", r"r\1", prefix)
    selectors = set(re.findall(r"uvec4 (r\d+) = uvec4\(s\d+_0,", source))
    constants = set(re.findall(r"(r\d+) = spu_ls_read128\(ctx, 0x",normalized))
    if not selectors <= constants:
        raise ValueError(f"Nonconstant blur selectors at {pc}")
    prefix = prefix.replace("ctx->gpr", "r")
    pair = LOOPS[job].index(pc)
    link = ((0x4C20, 0x4CCC, 0x4CFC, 0x4C84) if vertical
            else (0x4C20, 0x4CC4, 0x4CF4, 0x4C7C))[pair]
    helper = f"""static void prefix_{pc}(spu_context* ctx, u128* r) {{{prefix}}}
#define BATCH_{pc} prefix_{pc}, {vertical}, {link}, {87 if link in (0x4CF4,0x4CFC) else 80}, {pair}"""
    # The ordinary one-row ABI is unchanged. High bits encode a batch only
    # for the runtime, and only the last row exports live registers.
    source = source.replace("uint cases;", "uint packedCases;").replace(
        "if (id >= cases) return;", """uint cases = packedCases & 65535u;
    uint height = max(1u, (packedCases >> 16) & 255u);
    uint slot = ((packedCases >> 24) & 127u) * 33024u;
    bool second = (packedCases & 0x80000000u) != 0u;
    if (second) id += 4u * cases;
    if (second && id >= cases * (height-4u)) return;
    if (id >= cases * height) return;
    uint row = id / cases;""").replace(
        "uint lane = id, base = 0u, result = 16512u;",
        "uint lane = id % cases, base = slot + (second ? 16512u : 0u), result = slot + (second ? 0u : 16512u);").replace(
        "if (lane + 1u != cases)", "if (id + 1u != cases * height)")
    setup = ["if (row != 0u) {",
             f"r3 = words[base+81] + (row-1u)*words[base+{85+vertical}];",
             f"r4 = words[base+82] + (row-1u)*words[base+{83 if vertical else 86}];",
             "r5 = words[base+83];"]
    if vertical:
        setup.append("r6 = words[base+84];")
    setup.extend(op for op in translate(normalized) if op.split(" = ")[0] not in selectors)
    setup.append("}")
    # Save the prologue's induction variables before the backward slice
    # reconstructs preceding iterations.
    head, tail = source.split("if (lane >=", 1)
    for reg in sorted(set(re.findall(r"words\[base \+ (\d+)u\]",tail))):
        setup.append(f"uvec4 initial{reg} = r{reg};")
        tail = tail.replace(f"words[base + {reg}u]", f"initial{reg}")
    source = head + "\n".join(setup) + "\nif (lane >=" + tail
    return helper, source


if __name__ == "__main__":
    job, sdk, compiler, output = sys.argv[1:]
    dst = Path(output)
    chunks = []
    if job in ("horizontal_blur", "vertical_blur"):
        chunks.append("#define K3_BLUR_BATCH 1")
    for pc in LOOPS[job]:
        comp = dst.with_suffix(f".{pc}.comp")
        source = shader(job, pc, Path(sdk))
        masks = re.findall(r"uvec4 r(\d+) = uvec4\(s\d+_0,", source)
        chunks.append(f"static const uint8_t masks_{pc}[] = {{{len(masks)}, {','.join(masks)}}};")
        reg = re.search(r"if \(r(\d+)\.x == 0u\) break;", source)[1]
        step, = re.findall(rf"r{reg} = r{reg} \+ uint\(-(\d+)\);", source)
        parallel = independent(job, pc)
        spans = footprint(source, pc) if parallel else []
        chunks.append(f"#define grid_{pc} {GRID.get(pc, -1)}")
        layout = ",".join("{" + ",".join(map(str,span)) + "}" for span in spans)
        chunks.append(f"static const post_span spans_{pc}[] = {{{layout or '{0}'}}};")
        chunks.append(f"#define VK_COUNT_{pc} {reg}, {step}, {len(spans)}")
        if parallel:
            source = shader(job, pc, Path(sdk), parallel=True)
        if job in ("horizontal_blur", "vertical_blur"):
            helper, source = blur_batch(job, pc, source)
            chunks.append(helper)
        comp.write_text(source)
        spv = comp.with_suffix(".spv")
        subprocess.run([compiler, "-V", str(comp), "-o", str(spv)], check=True)
        code = spv.read_bytes()
        words = ",".join(hex(int.from_bytes(code[i:i+4],"little")) for i in range(0,len(code),4))
        chunks.append(f"static const uint32_t vk_{pc}[] = {{ {words} }};")
    dst.write_text("\n".join(chunks) + "\n")

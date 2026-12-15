"""Specialize channel-free post and geometry loops from their lifted source."""
import re
import sys
from pathlib import Path


LOOPS = {
    "mlaa": ("7938", "9340", "96C8", "9C80"),
    "transpose": ("6C30", "6DA8"),
    "depth_of_field": ("5390", "5668", "5830"),
    "k3_wws_skinning": ("53F8", "5868", "5D48", "5F38"),
    "k3_wws_01100f00": ("4638",),
    "k3_wws_01184580": ("5A60",),
    "k3_wws_01181e80": ("4C68", "54C8"),
    "upsample": ("5368", "5668"),
    "motion_blur": ("5258", "5370", "5700"),
    "vignette": ("53F0",),
    "horizontal_blur": ("52A0", "5660", "5AC8", "5FB0"),
    "vertical_blur": ("5330", "55C8", "5880", "5AA8"),
}


def address(text):
    def term(s):
        if re.fullmatch(r"-?0x[\da-fA-F]+", s):
            return s
        match = re.fullmatch(r"(r\d+)\._u32\[0\]", s)
        if not match:
            raise ValueError(s)
        return f"(uint32_t)_mm_cvtsi128_si32({match[1]})"
    return " + ".join(map(term, text.split(" + ")))


# Fixed byte selectors seen in campaign Upsample. They are inputs, not an
# assumption about the overlay: compare every byte before using this variant.
UPSAMPLE_MASKS = {
    "5368": {
        **{f"r{8+i}": bytes(v for j in range(4) for v in (4*i+j, 128, 128, 128))
           for i in range(4)},
        "r12": bytes.fromhex("0f0b07031f1b17138080808080808080"),
        "r14": bytes.fromhex("80808080808080800f0b07031f1b1713"),
    },
    "5668": {
        "r9": bytes.fromhex("11108080131280801514808017168080"),
        "r11": bytes.fromhex("191880801b1a80801d1c80801f1e8080"),
        "r10": bytes.fromhex("070603020f0e0b0a171613121f1e1b1a"),
    },
}


def vector(data):
    return "_mm_setr_epi8(" + ",".join(str(v if v < 128 else v-256) for v in data) + ")"


def fixed_shuffle(a, b, mask):
    # Only zero-fill and concatenation selectors occur here. Translate SPU
    # byte indices to the host's little-endian words once at generation time.
    assert len(mask) == 16 and all(v < 32 or v == 128 for v in mask)
    parts = []
    for src in dict.fromkeys((a, b)):
        indices = [((v & 15) ^ 3) if v < 32 and (a if v < 16 else b) == src else 128
                   for v in mask]
        if any(v != 128 for v in indices):
            parts.append(f"_mm_shuffle_epi8({src}, {vector(indices)})")
    return parts[0] if len(parts) == 1 else f"_mm_or_si128({', '.join(parts)})"


def arithmetic_temporaries(ops):
    """A signed zero can only affect the sign of another zero in +, -, *, FMA.
    Require an overwrite before the prefix ends; raw bits must never escape."""
    overwritten = set()
    for i in reversed(range(len(ops))):
        dst, _, rhs = ops[i].partition(" = ")
        if not rhs:
            overwritten.clear()
            continue
        if dst in overwritten:
            yield i
        overwritten.add(dst)
        if not re.fullmatch(r"post_(fa|fs|fm|fma)\(.*\);", rhs):
            overwritten.difference_update(re.findall(r"\br\d+\b", rhs))


def geometry_prefix(ops, written, fast):
    """Speculate only through the read-only prefix; retry from live-ins."""
    stop = next(i for i, op in enumerate(ops) if op.startswith("up_write("))
    defined, live = set(), set()
    for op in ops:
        dst, _, rhs = op.partition(" = ")
        live.update(set(re.findall(r"\br\d+\b", rhs or op)) - defined)
        if rhs:
            defined.add(dst)
    saved = sorted(live & written)
    for r in saved:
        yield f"const __m128i saved_{r} = {r};"
    for i in range(4):
        yield f"__m128i peak{i} = _mm_setzero_si128();"
    n = 0
    temps = set(arithmetic_temporaries(ops[:stop])) if fast else set()
    for i, op in enumerate(ops[:stop]):
        match = re.fullmatch(r"(r\d+) = post_(fa|fs|fm|fma)\((.*)\);", op)
        if not match:
            yield op
            continue
        dst, kind, args = match.groups()
        a, b, *c = args.split(", ")
        if kind == "fma":
            yield f"__m128i v{n} = {c[0]};"
            yield f'__asm__ volatile("vfmadd231ps %2, %1, %0" : "+x"(v{n}) : "x"({a}), "x"({b}));'
        else:
            ins = {"fa": "vaddps", "fs": "vsubps", "fm": "vmulps"}[kind]
            yield f"__m128i v{n};"
            yield f'__asm__ volatile("{ins} %2, %1, %0" : "=x"(v{n}) : "x"({a}), "x"({b}));'
        if fast:
            yield f"{dst} = geometry_record_fast(v{n}, &peak{n % 4}, {int(i not in temps)});"
        else:
            yield f"{dst} = geometry_record(v{n}, &peak{n % 4});"
        n += 1
    yield "const __m128i peak = _mm_max_epi32(_mm_max_epi32(peak0,peak1), _mm_max_epi32(peak2,peak3));"
    yield "if (__builtin_expect(_mm_movemask_epi8(_mm_cmpgt_epi32(peak, _mm_set1_epi32(0x7f7ffffe))) != 0, 0)) {"
    yield "    _mm_setcsr(csr);"
    for r in saved:
        yield f"    regs[{r[1:]}] = spu__x8_st(saved_{r});"
    yield "    return 0;"
    yield "}"
    yield from ops[stop:]


def emit(source, pc, masks=None, convert=False, batch=False, fast=False):
    # Most loops occur both inline and as a standalone trampoline target.
    # Fail the build on control-flow changes rather than silently skipping work.
    row_test = {"4C68": "5424", "54C8": "5CE4"}.get(pc)
    condition = "==" if row_test or pc in ("4638", "5A60") else "!="
    tail = f"after_{pc}:" if condition == "==" or pc in LOOPS["mlaa"] else r"        SPU_RET\(ctx\);"
    if pc == "5390":
        tail = re.escape("        { ctx->pc = 0x5570; g_spu_trampoline_fn = k3_post_depth_of_field_spu_func_00005570; return; }")
    copies = re.findall(
        rf"loc_0000{pc}:\n(.*?)        if \(ctx->gpr\[(\d+)\]\._u32\[0\] {condition} 0\) goto loc_0000{pc};\n{tail}",
        source, re.S)
    if len(copies) != (1 if row_test or pc in ("5370", "5A60") else 2) or len(set(copies)) != 1:
        raise ValueError(f"Unexpected loop shape at {pc}")
    text, counter = copies[0]
    if row_test:
        # The original initial test still handles empty rows. Enter only
        # on the back edge, then run through the final comparison.
        label = f"loc_0000{row_test}:\n"
        if text.count(label) != 1 or text.count("spu_ls_write128(") != 5:
            raise ValueError(f"Unexpected row loop at {pc}")
        text = text.replace(label, "")
    if pc == "5A60":
        # Initial entry jumps directly to the test. Only accelerate the
        # back edge; keep the original first test and standalone trampoline.
        if text.count("loc_0000711C:\n") != 1 or text.count("spu_cflts(") != 48:
            raise ValueError("Unexpected 5A60 inner loop")
        text = text.replace("loc_0000711C:\n", "")
    if pc == "5668" and "dof_fi(" in text:
        if text.count("dof_fi(") != 4:
            raise ValueError("Unexpected DoF interpolation count")
        text = text.replace("dof_fi(", "spu_fi(")
    body = re.sub(r"ctx->gpr\[(\d+)\]", r"r\1", text)
    regs = sorted(set(re.findall(r"\br\d+", body)))
    written = set()
    compares = {}
    ops = []
    for line in body.splitlines():
        line = line.strip()
        if line in ("/* nop */;", "/* branch hint (ignored) */;", f"UP_CONTINUE({pc});"):
            continue
        store = re.fullmatch(r"spu_ls_write128\(ctx, ([^,]+), (r\d+)\);", line)
        if store:
            addr, value = store.groups()
            ops.append(f"up_write(ls, {address(addr)}, {value});")
            continue
        m = re.fullmatch(r"(r\d+) = spu_(\w+)\((.*)\);", line)
        if not m:
            raise ValueError(line)
        dst, op, args = m.groups()
        written.add(dst)
        operands = args.split(", ")
        a, b, *rest = operands + [None]
        if compares:
            compares = {reg: item for reg, item in compares.items()
                        if reg != dst and dst not in item[:2]}
        compare = compares.get(rest[0]) if op == "selb" else None
        if op == "ls_read128":
            expr = f"up_read(ls, {address(b)})"
        elif op in ("mpy", "mpya"):
            expr = f"_mm_madd_epi16({a}, _mm_and_si128({b}, _mm_set1_epi32(65535)))"
            if op == "mpya":
                expr = f"_mm_add_epi32({expr}, {rest[0]})"
        elif op == "mpys":
            expr = f"_mm_srai_epi32(_mm_slli_epi32(_mm_mulhi_epi16({a}, {b}), 16), 16)"
        elif op == "mpyu":
            expr = f"_mm_mullo_epi32(_mm_and_si128({a}, low16), _mm_and_si128({b}, low16))"
        elif op == "mpyhhu":
            expr = f"_mm_mullo_epi32(_mm_srli_epi32({a}, 16), _mm_srli_epi32({b}, 16))"
        elif op == "mpyhh":
            expr = f"_mm_madd_epi16({a}, _mm_and_si128({b}, _mm_set1_epi32(-65536)))"
        elif op == "sumb":
            expr = f"mlaa_sumb({a}, {b})"
        elif op == "absdb":
            expr = f"_mm_sub_epi8(_mm_max_epu8({a}, {b}), _mm_min_epu8({a}, {b}))"
        elif op == "clgtb" or (op == "clgth" and pc in LOOPS["transpose"]):
            bits = 8 if op == "clgtb" else 16
            expr = f"_mm_cmpgt_epi{bits}(_mm_xor_si128({a}, sign{bits}), _mm_xor_si128({b}, sign{bits}))"
            if dst not in (a, b):
                compares[dst] = (a, b, bits)
        elif op == "clgt":
            expr = f"_mm_cmpgt_epi32(_mm_xor_si128({a}, sign32), _mm_xor_si128({b}, sign32))"
        elif op == "a":
            expr = f"_mm_add_epi32({a}, {b})"
        elif op == "sf":
            expr = f"_mm_sub_epi32({b}, {a})"
        elif op == "cgt":
            expr = f"_mm_cmpgt_epi32({a}, {b})"
        elif op == "selb" and compare and (compare[:2] == (a, b) or
                (pc in LOOPS["transpose"] and compare[:2] == (b, a))):
            fn = "min" if compare[:2] == (a, b) else "max"
            expr = f"_mm_{fn}_epu{compare[2]}({a}, {b})"
        elif op == "selb":
            expr = f"_mm_or_si128(_mm_andnot_si128({rest[0]}, {a}), _mm_and_si128({rest[0]}, {b}))"
        elif op == "ai":
            expr = f"_mm_add_epi32({a}, _mm_set1_epi32({b}))"
        elif op == "rotmi" and b in ("-3", "-4", "-5", "-6", "-16"):
            expr = f"_mm_srli_epi32({a}, {-int(b)})"
        elif op == "shli" and b == "16":
            expr = f"_mm_slli_epi32({a}, 16)"
        elif op == "shlqbyi" and (batch or pc in LOOPS["mlaa"]) and b in ("4", "8", "12"):
            expr = f"_mm_srli_si128({a}, {b})"
        elif fast and op == "rotqby":
            expr = f"geometry_rotate({a}, {b})"
        elif batch and op == "rotqbii" and b == "3":
            expr = (f"_mm_or_si128(_mm_slli_epi32({a}, 3), "
                    f"_mm_srli_epi32(_mm_alignr_epi8({a}, {a}, 4), 29))")
        elif batch and op == "rotm":
            expr = (f"_mm_srlv_epi32({a}, _mm_and_si128(_mm_sub_epi32("
                    f"_mm_setzero_si128(), {b}), _mm_set1_epi32(63)))")
        elif batch and op == "cuflt" and b == "155":
            expr = f"post_uint({a}, 0)"
        elif op == "ceqi" and b == "0":
            expr = f"_mm_cmpeq_epi32({a}, _mm_setzero_si128())"
        elif op == "ceqh":
            expr = f"_mm_cmpeq_epi16({a}, {b})"
        elif (row_test or pc == "5A60") and op == "shlqbyi" and b == "0":
            expr = a
        elif row_test and op == "fcgt":
            expr = f"_mm_cmpgt_epi32(post_order_key({a}), post_order_key({b}))"
        elif row_test and op == "cuflt" and b == "155":
            expr = f"post_uint({a}, 0)"
        elif row_test and op in ("ilhu", "ila", "fsmbi"):
            expr = f"spu__x8_ld(spu_{op}({a}))"
        elif pc == "5A60" and op == "cflts" and b == "173":
            expr = f"post_trunc_sat({a})"
        elif op in ("rotqbii", "shlqbii", "ori") and b == "0":
            expr = a
        elif op == "rotqbyi" and b in ("4", "8", "12"):
            expr = f"_mm_alignr_epi8({a}, {a}, {b})"
        elif op in ("fa", "fs", "fm", "fma"):
            expr = f"post_{op}({args})"
        elif convert and pc == "5868" and op == "csflt" and b == "155":
            expr = f"post_sint({a})"
        elif convert and pc == "5868" and op == "cflts" and b == "142":
            expr = f"post_q31({a})"
        elif convert and pc == "5868" and op == "cuflt" and b == "155":
            expr = f"post_uint({a}, 0)"
        elif convert and op == "cuflt" and b in ("147", "151"):
            expr = f"post_uint({a}, {155-int(b)})"
        elif convert and op == "frest":
            expr = f"post_recip_est({a})"
        elif op in ("fcgt", "fi", "frest", "frsqest", "cuflt", "cfltu",
                    "shlqby", "rotqmby", "rotqby", "rotqbii", "shlqbyi", "rotm",
                    "clgth", "andi", "and", "andc", "xshw", "xsbh", "csflt", "cflts",
                    "ceq", "il", "orx"):
            fn = "k3_fi_vector" if op == "fi" else f"spu_{op}"
            params = ", ".join(f"spu__x8_st({x})" if x.startswith("r") else x for x in operands)
            expr = f"spu__x8_ld({fn}({params}))"
        elif op == "or":
            expr = f"_mm_or_si128({a}, {b})"
        elif op == "shufb" and (batch or pc in LOOPS["mlaa"]) and a == b:
            expr = f"up_shuffle_single({a}, {rest[0]})"
        elif op == "shufb":
            expr = (fixed_shuffle(a, b, masks[rest[0]]) if masks else
                    f"up_shuffle({a}, {b}, {rest[0]})")
        else:
            raise ValueError(line)
        ops.append(f"{dst} = {expr};")
    if masks and written.intersection(masks):
        raise ValueError(f"Non-invariant selector at {pc}")
    prefix = "fixed" if masks else "converted" if convert else "up"
    if batch:
        prefix = "fast" if fast else "batch"
    result = "int" if batch else "void"
    yield f"static {result} {prefix}_{pc}(u128* restrict regs, uint8_t* restrict ls) {{"
    fp = any(f"post_{op}(" in line for line in ops for op in ("fa", "fs", "fm", "fma"))
    if convert and not fp:
        raise ValueError("Conversion requires the RTZ scope")
    if fp:
        yield "    const unsigned csr = post_enter_rtz();"
    if "spu_mpyu(" in body:
        yield "    const __m128i low16 = _mm_set1_epi32(65535);"
    if "spu_clgtb(" in body:
        yield "    const __m128i sign8 = _mm_set1_epi8(-128);"
    if "spu_clgth(" in body and pc in LOOPS["transpose"]:
        yield "    const __m128i sign16 = _mm_set1_epi16(-32768);"
    if "spu_clgt(" in body:
        yield "    const __m128i sign32 = _mm_set1_epi32(INT32_MIN);"
    for r in regs:
        if masks and r in masks and not any(re.search(rf"\b{r}\b", op) for op in ops):
            continue
        yield f"    __m128i {r} = spu__x8_ld(regs[{r[1:]}]);"
    yield "    do {"
    for op in geometry_prefix(ops, written, fast) if batch else ops:
        yield "        " + op
    yield f"    }} while (_mm_cvtsi128_si32(r{counter}) {condition} 0);"
    if fp:
        yield "    _mm_setcsr(csr);"
    for r in sorted(written):
        yield f"    regs[{r[1:]}] = spu__x8_st({r});"
    if batch:
        yield "    return 1;"
    yield "}"


def generate(code, job):
    for pc in LOOPS[job]:
        batch = (job == "k3_wws_skinning" and pc in ("53F8", "5868")) or job == "k3_wws_01100f00"
        fast = job in ("k3_wws_skinning", "k3_wws_01100f00")
        if fast:
            yield "#ifdef __AVX2__"
            yield from emit(code, pc, convert=pc == "5868", batch=True, fast=True)
            yield "#endif"
        if batch:
            yield "#ifdef __AVX2__"
            yield from emit(code, pc, convert=pc == "5868", batch=True)
            yield "#endif"
        if (job, pc) in {("k3_wws_skinning","5868"), ("motion_blur","5258"), ("motion_blur","5700"),
                          ("depth_of_field","5668"), ("depth_of_field","5830")}:
            yield "#ifdef __AVX2__"
            yield from emit(code, pc, convert=True)
            yield "#endif"
            for line in emit(code, pc):
                yield line
                if line.startswith("static void up_"):
                    yield "#ifdef __AVX2__"
                    enabled = "skin_convert_enabled" if job == "k3_wws_skinning" else "post_convert_enabled"
                    if fast:
                        yield f"    if ({enabled}() && geometry_fast_enabled() && fast_{pc}(regs,ls)) return;"
                    if batch:
                        yield f"    if ({enabled}() && geometry_batch_enabled() && batch_{pc}(regs,ls)) return;"
                    yield f"    if ({enabled}()) {{ converted_{pc}(regs,ls); return; }}"
                    yield "#endif"
        elif fast:
            for line in emit(code, pc):
                yield line
                if line.startswith("static void up_"):
                    yield "#ifdef __AVX2__"
                    yield f"    if (geometry_fast_enabled() && fast_{pc}(regs,ls)) return;"
                    if batch:
                        yield f"    if (geometry_batch_enabled() && batch_{pc}(regs,ls)) return;"
                    yield "#endif"
        else:
            yield from emit(code, pc)
        if job != "upsample":
            continue
        masks = UPSAMPLE_MASKS[pc]
        yield from emit(code, pc, masks)
        yield f"static void select_{pc}(u128* regs, uint8_t* ls) {{"
        yield "    if (up_fixed_enabled()) {"
        yield "        __m128i diff = _mm_setzero_si128();"
        for r, mask in masks.items():
            yield f"        diff = _mm_or_si128(diff, _mm_xor_si128(spu__x8_ld(regs[{r[1:]}]), {vector(mask)}));"
        yield f"        if (_mm_testz_si128(diff, diff)) {{ fixed_{pc}(regs, ls); return; }}"
        yield "    }"
        yield f"    up_{pc}(regs, ls);"
        yield "}"


if __name__ == "__main__":
    code = Path(sys.argv[1]).read_text()
    job = Path(sys.argv[1]).parent.name.removeprefix("k3_post_")
    Path(sys.argv[2]).write_text("".join(line + "\n" for line in generate(code, job)))

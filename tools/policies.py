"""BCUS98234 1.00 SPU boundaries. Addresses are file offsets or local-store PCs."""
import json
import struct

from find_spu_functions import detect_functions, parse_elf, text_image
from lift_jobmods import manual_link_targets, switch_table_targets
from wrap_spu_elf import wrap

# Registration order is part of the runtime ABI: IDs 200..230, then two optional jobs.
# Use explicit bounds: the size in the module header can include constants or scratch LS.
JOBS = [
    ("k3_wws_011f1180",        0x11E1180, 0x4000, 0x13DB0),
    ("k3_wws_01204800",        0x11F4800, 0x4000, 0x1DBC0),
    ("k3_post_mlaa",           0x115D380, 0x4000, 0xA940),
    ("k3_post_transpose",      0x1164480, 0x4000, 0x7010),
    ("k3_post_upsample",       0x1158280, 0x4000, 0x5A30),
    ("k3_post_depth_of_field", 0x117D880, 0x4000, 0x5AA0),
    ("k3_post_motion_blur",    0x117B900, 0x4000, 0x5C10),
    ("k3_wws_0128a180",        0x127A180, 0x4000, 0x7140),
    ("k3_wws_0125f400",        0x124F400, 0x4000, 0x16730),
    ("k3_wws_01279b00",        0x1269B00, 0x4000, 0xE9E0),
    ("k3_post_vertical_blur",  0x116CA80, 0x4000, 0x5DA0),
    ("k3_post_horizontal_blur",0x116A480, 0x4000, 0x6310),
    ("k3_post_vignette",       0x1179F00, 0x4000, 0x5660),
    ("k3_wws_skinning",        0x11C5B00, 0x4000, 0x6350),
    ("k3_wws_012abd80",        0x129BD80, 0x8000, 0x17FD0),
    ("k3_wws_01288f80",        0x1278F80, 0x8000, 0x9120),
    ("k3_wws_0129f100",        0x128F100, 0x8000, 0x128C0),
    ("k3_wws_01287f80",        0x1277F80, 0x8000, 0x8F80),
    ("k3_wws_01100f00",        0x10F0F00, 0x4000, 0x6998),
    ("k3_wws_01258280",        0x1248280, 0x4000, 0x9CB0),
    ("k3_wws_011d8080",        0x11C8080, 0x4000, 0x17B20),
    ("k3_wws_0117eb00",        0x116EB00, 0x4000, 0x7038),
    ("k3_wws_01181e80",        0x1171E80, 0x4000, 0x6370),
    ("k3_wws_01166900",        0x1156900, 0x4000, 0x568C),
    ("k3_wws_0113af00",        0x112AF00, 0x4000, 0x6B28),
    ("k3_wws_01188280",        0x1178280, 0x4000, 0x5990),
    ("k3_wws_0116ba80",        0x115BA80, 0x4000, 0x55FC),
    ("k3_wws_01184580",        0x1174580, 0x4000, 0x7990),
    ("k3_wws_0118fb80",        0x117FB80, 0x4000, 0x5410),
    ("k3_wws_01164a80",        0x1154A80, 0x4000, 0x5B20),
    ("k3_wws_01191280",        0x1181280, 0x4000, 0x4388),
    ("k3_wws_011a6d80",        0x1196D80, 0x4000, 0xA450),
    ("k3_wws_0111cc80",        0x110CC80, 0x4000, 0x175D8),
]

# Distinct indirect entries in the FIFO publication job. Do not merge across them.
UNLOCK = {0x41A8, 0x41D0, 0x41E0, 0x4200, 0x4260, 0x4298, 0x42A0,
          0x42C0, 0x42D8, 0x42F8, 0x4310, 0x4318, 0x4320, 0x437C}

# Separate executable segments share LS but are disassembled independently.
# The second element is the end of code in segment one, before the constant pool.
WORKLOADS = [
    ("havok_integrate", 0x1DAB8, [0x3070, 0x14B18, 0x33190, 0x190E0, 0x18D68,
                                  0x18A00, 0x18898, 0x18710, 0x18320, 0x17F10]),
    ("havok_collide", 0x25760, [0x3070, 0xE060, 0x154A8, 0x3BAB8, 0x3BF78,
                                0x3C0C8, 0x3C1D0, 0x3C218, 0x3C390, 0x16730,
                                0x16368, 0x15320, 0x150F8, 0x3C188, 0x3C140, 0x3C0F8]),
    ("havok_collision_query", 0x266F0, [0x3070, 0x96A8, 0x13F28, 0x16A20, 0x16AA0,
                                        0x18028, 0x3A450, 0x3B448, 0x3B478, 0x3B488,
                                        0x3B698, 0x3B8E8, 0x3B990]),
    ("havok_ray_cast", 0x29B40, [0x3070, 0x70A0, 0x3CA30, 0x3CB80, 0x3CC08, 0x22ED0,
                                 0x22B58, 0x22250, 0x22208, 0x22108, 0x22020]),
    ("edge_inflate", 0xAB90, [0x3050]),
]


def jobs(image, out, scratch, run):
    registrations = []
    signatures = []
    for index, (name, offset, base, end) in enumerate(JOBS, 200):
        raw = image[offset:offset + end - base]
        sig = "{" + ",".join(f"0x{x:02x}" for x in raw[:16]) + "}"
        if index < 231:
            registrations.append(f"    {{{index}, {base:#x}, {end:#x}, {name}_spu_recomp_register, {sig}}},\n")
        else:
            label = "kdtree" if index == 231 else "geometry"
            signatures.append(f"static const uint8_t k3_sig_{label}[16] = {sig};\n")
        entry = base + struct.unpack_from(">I", raw, 16)[0]
        seeds = {entry, *manual_link_targets(raw, base), *switch_table_targets(raw, base)}
        if index in (200, 201):
            seeds = {0x4030, 0x812C}
        elif index in (219, 220, 222, 230):
            # These lifts exclude the WWS header from branch-target discovery.
            raw, base = raw[entry-base:], entry
            seeds = {entry} | (UNLOCK if index == 230 else set())
        elif index == 232:
            # Include the pointer table for discovery only; cap emitted code below.
            raw = image[offset:offset + 0x13B80]
            seeds = {entry, 0x114D0}
        elf = scratch / "job.elf"
        elf.write_bytes(wrap(raw, base=base, entry=entry))
        args = ["--return-entries"] if index < 231 else []
        run("spu_lifter.py", "--auto-functions", elf, "--base", hex(base), "--code-end", hex(end),
            "--merge-chunks", "--extra-funcs", ",".join(map(hex, sorted(seeds))), *args,
            "--symbol-prefix", name + "_", "-o", out / name)
    (out / "wws_images.inc").write_text("".join(registrations))
    (out / "wws_signatures.h").write_text("".join(signatures))


def workloads(image, inventory, out, scratch, run):
    inputs = scratch / "manager"
    inputs.mkdir()
    manager = image[0x12AF080:0x12AF080 + 12160]
    (inputs / "pm_wwsjob.elf").write_bytes(wrap(manager, base=0xA00, entry=0xA00))
    run("build_spu_workloads.py", "--images", inputs, "--lifted", out, "--out",
        out / "spu_workloads.c", "--title", "Killzone 3", "--constructor")
    for index, (name, end, extras) in enumerate(WORKLOADS, 10):
        program = inventory["programs"][index]
        start = program["occurrences"][0]["offset"]
        blob = image[start:start + program["size"]]
        segments = parse_elf(blob)["phs"]
        code, base = text_image(blob, segments)
        ranges = [(base, code[:end-base])]
        if index != 14:
            second = segments[2]["vaddr"]
            ranges.append((second, code[second-base:]))
        bounds = []
        raw = bytearray()
        for addr, segment in ranges:
            funcs, _ = detect_functions(wrap(segment, base=addr, entry=addr), verbose=False)
            bounds.extend(dict(start=a, end=b) for a, b in funcs)
            # Fill holes only in the private disassembly buffer, never in live LS.
            raw.extend(bytes.fromhex("00200000") * ((addr - base - len(raw)) // 4))
            raw.extend(segment)
        (scratch / "text.bin").write_bytes(raw)
        (scratch / "bounds.json").write_text(json.dumps(bounds))
        prefix = "k3_edge_" if index == 14 else f"k3_hkp{index}_"
        args = [] if index == 14 else ["--return-entries"]
        run("spu_lifter.py", scratch / "text.bin", "--base", hex(base),
            "--functions", scratch / "bounds.json", "--extra-funcs", ",".join(map(hex, extras)),
            "--symbol-prefix", prefix, *args, "-o", out / name)
        if index == 14:
            for path in (out / name).glob("spu_recomp.*"):
                path.write_text(path.read_text().replace("../../runtime/spu/", ""))

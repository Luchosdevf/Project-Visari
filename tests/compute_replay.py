"""Replay captured post loops on Vulkan, outside the game."""
from pathlib import Path
import argparse
import os
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "generated/policy/k3_post_upsample"))
from kernel import LOOPS, emit

sys.path.insert(0, str(ROOT / "tools"))
from post_compute import shader, independent, blur_batch, footprint, GRID

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("jobs", nargs="*")
    parser.add_argument("--quick", action="store_true",
                        help="screen one captured state per loop, reporting missing fixtures")
    parser.add_argument("--grid", action="store_true",
                        help="batch compatible MLAA, motion blur and DoF snapshots per dispatch")
    parser.add_argument("--copies", action="store_true",
                        help="include register and touched LS range copies in grid timings")
    args = parser.parse_args()
    if args.copies and not args.grid:
        parser.error("--copies requires --grid")
    directory = args.directory
    count = 0
    with tempfile.TemporaryDirectory(dir=ROOT / "build") as tmp:
        binary = Path(tmp) / "replay"
        cache = (ROOT / "build/CMakeCache.txt").read_text()
        include = re.search(r"^PS3RECOMP_VULKAN_INCLUDE_DIR:PATH=(.+)$", cache, re.M)
        headers = ["-I", include[1]] if include else []
        policy = ROOT / "generated/policy"
        sdk = ROOT / ".local/ps3recomp"
        kernels = Path(tmp) / "loops.inc"
        jobs = args.jobs or (("mlaa", "motion_blur", "depth_of_field") if args.grid else
                             ("upsample", "horizontal_blur", "vertical_blur"))
        if "mlaa" in jobs:
            headers.append("-DK3_MLAA_KERNEL")
        if set(jobs) & {"depth_of_field", "motion_blur"}:
            headers.append("-DPOST_FP")
        if "upsample" in jobs and "depth_of_field" in jobs:
            sys.exit("Use separate capture directories for the two 5668 loops")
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
                if args.grid and pc not in GRID:
                    continue
                fixtures = sorted(directory.glob(f"{pc}-*.ls"))
                if args.quick:
                    if not fixtures:
                        print(f"{job}:{pc}: no fixture, skipped", flush=True)
                        continue
                    fixtures = fixtures[:1]
                comp = Path(tmp) / f"{pc}.comp"
                spv = comp.with_suffix(".spv")
                parallel = independent(job, pc)
                serial = shader(job, pc) if parallel else None
                source = shader(job, pc, parallel=parallel)
                if job in ("horizontal_blur", "vertical_blur"):
                    _, source = blur_batch(job, pc, source)
                comp.write_text(source)
                subprocess.run(["glslangValidator", "-V", comp, "-o", spv], check=True)
                subprocess.run(["spirv-val", spv], check=True)
                if fixtures:
                    masks = [int(i) for i in re.findall(r"uvec4 r(\d+) = uvec4\(s\d+_0,", source)]
                    groups = {}
                    for path in fixtures:
                        with path.open("rb") as f:
                            regs = f.read(2048)
                        key = b"".join(regs[i*16:i*16+16] for i in masks)
                        rows = None
                        if parallel:
                            reg = re.search(r"if \(r(\d+)\.x == 0u\) break;", serial)[1]
                            step, = re.findall(rf"r{reg} = r{reg} \+ uint\(-(\d+)\);", serial)
                            pos = int(reg)*16
                            rows, rem = divmod(int.from_bytes(regs[pos:pos+4],"little"), int(step))
                            if rem or not 1 <= rows <= 4096:
                                sys.exit(f"Invalid iteration count for {path}")
                        groups.setdefault((key, rows, path if parallel and not args.grid else None), []).append(path)
                    for (key, rows, _), paths in groups.items():
                        spv.with_suffix(".spec").write_bytes(key)
                        env = os.environ.copy()
                        env.pop("K3_REPLAY_ITERATIONS", None)
                        env.pop("K3_REPLAY_SPANS", None)
                        if rows:
                            env["K3_REPLAY_ITERATIONS"] = str(rows)
                        if args.grid:
                            env["K3_REPLAY_GRID"] = "1"
                            if args.copies:
                                spans = footprint(serial, pc)
                                env["K3_REPLAY_SPANS"] = str(Path(tmp)/"ranges.txt")
                                with open(env["K3_REPLAY_SPANS"], "w") as f:
                                    print(len(spans), file=f)
                                    for path in paths:
                                        with path.open("rb") as state:
                                            regs = state.read(2048)
                                        for write, a, b, bias, stride, width in spans:
                                            addr = bias + sum(int.from_bytes(regs[i*16:i*16+4], "little")
                                                              for i in (a,b) if i < 128)
                                            print(write, addr & 0x3fff0, width+(rows-1)*stride, file=f)
                        else:
                            env.pop("K3_REPLAY_GRID", None)
                        subprocess.run([binary, spv, *paths], env=env, check=True, timeout=60)
                    count += len(fixtures)
    if not count:
        sys.exit("No captured kernels")
    print(count, "complete GPU/CPU comparisons passed")

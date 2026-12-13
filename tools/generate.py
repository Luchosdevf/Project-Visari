#!/usr/bin/env python3
"""Generate local BCUS98234 1.00 sources from a user-supplied, readable PPU ELF."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SDK = ROOT / ".local/ps3recomp/tools"
TARGET = ROOT / "generated"
ELF_SHA256 = "faaa30432b7fec8529c25558ededc0568b6d630ec5c93842ae17b89b6a0bf611"


def apply_hook(hook, path):
    """Apply ordered edits to the exact lift they were authored against."""
    raw = path.read_bytes()
    header, *edits = hook.read_text().splitlines(keepends=True)
    if header.strip() != "sha256 " + hashlib.sha256(raw).hexdigest():
        raise ValueError(f"unexpected generated code for {hook.name}; check SDK and input revision")
    lines = raw.decode().splitlines(keepends=True)
    output = []
    cursor = 0
    for line in edits:
        if line.startswith("@@ "):
            _, offset, remove = line.split()
            start, count = int(offset), int(remove)
            if count < 0 or not cursor <= start <= start + count <= len(lines):
                raise ValueError(f"invalid splice in {hook.name}: {line.strip()}")
            output.extend(lines[cursor:start])
            cursor = start + count
        else:
            output.append(line)
    output.extend(lines[cursor:])
    path.write_text("".join(output))


def embedded(elf, out, run):
    run("build_spu_workloads.py", "--input", elf, "--lifted", out, "--out", out / "spu_workloads.c",
        "--register-fn", "killzone3_register_embedded_spu", "--constructor", "--allow-partial")
    inventory = json.loads((out / "inventory.json").read_text())
    programs = inventory["programs"]
    if len(programs) != 22 or inventory["errors"] or any(
        p["status"] != ("unsupported" if 10 <= i <= 14 else "registered")
        for i, p in enumerate(programs)
    ):
        raise ValueError("unexpected embedded image coverage, expected 17 automatic and 5 bounded lifts")
    # SDK paths refer to staging. Regenerate the list from the same registered set
    # so the build also works after relocating the private translation directory.
    sources = sorted(p["name"] + "/spu_recomp.c" for p in programs if p["status"] == "registered")
    sources.append("spu_workloads.c")
    manifest = out / "sources.cmake"
    manifest.write_text("set(SPU_GENERATED_SOURCES\n" + "".join(
        f'    "${{CMAKE_CURRENT_LIST_DIR}}/{name}"\n' for name in sources) + ")\n")
    inventory["outputs"]["sources.cmake"] = hashlib.sha256(manifest.read_bytes()).hexdigest()
    (out / "inventory.json").write_text(json.dumps(inventory, indent=2) + "\n")
    return inventory


def generate(elf, image, jobs, stage, scratch, log):
    sys.path.insert(0, str(SDK))
    import policies

    def run(tool, *args):
        subprocess.run([sys.executable, SDK / tool, *args], check=True,
                       stdout=log, stderr=subprocess.STDOUT)

    ppu, policy = stage / "ppu", stage / "policy"
    print("Translating the PPU image…", flush=True)
    run("ppu_loader.py", elf, "-o", scratch)
    run("ppu_lifter.py", elf, "--functions", scratch / (elf.stem + ".functions.json"),
        "--hle-stubs", scratch / (elf.stem + ".imports.json"), "--chunk-lines", "75000",
        "--code-end", "0xdfbbd4", "--jobs", str(jobs), "-o", ppu)
    declarations = re.findall(r"void func_[0-9A-Fa-f]{8}\(", (ppu / "ppu_recomp.h").read_text())
    if len(declarations) != 63608 or len(list(ppu.glob("ppu_recomp_*.cpp"))) != 75:
        raise ValueError("unexpected PPU translation layout")

    print("Scanning embedded SPU programs and lifting bounded workloads…", flush=True)
    inventory = embedded(elf, stage / "spu", run)
    policy.mkdir()
    policies.workloads(image, inventory, policy, scratch, run)
    print("Translating WWS jobs and graphics overlays…", flush=True)
    policies.jobs(image, policy, scratch, run)
    subprocess.run([sys.executable, ROOT / "tools/lift_gfx.py", elf, policy],
                   check=True, stdout=log, stderr=subprocess.STDOUT)
    if len(list(policy.glob("*/spu_recomp.c"))) != 50:
        raise ValueError("incomplete policy translation")
    for hook in sorted((ROOT / "src/hooks").glob("*.hook")):
        if hook.stem.startswith("ppu_"):
            dest = ppu / f"ppu_recomp_{hook.stem[4:]}.cpp"
        else:
            dest = policy / hook.stem / "spu_recomp.c"
        apply_hook(hook, dest)

    # Track the actual hand-written sources, including incremental edits. Use
    # paths relative to the final location, not to the temporary staging tree.
    source = ROOT / "src/policy"
    for path in source.rglob("*"):
        if path.suffix in (".h", ".py", ".comp") and path.is_file():
            rel = path.relative_to(source)
            (policy / rel).symlink_to(os.path.relpath(path, TARGET / "policy" / rel.parent))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--jobs", type=int, default=4, help="PPU translation workers (default: 4)")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if not (SDK / "spu_lifter.py").is_file():
        parser.error("run tools/prepare_sdk.py first")
    if TARGET.exists() or TARGET.is_symlink():
        parser.error("generated/ already exists; move it aside before regenerating")
    elf = args.elf.absolute()
    if not elf.is_file() or elf.stat().st_size != 20745952:
        parser.error("expected the BCUS98234 1.00 EBOOT.elf")
    image = elf.read_bytes()
    if hashlib.sha256(image).hexdigest() != ELF_SHA256:
        parser.error("unrecognized ELF SHA-256; only BCUS98234 1.00 is supported")
    log_path = ROOT / ".local/generation.log"
    print(f"Generation log: {log_path}", flush=True)
    with tempfile.TemporaryDirectory(dir=ROOT / ".local") as tmp, log_path.open("w") as log:
        scratch = Path(tmp)
        stage = scratch / "output"
        stage.mkdir()
        generate(elf, image, args.jobs, stage, scratch, log)
        stage.rename(TARGET)
    print("Ready: 63,608 PPU functions, 17 automatic SPU registrations and 50 policy units.")


if __name__ == "__main__":
    main()

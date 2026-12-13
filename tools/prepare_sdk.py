#!/usr/bin/env python3
"""Materialize the pinned, patched Linux SDK without modifying a developer checkout."""
import argparse
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
REVISION = "a6d76c895f77eb30b90a806c830544e61821b77f"
UPSTREAM = "https://github.com/sp00nznet/ps3recomp.git"
SDK = ROOT / ".local/ps3recomp"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--from-git", type=Path, help="local repository containing the pinned commit")
    args = parser.parse_args()
    if SDK.exists():
        parser.error(f"{SDK} already exists; move it aside before preparing a fresh SDK")
    source = args.from_git.resolve(strict=True) if args.from_git else UPSTREAM
    SDK.parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=SDK.parent) as tmp:
        stage = Path(tmp) / "ps3recomp"
        stage.mkdir()

        def git(*args):
            subprocess.run(["git", "-C", stage, *args], check=True)

        git("init", "-q", "-b", "main")
        git("fetch", "--no-tags", "--depth=1", source, REVISION)
        git("checkout", "--quiet", "--detach", REVISION)
        for patch in sorted((ROOT / "sdk/patches").glob("*.patch")):
            git("apply", "--index", patch)
        shutil.copytree(ROOT / "sdk/overlay", stage, dirs_exist_ok=True)
        tables = subprocess.check_output([sys.executable, stage / "tools/gen_spu_interp.py"], cwd=stage)
        (stage / "runtime/spu/spu_interp_tables.inc").write_bytes(tables)
        shaders = stage / "libs/video/vulkan"
        for name in ("rsx_vk_scene_fxaa", "rsx_vk_texture_r16"):
            subprocess.run(["glslangValidator", "-V", name + ".comp", "--vn", name + "_spv",
                            "-o", name + ".spv.h"], cwd=shaders, check=True)
        stage.rename(SDK)
    print(f"Patched ps3recomp {REVISION} ready at {SDK}")


if __name__ == "__main__":
    main()

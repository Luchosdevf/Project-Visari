"""Isolated 96-tile Upsample dispatch with a synthetic padded input."""
from pathlib import Path
import re
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
sdk = root / ".local/ps3recomp"
overlay = root / "generated/policy/k3_post_upsample"
cache = (root/"build/CMakeCache.txt").read_text()
include = re.search(r"^PS3RECOMP_VULKAN_INCLUDE_DIR:PATH=(.+)$", cache, re.M)
with tempfile.TemporaryDirectory(dir=root/"build") as tmp:
    exe, shader = Path(tmp)/"batch", Path(tmp)/"tile.spv"
    subprocess.run(["glslangValidator","-V","-DSCENE_BATCH",overlay/"tile.comp","-o",shader],check=True)
    subprocess.run(["spirv-val",shader],check=True)
    subprocess.run(["clang","-O2","-march=znver3","-DSCENE_BATCH","-DK3_UPSAMPLE_SIMD",
                    "-I",overlay,"-I",root/"build","-I",sdk/"runtime/spu","-I",sdk/"include",
                    *(["-I",include[1]] if include else []),root/"tests/compute_replay.c",
                    "-lvulkan","-o",exe],check=True)
    subprocess.run([exe,shader],check=True,timeout=30)

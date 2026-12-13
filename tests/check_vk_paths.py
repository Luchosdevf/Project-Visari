"""Compare Vulkan draws with isolated driver caches and exact readback."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

host = Path(sys.argv[1]).resolve()
option = sys.argv[2]
scenes = "shader rtt depthtex cube feedback mrt split-present tex-r16-cycle".split()
with tempfile.TemporaryDirectory(dir=Path(__file__).resolve().parents[1] / "build") as tmp:
    root = Path(tmp)
    env = dict(os.environ, PS3RECOMP_VK_GUEST_PROGRAMS="1", PS3RECOMP_VK_WINDOW="0",
               PS3RECOMP_VK_DRAW_BATCH="1", PS3RECOMP_VK_DRAW_INFLIGHT="2",
               PS3RECOMP_VK_R16_COMPUTE="1", PS3RECOMP_SPIRV_CACHE=tmp)

    def draw(scene, mode):
        image = root / f"{scene}-{mode}.ppm"
        env.update({option: str(int(mode != "off")), "PS3RECOMP_VK_DUMP": str(image),
                    "MESA_SHADER_CACHE_DIR": str(root / f"mesa-{scene}-{mode}")})
        p = subprocess.run([host, "--" + scene, "--frames=3"], env=env, text=True,
                           capture_output=True, timeout=30)
        if p.returncode or not image.exists() or "failed" in p.stderr.lower():
            raise RuntimeError(p.stdout + p.stderr)
        return image.read_bytes(), p.stderr

    for scene in scenes:
        ref, _ = draw(scene, "off")
        for mode in ("cold", "warm"):
            image, log = draw(scene, mode)
            assert image == ref and image.startswith(b"P6"), scene
            if option == "PS3RECOMP_VK_PIPELINE_CACHE" and mode == "warm":
                assert "pipeline cache:" in log and "pipeline cache: 0 bytes" not in log, log
        print(scene, "OK")
    if option == "PS3RECOMP_VK_PIPELINE_CACHE":
        cache, = root.glob("vk-*.bin")
        blob = cache.read_bytes()
        cache.write_bytes(blob[:-1])
        image, log = draw(scene, "truncated")
        assert "pipeline cache: 0 bytes" in log and image == ref
        print("Truncated cache rejected")

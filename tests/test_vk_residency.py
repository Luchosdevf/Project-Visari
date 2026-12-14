"""Use the standalone host's include flags and link dependencies."""
from pathlib import Path
import os
import shlex
import subprocess
import sys
import tempfile

build = Path(sys.argv[1]).resolve()
commands = subprocess.check_output(["ninja", "-t", "commands", "ps3recomp_host"],
                                  text=True, cwd=build).splitlines()
cc = shlex.split(next(c for c in commands if c.endswith("/rsx_vulkan_backend.c")))
link = shlex.split(commands[-1])
with tempfile.TemporaryDirectory() as tmp:
    obj = Path(tmp) / "test.o"
    exe = Path(tmp) / "test"
    scene = "--scene" in sys.argv
    src = Path(__file__).resolve().with_name("test_scene.c") if scene else Path(__file__).with_suffix(".c").resolve()
    subprocess.run([*cc[:cc.index("-MD")], "-UNDEBUG", "-I", src.parents[1]/"build", "-c", src,
                    "-o", obj], cwd=build, check=True)
    stubs = next(arg for arg in link if arg.endswith("/host_stubs.c.o"))
    runtime = next(i for i, arg in enumerate(link) if Path(arg).name == "libps3recomp_runtime.a")
    subprocess.run([link[2], obj, stubs, "-o", exe, *link[runtime:-2]],
                   cwd=build, check=True)
    env = dict(os.environ, PS3RECOMP_VK_GUEST_PROGRAMS="1", PS3RECOMP_VK_WINDOW="0",
               PS3RECOMP_VK_DRAW_BATCH="1", PS3RECOMP_VK_DRAW_INFLIGHT="2",
               PS3RECOMP_VK_RESIDENT_MESH="1", PS3RECOMP_VK_BATCH_FEEDBACK="1",
               PS3RECOMP_VK_BATCH_CLEARS="1")
    if scene:
        env.update(PS3RECOMP_VK_TEXTURE_POOL="1",PS3RECOMP_VK_R16_COMPUTE="1",PS3_K3_SCENE_COMPUTE="verify")
        for direct, mapped in (("0","0"), ("1","0"), ("1","1")):
            env["PS3_K3_SCENE_DIRECT"] = direct
            env["PS3_K3_SCENE_MAPPED"] = mapped
            env.pop("TEX_RGBA",None)
            subprocess.run([exe], env=env, check=True, timeout=30)
            env["TEX_RGBA"]="1"
            subprocess.run([exe], env=env, check=True, timeout=30)
    else:
        for feedback in ("0", "1", "2"):
            env.update(PS3RECOMP_VK_BATCH_FEEDBACK=feedback, PS3RECOMP_VK_REUSE_READBACK="0")
            subprocess.run([exe], env=env, check=True, timeout=30)
            env["PS3RECOMP_VK_REUSE_READBACK"] = "1"
            subprocess.run([exe], env=env, check=True, timeout=30)

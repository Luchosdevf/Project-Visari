"""One isolated headless campaign. Run from the port root; never reuse HDD0/HDD1."""
import argparse
from contextlib import ExitStack
import fcntl
import os
from pathlib import Path
import re
import shutil
import subprocess

PORT = Path(__file__).resolve().parents[1]
BUILD = PORT / "build"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path, help="new capture directory")
    parser.add_argument("--capture-stream", action="store_true",
                        help="save one private RSX dispatcher frame for visari-replay")
    parser.add_argument("-n", type=int, choices=(12, 40, 60, 100, 150, 240), default=40)
    parser.add_argument("--qa", type=Path, required=True, help="private fixture with disc/ and hdd0/")
    parser.add_argument("--prime", type=Path, default=BUILD/"spirv-cache")
    parser.add_argument("--cold", action="store_true")
    parser.add_argument("--launcher-aa", action="store_true",
                        help="test the launcher's AA default instead of the MLAA reference")
    parser.add_argument("--botzone", action="store_true",
                        help="use the offline Botzone menu route with the QA profile")
    parser.add_argument("--cpu", action="store_true", help="sample native workers via perf_event_open")
    parser.add_argument("--tmp-hdd1", action="store_true", help="scratch /dev/shm HDD1; removed on exit")
    args = parser.parse_args()
    cap, qa = args.capture.resolve(), args.qa.resolve()
    if not (qa/"hdd0").is_dir() or not (qa/"disc/PS3_GAME/USRDIR/EBOOT.elf").is_file():
        parser.error("expected a QA root with disc/ and hdd0/")
    if not args.cold and not args.prime.is_dir():
        parser.error("warm captures need --prime pointing to an existing shader cache")
    if cap.is_relative_to(qa) or cap.is_relative_to(args.prime.resolve()):
        parser.error("the capture must be outside the fixture and shader cache")
    if args.tmp_hdd1 and shutil.disk_usage("/dev/shm").free < 2 << 30:
        parser.error("need at least 2 GiB of free tmpfs")
    with ExitStack() as stack:
        lock = stack.enter_context((BUILD/"k3-campaign.lock").open("a"))
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        cap.mkdir(parents=True)
        spirv = cap/"spirv"
        env = dict(os.environ, PS3_K3_GUARD_FIBERS="1", PS3RECOMP_VK_WINDOW="0",
                   PS3RECOMP_SPIRV_CACHE=str(spirv), K3_SAMPLE_STALLS="1",
                   K3_SAMPLE_CPU=str(int(args.cpu)), PS3_FTRACE_AFTER_COPY8=str(args.n+4),
                   K3_FIFO_TRACE_START="65", K3_FIFO_TRACE_SECONDS="135", K3_FIFO_TIMEOUT="220",
                   PS3_FTRACE_CAP=str(16000000 if args.cold or args.n>100 else 13500000))
        if args.capture_stream:
            env["PS3_K3_CAPTURE_STREAM"] = str(cap/"frame.vsr")
        if args.cold:
            spirv.mkdir()
            (cap/"mesa").mkdir()
            env.update(MESA_SHADER_CACHE_DIR=str(cap/"mesa"), PS3_K3_SHADER_PREWARM="0")
        else:
            shutil.copytree(args.prime, spirv)
        env["VISARI_TMP_HDD1"] = str(int(args.tmp_hdd1))
        # Preserve the historical fidelity baseline even when launcher defaults change.
        if args.launcher_aa:
            env.pop("PS3_K3_AA", None)
        else:
            env.setdefault("PS3_K3_AA", "mlaa")
        env["VISARI_BOTZONE"] = str(int(args.botzone))
        if args.botzone:
            env.update(PAD_SCRIPT="12:0x4000,28:0x0008", K3_FIFO_TRACE_START="175",
                       K3_FIFO_TIMEOUT="300", K3_FIFO_TRACE_SECONDS="110",
                       PS3RECOMP_VK_DUMP=str(cap/"route.ppm"), PS3RECOMP_VK_DUMP_EVERY="32")
        binary = BUILD/"Killzone3Recomp"
        notes = subprocess.check_output(["readelf", "-n", binary], text=True,
                                        env=dict(os.environ, LC_ALL="C"))
        build_id = re.search(r"Build ID: (\w+)", notes)
        with (cap/"mode.txt").open("w") as config:
            print(args, file=config)
            print("ELF inode:", binary.stat().st_ino, file=config)
            if build_id:
                print("ELF build ID:", build_id[1], file=config)
            for line in (BUILD/"CMakeCache.txt").read_text().splitlines():
                if line.startswith(("K3_OPT_", "K3_ZEN3_", "K3_SPU_", "K3_PB_SELECTORS:", "K3_POST_COMPUTE:", "CMAKE_BUILD_TYPE:")):
                    print(line, file=config)
            for k,v in sorted(env.items()):
                if k.startswith(("PS3_RSX_", "PS3_K3_", "PS3_SPU_", "SPU_INTERP_", "PS3RECOMP_VK_", "GCM_FIFO_", "K3_SAMPLE_", "PPU_WWATCH", "PPU_RWATCH", "PS3_FTRACE_MEMORY")):
                    print(f"{k}={v}", file=config)
        with (cap/"runner.log").open("w") as log:
            subprocess.run(["bash", "profiling/run_fifo_capture.sh", cap, qa/"disc", qa/"hdd0"],
                           cwd=PORT, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
        presses = []
        filtered = False
        with (cap/"runtime.log").open(errors="replace") as runtime:
            for line in runtime:
                if "[RSX vulkan] scene FXAA:" in line:
                    filtered = True
                if line.startswith("[cellPad] PAD_FILE press "):
                    presses.append(int(line.split()[-1], 16))
                if re.search(r"FATAL|CROSS-IMAGE|spu-depth|no free resident|SPU_ERR", line):
                    raise RuntimeError(f"runtime error: {line[:200]}")
                if line.startswith(("[blur-", "[post-vk]", "[chain]", "[tile]")) and "mismatch" in line:
                    raise RuntimeError(f"post verification failed: {line[:200]}")
        if (args.launcher_aa or env.get("PS3_K3_AA") == "fxaa") and not filtered:
            raise RuntimeError("No FXAA scene copy observed; cannot use this capture as FXAA")
        if args.botzone and presses != [0x0040] * 3 + [0x4000] * 3:
            raise RuntimeError(f"Botzone input incomplete: {presses}")
        if args.capture_stream:
            subprocess.run([BUILD/"visari-replay", cap/"frame.vsr", cap/"frame.vsr.tex"], check=True)
            subprocess.run([BUILD/"visari-indices", cap/"frame.vsr.idx"], check=True)
        with (cap/"frame.ftrace").open() as trace:
            header = trace.readline().strip()
            if not header.endswith(" dropped=0") or float((cap/"events.tsv").read_text().split()[0]) < 65:
                raise RuntimeError(f"invalid trace: {header}")
        if not args.tmp_hdd1:
            for filename in ("cache.dat","cache.idx"):
                (cap/"hdd1/cache/BCUS98234/fios"/filename).unlink(missing_ok=True)
        for tool, name in [("fifo_profile","profile"), ("host_stalls","stalls"),
                           ("cpu_samples","cpu"), ("fault_window","faults")]:
            if name == "cpu" and (not args.cpu or not (cap/"cpu.tsv").is_file()):
                if args.cpu:
                    print("CPU sampling unavailable; see runner.log for details.")
                continue
            if name == "faults" and not (cap/"host.maps").is_file():
                continue
            params = [str(args.n), cap] if name in ("profile", "faults") else [cap, str(args.n)]
            if name == "cpu":
                params.append(BUILD/"Killzone3Recomp")
            with (cap/f"{name}.txt").open("w") as output:
                subprocess.run(["python3", f"profiling/{tool}.py", *params],
                               cwd=PORT, check=True, stdout=output)
        print(cap)
        for line in (cap/"profile.txt").read_text().splitlines():
            if " frames:" in line or line.startswith(("Frametime:", "FIFO wall ", "FIFO thread CPU",
                    "guest FIFO link", "FIFO link wait by", "GPU command", "GPU busy", "Draw submissions",
                    "textures/feedback", "vertex fetch", "host fence", "vkSubmit", "present finish",
                    "Host presents", "NV0039")):
                print(line)
        print((cap/"stalls.txt").read_text()[:1200])


if __name__ == "__main__":
    main()

#!/usr/bin/env bash
# usage: bash profiling/run_fifo_capture.sh CAPTURE DISC HDD0_TEMPLATE
set -euo pipefail
if (( $# != 3 )); then
    printf 'Usage: %s CAPTURE DISC HDD0_TEMPLATE\n' "$0" >&2
    exit 2
fi
mkdir -p -- "$1"
capture=$(realpath -e -- "$1")
disc=$(realpath -e -- "$2")
template=$(realpath -e -- "$3")
if [[ -e $capture/hdd0 || -L $capture/hdd0 || -e $capture/frame.ftrace ]]; then
    printf 'A fresh capture directory is required: %s\n' "$capture" >&2
    exit 2
fi
if [[ -n $(find "$template" -type l -print -quit) ]]; then
    printf 'HDD0 fixtures must be self-contained (no symbolic links).\n' >&2
    exit 2
fi
cp -a -- "$template" "$capture/hdd0"
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."
export PS3_HDD0_ROOT="$capture/hdd0" PS3_HDD1_ROOT="$capture/hdd1"
export PS3_GAMEDATA_ROOT="$PS3_HDD0_ROOT"
export PS3RECOMP_VK_WINDOW=0 VISARI_HEADLESS_QA=1
export PS3_RSX_PROFILE="${PS3_RSX_PROFILE:-1}"
export PS3_FTRACE="${K3_FIFO_TRACE_START:-85}:${K3_FIFO_TRACE_SECONDS:-48}:$capture/frame.ftrace"
export PS3_FTRACE_CAP="${PS3_FTRACE_CAP:-6500000}"
export PS3_VERBOSE=0 NV0039_DBG=1 GCM_PARK_TIMING=1
export PAD_SCRIPT="${PAD_SCRIPT:-12:0x4000,28:0x0008,40:0x4000,51:0x4000,65:0x4000}"

status=0
python3 -u -c '
from pathlib import Path
from threading import Event, Thread
from time import monotonic
import sys
import os
import subprocess
import tempfile

capture = Path(sys.argv[1])
hdd1 = capture / "hdd1"
ram = None
if os.getenv("VISARI_TMP_HDD1") == "1":
    ram = tempfile.TemporaryDirectory(prefix="visari-fios-", dir="/dev/shm")
    hdd1.symlink_to(ram.name, target_is_directory=True)
else:
    hdd1.mkdir()
start = monotonic()
done = Event()
botzone = os.getenv("VISARI_BOTZONE") == "1"
if botzone:
    os.environ["VISARI_QA_PAD"] = str(capture / "pad")

def select_botzone():
    # Short presses avoid D-pad auto-repeat. All input is confined to
    # the headless process using the copied QA profile.
    pad = capture / "pad"
    down, cross = 0x0040, 0x4000
    for second, mask in [(38, down), (42, down), (46, down),
                         (51, cross), (59, cross), (159, cross)]:
        if done.wait(max(0, start + second - monotonic())):
            return
        if pad.exists() and pad.stat().st_size:
            return
        tmp = capture / "pad.next"
        tmp.write_text(f"{mask} 4\n")
        tmp.replace(pad)

if botzone:
    Thread(target=select_botzone, daemon=True).start()
device = next(Path("/sys/class/drm").glob("card*/device/gpu_busy_percent"), None)

def sample_gpu():
    with (capture / "gpu-busy.tsv").open("w", buffering=1) as output:
        while not done.is_set():
            try:
                busy = int(device.read_text())
            except (OSError, ValueError):
                break
            print(f"{monotonic()-start:.3f}\t{busy}", file=output)
            done.wait(0.25)

sampler = Thread(target=sample_gpu, daemon=True) if device else None
if sampler:
    sampler.start()
runner = subprocess.Popen(["timeout", "--kill-after=4s", sys.argv[3] + "s",
                           "stdbuf", "-oL", "-eL", "./scripts/run.sh", sys.argv[2]],
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                          errors="replace", start_new_session=True)
finished = False
host = None
if os.getenv("K3_SAMPLE_STALLS") == "1":
    from profiling.host_stalls import sample
    host = Thread(target=sample, args=(runner.pid, capture, start, done), daemon=True)
    host.start()
try:
    copies = 0
    with (capture / "runtime.log").open("w") as output:
        for line in runner.stdout:
            output.write(line)
            if line.startswith("[NV0039]"):
                copies += 1
                if copies == 8:
                    (capture / "events.tsv").write_text(
                        f"{monotonic()-start:.3f}\tcampaign capture started\n")
            elif line.startswith("[ftrace] copy8_us="):
                marker = int(line.split("=")[1]) / 1e6
                if host:
                    (capture / "host-offset").write_text(str(monotonic()-start-marker))
                if botzone:
                    marker = max(marker, float(os.getenv("K3_FIFO_TRACE_START", "85")))
                route = "Botzone" if botzone else "campaign"
                (capture / "events.tsv").write_text(f"{marker:.6f}\t{route} capture started\n")
            elif line.startswith("[ftrace] wrote ") and os.getenv("PS3_FTRACE_AFTER_COPY8"):
                finished = True
                runner.terminate()
finally:
    if sys.exc_info()[0] is not None and runner.poll() is None:
        runner.terminate()
    status = runner.wait()
    done.set()
    if host:
        host.join()
    if sampler:
        sampler.join()
    if ram:
        hdd1.unlink()
        ram.cleanup()
if not finished:
    sys.exit(status if status >= 0 else 128 - status)
' "$capture" "$disc" "${K3_FIFO_TIMEOUT:-142}" || status=$?
case $status in 0|124|137) ;; *) exit "$status" ;; esac
test -s "$capture/frame.ftrace" && test -s "$capture/events.tsv"

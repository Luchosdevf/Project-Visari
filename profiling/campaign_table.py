"""Render comparable headless capture summaries as a compact Markdown table."""
import argparse
from math import ceil
from pathlib import Path
import re
import subprocess


def extract(text, pattern):
    match = re.search(pattern, text, re.MULTILINE)
    if not match:
        raise ValueError(f"missing metric: {pattern}")
    return match.groups()


def row(root):
    profile = (root/"profile.txt").read_text()
    stalls = (root/"stalls.txt").read_text() if (root/"stalls.txt").is_file() else ""
    frames, rate = extract(profile, r"^(\d+) frames: ([\d.]+) flips/s")
    mean, p95, p99, low = extract(
        profile, r"^Frametime: mean ([\d.]+) ms, p95 ([\d.]+) ms, p99 ([\d.]+) ms; 1% low ([\d.]+)")
    drops, = extract(profile, r"^# ps3_ftrace .* dropped=(\d+)$")
    lost = "-"
    if (root/"cpu.txt").is_file():
        lost, = extract((root/"cpu.txt").read_text(), r"^# workers=\d+ lost=(\d+)")
    parks = re.search(r"^parks >=90/250/1000 ms \[(\d+), (\d+), (\d+)\]", stalls, re.MULTILINE)
    busy = re.search(r"^GPU busy .*: ([\d.]+)%", profile, re.MULTILINE)
    sched = re.search(r"^Sampled schedstat CPU / runnable delay: ([\d.]+) / ([\d.]+)", stalls, re.MULTILINE)

    def metric(name):
        return extract(profile, "^" + re.escape(name) + r"\s+([\d.]+)")[0]

    return [f"`{root.name}`", frames, rate, f"{mean}/{p95}/{p99}", low,
            "/".join(map(metric, ("FIFO wall", "FIFO thread CPU", "guest FIFO link wait"))),
            metric("GPU command buffers") + "/" + (busy[1] + "%" if busy else "-"),
            metric("Draw submissions/frame:"),
            "/".join(map(metric, ("vkSubmit (CPU wall)", "host fence wait", "NV0039 transfers"))),
            metric("present finish (wall)") + "/" + metric("Host presents"),
            "/".join(parks.groups()) if parks else "-", f"{drops}/{lost}",
            "/".join(sched.groups()) if sched else "-"]


def intervals(root):
    """Match fifo_profile's window, never forming an interval across runs."""
    frames = int(extract((root/"profile.txt").read_text(), r"^(\d+) frames:")[0])
    marker = float((root/"events.tsv").read_text().split()[0]) * 1e6

    presents = []

    def read_flips(trace):
        if not trace.readline().rstrip().endswith(b" dropped=0"):
            raise ValueError(f"{root}: incomplete trace")
        flips = set()
        for line in trace:
            if line.startswith(b"8 "):
                flips.add(float(line.split()[4]))
            elif line.startswith(b"10 "):
                _, change, number, _, t, _ = line.split()
                presents.append((float(t), int(number, 16), int(change)))
        return sorted(flips)

    path = root/"frame.ftrace"
    if path.exists():
        with path.open("rb") as trace:
            flips = read_flips(trace)
    else:
        with subprocess.Popen(["zstd", "-dc", "--", str(path)+".zst"], stdout=subprocess.PIPE) as proc:
            flips = read_flips(proc.stdout)
        if proc.returncode:
            raise ValueError(f"{root}: failed to decompress trace")
    window = [t for t in flips if t >= marker][:frames+1]
    if not frames or len(window) != frames+1:
        raise ValueError(f"{root}: expected {frames+1} flips, got {len(window)}")
    samples = sorted(p for p in presents if window[0] <= p[0] < window[-1])
    if any(change for _, _, change in samples):
        if any(change not in (1, 2) for _, _, change in samples) or any(
                b[1] != a[1] + 1 for a, b in zip(samples, samples[1:])):
            raise ValueError(f"{root}: incomplete RGB comparison")
        changed = sum(change == 2 for _, _, change in samples)
        seconds = (window[-1] - window[0]) / 1e6
        print(f"{root.name}: {changed}/{len(samples)} presents changed RGB "
              f"({changed/seconds:.3f} changes/s)")
    return [(b-a)/1000 for a, b in zip(window, window[1:])]


def pooled(roots):
    if len({root.resolve() for root in roots}) != len(roots):
        raise ValueError("duplicate capture")
    times = sorted(dt for root in roots for dt in intervals(root))
    n = len(times)
    tail = times[-ceil(n/100):]
    mean = sum(times)/n
    print(f"{n} intervals: {1000/mean:.3f} flips/s; mean {mean:.2f} ms, "
          f"p95 {times[ceil(n*.95)-1]:.2f} ms, p99 {times[ceil(n*.99)-1]:.2f} ms, "
          f"max {times[-1]:.2f} ms; 1% low {1000*len(tail)/sum(tail):.2f} flips/s")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", type=Path, nargs="+")
    parser.add_argument("--pool", action="store_true", help="combine raw intervals for one variant")
    args = parser.parse_args()
    columns = ["Capture", "N", "Flips/s", "Mean/p95/p99", "1% low", "FIFO/CPU/link",
               "GPU/busy", "Draws", "Submit/fence/NV0039", "Finish/presents", "≥90/250/1000", "Lost trace/CPU",
               "Worker CPU/queue ms"]
    for cells in [columns, ["---"] + ["---:"] * (len(columns)-1), *(row(p) for p in args.captures)]:
        print("| " + " | ".join(cells) + " |")
    if args.pool:
        pooled(args.captures)

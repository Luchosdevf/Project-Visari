"""Render comparable headless capture summaries as a compact Markdown table."""
from pathlib import Path
import re
import sys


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

    def metric(name):
        return extract(profile, "^" + re.escape(name) + r"\s+([\d.]+)")[0]

    return [f"`{root.name}`", frames, rate, f"{mean}/{p95}/{p99}", low,
            "/".join(map(metric, ("FIFO wall", "FIFO thread CPU", "guest FIFO link wait"))),
            metric("GPU command buffers") + "/" + (busy[1] + "%" if busy else "-"),
            metric("Draw submissions/frame:"),
            "/".join(map(metric, ("vkSubmit (CPU wall)", "host fence wait", "NV0039 transfers"))),
            metric("present finish (wall)") + "/" + metric("Host presents"),
            "/".join(parks.groups()) if parks else "-", f"{drops}/{lost}"]


if __name__ == "__main__":
    columns = ["Capture", "N", "Flips/s", "Mean/p95/p99", "1% low", "FIFO/CPU/link",
               "GPU/busy", "Draws", "Submit/fence/NV0039", "Finish/presents", "≥90/250/1000", "Lost trace/CPU"]
    for cells in [columns, ["---"] + ["---:"] * (len(columns)-1), *(row(Path(p)) for p in sys.argv[1:])]:
        print("| " + " | ".join(cells) + " |")

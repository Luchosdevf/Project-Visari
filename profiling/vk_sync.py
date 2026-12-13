"""Attribute a headless capture's Vulkan waits without inferring completion from submit."""
from collections import Counter
from pathlib import Path
import sys


def site_name(tag):
    if tag & 0x80000000:
        return f"FIFO:{tag & 0xffff:04x}"
    return f"VK:{tag}"


def report(root, frames):
    marker = float((root / "events.tsv").read_text().split()[0]) * 1e6
    flips, rows = set(), []
    with (root / "frame.ftrace").open() as trace:
        if not next(trace).strip().endswith(" dropped=0"):
            raise ValueError("partial trace")
        for s in trace:
            if not s.startswith(("8 ", "15 ", "16 ", "29 ")):
                continue
            kind, who, a, b, lo, hi = s.split()
            if kind == "29" and int(a, 16) != 13:
                continue
            lo = float(lo)
            if kind == "8":
                if lo >= marker:
                    flips.add(lo)
            else:
                rows.append((kind, int(who), int(a, 16), int(b, 16), lo, float(hi)))
    flips = sorted(flips)
    if len(flips) <= frames:
        raise ValueError("incomplete campaign")
    start, end = flips[0], flips[frames]
    calls, singles, submit, wait, gpu = (Counter() for _ in range(5))
    for kind, who, count, site, lo, hi in rows:
        us = min(end, hi) - max(start, lo)
        if kind == "16":
            if us > 0:
                wait[site] += us
        elif kind == "15":
            if start <= lo < end:
                calls[site] += 1
                singles[site] += count == 1
            if us > 0:
                submit[site] += us
        elif start <= lo < end:
            gpu[site] += who / 1000
    print(root.name, frames, "intervals; host wait is clipped; GPU times by query start.")
    print("site           submits    single  submit ms   wait ms    GPU ms  (per frame)")
    for site in sorted(set(calls) | set(wait) | set(gpu), key=lambda k: -wait[k]):
        print(f"{site_name(site):12} {calls[site]/frames:9.2f} {singles[site]/frames:9.2f}",
              *(f"{c[site]/frames/1000:9.3f}" for c in (submit, wait, gpu)))


if __name__ == "__main__":
    for path in sys.argv[2:]:
        report(Path(path), int(sys.argv[1]))

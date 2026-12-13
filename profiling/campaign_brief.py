"""Summarize a completed campaign without counting a job's queue time as CPU."""
from collections import Counter
from pathlib import Path
import sys


def report(root, n):
    marker = float((root/"events.tsv").read_text().split()[0])*1e6
    flips, dispatches, calls = [], [], []
    with (root/"frame.ftrace").open() as f:
        header = next(f)
        if not header.rstrip().endswith(" dropped=0"):
            raise ValueError(header)
        for s in f:
            if not s.startswith(("8 ", "18 ", "32 ")):
                continue
            kind, _, sig, detail, start, end = s.split()
            if float(start) < marker:
                continue
            if kind == "8":
                flips.append(float(start))
            elif kind == "18":
                dispatches.append((float(end), sig))
            else:
                calls.append((float(start), float(end), sig, int(detail, 16)))
    flips = sorted(set(flips))
    lo, hi = flips[0], flips[n]
    count = Counter(sig for time, sig in dispatches if lo <= time < hi)
    matched, cpu = Counter(), Counter()
    for a,b,sig,us in calls:
        if lo <= a <= b <= hi and us != 0xffffffff:
            matched[sig] += 1
            cpu[sig] += us
    print(root.name, n, "frames; dispatched / timed bodies / summed CPU ms per frame")
    for sig in ("42aade02", "438a5402", "4358da02", "43d34e02", "431b3802",
                "42ec5602", "43188602", "43527002", "431e3a02", "43442e02", "43a39802"):
        print(sig, count[sig], matched[sig], round(cpu[sig] / (n * 1000), 3) if matched[sig] else "-")


if __name__ == "__main__":
    for path in sys.argv[2:]:
        report(Path(path), int(sys.argv[1]))

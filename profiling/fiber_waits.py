"""Correlate long PPU yields with FIFO parks and observed counter writes."""
from bisect import bisect_left
from collections import defaultdict
from pathlib import Path
import argparse


def report(root, frames):
    marker = float((root/"events.tsv").read_text().split()[0]) * 1e6
    flips, yields, parks, shaders = set(), [], [], []
    trace = root/"frame.ftrace"
    with trace.open() as rows:
        if not next(rows).strip().endswith(" dropped=0"):
            raise ValueError("incomplete trace")
        for row in rows:
            if not row.startswith(("8 ", "20 ", "29 ", "47 ")):
                continue
            kind, who, a, b, x, y = row.split()
            if kind == "29" and a != "8":
                continue
            x, y = float(x), float(y)
            if kind == "8" and x >= marker:
                flips.add(x)
            elif kind == "47":
                yields.append((x, y, int(b, 16), int(who), a))
            elif kind == "20":
                parks.append((x, y, b))
            elif kind == "29":
                shaders.append((x, y))
    if not 0 < frames < len(flips):
        raise ValueError("incomplete window")
    times = sorted(flips)[:frames+1]
    yields = sorted((r for r in yields if times[0] <= r[0] < r[1] <= times[-1]),
                    key=lambda r: r[0]-r[1])
    if not yields:
        raise ValueError("no complete yields; capture with PS3_K3_TRACE_FIBERS=1")
    for i, (lo, hi) in enumerate(zip(times, times[1:]), 1):
        build = sum(max(0, min(hi, y)-max(lo, x)) for x, y in shaders)
        if build >= 10000:
            print(f"#{i} {(hi-lo)/1000:.2f} ms: shader builds {build/1000:.2f} ms")
    addresses = sorted({r[2] for r in yields[:10]})
    writes = defaultdict(list)
    with trace.open() as rows:
        for row in rows:
            if not row.startswith(("35 ", "37 ", "38 ", "39 ", "40 ", "43 ", "44 ")):
                continue
            kind, who, a, b, x, y = row.split()
            ea = int(a, 16)
            size = 4 if kind in ("39", "40") else int(b, 16)
            for addr in addresses[bisect_left(addresses, ea-3):bisect_left(addresses, ea+size)]:
                writes[addr].append((float(y), kind, int(who)))
    print("Complete yields include other fibers. Overlaps do not prove a wakeup.")
    for x, y, addr, lr, scheduler in yields[:10]:
        overlap, link = max(((min(y, b)-max(x, a), ea) for a, b, ea in parks),
                            default=(0, "-"))
        hits = sorted((t, k, w) for t, k, w in writes[addr] if x <= t <= y)
        last = "none observed"
        if hits:
            t, k, w = hits[-1]
            last = f"event {k} source {w:08x}, {(y-t)/1000:.3f} ms before resume"
        print(f"{(y-x)/1000:.3f} ms LR {lr:08x} scheduler {scheduler} EA {addr:08x}; "
              f"FIFO {link if overlap > 0 else '-'} {max(0, overlap)/1000:.3f} ms; {last}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("frames", type=int)
    args = parser.parse_args()
    report(args.capture, args.frames)

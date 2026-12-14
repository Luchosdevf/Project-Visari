"""Find observed consumers of MAIN GET_REPORT slots. Absence does not prove safety."""
import argparse
from bisect import bisect_left
from collections import Counter, defaultdict
from pathlib import Path
from statistics import median


def analyze(root, frames):
    marker = float((root / "events.tsv").read_text().split()[0]) * 1e6
    mode = (root / "mode.txt").read_text().splitlines()
    watches = [line for line in mode if line.startswith(("PPU_RWATCH=", "PS3_FTRACE_MEMORY="))]
    flips, rows = set(), []
    with (root / "frame.ftrace").open() as trace:
        if not next(trace).strip().endswith(" dropped=0"):
            raise ValueError("incomplete trace")
        for line in trace:
            if not line.startswith(("8 ", "34 ", "35 ", "36 ", "37 ", "38 ", "39 ",
                                    "41 ", "42 ", "43 ", "44 ", "45 ")):
                continue
            kind, who, a, b, lo, hi = line.split()
            if kind == "8":
                if float(lo) >= marker:
                    flips.add(float(lo))
            else:
                rows.append((float(lo), float(hi), int(kind), int(who), int(a, 16), int(b, 16)))
    if len(flips) <= frames:
        raise ValueError("incomplete flip window")
    ordered = sorted(flips)
    start, end = ordered[0], ordered[frames]
    slots = sorted({ea for lo, hi, kind, who, ea, b in rows if kind == 41 and start <= lo < end})
    if not slots:
        raise ValueError("no report publications: check SDK and PS3_FTRACE_MEMORY range")
    print(root.name, frames, "intervals", *watches)
    print("Observed MAIN slots:", len(slots), hex(slots[0]), "..", hex(slots[-1]))
    counts, versions, readers = Counter(), {}, Counter()
    delays = defaultdict(list)
    first = set()
    pending, latency = [], []
    hazards = Counter()
    labels = {34: "DMA GET", 35: "DMA PUT", 36: "texture", 37: "copy source",
              38: "atomic", 39: "PPU store", 42: "scalar read", 43: "color", 44: "depth"}
    for lo, hi, kind, who, ea, b in sorted(rows):
        if not start <= lo < end:
            continue
        if kind == 45:
            pending.append((ea, b, who, lo))
            continue
        if kind == 41:
            if pending:
                dst, get, report_type, issued = pending.pop(0)
                if (ea, b, who) != (dst, get, report_type):
                    raise ValueError("publication does not match queued report")
                latency.append(hi - issued)
            counts["reports", who] += 1
            versions[ea] = hi
            continue
        size = 128 if kind == 38 else 4 if kind == 39 else b
        ranges = [(labels[kind], ea, size)]
        if kind == 37:
            ranges = [("copy source", who, b), ("copy destination", ea, b)]
        for label, addr, width in ranges:
            for dst, _, _, _ in pending:
                if dst < addr + width and addr < dst + 16:
                    hazards[label] += 1
            # A watched range can start inside a report or span many slots.
            i = bisect_left(slots, addr - 15)
            while i < len(slots) and slots[i] < addr + width:
                slot = slots[i]
                i += 1
                if slot not in versions:
                    continue
                counts[label, "overlaps"] += 1
                if kind in (35, 38, 39, 43, 44) or label == "copy destination":
                    del versions[slot]
                    continue
                key = slot, versions[slot], label
                if key not in first:
                    first.add(key)
                    delays[label].append(lo - versions[slot])
                    readers[label, hex(who), addr - slot, width] += 1
    print("Counts:", dict(counts))
    if pending:
        raise ValueError("unpublished reports at flip boundary")
    if latency:
        print("Ordered queued reports:", len(latency), "median/max us:",
              round(median(latency), 2), round(max(latency), 2), "pending overlaps:", dict(hazards))
    for label, times in delays.items():
        print(label, "first overlap per publication (us):", len(times),
              "during write", sum(t < 0 for t in times),
              "<100us after", sum(0 <= t < 100 for t in times),
              "min/median", round(min(times), 2), round(median(times), 2))
    print("Top first overlaps (kind, LR/signature/source, offset, width):", readers.most_common(10))
    print("Access times are probes, not completion proofs. Direct pointers, vector loads,"
          " other stores and accesses outside the watches can be missing.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("frames", type=int)
    parser.add_argument("capture", type=Path, nargs="+")
    args = parser.parse_args()
    for capture in args.capture:
        analyze(capture, args.frames)

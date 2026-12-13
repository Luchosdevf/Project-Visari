"""Correlate self-JUMPs with exact publications, intersecting writes and flip requests."""
from bisect import bisect_left
from collections import defaultdict
from pathlib import Path
from statistics import median
import sys


def ppu_links(stores, requests, start, stop):
    # BCUS98234: 5C740 builds the self-JUMP, 5DB04 publishes the next
    # pointer from +8 only after the refcount at +4 reaches zero.
    pending = {}
    intervals, tails = [], []
    for t, lr, ea, word in sorted(stores):
        if not start <= t < stop:
            continue
        if lr == 0x5c814 and word == (0x20000000 | (ea - 0x11600000)):
            pending[ea] = t
        elif lr == 0x5de04 and ea in pending and word >> 29 == 1:
            intervals.append((t - pending.pop(ea), ea))
            i = bisect_left(requests, t)
            if i < len(requests) and requests[i] < stop:
                tails.append(requests[i] - t)
    if intervals:
        duration, address = max(intervals)
        print(f"PPU 5C814 → 5DE04: {len(intervals)} enlaces; "
              f"mediana {median(dt for dt, _ in intervals)/1000:.3f} ms, "
              f"máximo {duration/1000:.3f} ms en {address:08x} (vida, no espera FIFO)")
    if tails:
        print(f"5DE04 → solicitud de flip: {median(tails):.2f} µs de mediana ({len(tails)})")


def report(path, count):
    marker = float((path / "events.tsv").read_text().split()[0]) * 1e6
    flips, requests, parks = [], [], []
    pubs = defaultdict(list)
    stores = []
    trace = path / "frame.ftrace"
    with trace.open() as source:
        header = next(source)
        if not header.strip().endswith("dropped=0"):
            raise ValueError(header)
        for line in source:
            if line.partition(" ")[0] not in {"8", "9", "20", "22", "39"}:
                continue
            k, who, a, b, t, end = line.split()
            if k == "39":
                lr, ea = int(who), int(a, 16)
                if lr in (0x5c814, 0x5de04) and 0x800 <= ea % 65536 < 0xb00:
                    stores.append((float(t), lr, ea, int(b, 16)))
                continue
            t, end = float(t), float(end)
            if k == "8" and t >= marker:
                flips.append(t)
            elif k == "9":
                requests.append(t)
            elif k == "20":
                parks.append((t, end, int(b, 16)))
            elif k == "22":
                pubs[int(a, 16)].append((t, end, b))
    flips.sort()
    requests.sort()
    start, stop = flips[0], flips[count]
    ppu_links(stores, requests, start, stop)
    for writes in pubs.values():
        writes.sort()
    unmatched = []
    totals = defaultdict(float)
    for t, end, ea in sorted(parks):
        if end <= start or t >= stop:
            continue
        writes = pubs[ea]
        i = bisect_left(writes, (t,))
        if i < len(writes) and writes[i][0] <= end:
            label = writes[i][2]
        else:
            label = "sin firma"
            unmatched.append((t, end, ea))
        totals[label] += (min(stop, end) - max(start, t)) / 1000 / count
    print(path, "ms/cuadro:", {k: round(v, 3) for k, v in totals.items()})
    if not unmatched:
        return
    addresses = sorted({ea for _, _, ea in unmatched})
    hits = defaultdict(list)
    with trace.open() as source:
        for line in source:
            if line.partition(" ")[0] not in {"35", "37", "38", "39", "40"}:
                continue
            k, who, a, b, t, end = line.split()
            a, b = int(a, 16), int(b, 16)
            if k in ("39", "40"):
                k = f"{k}:intento={b:08x}"
                b = 4
            for i in range(bisect_left(addresses, a-3), bisect_left(addresses, a+b)):
                hits[addresses[i]].append((float(t), float(end), k, int(who)))
    for t, end, ea in sorted(unmatched, key=lambda row: row[0]-row[1])[:12]:
        req = requests[bisect_left(requests, t):bisect_left(requests, end)]
        overlaps = [(k, f"{who:08x}", round((end-y)/1000, 3))
                    for x, y, k, who in sorted(hits[ea]) if x <= end and y >= t]
        print(f"EA {ea:08x} espera {(end-t)/1000:.3f} ms;",
              "ms hasta reanudación desde solicitud de flip:",
              [round((end-r)/1000, 3) for r in req],
              "escrituras solapadas (tipo, origen, ms):", overlaps[-4:])


if __name__ == "__main__":
    for directory in sys.argv[2:]:
        report(Path(directory), int(sys.argv[1]))

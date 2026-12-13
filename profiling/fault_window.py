"""Correlate Linux faults and blocked PCs with the slowest RSX intervals."""
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
from pathlib import Path
import sys


def report(root, frames):
    marker = float((root / "events.tsv").read_text().split()[0])
    offset = float((root / "host-offset").read_text())
    flips, parks, writers = [], [], defaultdict(list)
    with (root / "frame.ftrace").open() as src:
        if not next(src).strip().endswith(" dropped=0"):
            raise ValueError("incomplete trace")
        for line in src:
            if not line.startswith(("8 ", "20 ", "22 ")):
                continue
            kind, _, a, b, start, end = line.split()
            lo = float(start) / 1e6
            if kind == "8" and lo >= marker:
                flips.append(lo + offset)
            elif kind == "20":
                parks.append((lo + offset, float(end) / 1e6 + offset, b))
            elif kind == "22":
                writers[a].append((lo + offset, b))
    flips = sorted(set(flips))
    if len(flips) <= frames:
        raise ValueError("incomplete campaign")
    for events in writers.values():
        events.sort()
    maps = (root / "host.maps").read_text().splitlines()
    exe = [s.split() for s in maps if s.endswith("/Killzone3Recomp")]
    base = int(exe[0][0].split("-")[0], 16)
    regions = [(int(a, 16), int(b, 16), "x" in row[1])
               for row in exe for a, b in [row[0].split("-")]]
    objects = []
    for row in maps:
        info = row.split(maxsplit=5)
        if len(info) == 6 and info[5].startswith("/"):
            a, b = (int(v, 16) for v in info[0].split("-"))
            objects.append((a, b, int(info[2], 16), Path(info[5]).name))

    def describe(addr):
        for lo, hi, code in regions:
            if lo <= addr < hi:
                return f"{'text' if code else 'elf'}+{addr-base:#x}"
        for lo, hi, file_offset, name in objects:
            if lo <= addr < hi:
                return f"{name}@{file_offset+addr-lo:#x}"
        return f"{addr:#x}"

    # /proc samples include transient threads but no address of the fault.
    # perf samples identify faulted addresses in workers present at arm time.
    rows = [s.split() for s in (root / "host.tsv").read_text().splitlines()]
    rows = [r for r in rows if r[2] == "D" or int(r[4])]
    faults = defaultdict(list)
    if (root / "major.tsv").exists():
        with (root / "major.tsv").open() as src:
            print("major", next(src).strip())
            for line in src:
                t, tid, ip, addr = line.split()
                i = bisect_right(flips, float(t)) - 1
                if 0 <= i < frames:
                    faults[i].append((tid, describe(int(ip, 16)), describe(int(addr, 16))))
    durations = [(flips[i+1]-flips[i], i) for i in range(frames)]
    print(root.name, "ELF inode", exe[0][4], "fault samples",
          sum(map(len, faults.values())) if (root / "major.tsv").exists() else "not recorded")
    for rank, (dt, i) in enumerate(sorted(durations, reverse=True)):
        if dt < .25 and i not in faults and rank >= 3:
            continue
        start, stop = flips[i:i+2]
        blocked = Counter()
        deltas = Counter()
        for row in rows:
            if not start <= float(row[0]) < stop:
                continue
            if int(row[4]):
                deltas[row[1]] += int(row[4])
            if row[2] == "D":
                call = row[8] if len(row) > 8 else "-"
                pc = describe(int(call.split(":")[1], 16)) if ":" in call else "-"
                blocked[row[1], row[3], pc] += 1
        links = []
        for lo, hi, ea in parks:
            ms = (min(hi, stop)-max(lo, start))*1000
            if ms < 5:
                continue
            events = writers[ea]
            p = bisect_left(events, (lo,))
            sig = events[p][1] if p < len(events) and events[p][0] <= hi else "?"
            links.append((round(ms, 2), ea, sig))
        print(f"#{i+1} {start:.6f}..{stop:.6f} {dt*1000:.2f} ms",
              "links", sorted(links, reverse=True)[:3],
              "D", blocked.most_common(4), "major Δ", dict(deltas))
        if i in faults:
            print("  major (tid, ip, addr)", Counter(faults[i]).most_common(6))


if __name__ == "__main__":
    for path in sys.argv[2:]:
        report(Path(path), int(sys.argv[1]))

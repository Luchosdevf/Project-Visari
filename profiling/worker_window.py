"""CPU estimates split by the actual FIFO wait windows, with matching ELF symbols.

Columns are wall time and aggregate worker CPU ms per decoded interval. A
sample in a wait window is evidence of concurrency, not a causal dependency.
"""
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
from math import sqrt
from pathlib import Path
import re
import sys


def windows(root, n):
    marker = float((root/"events.tsv").read_text().split()[0])
    offset = float((root/"host-offset").read_text())
    flips, waits, pubs = set(), [], defaultdict(list)
    dispatches = defaultdict(list)
    with (root/"frame.ftrace").open() as trace:
        if not next(trace).strip().endswith(" dropped=0"):
            raise ValueError("incomplete trace")
        for line in trace:
            if not line.startswith(("8 ", "18 ", "20 ", "22 ")):
                continue
            kind, _, a, b, start, end = line.split()
            t = float(start)/1e6
            if kind == "8" and t >= marker:
                flips.add(t + offset)
            elif kind == "18" and int(b, 16) == 0x015D0200:
                dispatches[a].append(float(end)/1e6 + offset)
            elif kind == "20":
                waits.append((t + offset, float(end)/1e6 + offset, b))
            elif kind == "22":
                pubs[a].append((t + offset, b))
    flips = sorted(flips)
    if len(flips) <= n:
        raise ValueError("incomplete campaign")
    for series in pubs.values():
        series.sort()
    phases = []
    cursor = flips[0]
    for lo, hi, addr in sorted(waits):
        if hi <= cursor or lo >= flips[n]:
            continue
        events = pubs[addr]
        i = bisect_left(events, (lo,))
        sig = events[i][1] if i < len(events) and events[i][0] <= hi else "other"
        if cursor < lo:
            phases.append((cursor, lo, "outside"))
        phases.append((max(lo, cursor), min(hi, flips[n]), sig))
        cursor = min(hi, flips[n])
    if cursor < flips[n]:
        phases.append((cursor, flips[n], "outside"))
    return phases, flips[:n+1], dispatches


def rates(flips, dispatches):
    """Distinguish a per-frame job count from a time-driven dispatch rate.

    A two-point rate would be dominated by a single stall. Compare equal
    sets of the fastest/slowest frames and show the fit using *every* frame.
    """
    durations = [b-a for a,b in zip(flips, flips[1:])]
    n = len(durations)
    mean = sum(durations)/n
    variance = sum((t-mean)**2 for t in durations)
    order = sorted(range(n), key=durations.__getitem__)
    quartile = max(1, n//4)
    print("015D0200    jobs/frame   jobs/s    fast/s   slow/s    r(dt,jobs)  slope/s")
    for sig, series in sorted(dispatches.items()):
        series.sort()
        bounds = [bisect_left(series, t) for t in flips]
        counts = [b-a for a,b in zip(bounds, bounds[1:])]
        if not sum(counts):
            continue
        avg = sum(counts)/n
        cov = sum((t-mean)*(c-avg) for t,c in zip(durations, counts))
        norm = sqrt(variance * sum((c-avg)**2 for c in counts))
        def rate(group):
            return sum(counts[k] for k in group)/sum(durations[k] for k in group)
        print(f"{sig} {avg:12.2f} {avg/mean:8.1f} {rate(order[:quartile]):9.1f}"
              f" {rate(order[-quartile:]):8.1f} {cov/norm if norm else float('nan'):12.3f}"
              f" {cov/variance if variance else float('nan'):8.1f}")


def symbols(root):
    maps = (root/"host.maps").read_text().splitlines()
    exe = next(line.split() for line in maps if line.endswith("/Killzone3Recomp"))
    base = int(exe[0].split("-")[0], 16)
    config = (root/"mode.txt").read_text()
    if f"ELF inode: {exe[4]}\n" not in config:
        raise ValueError("capture and ELF mismatch")
    path = root.parent/f"symbols-{exe[4]}.txt"
    if not path.is_file():
        path = root/"native-symbols.txt"
    table = []
    with path.open() as lines:
        for line in lines:
            row = line.split()
            if len(row) == 4 and row[2] in ("T", "t", "W", "w"):
                table.append((int(row[0],16), int(row[1],16), row[3]))
    starts = [a for a, _, _ in table]

    def lookup(pc):
        i = bisect_right(starts, pc-base)-1
        if i >= 0:
            a, size, name = table[i]
            if pc-base < a+size:
                return re.sub(r"^_Z\d+(func_[0-9A-Fa-f]{8}).*$", r"\1", name)
        return "-"
    return lookup


def report(root, n):
    phases, flips, dispatches = windows(root, n)
    starts = [a for a, _, _ in phases]
    lookup = symbols(root)
    totals, samples, worker, faults = Counter(), defaultdict(Counter), Counter(), Counter()
    for lo, hi, phase in phases:
        totals[phase] += (hi-lo)*1000/n
    with (root/"cpu.tsv").open() as rows:
        if not next(rows).strip().endswith(" lost=0"):
            raise ValueError("CPU samples lost")
        for line in rows:
            t, tid, ip = line.split()
            t = float(t)
            if starts[0] <= t < phases[-1][1]:
                name = lookup(int(ip,16))
                if name.startswith("k3_wws_01204800_"):
                    worker[tid] += 1
                phase = phases[bisect_right(starts,t)-1][2]
                samples[phase][tid,name] += 1
    if (root/"major.tsv").is_file():
        with (root/"major.tsv").open() as rows:
            print(root.name, "major", next(rows).strip())
            for line in rows:
                t, tid, ip, addr = line.split()
                if starts[0] <= float(t) < phases[-1][1]:
                    faults[tid,lookup(int(ip,16)),lookup(int(addr,16))] += 1
    hot = worker.most_common(1)[0][0] if worker else None
    print(root.name, "01204800 TID", hot, "faults (tid, IP symbol, ADDR symbol)", faults.most_common(6))
    print("phase           wall   interp  lookup    lock   drain  01204800  hot TID")
    all_counts = Counter()
    for values in samples.values():
        all_counts.update(values)
    for phase, wall in [*totals.most_common(), ("total",sum(totals.values()))]:
        counts = samples[phase] if phase != "total" else all_counts
        by_name = Counter()
        for (tid, name), count in counts.items():
            by_name[name.split("_spu_func_")[0]] += count
        columns = (by_name["spu_interp_run_impl"] + by_name["spu_decode_lazy"],
                   by_name["spu_lookup"] + by_name["spu_lifted_lookup"],
                   by_name["spu_lockline_lock"],
                   by_name["spu_task_launch_check"] + by_name["spu_drain_call"] +
                   by_name["spu_check_stack_reset"] + by_name["spu_depth_guard"],
                   by_name["k3_wws_01204800"],
                   sum(c for (tid, _), c in counts.items() if tid == hot))
        print(f"{phase:11} {wall:8.2f}", *(f"{v*.75/n:7.2f}" for v in columns))
    rates(flips, dispatches)


if __name__ == "__main__":
    for path in sys.argv[2:]:
        report(Path(path), int(sys.argv[1]))

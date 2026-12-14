"""Attribute FIFO parks to the actual publisher, including PB.Geometry PUTLLC."""
from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
from pathlib import Path
import sys
from post_dependency import GFX_BODIES

GFX = 0x11118D80
JOBS = (0x42EC5602, 0x43188602)
PB = 0x422A7E02


def body_overlap(spans, start, stop, by_job):
    """Intersect non-overlapping body intervals on one worker with a wait."""
    if stop <= start:
        return 0
    covered = 0
    left = max(0, bisect_left(spans, (start,)) - 1)
    for t, end, sig, _ in spans[left:bisect_left(spans, (stop,))]:
        us = max(0, min(end, stop) - max(t, start))
        by_job[sig] += us
        covered += us
    return stop - start - covered


def analyze(root, frames):
    marker = float((root / "events.tsv").read_text().split()[0]) * 1e6
    flips, waits = [], []
    pubs, loads, queues, dispatch = (defaultdict(list) for _ in range(4))
    claims = {}
    bodies = defaultdict(list)
    pb_jobs = defaultdict(list)
    dependencies = []
    with (root / "frame.ftrace").open() as f:
        header = next(f).strip()
        if not header.endswith("dropped=0"):
            raise ValueError(f"Incomplete trace: {root}")
        print(root, header)
        for line in f:
            if line.partition(" ")[0] not in {"8", "17", "18", "20", "22", "23", "26", "28", "31", "32"}:
                continue
            kind, worker, a, b, t, end = line.split()
            t, end, w, a, b = float(t), float(end), int(worker), int(a, 16), int(b, 16)
            if kind == "8" and t >= marker:
                flips.append(t)
            elif kind == "20":
                waits.append((t, end, b))
            elif kind == "22" and b in JOBS:
                pubs[a].append((t, w, b, end))
            elif kind == "23" and b == GFX:
                dependencies.append((t, end))
            elif kind == "17" and a in JOBS:
                loads[w, a].append((end, t, b))
            elif kind == "26" and b == GFX:
                claims[w, t] = a
            elif kind == "28":
                queues[a, b].append((t, w))
            elif kind == "18":
                dispatch[w].append((end, a, b))
            elif kind == "31" and a == PB:
                pb_jobs[w].append((t, end, b))
            elif kind == "32":
                bodies[w].append((t, end, a, b))
    for table in (pubs, loads, queues, dispatch, pb_jobs, bodies):
        for series in table.values():
            series.sort()
    flips = sorted(set(flips))
    if len(flips) <= frames:
        raise ValueError(f"Need {frames+1} flips; got {len(flips)}")
    cpu, counts, overlap = Counter(), Counter(), Counter()
    for series in bodies.values():
        if any(a[1] > b[0] for a,b in zip(series, series[1:])):
            raise ValueError("overlapping body intervals on one worker")
        for t, end, sig, us in series:
            if sig in GFX_BODIES and flips[0] <= t <= end <= flips[frames] and us != 0xffffffff:
                counts[sig] += 1
                cpu[sig] += us
    for sig, us in cpu.most_common(12):
        print(f"{sig:08x}: {counts[sig]} calls, {us/frames/1000:.3f} CPU ms/frame")
    samples = [us for lane in pb_jobs.values() for t,end,us in lane
               if flips[0] <= t <= end <= flips[frames] and us != 0xffffffff]
    if samples:
        print(f"PB selection intervals: {len(samples)}, {sum(samples)/frames/1000:.3f} CPU ms/frame")
    totals, sources, preceding = Counter(), Counter(), Counter()
    producer_time = Counter()
    pre_pb, pre_all = Counter(), Counter()
    pre_gap = queue_gap = 0
    # Union observations across workers. Seeing a barrier elsewhere on the
    # same list is not proof that it blocked this particular descriptor.
    merged = []
    for t, end in sorted(dependencies):
        if merged and t <= merged[-1][1]:
            merged[-1] = merged[-1][0], max(merged[-1][1], end)
        else:
            merged.append((t, end))
    progress = Counter()
    during = Counter()
    barrier = 0
    matched = found = 0
    for lo, hi, addr in sorted(waits):
        if not flips[0] <= lo < hi <= flips[frames]:
            continue
        series = pubs[addr]
        i = bisect_left(series, (lo,))
        if i == len(series) or series[i][0] > hi:
            continue
        put, w, sig, completed = series[i]
        found += 1
        jobs = dispatch[w]
        j = bisect_right(jobs, (put, float("inf"))) - 1
        if j < 0 or jobs[j][1:] != (sig, GFX):
            continue
        enter = jobs[j][0]
        batch = loads[w, sig]
        k = bisect_right(batch, (enter, float("inf"))) - 1
        if k < 0:
            continue
        ready, selected, cmd = batch[k]
        q = queues[claims.get((w, selected)), cmd]
        k = bisect_right(q, (selected, float("inf"))) - 1
        if k < 0 or selected - q[k][0] > 250000:
            continue
        queued, producer = q[k]
        if queued > lo:
            # PB enqueue records encode worker + 1. A worker ID alone is
            # insufficient: require a measured interval spanning the commit.
            lane = pb_jobs.get(producer - 1, ())
            idx = bisect_right(lane, (queued, float("inf"))) - 1
            if producer and idx >= 0 and queued <= lane[idx][1]:
                begin = max(lo, lane[idx][0])
                producer_time["before PB"] += begin - lo
                producer_time["PB to enqueue"] += queued - begin
                if begin > lo:
                    for worker, spans in bodies.items():
                        body_overlap(spans, lo, begin, pre_all)
                    pre_gap += body_overlap(bodies.get(producer - 1, ()), lo, begin, pre_pb)
            else:
                producer_time["unresolved"] += queued - lo
        # An earlier dispatch is not evidence that the worker was still busy.
        # Count only measured bodies intersecting the exposed queue wait.
        start = max(lo, queued)
        if selected > start:
            n = 0
            for lane in dispatch.values():
                for _, active, job_list in lane[bisect_left(lane,(start,)):bisect_left(lane,(selected,))]:
                    if job_list == GFX:
                        during[f"{active:08x}"] += 1
                        n += 1
            progress["other gfx dispatches" if n else "no gfx dispatch"] += selected-start
            first = max(0, bisect_left(merged, (start,))-1)
            for t, end in merged[first:bisect_left(merged, (selected,))]:
                barrier += max(0, min(end, selected)-max(t, start))
        queue_gap += body_overlap(bodies.get(w, ()), start, selected, overlap)
        matched += 1
        sources["PB" if producer else "PPU"] += hi - lo
        # A consumer can observe the word before the writer records its end.
        for stage, stop in zip(("producer", "queue", "load", "dispatch", "body", "put", "wake"),
                               (queued, selected, ready, enter, put, min(completed, hi), hi)):
            totals[stage] += max(0, stop - lo)
            lo = max(lo, stop)
        if j:
            preceding[f"{jobs[j-1][1]:08x}"] += selected - queued
    print("Matched", matched, "/", found, "geometry parks")
    for group in (totals, sources):
        print("ms/frame", {k: round(v / frames / 1000, 3) for k, v in group.items()})
    print("Producer split (ms/frame)", {k: round(v/frames/1000, 3) for k,v in producer_time.items()})
    for label, data in (("PB worker", pre_pb), ("all workers", pre_all)):
        print(f"Before PB: {label} body overlap (worker-ms/frame)",
              {f"{sig:08x}": round(us/frames/1000, 3) for sig,us in data.most_common(8) if us})
    print("Previous job on claimant (queue µs, unclipped)", preceding.most_common(6))
    print("Queue windows (ms/frame)", {s: round(t/frames/1000, 3) for s,t in progress.items()},
          "overlap with observed gfx dependencies", round(barrier/frames/1000, 3))
    print("Other gfx dispatches in those windows", during.most_common(6))
    print("Claimant body overlap during queue wait (ms/frame)",
          {f"{s:08x}": round(t/frames/1000, 3) for s,t in overlap.most_common(8) if t})
    print("Outside measured bodies (ms/frame, not necessarily idle):",
          "before PB", round(pre_gap/frames/1000, 3), "queue", round(queue_gap/frames/1000, 3))


for path in sys.argv[2:]:
    analyze(Path(path), int(sys.argv[1]))

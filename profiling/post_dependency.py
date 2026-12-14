"""Correlate jm_post enqueue, worker selection and the real FIFO link write."""

from bisect import bisect_left, bisect_right
from collections import Counter, defaultdict
from pathlib import Path
from statistics import median
import sys

UNLOCK = 0x4226AC02
POST = 0x11114C00
GFX_BODIES = {
    0x422A7E02: "PB.Geometry",
    0x43188602: "Skinning",
    0x42EC5602: "LightProbes",
    0x431B3802: "WWS 01104A00",
    0x4376BE02: "WWS 011CC280",
    0x43E33602: "WWS 01039000",
    0x43CE2202: "WWS 01031280",
    0x4358DA02: "WWS 01191700",
    0x438ABC02: "WWS 010F2180",
    0x43AB3202: "WWS 01140F00",
    0x4216F802: "WWS 010E4380",
    0x43D34E02: "Gfx.Scene.KdTree",
}
OTHER_BODIES = {
    0x438A5402: "WWS 01059680",
    0x43442E02: "WWS 01041100",
    0x43A39802: "WWS 0104E880",
}
POST_NAMES = {
    UNLOCK: "Unlock",
    0x42AADE02: "MLAA",
    0x42FA8002: "Transpose",
    0x43527002: "DepthOfField",
    0x42AE5C02: "MotionBlur",
    0x431E3A02: "Upsample",
    0x438F7002: "VerticalBlur",
    0x435E7E02: "HorizontalBlur",
    0x43685E02: "Vignette",
    **GFX_BODIES,
    **OTHER_BODIES,
    0x4379CC02: "WWS 0117EB00",
    0x42209802: "WWS 01181E80",
    0x43E45A02: "WWS 01166900",
    0x4350C202: "WWS 01188280",
    0x43BCDA02: "WWS 0116BA80",
    0x43C3F002: "WWS 01184580",
    0x436BE402: "WWS 0118FB80",
    0x43B6FA02: "WWS 01164A80",
    0x4252CE02: "WWS 01204800",
    0x42F69E02: "WWS 011F1180",
}


def name(signature):
    return f"{POST_NAMES.get(signature, 'desconocido')} ({signature:08X})"


def analyze(path, frames):
    marker = float((path / "events.tsv").read_text().split()[0]) * 1e6
    events = defaultdict(list)
    with (path / "frame.ftrace").open() as stream:
        print(path, next(stream).strip(), sep="\n")
        for line in stream:
            kind, _, _ = line.partition(" ")
            if kind not in {"8", "17", "18", "20", "22", "23", "24", "26", "28", "31", "32", "33"}:
                continue
            kind, who, a, b, start, end = line.split()
            events[int(kind)].append((float(start), float(end), int(who), int(a, 16), int(b, 16)))

    flips = sorted({start for start, *_ in events[8] if start >= marker})
    if len(flips) <= frames:
        raise ValueError(f"{len(flips)} flips; se necesitan {frames + 1}")
    start, finish = flips[0], flips[frames]
    loads = {(worker, ready): (selected, command) for selected, ready, worker, signature, command
             in events[17] if signature == UNLOCK}
    entries = {(worker, selected): entry for selected, _, worker, entry, job_list
               in events[26] if job_list == POST}
    writes, queued, unlocks, worker_jobs, cleared = (defaultdict(list) for _ in range(5))
    post_jobs = []
    for put, completed, worker, address, signature in sorted(events[22]):
        if signature == UNLOCK:
            writes[address].append((put, worker, completed))
    for time, _, _, entry, command in sorted(events[28]):
        queued[entry, command].append(time)
    for ready, entered, worker, signature, job_list in sorted(events[18], key=lambda row: row[1]):
        worker_jobs[worker].append((entered, signature, job_list))
        if job_list == POST:
            post_jobs.append((entered, signature))
            if signature == UNLOCK:
                unlocks[worker].append((entered, ready))
    for time, _, worker, counter, remaining in sorted(events[24]):
        if not remaining:
            cleared[counter].append((time, worker))
    observations = sorted(row for row in events[23] if row[4] == POST)
    intervals = sorted(row for row in events[31] if row[0] >= start and row[1] <= finish)
    body_returns = sorted(row for row in events[32] if row[0] >= start and row[1] <= finish)
    # Count complete jobs even when a faster overlay finishes before the
    # FIFO parks. Restricting CPU totals to parked intervals biases A/Bs.
    for signature in sorted({row[3] for row in body_returns}):
        cpu = [row[4] for row in body_returns if row[3] == signature and row[4] != 0xFFFFFFFF]
        if cpu:
            print(f"Ventana completa {name(signature)}: {len(cpu)} trabajos, "
                  f"{sum(cpu)/frames/1000:.2f} ms CPU/cuadro, "
                  f"{sum(cpu)/len(cpu):.1f} µs CPU/trabajo, mediana {median(cpu):.1f} µs")
    barriers = defaultdict(list)
    for retired, _, worker, entry, counter in sorted(events[33]):
        barriers[entry].append((retired, worker, counter))
    totals = defaultdict(list)
    predecessors, releasing = Counter(), Counter()
    job_counts, interval_wall, interval_cpu = Counter(), defaultdict(list), defaultdict(list)
    adjacent_counters, adjacent_writers = Counter(), Counter()
    body_wall, body_cpu = defaultdict(list), defaultdict(list)
    last_return_gaps = defaultdict(list)
    concurrency = Counter()
    alone = Counter()
    coverage = Counter()
    phases = Counter()
    gaps = Counter()
    post_times = [time for time, _ in post_jobs]

    def account_gap(begin, end, parked, local_gaps):
        # Split uncovered wall time at dispatches, even when there is no
        # instrumented body for the dispatched overlay. Do not charge it CPU.
        if end <= begin:
            return
        index = bisect_right(post_times, begin)
        signature = post_jobs[index-1][1] if index and post_times[index-1] >= parked else None
        while index < len(post_jobs) and post_times[index] < end:
            local_gaps[signature] += post_times[index] - begin
            begin, signature = post_jobs[index]
            index += 1
        local_gaps[signature] += end - begin
    # Clip also the jobs already active when the walker parks. These spans
    # measure wall occupancy, not CPU time or proof of a dependency.
    longest = max((b - a for a, b, *_ in events[32]), default=0)
    all_bodies = sorted(events[32])
    worker_returns = defaultdict(list)
    for begin, end, worker, signature, _ in all_bodies:
        worker_returns[worker].append((end, begin, signature))
    for history in worker_returns.values():
        history.sort()

    matched_parks = []
    for parked, resumed, _, _, address in sorted(events[20]):
        if not start <= parked < resumed <= finish:
            continue
        submitted = writes.get(address, [])
        i = bisect_left(submitted, (parked, 0))
        if i == len(submitted) or submitted[i][0] > resumed:
            continue
        put, worker, completed = submitted[i]
        jobs = unlocks[worker]
        i = bisect_right(jobs, (put, float("inf"))) - 1
        if i < 0:
            continue
        entered, ready = jobs[i]
        load = loads.get((worker, ready))
        if not load or not parked <= entered <= put or put - entered > 1000:
            continue
        selected, command = load
        totals["RSX aparcado"].append(resumed - parked)
        totals["Aparcamiento → selección"].append(max(0, selected - parked))
        totals["Selección → entrada"].append(entered - selected)
        totals["Entrada → inicio PUT"].append(put - entered)
        totals["Duración PUT"].append(completed - put)
        # The consumer can see the store before the producer returns from
        # spu_wrch. Do not invent a negative wake latency in that case.
        totals["Fin PUT → RSX"].append(max(0, resumed - completed))
        changes = []
        lo = bisect_left(all_bodies, (parked - longest,))
        hi = bisect_left(all_bodies, (selected,))
        for a, b, _, signature, _ in all_bodies[lo:hi]:
            if signature in GFX_BODIES or signature in OTHER_BODIES or b <= parked:
                continue
            changes.append((max(a, parked), signature, 1))
            changes.append((min(b, selected), signature, -1))
        active = Counter()
        local_coverage = Counter()
        local_gaps = Counter()
        previous = parked
        for instant, signature, delta in sorted(changes):
            elapsed = instant - previous
            if not active:
                account_gap(previous, instant, parked, local_gaps)
            concurrency[sum(active.values())] += elapsed
            for effect in active:
                local_coverage[effect] += elapsed
                coverage[effect] += elapsed
                if len(active) == 1:
                    alone[effect] += elapsed
            active[signature] += delta
            if not active[signature]:
                del active[signature]
            previous = instant
        concurrency[0] += max(0, selected - previous)
        account_gap(previous, selected, parked, local_gaps)
        gaps.update(local_gaps)
        entry = entries.get((worker, selected))
        queue = queued.get((entry, command), [])
        i = bisect_right(queue, selected) - 1
        if i >= 0 and selected - queue[i] < 2e6:
            enqueued = queue[i]
            totals["Encolado → selección"].append(selected - enqueued)
            # Entries are eight bytes. Match only a committed, immediately
            # preceding slot in the same enqueue lifetime; omit ring wraps.
            retired_barriers = barriers.get(entry - 8, [])
            j = bisect_right(retired_barriers, (selected, float("inf"), float("inf"))) - 1
            if j >= 0:
                retired, _, counter = retired_barriers[j]
                if enqueued <= retired:
                    adjacent_counters[counter] += 1
                    totals["Retiro de barrera contigua → selección"].append(selected - retired)
                    commits = cleared[counter]
                    k = bisect_right(commits, (retired, float("inf"))) - 1
                    if k >= 0 and enqueued <= commits[k][0]:
                        zero, writer = commits[k]
                        totals["Decremento a cero → retiro de barrera contigua"].append(retired - zero)
                        history = worker_jobs[writer]
                        last = bisect_right(history, (zero, float("inf"), float("inf"))) - 1
                        if last >= 0:
                            dispatch, signature, job_list = history[last]
                            adjacent_writers[signature] += 1
                            # A dispatch alone cannot establish completion. Require
                            # the same worker, job and queue, within this dispatch.
                            returns = worker_returns[writer]
                            pos = bisect_right(returns, (zero, float("inf"))) - 1
                            if pos >= 0 and job_list == POST:
                                end, begin, effect = returns[pos]
                                if effect == signature and max(dispatch, enqueued) <= begin <= end:
                                    totals[f"Retorno {name(effect)} → cero en el mismo SPU"].append(zero - end)
        before = bisect_left(worker_jobs[worker], (entered, 0, 0)) - 1
        if before >= 0:
            _, predecessor, _ = worker_jobs[worker][before]
            predecessors[predecessor] += 1
        lo = bisect_left(post_jobs, (parked, 0))
        hi = bisect_left(post_jobs, (entered, 0))
        job_counts.update(signature for _, signature in post_jobs[lo:hi])
        # Classify time between dispatches, not execution time. This also
        # shows uninstrumented phases and policy gaps between consecutive jobs.
        cursor = parked
        last_signature = None
        local_phases = Counter()
        for dispatched, signature in post_jobs[lo:hi]:
            if dispatched >= selected:
                break
            local_phases[last_signature] += dispatched - cursor
            cursor, last_signature = dispatched, signature
        local_phases[last_signature] += max(0, selected - cursor)
        phases.update(local_phases)
        matched_parks.append((resumed - parked, max(0, resumed - completed),
                              local_phases, local_coverage, local_gaps))
        lo = bisect_left(intervals, (parked,))
        hi = bisect_left(intervals, (entered,))
        for started, done, _, signature, cpu in intervals[lo:hi]:
            if done <= entered:
                interval_wall[signature].append(done - started)
                if cpu != 0xFFFFFFFF:
                    interval_cpu[signature].append(cpu)
        lo = bisect_left(body_returns, (parked,))
        hi = bisect_left(body_returns, (entered,))
        last_return = {}
        for started, returned, _, signature, cpu in body_returns[lo:hi]:
            if returned <= entered:
                body_wall[signature].append(returned - started)
                last_return[signature] = max(last_return.get(signature, started), returned)
                if cpu != 0xFFFFFFFF:
                    body_cpu[signature].append(cpu)
        for signature, returned in last_return.items():
            last_return_gaps[signature].append(entered - returned)

        # An observed barrier is only a candidate if its zero is seen right
        # around selection and the same address has a committed final decrement.
        candidates = [row for row in observations
                      if row[0] < selected and max(parked, selected - 1000) <= row[1] <= selected + 100]
        for observed, zero, _, counter, _ in sorted(candidates, key=lambda row: row[1], reverse=True):
            commits = cleared[counter]
            i = bisect_right(commits, (zero + 100, float("inf"))) - 1
            if i < 0 or commits[i][0] < observed:
                continue
            total_wait = max(0, min(selected, zero) - max(parked, observed))
            totals["Dependencia coincidente en jm_post"].append(total_wait)
            time, writer = commits[i]
            history = worker_jobs[writer]
            k = bisect_right(history, (time, float("inf"), float("inf"))) - 1
            if k >= 0:
                releasing[history[k][1]] += 1
            break

    print(f"\n{frames} cuadros, {len(totals['RSX aparcado'])} enlaces de Unlock emparejados")
    for label, values in totals.items():
        if values:
            print(f"{label}: {median(values)/1000:.3f} ms de mediana, {len(values)} casos")
    if matched_parks:
        # Rank complete waits once, then measure every stage on that same subset.
        matched_parks.sort(key=lambda row: row[0], reverse=True)
        tail = matched_parks[:(len(matched_parks) + 9) // 10]
        scale = 1000 * len(tail)
        slow_phases = Counter()
        slow_bodies = Counter()
        slow_gaps = Counter()
        for _, _, spans, bodies, gap_spans in tail:
            slow_phases.update(spans)
            slow_bodies.update(bodies)
            slow_gaps.update(gap_spans)
        print(f"Longest 10% of matched Unlock waits (n={len(tail)}), mean ms/link: "
              f"parked {sum(row[0] for row in tail)/scale:.3f}, "
              f"before selection {sum(slow_phases.values())/scale:.3f}, "
              f"after PUT {sum(row[1] for row in tail)/scale:.3f}")
        print("Slow links by last dispatch (ms/link including gaps, not CPU):",
              [(name(k) if k is not None else "prior", round(us/scale, 3))
               for k, us in slow_phases.most_common(5)])
        print(f"Slow links without a traced post body: {sum(slow_gaps.values())/scale:.3f} ms/link",
              "by last dispatch (not CPU):",
              [(name(k) if k is not None else "prior", round(us/scale, 3))
               for k, us in slow_gaps.most_common(6)])
        print("Slow links by active post body (union ms/link per effect; effects can overlap):",
              [(name(k), round(us/scale, 3)) for k, us in slow_bodies.most_common(6)])
    if concurrency:
        divisor = 1000 * len(totals["RSX aparcado"])
        print("Tiempo por último despacho jm_post antes de selección (ms/enlace, incluye huecos):",
              [(name(k) if k is not None else "previo", round(t / divisor, 3))
               for k, t in phases.most_common()])
        print("Cuerpos post simultáneos antes de selección (ms/enlace; 0 = sin cuerpo instrumentado):",
              [(n, round(us / divisor, 3)) for n, us in sorted(concurrency.items())])
        print("Huecos por último despacho jm_post (ms/enlace, no CPU):",
              [(name(k) if k is not None else "previo", round(us / divisor, 3))
               for k, us in gaps.most_common()])
        for signature, us in coverage.most_common():
            print(f"Ocupación {name(signature)}: {us/divisor:.3f} ms/enlace, "
                  f"{alone[signature]/divisor:.3f} sin otros efectos instrumentados")
    print("Predecesor en el mismo trabajador:", [(name(k), n) for k, n in predecessors.most_common(8)])
    print("Último trabajo visto en el trabajador que puso el contador a cero:",
          [(name(k), n) for k, n in releasing.most_common(8)])
    print("Trabajos despachados en jm_post durante la espera:",
          [(name(k), n) for k, n in job_counts.most_common(10)])
    if adjacent_counters:
        print("Contadores de barreras contiguas:", [(f"{k:08X}", n) for k, n in adjacent_counters.most_common(8)])
        print("Último despacho en el trabajador del decremento a cero:", [
            (name(k), n) for k, n in adjacent_writers.most_common(8)])
    elif barriers:
        print("No se emparejaron barreras contiguas con los enlaces de Unlock de esta muestra.")
    if body_wall:
        divisor = 1000 * len(totals["RSX aparcado"])
        print("Cuerpos observados desde entrada de overlay hasta retorno invitado:")
        for signature, samples in body_wall.items():
            cpu = body_cpu[signature]
            print(f"  {name(signature)}: {len(samples)} observados, "
                  f"{sum(samples)/divisor:.2f} ms pared/enlace, "
                  f"{sum(cpu)/divisor:.2f} ms CPU/enlace ({len(cpu)} con reloj CPU)")
            gaps = last_return_gaps[signature]
            print(f"    Último retorno observado → entrada de Unlock: "
                  f"{median(gaps)/1000:.3f} ms de mediana ({len(gaps)} enlaces).")
    if interval_wall:
        divisor = 1000 * len(totals["RSX aparcado"])
        count = sum(map(len, interval_wall.values()))
        cpu_count = sum(map(len, interval_cpu.values()))
        wall = sum(map(sum, interval_wall.values()))
        cpu = sum(map(sum, interval_cpu.values()))
        print(f"Tramos de despacho → siguiente selección durante la espera: "
              f"{count} completos, {cpu_count} con reloj CPU.")
        print(f"Total por enlace: {wall/divisor:.2f} ms de pared y {cpu/divisor:.2f} ms de CPU medidos, "
              "sumados entre SPU (incluyen gestión del trabajo y pueden solaparse).")
        for signature in sorted(interval_wall, key=lambda k: -sum(interval_cpu[k]))[:10]:
            wall_samples = interval_wall[signature]
            cpu_samples = interval_cpu[signature]
            measured = (
                f"{sum(cpu_samples)/divisor:.2f} ms CPU/enlace, "
                f"mediana {median(cpu_samples):.1f} µs CPU/tramo" if cpu_samples else "CPU sin dato"
            )
            print(f"  {name(signature)}: {len(wall_samples)} tramos, "
                  f"{sum(wall_samples)/divisor:.2f} ms pared/enlace, {measured}")
    else:
        print("Sin duraciones WWS_JOB completas en las esperas emparejadas.")


if __name__ == "__main__":
    for directory in sys.argv[2:]:
        analyze(Path(directory), int(sys.argv[1]))

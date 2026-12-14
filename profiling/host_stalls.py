"""Linux host scheduling evidence for headless campaign FIFO parks."""
from pathlib import Path
from time import monotonic
from collections import Counter
from io import StringIO
import os


def blocked_file(proc, call):
    """Snapshot descriptor targets for blocked Linux x86-64 file operations."""
    if len(call) < 3 or call[0] not in ("0", "1", "17", "18", "19", "20", "74", "75"):
        return "-"
    try:
        fd = int(call[1], 0)
        path = (proc / "fd" / str(fd)).readlink()
        return f"{fd}:{str(path).replace(' ', '%20')}"
    except (OSError, ValueError):
        return "-"


def sample(parent, capture, start, done):
    children = Path(f"/proc/{parent}/task/{parent}/children")
    while not done.wait(.1):
        if not (capture / "events.tsv").exists():
            continue
        try:
            pid = next(p for p in children.read_text().split()
                       if Path(f"/proc/{p}/comm").read_text().strip() == "Killzone3Recomp")
        except (OSError, StopIteration):
            continue
        break
    else:
        return
    tasks = Path(f"/proc/{pid}/task")
    previous = {}
    text = None
    if os.getenv("K3_SAMPLE_TEXT") == "1":
        from profiling.text_pages import TextPages
        try:
            text = TextPages(tasks.parent)
            text.sample(monotonic()-start)
        except (OSError, ValueError) as e:
            text = None
            print("K3 text pages:", e)
    profiler = None
    major = None
    if os.getenv("K3_SAMPLE_CPU") == "1":
        from profiling.cpu_samples import Sampler
        try:
            profiler = Sampler(tasks, start)
        except (RuntimeError, OSError) as e:
            print("K3 CPU samples:", e)
        if os.getenv("K3_SAMPLE_MAJOR", "1") == "1":
            try:
                major = Sampler(tasks, start, major=True)
            except (RuntimeError, OSError) as e:
                print("K3 major faults:", e)
    try:
        (capture / "host.maps").write_text((tasks.parent / "maps").read_text())
    except OSError:
        pass
    # Don't let writeback of the log being collected stall the sampler.
    with StringIO() as output, StringIO() as io:
        cache = capture / "hdd1/cache/BCUS98234/fios/cache.dat"
        while not done.is_set() and tasks.exists():
            if profiler:
                profiler.drain()
            if major:
                major.drain()
            if text and not (capture/"frame.ftrace").exists():
                try:
                    text.sample(monotonic()-start)
                except OSError as e:
                    print("K3 text pages:", e)
                    text = None
            try:
                totals = dict(line.split() for line in (tasks.parent / "io").read_text().splitlines())
                info = cache.stat()
                print(f"{monotonic()-start:.6f}", info.st_size, info.st_blocks*512,
                      totals["read_bytes:"], totals["write_bytes:"], totals["wchar:"], file=io)
            except OSError:
                pass
            for task in tasks.glob("[0-9]*"):
                try:
                    fields = (task / "stat").read_text().rsplit(")", 1)[1].split()
                    state, faults = fields[0], int(fields[9])
                    cpu, delay, _ = map(int, (task / "schedstat").read_text().split())
                    now = monotonic() - start
                    old = previous.get(task.name, (now, faults, cpu, delay))
                    previous[task.name] = now, faults, cpu, delay
                    if state == "S" and old[1:] == (faults, cpu, delay):
                        continue
                    wait = (task / "wchan").read_text().strip() if state != "R" else "-"
                    pc = "-"
                    target = "-"
                    if state == "D":
                        try:
                            call = (task / "syscall").read_text().split()
                            if len(call) >= 3:
                                pc = call[0] + ":" + call[-1]
                                target = blocked_file(tasks.parent, call)
                        except OSError:
                            pass
                    print(f"{now:.6f}", task.name, state, wait, faults-old[1],
                          (cpu-old[2])//1000, (delay-old[3])//1000,
                          round((now-old[0])*1e6), pc, target, file=output)
                except OSError:
                    continue
            done.wait(.02)
        (capture / "host.tsv").write_text(output.getvalue())
        (capture / "host-io.tsv").write_text(io.getvalue())
    if profiler:
        profiler.finish(capture)
    if major:
        major.finish(capture)
    if text:
        text.save(capture, major.rows if major else ())


def scheduler_cost(samples, start, end, frames):
    """Sum worker CPU and runqueue deltas, prorating only boundary samples."""
    cpu = delayed = 0
    for row in samples:
        duration = int(row[7])
        if duration <= 0:
            continue
        stop = float(row[0])
        overlap = min(stop, end) - max(stop - duration / 1e6, start)
        if overlap > 0:
            fraction = min(1, overlap * 1e6 / duration)
            cpu += int(row[5]) * fraction
            delayed += int(row[6]) * fraction
    return cpu / (1000 * frames), delayed / (1000 * frames)


def report(root, frames=None):
    marker = float((root / "events.tsv").read_text().split()[0])
    samples = []
    if (root / "host-offset").exists():
        offset = float((root / "host-offset").read_text())
        samples = [line.split() for line in (root / "host.tsv").read_text().splitlines()]
    flips, links, bodies, main = [], [], [], []
    with (root / "frame.ftrace").open() as trace:
        print(next(trace).strip())
        for line in trace:
            if not line.startswith(("8 ", "20 ", "32 ", "1 1 ", "2 1 ")):
                continue
            kind, worker, sig, detail, a, b = line.split()
            lo, hi = float(a)/1e6, float(b)/1e6
            if hi < marker:
                continue
            if kind == "8":
                flips.append(lo)
            elif kind in ("1", "2"):
                main.extend((lo, hi))
            elif kind == "20" and hi-lo >= .09:
                links.append((lo, hi, detail))
            elif kind == "32" and hi-lo >= .05:
                bodies.append((lo, hi, sig, worker, int(detail, 16)))
    flips = sorted(set(flips))
    end = flips[frames] if frames else flips[-1]
    durations = [hi-lo for lo, hi, _ in links if flips[0] <= lo < end]
    print("parks >=90/250/1000 ms", [sum(t >= cutoff for t in durations)
                                     for cutoff in (.09, .25, 1.)])
    if samples:
        count = frames or len(flips) - 1
        if count:
            cpu, delay = scheduler_cost(samples, flips[0] + offset, end + offset, count)
            print(f"Sampled schedstat CPU / runnable delay: {cpu:.2f} / {delay:.2f} "
                  "aggregate ms/interval (overlapping workers)")
        samples = [s for s in samples if flips[0] <= float(s[0])-offset < end]
        print(len(samples), "campaign samples, major fault deltas", sum(int(s[4]) for s in samples),
              "blocked", Counter((s[1], s[3]) for s in samples if s[2]=="D").most_common(5))
        print("blocked fds", Counter((s[1],s[8].split(":")[0],s[9]) for s in samples
                                     if len(s)>9 and s[9]!="-").most_common(6))
        if (root / "host-io.tsv").exists():
            io = [line.split() for line in (root / "host-io.tsv").read_text().splitlines()]
            io = [r for r in io if flips[0] <= float(r[0])-offset < end]
            if io:
                times = [flips[0], *(float(r[0])-offset for r in io), end]
                print("max host sampling gap ms", round(1000 * max(y-x for x,y in zip(times,times[1:])),2))
                print("campaign ΔMiB (FIOS size/allocated, process read/write/wchar)",
                      [round((int(b)-int(a))/1048576,1) for a,b in zip(io[0][1:],io[-1][1:])])
    main.sort()
    for lo, hi, ea in sorted(links):
        if not flips[0] <= lo < end:
            continue
        points = [lo, *(x for x in main if lo < x < hi), hi]
        gap = max(y-x for x,y in zip(points, points[1:]))
        print(ea, round((hi-lo)*1000), "ms, main event gap", round(gap*1000), "ms")
        for x, y, sig, worker, cpu in bodies:
            if x < hi and y > lo:
                print("  overlay", sig, worker, "wall/CPU ms", round((y-x)*1000,2),
                      cpu/1000 if cpu != 0xffffffff else None)
        if samples:
            rows = [s for s in samples if lo <= float(s[0])-offset <= hi+.025]
            print("  major", sum(int(s[4]) for s in rows),
                  "blocked", Counter((s[1], s[3]) for s in rows if s[2]=="D").most_common(5),
                  "max sampled runqueue delta ms", max((int(s[6])/1000 for s in rows), default=None))
            pc_counts = Counter((s[1], s[8]) for s in rows if len(s)>8 and s[8]!="-")
            if pc_counts:
                print("  blocked syscall:PC", pc_counts.most_common(5))
            files = Counter((s[1], s[9]) for s in rows if len(s)>9 and s[9]!="-")
            if files:
                print("  blocked files", files.most_common(5))


if __name__ == "__main__":
    import sys
    report(Path(sys.argv[1]), int(sys.argv[2]) if len(sys.argv) > 2 else None)

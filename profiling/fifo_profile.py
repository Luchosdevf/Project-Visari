from bisect import bisect_left
from collections import Counter, defaultdict
from math import ceil
from pathlib import Path
from statistics import median
import sys
from vk_sync import site_name

STAGES = (
    "FIFO mutex", "FIFO thread CPU", "vertex fetch/layout", "state/targets",
    "pipeline lookup", "textures/feedback", "Vulkan draw",
    "shader build", "pipeline build", "Vulkan queue mutex",
    "present record (wall)", "present finish (wall)", "GPU command buffers",
    "NV0039 transfers", "FIFO header (sample estimate)", "FIFO argument (sample estimate)",
    "legacy RSX dispatch (sample estimate)",
    "swapchain acquire", "swapchain fence", "vkQueuePresentKHR",
    "surface-view cache", "guest-texture cache",
    "full texture hash", "sparse texture hash", "texture decode/upload",
    "texture image creation", "texture CPU decode", "texture upload staging", "texture upload recording",
    "R16 compute upload (CPU wall)",
    "FIFO fast packets",
    "texture pool reuse",
    "FIFO custom packets",
    "custom transform words", "custom fetch (sample estimate)",
    "custom registers (sample estimate)", "custom execution (inclusive)",
    "custom legacy mirror (sample estimate)",
    "vertex remap hash", "vertex remap dense16",
    "resident vertex", "resident index", "scene compute (CPU wall)",
    "colour feedback", "colour readback", "depth readback", "depth guest pack",
    "readback buffer reuse",
)


def merge(spans, start, end):
    result = []
    for lo, hi in sorted(spans):
        lo, hi = max(lo, start), min(hi, end)
        if lo >= hi:
            continue
        if result and lo <= result[-1][1]:
            result[-1] = (result[-1][0], max(result[-1][1], hi))
        else:
            result.append((lo, hi))
    return result


def overlap(left, right):
    data = 0
    j = 0
    for a, b in left:
        while j < len(right) and right[j][1] <= a:
            j += 1
        k = j
        while k < len(right) and right[k][0] < b:
            c, d = right[k]
            data += max(0, min(b, d) - max(a, c))
            k += 1
    return data


def analyze(directory, frames):
    campaign = float((directory / "events.tsv").read_text().split()[0]) * 1e6
    events, stages, async_spu = defaultdict(list), defaultdict(list), defaultdict(list)
    with (directory / "frame.ftrace").open() as trace:
        header = next(trace).strip()
        for line in trace:
            if line.startswith(("T ", "#")):
                continue
            kind, who, a, b, lo, hi = line.split()
            kind, who, a, b = int(kind), int(who), int(a, 16), int(b, 16)
            lo, hi = float(lo), float(hi)
            if kind == 29:
                stages[a].append((lo, hi, who, b))
            elif kind == 30:
                async_spu[who].append((lo, hi, a))
            elif kind in (5, 7, 8, 10, 15, 16, 17, 18, 20, 22):
                events[kind].append((lo, hi, a, b))
    flips = sorted({t for t, _, _, _ in events[8] if t >= campaign})
    if len(flips) <= frames:
        raise ValueError(f"{directory}: {len(flips)} flips, need {frames + 1}")
    start, end = flips[0], flips[frames]
    units = 1000 * frames
    frametimes = sorted((right - left) / 1000 for left, right in zip(flips[:frames], flips[1:frames + 1]))
    slowest = frametimes[-ceil(frames / 100):]
    print(f"\n{directory}\n{header}\n{frames} frames: {frames*1e6/(end-start):.3f} flips/s")
    print(f"Frametime: mean {sum(frametimes)/frames:.2f} ms, "
          f"p95 {frametimes[ceil(frames*.95)-1]:.2f} ms, "
          f"p99 {frametimes[ceil(frames*.99)-1]:.2f} ms; "
          f"1% low {1000*len(slowest)/sum(slowest):.2f} flips/s ({len(slowest)} samples)")
    busy_path = directory / "gpu-busy.tsv"
    if busy_path.is_file():
        alignment = directory / "host-offset"
        offset = float(alignment.read_text()) if alignment.exists() else 0
        busy = [value for timestamp, value in
                (map(float, line.split()) for line in busy_path.read_text().splitlines())
                if start <= (timestamp-offset) * 1e6 < end]
        if busy:
            print(f"GPU busy (device-wide sysfs): {sum(busy)/len(busy):.1f}% mean "
                  f"({len(busy)} samples)")
    phases = {kind: merge([(lo, hi) for lo, hi, _, _ in rows], start, end)
              for kind, rows in events.items()}
    waits = merge(phases.get(16, []) + phases.get(5, []), start, end)
    for kind, label in ((7, "FIFO wall"), (15, "vkSubmit (CPU wall)"), (16, "host fence wait"),
                        (5, "RSX semaphore wait"), (20, "guest FIFO link wait")):
        print(f"{label:34s} {sum(b-a for a,b in phases.get(kind, []))/units:8.3f} ms/frame")
    print(f"{'FIFO wall overlapping link wait':34s} "
          f"{overlap(phases.get(7, []), phases.get(20, []))/units:8.3f} ms/frame (do not add)")
    # Vulkan records presents only with RSX profiling enabled.
    if events.get(10) or stages:
        print(f"{'Host presents':34s} {sum(start <= t < end for t, *_ in events.get(10, [])):8d}")
    else:
        print(f"{'Host presents':34s} not recorded")
    writers = defaultdict(list)
    for lo, _, address, signature in sorted(events[22]):
        writers[address].append((lo, signature))
    linked = Counter()
    for lo, hi, _, address in events[20]:
        if lo >= end or hi <= start:
            continue
        matches = writers.get(address, [])
        index = bisect_left(matches, (lo, 0))
        signature = matches[index][1] if index < len(matches) and matches[index][0] <= hi else 0
        linked[signature] += min(hi, end) - max(lo, start)
    if linked:
        print("FIFO link wait by writer, ms/frame:",
              [(f"{signature:08x}" if signature else "unknown", round(duration/units, 2))
               for signature, duration in linked.most_common(8)])
    ready = Counter(signature for lo, hi, signature, _ in events[18] if start <= hi < end)
    if ready:
        print("WWS dispatches by signature:", [(f"{key:08x}", value) for key, value in ready.most_common(8)])
    for id, label in enumerate(STAGES, 1):
        rows = stages[id]
        inside = [(a, b, who, detail) for a, b, who, detail in rows if start <= a < end]
        if not inside:
            continue
        if label in ("FIFO fast packets", "FIFO custom packets"):
            print(f"{label}/frame: {sum(who for _, _, who, _ in inside)/frames:.1f}, "
                  f"payload words/frame: {sum(b for _, _, _, b in inside)/frames:.1f}")
            continue
        if label.startswith("vertex remap"):
            print(f"{label} references/frame: {sum(b for _, _, _, b in inside)/frames:.1f}")
        if label == "custom transform words":
            print(f"{label}/frame: {sum(b for _, _, _, b in inside)/frames:.1f}")
            continue
        if label.startswith("resident "):
            print(f"{label}: {len(inside)/frames:.1f} hits/frame, "
                  f"{sum(b for _, _, _, b in inside)/frames/1048576:.2f} MiB/frame reused")
            continue
        if label == "texture pool reuse":
            print(f"Texture pool: {len(inside)/frames:.1f} images/frame reused, "
                  f"{sum(b for _, _, _, b in inside)/frames/1048576:.2f} MiB/frame")
            continue
        if id in (7, 23, 28, 30, 44, 45, 46, 47, 48):
            if id == 7:
                print(f"Draw submissions/frame: {len(inside)/frames:.1f}")
            else:
                print(f"{label} payload: {sum(b for _, _, _, b in inside)/frames/1048576:.2f} MiB/frame")
        if id == 2:
            total = sum(detail * (min(b, end) - a) / max(b-a, 1) for a, b, _, detail in inside)
        elif id == 13:
            total = sum(who for _, _, who, _ in inside) / 1000
        elif id in (15, 16, 17, 35, 36, 38):
            total = sum((min(b, end) - a) * weight for a, b, _, weight in inside)
        else:
            spans = merge([(a, b) for a, b, _, _ in rows], start, end)
            total = sum(b-a for a,b in spans)
            print(f"{label:34s} {total/units:8.3f} ms/frame (overlapping waits "
                  f"{overlap(spans, waits)/units:.3f}; {len(inside)} samples)")
            continue
        print(f"{label:34s} {total/units:8.3f} ms/frame ({len(inside)} samples)")
    submits = Counter(detail for a, _, _, detail in events[15] if start <= a < end)
    print("Submissions/frame by site:", [(site_name(line), round(n/frames, 2))
                                         for line,n in submits.most_common(10)])
    for stage, label in enumerate(("create/detach", "launch to start",
                                   "worker setup", "worker execution")):
        completed = [(hi - lo, image) for lo, hi, image in async_spu[stage]
                     if start <= lo <= hi < end]
        if not completed:
            continue
        durations = sorted(duration for duration, _ in completed)
        p95 = durations[(95 * len(durations) - 1) // 100]
        print(f"SPU async {label:18s} {len(completed):6d} spans, "
              f"{median(durations):8.1f} µs p50, {p95:8.1f} µs p95, "
              f"{sum(durations)/units:8.3f} ms/frame summed")
        if stage == 0:
            print("SPU async creations by image:", Counter(image for _, image in completed).most_common())


frames = int(sys.argv[1])
for directory in map(Path, sys.argv[2:]):
    analyze(directory, frames)

"""Identify sampled WWS pages without emitting game bytes or generated code."""
import argparse
from collections import Counter, defaultdict
from hashlib import sha256
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from generate import ELF_SHA256


def gameplay(capture, frames, headers):
    marker = float((capture/"events.tsv").read_text().split()[0]) * 1e6
    flips, samples = set(), []
    with (capture/"frame.ftrace").open() as trace:
        if not next(trace).strip().endswith(" dropped=0"):
            raise ValueError("incomplete trace")
        for line in trace:
            if not line.startswith(("8 ", "46 ")):
                continue
            kind, _, job, pc, start, _ = line.split()
            t = float(start)
            if t < marker:
                continue
            if kind == "8":
                flips.add(t)
            else:
                samples.append((t, job.zfill(8).lower(), int(pc, 16)))
    if not 0 < frames < len(flips):
        raise ValueError("incomplete gameplay window")
    first, last = sorted(flips)[0], sorted(flips)[frames]
    counts, pages = Counter(), defaultdict(Counter)
    for t, job, pc in samples:
        if first <= t < last:
            counts[job] += 1
            pages[job][pc & ~1023] += 1
    if not counts:
        raise ValueError("no event 46 samples; use SPU_INTERP_STATS=1 with the updated SDK")
    print("Gameplay only, every 256 steps. Signature candidates, not verified code or CPU time.")
    print("signature candidate samples share hottest LS pages")
    total = sum(counts.values())
    for job, count in counts.most_common():
        offsets = headers.get(job, ())
        candidate = f"{offsets[0]+0x10000:08X}" if job != "00000000" and len(offsets) == 1 else "-"
        print(job, candidate, count, f"{count/total:.1%}",
              *[f"{page:05X}" for page, _ in pages[job].most_common(4)])


def inventory(capture, elf, frames=None):
    image = elf.read_bytes()
    if sha256(image).hexdigest() != ELF_SHA256:
        raise ValueError("unexpected input revision")
    headers = defaultdict(list)
    for offset in range(0, len(image) - 36, 128):
        if image[offset+32:offset+36] == bytes.fromhex("c0dec0de"):
            headers[image[offset:offset+4].hex()].append(offset)
    if frames is not None:
        return gameplay(capture, frames, headers)
    pattern = re.compile(r"\[spu-interp\].*?job=([0-9A-Fa-f]{8}) ([0-9.]+)M steps/s"
                         r" sample=([0-9A-Fa-f]+):([0-9A-Fa-f]{32})")
    bins, sites, rates = Counter(), defaultdict(Counter), Counter()
    with (capture / "runtime.log").open(errors="replace") as log:
        for line in log:
            match = pattern.search(line)
            if not match:
                continue
            signature, rate, pc, words = match.groups()
            signature = signature.lower()
            pc = int(pc, 16)
            relative = pc - 0x4000
            hits = [off for off in headers.get(signature, ()) if relative >= 0
                    and image[off+relative:off+relative+16] == bytes.fromhex(words)]
            name = f"{hits[0]+0x10000:08X}" if len(hits) == 1 else "unverified"
            key = signature, name
            bins[key] += 1
            sites[key][f"{pc & ~1023:05X}"] += float(rate)
            rates[key] += float(rate)
    if not bins:
        raise ValueError("no samples; capture with SPU_INTERP_STATS=1")
    print("Whole log including boot. Sum of reported rates ranks samples only, not CPU time.")
    print("signature overlay bins rate-sum hottest LS pages")
    for key, rate in rates.most_common(20):
        print(*key, bins[key], round(rate, 2), *[page for page, _ in sites[key].most_common(4)])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("elf", type=Path)
    parser.add_argument("--frames", type=int, help="restrict step samples to this many gameplay intervals")
    args = parser.parse_args()
    inventory(args.capture, args.elf, args.frames)

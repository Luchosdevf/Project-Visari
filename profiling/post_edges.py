"""Count traced GET bytes by last completed writer, not proof of ownership."""
from collections import Counter
from pathlib import Path
import sys

NAMES = {
    0x42AADE02: "MLAA", 0x42AE5C02: "MotionBlur", 0x431E3A02: "Upsample",
    0x43527002: "DoF", 0x435E7E02: "Horizontal", 0x438F7002: "Vertical",
    0x43685E02: "Vignette",
}
BASE, END = 0x12910400, 0x13800000


def edges(path, frames):
    if "PS3_FTRACE_MEMORY=12910400:13800000" not in (path/"mode.txt").read_text().splitlines():
        raise ValueError("requires PS3_FTRACE_MEMORY=12910400:13800000")
    marker = float((path/"events.tsv").read_text().split()[0])*1e6
    flips, events = set(), []
    with (path/"frame.ftrace").open() as trace:
        if not next(trace).strip().endswith("dropped=0"):
            raise ValueError("incomplete trace")
        for line in trace:
            if not line.startswith(("8 ", "34 ", "35 ", "37 ", "38 ")):
                continue
            kind, who, addr, size, start, end = line.split()
            start = float(start)
            if start < marker:
                continue
            if kind == "8":
                flips.add(start)
                continue
            addr = int(addr,16)
            lo, hi = max(addr,BASE)-BASE, min(addr+int(size,16),END)-BASE
            if lo >= hi:
                continue
            writer = int(who) if kind == "35" else 0
            if kind == "34":
                if int(who) in NAMES:
                    events.append((start, 1, lo, hi, int(who)))
            else:
                # Invalidate on entry, then tag only completed MFC PUTs.
                events.append((start, 0, lo, hi, 0))
                if writer in NAMES:
                    events.append((float(end), 2, lo, hi, writer))
    first, last = sorted(flips)[0], sorted(flips)[frames]
    tags = {sig: i for i, sig in enumerate(NAMES, 1)}
    labels = [None, *NAMES.values()]
    owners = bytearray(END-BASE)
    totals = Counter()
    for t, action, lo, hi, sig in sorted(events):
        if t >= last:
            break
        if action != 1:
            owners[lo:hi] = bytes([tags.get(sig, 0)])*(hi-lo)
        elif t >= first:
            block = owners[lo:hi]
            for tag in set(block)-{0}:
                totals[labels[tag], NAMES[sig]] += block.count(tag)
    return totals


if __name__ == "__main__":
    for (source, target), size in edges(Path(sys.argv[1]), int(sys.argv[2])).most_common():
        print(f"{source} -> {target}: {size:,} B")

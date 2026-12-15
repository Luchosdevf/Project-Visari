"""Count traced GET bytes by last completed writer, not proof of ownership."""
from collections import Counter
from pathlib import Path

NAMES = {
    0x42AADE02: "MLAA", 0x42AE5C02: "MotionBlur", 0x431E3A02: "Upsample",
    0x43527002: "DoF", 0x435E7E02: "Horizontal", 0x438F7002: "Vertical",
    0x43685E02: "Vignette",
}
BASE, END = 0x12910400, 0x13800000


def edges(path, frames, coverage=None, writers=False, gaps=None):
    if "PS3_FTRACE_MEMORY=12910400:13800000" not in (path/"mode.txt").read_text().splitlines():
        raise ValueError("requires PS3_FTRACE_MEMORY=12910400:13800000")
    marker = float((path/"events.tsv").read_text().split()[0])*1e6
    flips, events = set(), []
    with (path/"frame.ftrace").open() as trace:
        if not next(trace).strip().endswith("dropped=0"):
            raise ValueError("incomplete trace")
        for line in trace:
            if not line.startswith(("8 ", "34 ", "35 ", "37 ", "38 ", "43 ", "44 ")):
                continue
            kind, who, addr, size, start, end = line.split()
            start = float(start)
            if start < marker and not writers:
                continue
            if kind == "8":
                if start >= marker:
                    flips.add(start)
                continue
            addr = int(addr,16)
            length = int(size,16)
            lo, hi = max(addr,BASE)-BASE, min(addr+length,END)-BASE
            if lo >= hi:
                continue
            if kind == "34":
                if int(who) in NAMES:
                    events.append((start, 1, lo, hi, int(who), length))
            else:
                # Invalidate on entry, then tag the completed write.
                writer = int(who) if kind == "35" else -int(kind)
                events.append((start, 0, lo, hi, 0, length))
                if writer in NAMES or writers:
                    events.append((float(end), 2, lo, hi, writer, length))
    if not 0 < frames < len(flips):
        raise ValueError(f"requested {frames} intervals, observed {len(flips)} flips")
    first, last = sorted(flips)[0], sorted(flips)[frames]
    names = dict(NAMES)
    if writers:
        for _, action, _, _, sig, _ in events:
            if action == 2:
                names.setdefault(sig, {-37: "NV0039", -38: "atomic", -43: "color",
                                       -44: "depth"}.get(sig, f"LS:{sig:08x}"))
    tags = {sig: i for i, sig in enumerate(names, 1)}
    if len(tags) > 255:
        raise ValueError("too many distinct writers for byte tags")
    labels = [None, *names.values()]
    owners = bytearray(END-BASE)
    touched = bytearray(END-BASE) if gaps is not None else None
    totals = Counter()
    for t, action, lo, hi, sig, length in sorted(events):
        if t >= last:
            break
        if action != 1:
            owners[lo:hi] = bytes([tags[sig] if action == 2 else 0])*(hi-lo)
            if touched is not None and action == 0:
                touched[lo:hi] = b"\1" * (hi-lo)
        elif t >= first:
            block = owners[lo:hi]
            sources = set(block)
            if gaps is not None and 0 in sources:
                # Count only untagged bytes, including parts of mixed GETs.
                for i, tag in enumerate(block, lo):
                    if not tag:
                        state = "invalidated" if touched[i] else "unseen"
                        gaps[NAMES[sig], state, (BASE+i) & ~0xffff] += 1
            if coverage is not None:
                # A single tag may span many PUTs by different jobs of the
                # same type. Never count clipped GETs as fully covered.
                if length != len(block):
                    source = "clipped"
                elif len(sources) != 1:
                    source = "mixed"
                else:
                    source = labels[block[0]] or "unknown"
                coverage[NAMES[sig], source, "GETs"] += 1
                coverage[NAMES[sig], source, "bytes"] += len(block)
            for tag in sources-{0}:
                totals[labels[tag], NAMES[sig]] += block.count(tag)
    return totals


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("capture", type=Path)
    parser.add_argument("frames", type=int)
    parser.add_argument("--coverage", action="store_true",
                        help="group observed GETs by whole-range producer signature")
    parser.add_argument("--writers", action="store_true",
                         help="include all traced PUTs, copies and atomics, seeding from pre-marker writes")
    parser.add_argument("--gaps", action="store_true",
                        help="include all writers and locate untagged GET bytes by 64 KiB region")
    args = parser.parse_args()
    coverage = Counter() if args.coverage else None
    gaps = Counter() if args.gaps else None
    for (source, target), size in edges(args.capture, args.frames, coverage,
                                        args.writers or args.gaps, gaps).most_common():
        print(f"{source} -> {target}: {size:,} B")
    if gaps is not None:
        for (target, state, region), size in gaps.most_common():
            print(f"{target} {state} {region:08x}: {size:,} B")
    if coverage is not None:
        print("GET coverage (in-range bytes; signatures, not individual jobs):")
        for target, source, unit in sorted(coverage):
            if unit == "GETs":
                print(f"{target} <- {source}: {coverage[target, source, unit]:,} GETs, "
                      f"{coverage[target, source, 'bytes']:,} B")

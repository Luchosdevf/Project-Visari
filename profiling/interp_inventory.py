"""Identify sampled WWS pages without emitting game bytes or generated code."""
import argparse
from collections import Counter, defaultdict
from hashlib import sha256
from pathlib import Path
import re
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from generate import ELF_SHA256


def inventory(capture, elf):
    image = elf.read_bytes()
    if sha256(image).hexdigest() != ELF_SHA256:
        raise ValueError("unexpected input revision")
    headers = defaultdict(list)
    for offset in range(0, len(image) - 36, 128):
        if image[offset+32:offset+36] == bytes.fromhex("c0dec0de"):
            headers[image[offset:offset+4].hex()].append(offset)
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
    args = parser.parse_args()
    inventory(args.capture, args.elf)

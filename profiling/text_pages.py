"""Measure native executable PTE transitions in the headless QA child.

A missing PTE says nothing about whether a file page is in the Linux page
cache. Only major.tsv identifies actual major faults. Keep newly present
ranges, not the most commonly sampled PCs: rare code is easily missed by
CPU sampling. No guest pages, physical page numbers or absolute addresses
are written to the warmup profile.
"""
import mmap
import os
from pathlib import Path
import sys


PAGE = mmap.PAGESIZE
MODULES = {"Killzone3Recomp", "libvulkan_radeon.so", "libc.so.6"}


class TextPages:
    def __init__(self, proc):
        self.proc = proc
        self.regions = []
        self.start = self.end = None
        self.next_sample = 0.
        for line in (proc/"maps").read_text().splitlines():
            fields = line.split(maxsplit=5)
            if len(fields) != 6 or fields[1] != "r-xp":
                continue
            path = Path(fields[5])
            if path.name not in MODULES:
                continue
            info = path.stat()
            if info.st_ino != int(fields[4]):
                continue
            lo, hi = (int(t, 16) for t in fields[0].split("-"))
            # Compare module identity AND mapping shape; address independent.
            key = (path.name, fields[3], info.st_ino, info.st_mtime_ns,
                   int(fields[2], 16), hi-lo)
            self.regions.append((key, lo, (hi-lo)//PAGE))
        if not self.regions:
            raise ValueError("No native code maps")

    def sample(self, now):
        if now < self.next_sample:
            return
        # Keep this opt-in. Only two views survive: at copy 8 and the latest
        # complete observation before the trace is dumped.
        self.next_sample = now + 1
        current = {}
        with (self.proc/"pagemap").open("rb", buffering=0) as src:
            for key, lo, pages in self.regions:
                raw = os.pread(src.fileno(), pages*8, lo//PAGE*8)
                if len(raw) != pages*8:
                    return
                # Linux bit 63, host byte order. Discard all other bits.
                msb = 7 if sys.byteorder == "little" else 0
                current[key] = raw[msb::8].translate(PRESENT)
        if self.start is None:
            self.start, self.initial = now, current
        self.end, self.current = now, current

    def save(self, root, major=()):
        if self.start == self.end:
            return
        with (root/"text-pages.tsv").open("x") as output:
            print("K3TEXT1", PAGE, f"{self.start:.6f}", f"{self.end:.6f}", file=output)
            for key, lo, pages in self.regions:
                first, last = self.initial[key], self.current[key]
                touched = {i for i,(a,b) in enumerate(zip(first,last)) if b and not a}
                faults = {(addr-lo)//PAGE for t,_,_,addr in major
                          if self.start <= t <= self.end and lo <= addr < lo+pages*PAGE}
                chosen = sorted(touched | faults)
                print("#", key[0], "initial/final/new/faulted pages",
                      first.count(1), last.count(1), len(touched), len(faults), file=output)
                i = 0
                while i < len(chosen):
                    j = i+1
                    while j < len(chosen) and chosen[j] == chosen[j-1]+1:
                        j += 1
                    print(*key, chosen[i]*PAGE, (j-i)*PAGE, file=output)
                    i = j


PRESENT = bytes(v >> 7 for v in range(256))

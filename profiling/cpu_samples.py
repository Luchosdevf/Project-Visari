"""Attribute user CPU samples to native symbols in a headless K3 QA capture.

Linux x86-64, perf_event_open on the game's existing workers only. No root,
system-wide counters, instrumentation of generated code or perf CLI required.
"""
from bisect import bisect_right
from collections import Counter, defaultdict
import ctypes
import mmap
import os
from pathlib import Path
import platform
import re
import struct
import subprocess
import sys
import time


class Sampler:
    def __init__(self, tasks, start, *, major=False):
        if platform.machine() != "x86_64":
            raise RuntimeError("x86-64 Linux only")
        self.start = start
        self.major = major
        self.streams = []
        self.rows = []
        self.lost = 0
        # SW_CPU_CLOCK: every 0.75 ms, IP|TIME. SW_PAGE_FAULTS_MAJ: every
        # event, IP|TIME|ADDR. Keep their rings and loss counts separate.
        # Exclude kernel and hypervisor. Match Python's monotonic clock.
        attr = bytearray(128)
        config, period, sample = (6, 1, 13) if major else (0, 750000, 5)
        struct.pack_into("IIQQQQQ", attr, 0, 1, len(attr), config, period, sample, 0,
                         (1 << 5) | (1 << 6) | (1 << 25))
        struct.pack_into("i", attr, 92, time.CLOCK_MONOTONIC)
        syscall = ctypes.CDLL(None, use_errno=True).syscall
        for task in tasks.glob("[0-9]*"):
            fd = syscall(298, bytes(attr), int(task.name), -1, -1, 8)
            if fd < 0:
                continue
            try:
                ring = mmap.mmap(fd, (2 if major else 9)*mmap.PAGESIZE, mmap.MAP_SHARED,
                                 mmap.PROT_READ | mmap.PROT_WRITE)
                self.streams.append((int(task.name), ring))
            except OSError:
                pass
            finally:
                os.close(fd)
        if not self.streams:
            raise RuntimeError("perf_event_open or ring mapping unavailable")

    def drain(self):
        for tid, buf in self.streams:
            # The perf ABI's data_head/tail/offset/size. One consumer. x86
            # loads/stores of the aligned u64 indices have acquire/release order.
            head, tail, base, size = struct.unpack_from("QQQQ", buf, 1024)
            while tail < head:
                at = base + tail % size
                kind, _, n = struct.unpack_from("IHH", buf, at)
                if n < 8 or tail+n > head:
                    raise ValueError("incomplete perf record")
                data = buf[at:min(at+n,base+size)]
                if len(data) < n:
                    data += buf[base:base+n-len(data)]
                if kind == 9:  # PERF_RECORD_SAMPLE
                    pc, ns = struct.unpack_from("QQ", data, 8)
                    if self.major:
                        addr, = struct.unpack_from("Q", data, 24)
                        self.rows.append((ns/1e9-self.start, tid, pc, addr))
                    else:
                        self.rows.append((ns/1e9-self.start, tid, pc))
                elif kind == 2:  # PERF_RECORD_LOST
                    self.lost += struct.unpack_from("Q", data, 16)[0]
                tail += n
            struct.pack_into("Q", buf, 1032, tail)

    def finish(self, capture):
        self.drain()
        for _, buf in self.streams:
            buf.close()
        with (capture/("major.tsv" if self.major else "cpu.tsv")).open("w") as out:
            print(f"# workers={len(self.streams)} lost={self.lost}", file=out)
            if self.major:
                for t, tid, pc, addr in self.rows:
                    print(f"{t:.6f} {tid} {pc:x} {addr:x}", file=out)
            else:
                for t, tid, pc in self.rows:
                    print(f"{t:.6f} {tid} {pc:x}", file=out)


def report(root, frames, binary):
    marker = float((root/"events.tsv").read_text().split()[0])
    offset = float((root/"host-offset").read_text())
    with (root/"frame.ftrace").open() as trace:
        complete = next(trace).strip().endswith(" dropped=0")
        flips, parks = set(), []
        for line in trace:
            if line.startswith("8 "):
                t = float(line.split()[4])/1e6
                if t >= marker:
                    flips.add(t)
            elif line.startswith("20 "):
                _, _, _, ea, lo, hi = line.split()
                if float(hi) - float(lo) >= 90000:
                    parks.append((float(lo)/1e6 + offset, float(hi)/1e6 + offset, ea))
    flips = sorted(flips)
    begin, end = flips[0]+offset, flips[frames]+offset
    # Attribute only complete parks. A busy worker need not own the link.
    parks = sorted((lo, hi, ea) for lo, hi, ea in parks if begin <= lo < hi <= end)
    starts = [lo for lo, _, _ in parks]
    park_cpu = defaultdict(Counter)
    maps = (root/"host.maps").read_text().splitlines()
    base = int(next(s for s in maps if s.endswith("/Killzone3Recomp")).split("-")[0], 16)
    libs = []
    for line in maps:
        interval, perms, *rest = line.split()
        if "x" in perms:
            a,b = interval.split("-")
            libs.append((int(a,16), int(b,16), Path(rest[-1]).name))
    symbols = subprocess.check_output(["nm","-n","-S",binary], text=True)
    table = [(base+int(a,16), int(size,16), name) for a,size,kind,name in
             (s.split() for s in symbols.splitlines() if len(s.split())==4)
             if kind in ("t","T","w","W")]
    addresses = [s[0] for s in table]
    counts, groups, threads = Counter(), Counter(), defaultdict(Counter)
    with (root/"cpu.tsv").open() as src:
        header = src.readline().strip()
        print(header)
        partial = not header.endswith(" lost=0")
        for line in src:
            t, tid, ip = line.split()
            if not begin <= float(t) < end:
                continue
            pc = int(ip,16)
            addr, length, name = table[bisect_right(addresses,pc)-1]
            if not addr <= pc < addr+length:
                name = next((n for a,b,n in libs if a<=pc<b), "other")
            name = re.sub(r"^_Z\d+(func_[0-9A-Fa-f]{8}).*$", r"\1",name)
            group = "PPU lift" if name.startswith("func_") else name.split("_spu_func_")[0]
            counts[name] += 1
            groups[group] += 1
            threads[tid][group] += 1
            if parks:
                i = bisect_right(starts, float(t)) - 1
                if i >= 0 and float(t) < parks[i][1]:
                    park_cpu[i][tid, name] += 1
    if partial:
        print("INCOMPLETE: sample loss, do not compare absolute CPU times.")
    print(f"{sum(counts.values())} samples; approximate aggregate ms CPU/frame:")
    for c in (groups, counts):
        print([(k,round(v*.75/frames,2)) for k,v in c.most_common(32)])
    for tid,c in sorted(threads.items(), key=lambda x:-sum(x[1].values()))[:10]:
        print(tid, round(sum(c.values())*.75/frames,2),
              [(k,round(v*.75/frames,2)) for k,v in c.most_common(6)])
    if complete and not partial:
        for i, (lo, hi, ea) in enumerate(parks):
            print(f"FIFO park {ea} {lo:.6f}..{hi:.6f} ({(hi-lo)*1000:.2f} ms); "
                  "concurrent samples (tid, symbol), not proof of dependency:",
                  park_cpu[i].most_common(8))


if __name__ == "__main__":
    report(Path(sys.argv[1]), int(sys.argv[2]), sys.argv[3])

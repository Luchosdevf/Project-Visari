"""First observed MFC/texture overlap after an Upsample PUT, not proof of ownership."""
from collections import Counter, defaultdict
from pathlib import Path
from statistics import median
from bisect import bisect_left
import sys

# Internal event only: NV0039 records the source EA in `who`, but the
# capture range filter is applied to the destination. A missing source
# hit is not proof that the guest no longer needs the buffer.
COPY_READ = -1
ACCESS = {34: "GET", 35: "PUT", 36: "textura", 37: "NV0039",
          38: "atómico", COPY_READ: "lectura NV0039"}


def texture_lifetime(events, last):
    """Follow texture-first bytes to their next GET or overwriting MFC PUT."""
    live = defaultdict(dict)
    totals = defaultdict(Counter)
    readers = defaultdict(Counter)
    for start,end,kind,who,ea,size in events:
        if not size:
            continue
        pages = range(ea >> 12, ((ea+size-1) >> 12)+1)
        if kind == 36:
            if start >= last:
                continue
            key = ea, size, who
            totals[key]["lookups"] += 1
            for page in live.keys() & set(pages):
                for fragment, (done, texture) in list(live[page].items()):
                    lo, hi = fragment
                    if texture is not None or hi <= ea or lo >= ea+size:
                        continue
                    a,b = max(lo,ea), min(hi,ea+size)
                    totals[key]["first"] += b-a
                    if start < done:
                        totals[key]["racing"] += b-a
                    del live[page][fragment]
                    if lo < a:
                        live[page][lo,a] = done,None
                    if hi > b:
                        live[page][b,hi] = done,None
                    live[page][a,b] = done,key
            continue
        for page in pages:
            a, b = max(ea,page<<12), min(ea+size,(page+1)<<12)
            fragments = live[page]
            for (lo,hi), (done,texture) in list(fragments.items()):
                if hi <= a or lo >= b:
                    continue
                del fragments[lo,hi]
                if lo < a:
                    fragments[lo,a] = done,texture
                if hi > b:
                    fragments[b,hi] = done,texture
                if texture is not None:
                    key = texture
                    n = min(b,hi)-max(a,lo)
                    totals[key][kind] += n
                    if kind == 34 and n:
                        readers[key][who] += n
            if kind == 35 and who == 0x431e3a02 and start < last:
                fragments[a,b] = end,None
            if not fragments:
                del live[page]
    for (ea,size,fmt), c in totals.items():
        print(f"Textura {ea:08x}+{size:x} fmt={fmt:x}, {c['lookups']} consultas: "
              f"{c['first']} B con textura primero ({c['racing']} B concurrentes), "
               f"GET posterior {c[34]} B, PUT posterior {c[35]} B, "
               f"NV0039 destino {c[37]} B, origen {c[COPY_READ]} B, atómico {c[38]} B, "
               f"sin resolver {c['first']-sum(c[k] for k in ACCESS)} B")
        print("  LS al leer:", [(f"{sig:08x}",n) for sig,n in readers[ea,size,fmt].most_common(8)])


def scene_timing(events, unlocks, first, last):
    base, length = 0x12910400, 1280*720*4
    expected = set(range(base,base+length,640))
    addresses, times, samples = set(), [], []
    unlocks.sort()
    for t,end,kind,who,ea,size in events:
        if kind == 35 and who == 0x431e3a02 and base <= ea < base+length and size == 640:
            addresses.add(ea)
            times.append(end)
        elif kind == 36 and ea == base and size == length:
            if first <= t < last and addresses == expected and len(times) == len(expected):
                finish = max(times)
                i = bisect_left(unlocks,finish)
                if i < len(unlocks) and unlocks[i] < t:
                    samples.append((finish-min(times),unlocks[i]-finish,t-unlocks[i]))
            addresses.clear()
            times.clear()
    if samples:
        print(f"Escena completa: {len(samples)} consultas; medianas en µs, primer fin PUT → "
              "último fin PUT, último fin PUT → Unlock, Unlock → textura:",
              [round(median(col),2) for col in zip(*samples)])


def report(path, frames):
    marker = float((path/"events.tsv").read_text().split()[0])*1e6
    flips, events, unlocks = [], [], []
    with (path/"frame.ftrace").open() as f:
        if not next(f).strip().endswith("dropped=0"):
            raise ValueError("incomplete trace")
        for line in f:
            if not line.startswith(("8 ", "22 ", "34 ", "35 ", "36 ", "37 ", "38 ")):
                continue
            kind, who, address, size, start, end = line.split()
            if float(start) < marker:
                continue
            if kind == "8":
                flips.append(float(start))
            elif kind == "22":
                if int(size,16) == 0x4226ac02:
                    unlocks.append(float(start))
            else:
                if kind == "37":
                    # Sort the read before the write even for overlapping rows.
                    events.append((float(start), float(end), COPY_READ, int(address,16),
                                   int(who), int(size,16)))
                events.append((float(start),float(end),int(kind),int(who),int(address,16),int(size,16)))
    flips = sorted(set(flips))
    first, last = flips[0], flips[frames]
    # Keep writes until the first subsequent overlapping access. A partial
    # overlap says nothing about the remainder of the original write.
    pending = defaultdict(set)
    groups = Counter()
    results = defaultdict(list)
    writes = 0
    events.sort()
    scene_timing(events,unlocks,first,last)
    for start, end, kind, who, ea, size in events:
        if start < first or not size:
            continue
        pages = range(ea >> 12, ((ea+size-1) >> 12)+1)
        hits = set()
        if len(pages) > len(pending):
            for page in pending.keys() & set(pages):
                hits.update(pending[page])
        else:
            for page in pages:
                hits.update(pending.get(page, ()))
        for w in hits:
            done, addr, n, index = w
            if addr+n <= ea or ea+size <= addr:
                continue
            for page in range(addr >> 12, ((addr+n-1) >> 12)+1):
                pending[page].remove(w)
                if not pending[page]:
                    del pending[page]
            action = "concurrente" if start < done else ACCESS[kind]
            results[action, who, n].append(start-done)
        if kind == 35 and who == 0x431e3a02 and start < last:
            writes += 1
            groups[ea >> 20, size] += 1
            for page in pages:
                pending[page].add((end,ea,size,writes))
        if start >= last and not pending:
            break
    print(path, frames, "intervalos;", writes, "PUT Upsample;",
          writes-sum(map(len,results.values())), "sin solapamiento posterior observado")
    print("EA MiB / bytes / escrituras:", [(hex(p<<20),n,k) for (p,n),k in groups.most_common(16)])
    for (kind,who,n),times in sorted(results.items(),key=lambda x:-len(x[1]))[:20]:
        print(f"{kind} {who:08x} tras PUT de {n} B: {len(times)}, mediana {median(times):.2f} µs")
    if not writes:
        raise ValueError("no Upsample output in selected EA range")
    texture_lifetime((e for e in events if e[0] >= first), last)


if __name__ == "__main__":
    report(Path(sys.argv[1]), int(sys.argv[2]))

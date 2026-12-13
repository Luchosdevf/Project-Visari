"""Check relocation and stale-map rejection with an isolated, read-only text fixture."""
import mmap
import os
from pathlib import Path
import subprocess
import tempfile

import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "profiling"))
from text_pages import PAGE, TextPages


# Map an inert file with the target's basename in two different processes.
# It is never executed. Restrict the check to that file, not libc's usage by
# the Python interpreter preparing the fixture.
fixture = r"""
#include <cassert>
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
void k3_prewarm_text();
static void* base;
static int calls;
extern "C" int __wrap_madvise(void* addr, size_t size, int advice) {
    assert(advice == MADV_WILLNEED && base == addr && size == (size_t)sysconf(_SC_PAGESIZE));
    ++calls;
    return 0;
}
int main(int argc, char** argv) {
    const int fd = open(argv[1], O_RDONLY);
    assert(fd != -1);
    base = mmap(nullptr, sysconf(_SC_PAGESIZE), PROT_READ|PROT_EXEC, MAP_PRIVATE, fd, 0);
    assert(base != MAP_FAILED);
    close(fd);
    k3_prewarm_text();
    assert(calls == (argc == 2));
}
"""

with tempfile.TemporaryDirectory() as directory:
    root = Path(directory)
    image = root/"Killzone3Recomp"
    image.write_bytes(bytes(PAGE))
    with image.open("rb") as src, mmap.mmap(src.fileno(), PAGE, mmap.MAP_PRIVATE,
                                           mmap.PROT_READ | mmap.PROT_EXEC) as code:
        pages = TextPages(Path("/proc/self"))
        pages.regions = [r for r in pages.regions if r[0][0] == image.name]
        pages.sample(1)
        assert code[0] == 0
        pages.sample(2)
        pages.save(root)
    profile = root/"text-pages.tsv"
    lines = profile.read_text().splitlines()
    assert len(lines) == 3 and lines[1].endswith("0 1 1 0")
    prefix = lines[2].rsplit(" ", 2)[0]
    with profile.open("a") as out:
        for off, size in [(1, PAGE), (0, PAGE+1), (PAGE, PAGE), (0, 2*PAGE), (0, 0)]:
            print(prefix, off, size, file=out)
    source = Path(__file__).resolve().parents[1]/"src/text_prewarm.cpp"
    binary = root/"test"
    subprocess.run([os.getenv("CXX", "clang++"), "-std=c++17", "-O2", "-Wall",
                    "-Wextra", "-Wl,--wrap=madvise", source, "-x", "c++", "-", "-o", binary],
                   input=fixture, text=True, check=True)
    env = dict(os.environ, PS3_K3_TEXT_PROFILE=str(profile))
    subprocess.run([binary, image], env=env, check=True)
    stamp = image.stat().st_mtime_ns + 1_000_000_000
    os.utime(image, ns=(stamp, stamp))
    subprocess.run([binary, image, "stale"], env=env, check=True)
    print("PASS: new PTE, relocation, alignment, bounds and stale text profile")

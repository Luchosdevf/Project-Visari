"""Check captured Upsample states with the actual private-LS dispatch."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
sdk = root / ".local/ps3recomp"
overlay = root / "generated/policy/k3_post_upsample"
fixtures = Path(sys.argv[1])
source = r'''
#include "spu_recomp.h"
#include "spu_helpers.h"
#include "upsample.h"
#include <assert.h>
#include <time.h>
typedef struct { u128 regs[128]; uint8_t ls[SPU_LS_SIZE]; } State;
static State before[8], after[8], work[8];
static double run(void (*fn)(u128*,uint8_t*), int count) {
    double total = 0;
    for (int repeat = 0; repeat <= 100; ++repeat) {
        memcpy(work, before, count * sizeof(State));
        struct timespec a, b;
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &a);
        for (int i=0; i<count; ++i) fn(work[i].regs, work[i].ls);
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &b);
        if (repeat) total += (b.tv_sec-a.tv_sec)*1e6 + (b.tv_nsec-a.tv_nsec)*1e-3;
        assert(!memcmp(work, after, count * sizeof(State)));
    }
    return total / 100;
}
int main(int argc, char** argv) {
    assert(argc >= 3 && argc <= 10);
    setenv("PS3_K3_UPSAMPLE_FIXED", "1", 1);
    for (int i=2; i<argc; ++i) {
        FILE* f = fopen(argv[i], "rb");
        assert(f && fread(&before[i-2], sizeof(State), 1, f) == 1);
        assert(fread(&after[i-2], sizeof(State), 1, f) == 1 && fgetc(f) == EOF);
        fclose(f);
    }
    int first = !strcmp(argv[1], "5368");
    double base = run(first ? up_5368 : up_5668, argc-2);
    double fixed = run(first ? fixed_5368 : fixed_5668, argc-2);
    double dispatch = run(first ? select_5368 : select_5668, argc-2);
    printf("%s: %d states OK; generic %.2f, fixed %.2f, checked %.2f us/batch\n",
           argv[1], argc-2, base, fixed, dispatch);
}
'''
with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    exe = Path(tmp) / "test"
    subprocess.run([sys.executable, overlay / "kernel.py", overlay / "spu_recomp.c",
                    Path(tmp) / "k3_upsample.inc"], check=True)
    subprocess.run(["clang", "-x", "c", "-std=gnu17", "-O2", "-march=znver3", "-fwrapv",
                    "-ffp-contract=off", "-DK3_UPSAMPLE_SIMD", "-I", overlay, "-I", tmp,
                    "-I", sdk / "runtime/spu", "-I", sdk / "include", "-", "-o", exe, "-lm"],
                   input=source, text=True, check=True)
    for pc in ("5368", "5668"):
        files = sorted(fixtures.glob(f"{pc}-*.ls"))
        if not files:
            sys.exit(f"Missing fixtures: {pc}")
        subprocess.run([exe, pc, *files], check=True, timeout=30)

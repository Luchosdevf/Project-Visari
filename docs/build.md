# Building and regenerating the port

Use the [root build sequence](../README.md#build) from a clean checkout. The
project is specific to Linux x86-64 and the US disc revision **BCUS98234 1.00**.
It does not provide a game download, key database or decryption utility.

## Local inputs

```text
$DISC/
└── PS3_GAME/
    ├── PARAM.SFO
    └── USRDIR/
        ├── EBOOT.elf
        ├── data_ps3.psarc
        └── MOVIES/
```

This shows the relevant paths, not a complete disc manifest. Keep the remaining
disc files in place. Do not rename a retail `EBOOT.BIN` to `EBOOT.elf`: the
loader requires an already-readable ELF. The original executable is left intact.

| Input | Expected value |
| --- | --- |
| `EBOOT.elf` | 20,745,952 bytes |
| ELF SHA-256 | `faaa30432b7fec8529c25558ededc0568b6d630ec5c93842ae17b89b6a0bf611` |
| `data_ps3.psarc` | 9,678,449,456 bytes in the tested dump, one complete file |

Verify with `sha256sum "$DISC/PS3_GAME/USRDIR/EBOOT.elf"` and
`stat -c %s "$DISC/PS3_GAME/USRDIR/data_ps3.psarc"`. If the archive is split,
prepare a complete copy outside the source disc first. The build needs the ELF;
running the native program still needs the original memory image and game data.

## Reproducible inputs

1. `tools/prepare_sdk.py` materializes the [pinned SDK](../sdk/README.md) in
   `.local/ps3recomp/`. It needs Git, Python and `glslangValidator` on `PATH`.
   An existing local Git repository containing the pinned object works offline.
2. `tools/generate.py` verifies the input, runs the SDK PPU loader and lifter,
   scans embedded SPU programs and generates the WWS jobs and registration
   tables. It applies project-specific edits only after matching the original
   generated file's SHA-256. See `.local/generation.log` for tool output.
3. CMake builds the SDK as a subproject. Ninja generates the firmware import
   table, selected SIMD loops and compute shader headers, then links
   `build/Killzone3Recomp`. The runner and profiling tools expect `build/`.

`generated/` is private. It contains translated code, local image fragments,
metadata and relative links to the maintained kernels under `src/policy/`.
Never edit the generated files as the source of record. Move `generated/`
aside before changing the ELF, generator or hooks. To change SDK revisions
or patches, also move `.local/ps3recomp/` aside, rerun setup and use a fresh
build tree. Do not remove `.local/` wholesale: it may contain saves.

### Headers outside a system prefix

If `vulkan/vulkan.h` is not on the compiler's default include path, set
`VK_HEADERS` to the `include` directory of a Vulkan-Headers checkout. Configure
with the following command in place of the default configure step:

```sh
CC=clang CXX=clang++ cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE:STRING= -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld \
    -DPS3RECOMP_VULKAN_INCLUDE_DIR="$VK_HEADERS"
```

The header directory must contain `vulkan/vulkan.h`, not just the file
`vulkan.h`. The driver and Vulkan loader are still required at runtime.

### CPU options

Linux records Vulkan colour feedback copies with the draw batch. Use
`PS3RECOMP_VK_BATCH_FEEDBACK=0` for synchronous snapshots or `2` to join
the producer but wait before returning the snapshot.

Linux uses `PS3_K3_GFX_LIFTS=1855`. Set `PS3_K3_GFX_LIFTS=1823` to
restore the previous WWS set. `-DK3_OPT_RSX_PROGRAMS=OFF` restores the
previous shader analysis flags in builds without a CMake build type.
`PS3_RSX_VECTOR_FP16=0` selects scalar
linear FP16 texture decoding. `PS3_RSX_DIRECT_TEXTURE_UPLOAD=0` restores
the intermediate CPU copy for ordinary Vulkan texture uploads.

Linux Vulkan defaults to `PS3_K3_REPORT_BATCH=1`: queue up to
eight eligible MAIN visibility reports, then wait for GPU completion
and publish them in FIFO order. Set `PS3_K3_REPORT_BATCH=0` to wait at
each report. Report timing and all consumers are not fully verified.

The default build uses SSE4.1 in SPU translation units. On a native Ryzen 5
5600G build, CMake also selects Zen 3 for certain post-processing and geometry
jobs. With geometry tuning enabled, `-DK3_ZEN3_PB=OFF` restores the
reference compiler flags for the PB.Geometry producer alone.
`-DK3_PB_SELECTORS=OFF` keeps Zen 3 tuning but restores the original
ROTQBY and CWD helpers for that producer. Use
`-DK3_GFX_BYTES=OFF` to disable SIMD byte moves for WWS 01104A00,
`-DK3_GFX_CC280=OFF` for the original byte moves and interpolation
in WWS 011CC280, or
`PS3_K3_SKIN_CONVERT=0` at runtime for the reference Skinning conversions.
Disable both `-DK3_ZEN3_POST=OFF` and `-DK3_ZEN3_GEOMETRY=OFF` for the
non-Zen-specific path. Do not transfer a `-march=znver3` binary to an
incompatible machine. No minimum CPU or RAM specification has been validated.

Keep `CMAKE_BUILD_TYPE` empty to reproduce the per-file optimization settings.
`K3_SPU_TRACE_GATE` groups inactive SPU diagnostics behind one check per
instruction. Set `-DK3_SPU_TRACE_GATE=OFF` for separate checks; the default
still supports interpreter statistics, tracing and instruction limits.
`K3_SPU_DECODE_ON_USE` and `K3_SPU_REJOIN_LIMIT` default to `ON`; each has an
`OFF` reference. `K3_OPT_SPU_DRAIN` defaults to `ON` for fresh configurations;
use `cmake -S . -B build -U K3_OPT_SPU_DRAIN` to drop a cached override, or
`-DK3_OPT_SPU_DRAIN=OFF` for the unoptimized trampoline reference.
`K3_OPT_PPU_VM` and `K3_OPT_PPU_VMX` remain independent experiments.
Lower `--parallel` and `--jobs` if memory is tight.

## Running and troubleshooting

- **Missing boot progress:** check the disc root, archive size, ELF revision
  and `PARAM.SFO`. Use the no-video view for the known test route. That view
  is made of links; keep the original disc available at its original path.
- **Repeated startup or black screen:** if `cache.idx` and `cache.dat` keep
  reopening, run `env -u PS3_HDD1_ROOT ./scripts/run.sh .local/no-video`.
  The launcher creates a temporary HDD1 and removes it on normal exit.
  Existing HDD0 saves, shader caches and explicit HDD1 paths are separate.
- **No window:** the interactive path uses X11 or XWayland, SDL2 and a Vulkan
  driver. Check `DISPLAY` and the Vulkan device. Headless QA still uses Vulkan.
- **Slow first run:** translated shader and pipeline caches populate during use.
  `./scripts/run.sh --precompile-shaders` processes known cache records only.
  An empty catalog cannot predict which shaders the game will request.
- **Controller mapping:** pass `--controller-db /path/to/gamecontrollerdb.txt`
  with SDL2 `platform:Linux` entries. No automated input is required for normal use.
- **Crash during a fiber switch:** try `PS3_K3_GUARD_FIBERS=1` for diagnosis.
  This places guard pages at each end of the 8 MiB host stack. It has not
  established the cause of the observed allocator crash.

## Tests

CTest exercises Linux text profile validation and, on the tuned build,
post-processing loop equivalence. The following additional checks use local
generated data or the prepared SDK:

```sh
python3 tests/test_gfx_lifts.py "$DISC/PS3_GAME/USRDIR/EBOOT.elf"
python3 tests/test_dof.py
python3 tests/test_trio.py
(
    cd .local/ps3recomp
    CC=clang python3 tools/test_spu_decode_on_use.py
    CC=clang python3 tools/test_spu_interpreter_handoff.py
)
```

The specialized loop tests compile for Zen 3. Vulkan replay and residency
tests are developer tools; some require local captures or a separate standalone
SDK host build. Passing a kernel or renderer test does not certify a whole scene.
See [performance.md](performance.md) for the headless route and data interpretation.

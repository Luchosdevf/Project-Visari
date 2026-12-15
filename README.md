# Project Visari

**Early Proof of Concept · Linux x86-64 · Killzone 3 (BCUS98234, version 1.00)**

**Windows developers:** see [Windows via WSL2 and WSLg](docs/windows.md)
for the experimental `visari.cmd` launcher. It builds the Linux executable
inside WSL. Windows execution has not been verified on a Windows host.

Project Visari is an unofficial native PC recompilation of *Killzone 3*. It uses
[ps3recomp](https://github.com/sp00nznet/ps3recomp) to translate PowerPC and
selected SPU programs into native code. A patched runtime handles system calls,
interprets remaining SPU work and translates RSX commands to Vulkan.

The port has reached the main menu, the opening campaign and offline **Botzone**
on Corinth Highway (Warzone, eight Recruit bots). These are tested paths, not
full game coverage. The experimental **6i** profile averaged **20.08
presentation FPS** in a one-minute windowed campaign sample at 1280×720
on a Ryzen 5 5600G with integrated graphics. The HUD can count repeated
frames. See [performance and limitations](#performance-and-limitations).
Expect long pauses, rendering errors and possible crashes.
This is a research build, not a stable or playable release.

The repository contains the port, SDK changes, generation tools and tests. You
need your own matching game files to build and run it. No game executable, assets,
firmware, keys, translated game code or ready-to-run binary are provided.

## What works today

- **CPU:** 63,608 PPU functions across 75 C++ translation units, native stack
  switching for guest fibers, firmware import dispatch and title-specific SPURS queues.
- **SPU:** 17 of 22 embedded images register through the automatic pipeline.
  Five more use explicit code boundaries. The WWS manager, streamed overlays and
  interpreter cooperate through local-store residency, DMA and reservation tracking.
- **Graphics:** a custom RSX FIFO consumer, Vulkan guest shader translation,
  persistent caches, texture pooling, batched draws and compute-based R16 conversion.
  The 1280×720 path publishes big-endian R32F depth data to the SPUs before
  label release, correcting excessive blur. The Linux launcher selects Vulkan
  FXAA at 720p. Use `--aa mlaa` to restore the original filter.
- **Audio:** the runtime implements Cell Audio output through SDL2. Audio
  synchronization throughout the game has not been verified.
- **Input:** SDL2 hot-plug, stable controller ports, analog sticks and triggers,
  and rumble. An Xbox 360 controller has been tested.
- **Diagnostics:** isolated headless captures, per-stage FIFO and Vulkan timings,
  SPU workload traces, CPU samples and Linux page-fault correlation.

## Build

The Linux x86-64 build uses Clang/Clang++, LLD, Ninja, CMake,
Python 3, Git, SDL2, Cairo, pkg-config, X11, Vulkan headers and loader, a Vulkan driver,
and glslang with its CMake package and `glslangValidator`. On CachyOS/Arch the
corresponding packages include:

```sh
sudo pacman -S --needed base-devel git clang lld cmake ninja python \
    sdl2-compat cairo pkgconf libx11 vulkan-headers vulkan-icd-loader glslang
```

The test system uses `vulkan-radeon` (RADV). Use the driver for your own GPU.
Optional: install `xxhash` (libxxhash ≥0.8.0) before configuring to accelerate
full texture checks. `PS3_RSX_XXH3=0` selects the reference hash.
The build scripts check tool versions during configuration.

Clone the repository, then set `DISC` to the directory **containing**
`PS3_GAME`. The generator checks the SHA-256 of your already-readable
`PS3_GAME/USRDIR/EBOOT.elf` before writing any translations. Runtime also needs
the disc tree, including `PARAM.SFO` and the complete, joined
`PS3_GAME/USRDIR/data_ps3.psarc`.

```sh
git clone https://github.com/Luchosdevf/Project-Visari.git
cd Project-Visari
export DISC="/absolute/path/to/your/disc"
python3 tools/prepare_sdk.py
python3 tools/generate.py "$DISC/PS3_GAME/USRDIR/EBOOT.elf" --jobs 4
CC=clang CXX=clang++ cmake -S . -B build -G Ninja \
    -DCMAKE_BUILD_TYPE:STRING= -DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld
cmake --build build --parallel 4
ctest --test-dir build --output-on-failure
```

The first step fetches a pinned SDK revision. For an offline checkout use
`python3 tools/prepare_sdk.py --from-git /path/to/ps3recomp` **instead**.
Both generation steps require fresh output directories. An empty CMake build
type is intentional: optimization is selected per translation unit.
See [Building and regeneration](docs/build.md) for the exact input fingerprint,
non-system Vulkan headers, CPU options and troubleshooting.

## Run

The verified campaign route uses a separate disc view without Bink movies.
Create it once. The view links to the original files and keeps subtitles.

```sh
python3 tools/disc_view.py "$DISC" .local/no-video
./scripts/run.sh .local/no-video
```

Use `./scripts/run.sh "$DISC"` to investigate the full disc path. Cinematics
can block progress. The launcher defaults to X11, Vulkan, FXAA and the custom
FIFO. Run `./scripts/run.sh --help` for the legacy FIFO, AA selection and
SDL2 controller mapping options. Interactive input is manual.

Saves persist in `.local/hdd0`. The launcher creates a fresh temporary HDD1
for FIOS on each run to avoid a black screen when reopening stale cache files.
An explicit `PS3_HDD1_ROOT` is used as supplied and is never cleaned by the launcher.

Interactive startup shows the number of shader records processed, including
cache hits, out of the known catalog. Press **Esc** to exit during preparation.
Use **F3** in the game window to toggle the performance overlay, or launch
with `PS3_K3_HUD=0` to start with it hidden. The overlay measures Vulkan
window presentation cadence and frame times, process CPU as a share of all
logical CPUs, and device-wide GPU busy where Linux exposes it. Repeated
boot presents can count even when the game has not yet produced a new flip.
Headless captures and `--precompile-shaders` do not open either interface.

Press **F4** to compare the depth-of-field gather radius at **100%** (original),
**50%** and **0%** while keeping the camera still. The overlay shows the
selection. This diagnostic resets at startup and does not disable motion
blur, AA, scene upsampling or the rest of the post-processing chain.

The shader cache lives in `build/spirv-cache/`. Keep saves separate from QA.

### Experimental renderer profiles

After creating the no-video view, run `./scripts/native.sh 6i` to try the
[cumulative renderer and SPU optimizations](docs/native-renderer.md).
Use `./scripts/native.sh 6h` for the previous FIFO cadence or
`./scripts/native.sh 0` for the reference path. Without an argument the
script selects level 5. The standard `run.sh` launcher does not select 6i.

The benchmark build used the Ryzen 5 5600G defaults plus
`-DK3_POST_COMPUTE=ON` at CMake configuration time. That experimental
option requires Vulkan and Zen 3 post-processing support. See the
[build notes](docs/build.md) before enabling CPU-specific options.

## Test environment

This is the development machine, **not a minimum specification**.

| Component | Tested configuration |
| --- | --- |
| OS | CachyOS Linux x86-64 |
| CPU | AMD Ryzen 5 5600G, 6 cores / 12 threads (Zen 3) |
| Memory | 16 GB installed, shared with integrated graphics |
| GPU | Integrated AMD Radeon Graphics (Cezanne/Vega), PCI `1002:1638` |
| Graphics stack | Mesa RADV, device reported as `RENOIR`, Vulkan 1.4.363 |
| Toolchain | Clang/LLD 23.1.5, CMake 4.5.1, Ninja 1.13.2, Python 3.14.10 |

## Performance and limitations

The [interactive samples](docs/performance.md#interactive-campaign-and-botzone)
use the Vulkan HUD at 1280×720 and 100% DoF. The 6i run used FXAA and
manual input. The 1,205 measured intervals include one 1.15 s pause.
The routes and builds
differ, so the historical rows are context rather than an A/B test.

| Route | Duration | Presentation FPS | Mean / p95 / p99 (ms) | Longest interval |
| --- | ---: | ---: | ---: | ---: |
| Campaign (6i) | 60.01 s | **20.08** | 49.80 / 100.88 / 108.58 | 1.15 s |
| Campaign (historical) | 61.00 s | 11.54 | 86.65 / 168.61 / 220.44 | 1.90 s |
| Botzone (historical) | 60.06 s | 10.49 | 95.34 / 207.43 / 370.29 | 0.93 s |

### What changed

These are separate measurements on the development machine. They
cover different parts of a frame and cannot be added together.

| Change | Measured impact |
| --- | --- |
| Batch up to eight geometry reports after GPU completion | Campaign throughput rose from 8.797 to 9.296 RSX flips/s |
| Vectorize FP16 uploads, stage textures directly and run more SPU jobs natively | Campaign throughput rose from 9.334 to 9.889 RSX flips/s |
| Fuse vertex index processing in the hybrid renderer | Vertex preparation fell from 11.90 to 8.37 ms per interval |
| Group arithmetic checks in two Skinning loops (6h) | Captured loops took 13–14% less CPU time per call |
| Check for FIFO work every 2 ms after boot (6i) | Campaign p95 fell from 110.11 to 107.23 ms in paired headless tests |

Level 6c also added Vulkan visibility queries for light sources. This
removed flares on the floor and characters in the tested opening scene.
Some clothing still appeared darker in a later manual test.
See [renderer experiments](docs/native-renderer.md) for comparisons,
fallbacks and remaining visual issues.

### Headless measurements

These warm-cache captures count **decoded RSX flips**, not displayed FPS.
The 6i sample covers 240 intervals; the historical samples cover 100 each.
They are different workloads, not a controlled speedup comparison.

| Route | RSX flips/s | Mean / p95 / p99 (ms) | FIFO thread CPU (ms/interval) | GPU command buffers (ms/interval) |
| --- | ---: | ---: | ---: | ---: |
| Campaign (6i, FXAA) | 11.497 | 86.98 / 107.89 / 112.24 | 43.93 | 17.69 |
| Campaign (historical) | 7.429 | 134.61 / 160.97 / 167.46 | 71.31 | 20.06 |
| Botzone (historical) | 6.962 | 143.63 / 163.61 / 167.08 | 62.32 | 13.20 |

CPU and GPU work overlap. Campaign depth packing fell from 7.05 to 3.76 ms
with AVX2 in one comparison. A separate change reduced full texture checking
from 6.13 to 3.71 ms for 43.89 MiB per interval. Botzone spawn locations,
objectives and draw counts vary. See the [measurement log](docs/performance.md)
and [post-processing analysis](docs/post-processing.md) for reference runs.

### Known limitations

- CPU time in the command consumer, SPU work, delayed FIFO publication,
  depth readback and fence waits dominate the current frame budget.
- Multi-second stalls have occurred. Page faults and blocked filesystem I/O
  coincide with some stalls; a single cause has not been established.
- An interactive crash in `malloc` during a fiber transition remains unresolved.
  Guarded QA stacks are a diagnostic aid.
- An unresolved indirect PPU call to `0x00C7339C` was logged in a manually
  closed session. One Botzone run reached deployment but recorded no flips
  in the measurement window. Neither observation establishes a cause.
- Full campaign coverage, sustained movement, checkpoint reloads and visual
  equivalence across scenes have not been established. The no-video route does
  not validate cinematic playback.

## Roadmap

1. Reproduce long stalls and the fiber crash with matching executable symbols.
2. Move measured hot SPU interpreter loops to native kernels, preserving
   local-store contents, live registers, floating-point behavior and DMA order.
3. Reduce work on the actual FIFO dependency path and validate readback changes
   against reference pixels, guest memory and synchronization.
4. Improve frame-time consistency toward 33.33 ms, then assess the 16.67 ms target.
5. Extend interactive validation to sustained movement, camera control, checkpoint
   reloads and additional scenes on the full disc.

## Repository guide

| Path | Contents |
| --- | --- |
| `src/` | Linux runner, fibers, queues and prewarming |
| `src/policy/`, `src/hooks/` | Native CPU/compute kernels, registrations and verified lift edits |
| `sdk/` | Pinned SDK changes, new runtime files and upstream license |
| `tools/`, `scripts/` | Local source generation, disc view and launcher |
| `cmake/`, `CMakeLists.txt` | Runtime, policy and executable build rules |
| `tests/`, `profiling/` | Differential tests and headless measurement tools |
| `docs/` | [Build](docs/build.md), [architecture](docs/architecture.md), [performance](docs/performance.md) |
| [`AGENTS.md`](AGENTS.md) | Reproducible profiling, acceptance criteria and publication checks |

## Attribution and independence

Project Visari is an independent, unofficial project. It is not affiliated
with, authorized by, sponsored by or endorsed by Sony Interactive Entertainment,
Sony or Guerrilla Games. *Killzone* and *Killzone 3* and all associated game
content and trademarks belong to their respective owners.

The runtime and boot scaffold are based on ps3recomp, copyright © 2026
Ned Heller / sp00nznet. See the [upstream MIT license](sdk/LICENSE.ps3recomp)
and [SDK integration notes](sdk/README.md). That license does not cover the game.

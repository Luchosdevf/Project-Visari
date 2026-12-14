# Post-processing on Linux

## Guest row producers (base `8e37a72`)

`profiling/post_edges.py CAPTURE 12 --coverage --writers` also follows
non-post SPU PUTs, NV0039, atomics and guest colour/depth rows, including
pre-marker writes. Replaying `fxaa-dma` recovered 287,232 previously
unclassified DoF bytes. The original mode reproduced 25,785,856 unknown
bytes. `rep-post` added row tracing with the same address range, FXAA
and `SPU_INTERP_STATS=1`. Of DoF's whole GETs, 24,523,776 bytes followed
colour publication, 22,423,680 Upsample and 10,728,320 Motion Blur;
1,007,312 remained unknown and 48,256 mixed. Motion Blur consumed
17,134,208 bytes last tagged colour. Upsample consumed 42,624,000 last
tagged NV0039. These are repeated reads. Colour includes R32F surfaces;
tags do not prove producer identity across overlapping writes or exclude
other readers. Preserve guest publication. Diagnostic only: 12 intervals,
136.60/156.88/156.88 ms, 7.320 flips/s, zero lost events.

## Whole GET attribution (base `27887d2`)

Use `PS3_FTRACE_MEMORY=12910400:13800000` with `campaign.py --launcher-aa
--tmp-hdd1 --cpu -n 12` for short dependency captures. Run
`python3 profiling/post_edges.py build/captures/fxaa-dma 12 --coverage`.
The first attempt rejected `-n 12` before launch; the runner now accepts it.
The existing `chain-dma` reference still reports 10,812,544 bytes from
motion to DoF, including 10,804,480 in single-signature GETs.

In `fxaa-dma`, of 59,688,768 observed in-range DoF GET bytes, entire GETs
tagged Motion Blur accounted for 10,729,472 (17.98%), Upsample 22,446,656
(37.61%) and unknown 25,785,856 (43.20%). Mixed GETs covered 40,192 bytes.
These are repeated accesses, not unique bytes. A tag is the last observed
completed producer signature at GET entry, not a job ID, proof of exclusive
ownership or a guarantee against overlapping writes. Keep CPU publication.
Next identify untagged writers before attempting resident handoff.

Diagnostic only (memory tracing overhead): 12 intervals, 7.453 flips/s,
134.17/154.85/154.85 ms mean/p95/p99, max 154.85, low 6.46, 22 presents.
FIFO wall/CPU/link 98.48/65.44/31.33 ms (LightProbes 15.62, Skinning
15.37 ms of link waits); worker CPU/queue 823.14/128.52 ms, GPU 21.61 ms
and 20.7% busy, 1,299 draws, submit/fence/NV0039 7.41/29.88/1.53 ms.
No trace drops, major fault samples or ≥90 ms parks.

## Launcher AA and FIFO screening (base `a67e20a`)

The Linux launcher now requests Vulkan FXAA by default, retaining the
original MLAA fallback when FXAA cannot initialize. `--aa mlaa` selects
the original explicitly. `profiling/campaign.py` keeps MLAA as its
historical control; `--launcher-aa` removes any inherited AA override and
requires evidence of an actual filtered scene copy. An explicit
`PS3_K3_AA=fxaa` capture requires the same evidence. This does not establish
visual parity between the filters or certify every frame.

Warm isolated campaign, 40 headless intervals per run with CPU sampling.
Unless noted, paired series ran forward and then in reverse. No change
to Motion Blur, DoF radius, DMA or guest synchronization was retained.

* `fastpost-a/b/c`: FXAA control, guarded constant shuffles in motion
  5700 and DoF 5668, or direct fragment-length byte scan. Mean/p95/p99
  were 120.88/138.33/145.44, 126.31/145.93/158.36 and
  122.32/142.84/146.67 ms. Shuffles passed 2,560 GPR/LS checks and
  7M FP lanes. Motion/DoF CPU dropped from 19.37/16.31 to 18.64/16.18 ms,
  but total worker CPU rose from 713.67 to 754.24 ms. Removed. One major
  fault sample in a2 and four in c1. Byte scanning passed eight Vulkan
  scenes but did not show a sustained benefit.
* `fastfifo-a/b/c` (single pass): native, pipeline index, index + byte
  scan at 119.88/119.62/120.42 ms mean. Removed byte scanning.
* `texsnap-a/b/c`: native, pipeline index, index + per-draw texture
  decoding snapshot. Pipeline lookup fell from 7.73 to 7.50 to 6.98 ms,
  but mean/p95/p99 were 120.30/139.67/149.29, 121.72/142.67/150.26 and
  120.30/137.57/157.69 ms. `texsolo` BAAB isolated the snapshot:
  121.32/141.89/151.76 → 122.93/140.71/146.09 ms. Worker CPU rose from
  719.15 to 753.52 ms. Both paths passed eight exact Vulkan scenes.
  Removed the snapshot and left indexing off.
* `launcher-fxaa` after rebuilding without the trials: 8.260 flips/s,
  121.06/139.12/148.67 ms, maximum 148.67, 1% low 6.73. FIFO wall/CPU/link
  94.30/65.00/23.42 ms; submit/fence/NV0039 6.88/28.60/1.69 ms;
  1,305 draws, GPU 21.11 ms and 23.8% device busy. Worker CPU/queue
  712.86/64.41 ms, zero major fault samples, trace losses or ≥90 ms parks.
  2,560 motion and 3,840 DoF jobs, no MLAA jobs recorded. The longest
  interval included a 42.09 ms link wait attributed to skinning. CTest 3/3.

## AA selection and post grids (base `6667982`)

Use `./scripts/run.sh --aa fxaa .local/no-video` for the Vulkan
performance route. Keep `--aa mlaa` as the fidelity reference. FXAA is a
different filter on the 1280×720 pre-HUD scene, not a pixel-equivalent
implementation of MLAA. No higher internal resolution was tested.

`aaquick-mlaa/fxaa/fxaa2/mlaa2` used warm isolated campaign captures,
`--tmp-hdd1 --cpu -n 40`, setting `PS3_K3_AA` and removing the override
for the final reference. Both FXAA logs confirmed filtering. Each MLAA
run recorded 400 MLAA jobs versus none with FXAA. All four recorded
2,560 motion blur and 3,840 DoF jobs. No dropped samples, major fault
samples or ≥90 ms parks. Each row pools 80 headless intervals; the 1%
low and p99 each depend on one interval.

| Mode | Flips/s / low | Mean/p95/p99/max ms | Unlock | Worker CPU/queue | FIFO wall/CPU/link | Graphics/busy | Draws | Submit/fence/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| MLAA | 7.824/6.48 | 127.81/148.65/154.41/154.41 | 12.32 | 772.52/71.97 | 94.04/63.79/30.01 | 20.89/23.1% | 1306 | 7.12/29.40/1.28 |
| FXAA | 8.376/6.84 | 119.39/139.52/146.14/146.14 | 1.43 | 707.92/62.41 | 90.37/62.45/25.68 | 20.83/23.9% | 1304 | 6.76/27.58/1.48 |

Prioritize motion and DoF over further MLAA compute work. `grid-check`
tested asynchronous exact-input reuse, with zero hits at the 8,192 MLAA,
2,048 motion and 2,048 DoF probe milestones. Removed the cache. With
`K3_POST_COMPUTE=ON`, `PS3_K3_POST_VK=verify PS3_K3_POST_GRID=1` checks
one 16-job grid per eligible loop and retains native guest publication.
`grid-verified` matched all registers and LS bytes in 48 states (7938:
178 lanes, 5258: 1,484, 5830: 1,276). These are independent invocations,
not complete frames. Motion uses exact byte products for interior lanes
with guarded selectors. DoF normalizes a split 24×24-bit product.

Run `python3 tests/compute_replay.py --grid build/vk-loops` with and
without `--copies`. For eight captured states per dispatch, 100 timed
repetitions after warmup, resident/copies/copies/resident, mean µs:

| Loop | Native during copy trials | GPU + sync resident | GPU + sync + touched ranges |
| --- | ---: | ---: | ---: |
| 7938 | 39.55 | 72.10 | 90.65 |
| 5258 | 161.70 | 139.30 | 165.50 |
| 5830 | 177.25 | 166.50 | 203.30 |

CPU timing excludes fixture reset. Copy timing includes GPR upload,
output register initialization, LS reads and guest-visible output copies.
Dispatch recording and validation are outside the timer. The GPU advantage
for resident motion and DoF disappeared with transfers. Keep grids for
differential replay until inputs and downstream consumers can stay resident.

## Direct scene output and mapped input (base `bfd3776`)

The experimental 1280×720 upsample + blend path still needs the original
SPU publication for other guest readers. It is not a replacement for MLAA,
motion blur or DoF. The existing dispatch covers all 96 tiles together.
`PS3_K3_SCENE_DIRECT=1` writes the composed result to the sampled image
through an identity storage view, avoiding a 3,686,400-byte GPU copy.
`PS3_K3_SCENE_MAPPED=1` additionally rotates a coherent producer buffer
with a fence-retired batch slot, avoiding a 4,768,128-byte host copy
after initialization. The producer retains its buffer on a rejected
snapshot. Original input gathering, full byte comparison, guest PUTs
and Unlock remain in place. Both additions are off by default.

```sh
PS3_K3_SCENE_COMPUTE=verify PS3_K3_SCENE_DIRECT=1 PS3_K3_SCENE_MAPPED=1 \
  python3 profiling/campaign.py build/captures/scene-check \
  --qa .local/qa --prime build/bot-nav/spirv --tmp-hdd1 --cpu -n 40
```

Use `PS3_K3_SCENE_COMPUTE=1` for timings, `=0` for native. The standalone
`python3 tests/test_vk_residency.py build --scene` verified 24 synthetic
images across three paths and two byte orders. `directscene-verify` and
`mappedscene-verify` each logged at least 64 exact scene readbacks. CTest
passed 3/3. Discarded `directscene-ref`: relinking invalidated CPU maps.
Initial 40-interval screens `directscene-native/a/b` (native/buffer/direct)
averaged 127.29/127.35/129.19 ms; direct output alone did not improve time.

`mappedscene-b/a/a2/b2` compared direct output with mapped input off (a)
and on (b), 40 warm headless intervals each, same executable. Times in ms
per flip. Scene measures FIFO-side preparation, not GPU shader duration.

| Mode | Flips/s / low | Mean/p95/p99/max | Scene / Upsample CPU | Unlock | Worker CPU/queue | FIFO wall/CPU/link | Graphics/busy | Draws | Submit/fence/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| a | 7.787/6.10 | 128.42/147.08/164.05/164.05 | 0.568/11.86 | 13.03 | 770.46/78.60 | 93.77/64.15/30.56 | 21.08/23.2% | 1308 | 7.07/29.09/1.25 |
| b | 7.825/6.64 | 127.79/142.83/150.68/150.68 | 0.215/11.44 | 12.17 | 765.13/69.54 | 94.64/64.75/29.28 | 21.30/23.1% | 1305 | 7.11/29.37/1.34 |

No dropped samples, major fault samples or ≥90 ms parks in the paired
windows. Preparation fell in both pairs, but graphics and fence time
increased slightly. This does not demonstrate a win over native execution.

## Fast screening and repeated rows (base `a49ac85`)

Run `python3 tests/compute_replay.py --quick build/vk-loops horizontal_blur vertical_blur`
to check one captured state per available loop against both Vulkan and
native execution without booting the game. Missing loops are reported.
Dispatch timings include synchronization but exclude host copies. This
screen cannot validate inter-job reuse, multi-row state or frame pacing.
Drop `--quick` for full replay. Use a warm 40-interval campaign for
integration screening before scheduling longer reversed pairs or Botzone.

With the compute build, `PS3_K3_BLUR_REPEAT=verify` checks identical
interior input windows against native row outputs. `=1` copies repeated
rows after eight checks per site. The first five and last four rows run
natively. Default off; unset both `PS3_K3_POST_VK` and
`PS3_K3_BLUR_REPEAT` for the reference. `blurrepeat-check` and
`blurrepeat-bot` (40 intervals each) reported no row mismatch, covering
six sites in campaign and all eight in Botzone.

Warm campaign with isolated HDDs, CPU sampling, same shader seed. Each
series ran forward and then in reverse. H/V are worker CPU ms per flip.

| Series / mode | Intervals | Flips/s / low | Mean/p95/p99/max ms | H/V | Unlock |
| --- | ---: | ---: | ---: | ---: | ---: |
| blurflat-a native | 200 | 7.530/5.93 | 132.79/157.71/165.16/169.50 | 2.34/3.24 | 23.93 |
| blurflat-b repeat | 200 | 7.573/5.85 | 132.05/161.31/168.44/172.53 | 2.08/2.66 | 22.96 |
| blurflat-c repeat + paired | 200 | 7.567/5.72 | 132.16/161.98/171.45/175.69 | 2.76/2.40 | 23.64 |
| blurgroup-a native | 300 | 7.690/5.80 | 130.03/154.86/168.91/176.19 | 2.34/3.20 | 30.21 |
| blurgroup-b repeat | 300 | 7.622/5.66 | 131.20/159.09/168.57/185.49 | 2.13/2.69 | 29.68 |
| blurgroup-c repeat + pairs of two | 300 | 7.611/5.53 | 131.38/159.34/170.50/186.19 | 2.58/2.73 | 30.31 |
| blurgroup-d repeat + pairs of four | 300 | 7.648/5.79 | 130.76/160.10/171.68/173.90 | 2.44/2.92 | 30.41 |

Grouping delayed publication: only 195 and 215 of the first 2,048
requests reused output in the four-way runs. Removed grouping after
`blurgroup-test` (40 Botzone intervals) and the campaign comparison.
Repeated rows saved local CPU but did not consistently improve frame time.

`blurplay` used the same A/B/C modes as `blurflat` in offline Botzone,
100 intervals per run, ABCCBA. All six route images showed deployment,
but viewpoints differed and draws ranged from 1,016 to 1,571 per flip.
Treat these as coverage, not evidence for promotion.

| Mode | Flips/s / low | Mean/p95/p99/max ms | H/V CPU | Worker CPU/queue | FIFO wall/CPU/link | Graphics/busy | Submit/fence/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| a | 7.428/1.60 | 134.62/151.82/188.95/1054.57 | 2.12/3.01 | 689.38/12.24 | 51.99/40.95/77.70 | 9.93/12.7% | 2.59/10.94/1.27 |
| b | 7.374/3.32 | 135.60/159.81/199.28/366.20 | 1.83/2.30 | 722.33/13.03 | 58.43/47.04/72.30 | 10.18/13.3% | 2.73/11.21/1.32 |
| c | 7.400/1.64 | 135.13/150.21/181.36/928.60 | 1.95/1.77 | 661.57/10.53 | 48.19/37.56/82.09 | 9.62/13.4% | 2.42/10.60/1.25 |

The longest intervals in a1 and c2 included 957.84 and 851.98 ms
of link wait with unidentified writers and no major fault delta.
The eight-loop quick blur replay passed in 1.96 s. Eight other quick
checks passed across MLAA, motion and DoF; this fixture directory lacked
motion 5370 and DoF 5390. Individual synchronous dispatches exceeded
native time in all 16 samples, even before copies.

## Asynchronous paired blur

Use `PS3_K3_POST_VK=verify-blur PS3_K3_BLUR_CHAIN=1` for differential
testing or `PS3_K3_POST_VK=blur PS3_K3_BLUR_CHAIN=1` for publication.
Do not restrict the effect: the path needs both directions. The default
is off. A horizontal job submits two dispatches in one command buffer
with a compute-to-compute barrier, using one of 12 private storage slots.
Vertical reads the horizontal output directly. The SPU still publishes
the horizontal result independently; other readers may need it.

The first vertical job teaches the backend the layout, constants and
specialization. Later vertical jobs check the fence with zero timeout,
compare the full central input and relevant parameters, and consume only
the interior rows. Four rows at either end remain on the host for neighbor
samples, read-ahead and register reconstruction. An unavailable or stale
slot falls back to native execution. Verification compares the final
register file and complete output tile with the native path, retaining
the latter. A mismatch disables that hook. An earlier experiment racing
CPU rows against a same-job dispatch avoided just 4,264 of 112,448 rows.

`blurchain-check3` matched 997 of the first 2,048 vertical requests reaching
the backend in campaign and `blurchain-bot` 8,839 of 16,384 in Botzone,
without a reported mismatch. These counts include warmup; a busy backend
can decline a request before counting it. `blurpair` campaign ABBA (two
100-interval runs per mode) used the same isolated warm setup as below:

| Variant | Flips/s / low | Mean/p95/p99/max ms | H/V CPU | Unlock | Worker CPU/queue | FIFO wall/CPU/link | Graphics/busy | Draws | Submit/fence/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| a native | 7.477/5.83 | 133.74/159.83/168.47/174.21 | 2.38/3.26 | 24.06 | 804.53/53.26 | 96.24/69.46/33.72 | 20.14/23.2% | 1520 | 7.44/26.79/1.34 |
| b paired | 7.476/5.78 | 133.76/160.63/170.83/173.14 | 3.30/2.70 | 25.54 | 804.96/51.57 | 95.97/69.31/34.08 | 20.18/25.1% | 1520 | 7.55/26.72/1.27 |

No trace losses or ≥90 ms parks. The gain in vertical worker time was
smaller than the additional cost at the horizontal producer.

## Whole-tile horizontal and vertical blur

With `K3_ZEN3_POST` and `K3_POST_COMPUTE` enabled, use
`PS3_K3_POST_VK=verify-blur` to compare each accepted tile with the CPU
or `PS3_K3_POST_VK=blur` to publish after eight matches per call site.
`PS3_K3_POST_EFFECT=vertical_blur` or `horizontal_blur` restricts the test.
These modes leave the other effects on their native paths.

All eight blur loops use a flattened row × iteration grid. The host
uploads one register snapshot, constant tables and a padded input range.
The shader reconstructs row arguments and runs the lifted row prologue;
only the last lane exports registers. The host advances the outer pointers
and counter in all four lanes. The original caller handles the exit test.
Reject overlapping inputs/outputs, wrapping LS ranges and unsupported
layouts. A busy queue leaves the entire tile with the CPU. Verification
compares the complete 2 KiB register file and 256 KiB LS against repeated
native row execution. The two directions still have separate guest DMA
boundaries. No cross-job residency is assumed.

### Headless campaign, Ryzen 5600G / RADV RENOIR

Warm isolated runs with `--tmp-hdd1 -n 100 --cpu`. Each row pools two runs.
The first prototype (`blurrows`, ABBA) uploaded one register bank per row:
134.05 → 136.07 ms. The shader-prologue version below used ABBA for
`blurgrid` and BAAB for `blurvertical`. `a` is CPU, `b` is GPU eligible.
All eight paths published in each combined B run. No trace or CPU losses
or ≥90 ms parks in these campaign samples. Times in ms per flip; graphics
timestamps exclude the private queue, and GPU busy is device-wide.

| Route | Flips/s / low | Mean/p95/p99/max | Worker CPU/queue | Unlock | FIFO wall/CPU/link | Graphics/busy | Draws | Submit/fence/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| blurgrid-a | 7.448/5.63 | 134.27/163.17/174.66/180.68 | 797.75/52.00 | 24.28 | 96.08/69.49/34.67 | 20.04/23.2% | 1521 | 7.49/26.77/1.32 |
| blurgrid-b | 7.368/5.67 | 135.72/159.17/173.04/177.25 | 791.65/46.57 | 28.72 | 97.16/70.58/34.77 | 20.07/24.5% | 1521 | 7.59/26.78/1.40 |
| blurvertical-a | 7.569/5.59 | 132.12/160.75/170.91/182.66 | 786.20/49.07 | 23.69 | 95.58/69.08/32.36 | 19.97/23.5% | 1520 | 7.49/26.63/1.29 |
| blurvertical-b | 7.515/5.87 | 133.06/157.67/164.89/171.98 | 781.24/48.96 | 26.90 | 94.93/68.50/34.27 | 19.98/24.4% | 1519 | 7.46/26.81/1.28 |

Vertical-only CPU inside the effect fell from 3.31 to 3.14 ms, but the
Unlock wait grew by 3.21 ms. Keep the experiment off by default. The
40-interval `blurgrid-bot` verification covered all eight paths with no
reported mismatch, but included a 396.25 ms maximum and one park ≥250 ms.
The offline replay separately passed 64 single-row comparisons.

## Fused Upsample and layer composition

With `K3_ZEN3_POST` and `K3_POST_COMPUTE` enabled, set `PS3_K3_CHAIN=1`
and `PS3_K3_UPSAMPLE_VK=verify` to check the 160×60 RGBA8 path. Use
`PS3_K3_UPSAMPLE_VK=1` to publish after eight matches per blend type.
Leave the other compute experiments off. The default remains native.

One dispatch performs the padded 2× filter and either saturating addition
or alpha-weighted addition. The blend consumes the filtered value directly
in registers. The host still needs both outputs: the lifted caller can
return to the scheduler between operations. Before using a cached blend,
check the context, layout, operation and both full input byte sequences.
Keep the lifted last row pair and blend tail for register state. Queue
contention falls back to the native job. This is one fence per accepted
tile, not a resident frame graph.

`chain-check` logged at least 2,048 alpha and 512 additive comparisons
without mismatch. `chain-bot` published both variants (40 intervals,
7.129 flips/s, mean/p95/p99 140.28/164.86/171.76 ms, low 5.82).
Campaign ABBA, 100 intervals per run, same binary and warm isolated route:

| Mode | Flips/s / low | Mean/p95/p99/max ms | Upsample CPU / Unlock | Worker CPU/queue | FIFO wall/CPU/link | Graphics ms / busy | Draws | Submit/fence/NV0039 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| chain-a CPU | 7.369/5.59 | 135.71/161.22/175.36/179.48 | 11.31/22.77 | 797.24/63.90 | 100.48/72.48/31.49 | 20.42/23.8% | 1523 | 7.68/27.74/1.36 |
| chain-b fused | 7.337/5.58 | 136.29/168.36/174.77/181.84 | 13.05/24.65 | 806.25/60.08 | 100.84/73.21/31.70 | 20.38/24.1% | 1521 | 7.64/27.55/1.45 |

No recorded parks ≥90 ms or trace losses. The mean difference is within
run-to-run variation; both fused runs increased Upsample CPU and Unlock.

For inter-job dependencies use `PS3_FTRACE_MEMORY=12910400:13800000`
on a separate 40-interval capture, then run
`python3 profiling/post_edges.py build/captures/chain-dma 12`.
In those 12 intervals, observed GET bytes following tagged PUTs included
42,201,600 MLAA → Upsample, 22,358,720 Upsample → DoF, 10,812,544 Motion
Blur → DoF, 11,624,832 Horizontal → Vertical and 2,905,408 Vertical →
Horizontal. These are repeated accesses across address reuse. They do
not establish unique surfaces, order within a frame, concurrent write
ownership or absence of PPU readers. Guest publication remains required.

## Experimental Vulkan post loops

Build with `-DK3_ZEN3_POST=ON -DK3_POST_COMPUTE=ON`. Both the additional
build option and runtime switch default off. Use the same private inputs
and isolated HDDs as in the [performance guide](performance.md).

```sh
PS3_K3_POST_VK=verify PS3_K3_MLAA_KERNEL=3 python3 profiling/campaign.py \
  build/captures/check-post --qa .local/qa --prime build/bot-nav/spirv --tmp-hdd1 -n 100 --cpu
```

`verify` compares up to eight completed submissions per hook against the
native path and retains CPU output. Look for `[post-vk]` records, including
`mismatch`; missing records are not coverage. `PS3_K3_POST_VK=1` allows GPU
publication after eight successful checks at the hook. A mismatch disables
that hook. `PS3_K3_POST_MIN` is the minimum iteration count (128, or 1 to
try all parallel kernels). `PS3_K3_POST_EFFECT` optionally selects one of
`mlaa`, `motion_blur`, `depth_of_field`, `horizontal_blur`, `vertical_blur`,
`upsample`. CPU fallback applies on contention, unrecognized layouts,
changed selectors, unavailable dedicated queues or missing shaderInt64.

The generator produces 20 private SPIR-V modules from the local lift.
Thirteen loops have parallel implementations: MLAA 7938, motion 5258,
DoF 5830, both Upsample loops and four loops per blur direction. Remaining
loops are sequential verification kernels only. These are parts of jobs,
not a replacement for the whole effects chain. The 64-wide kernels
reconstruct pipelined register inputs with a backward slice. Separate
input and output buffers prevent in-place MLAA stores racing lookahead
loads. Only the last invocation publishes registers. The host checks
affine LS ranges and copies the input and output spans; guest DMA,
notifications, labels and Unlock stay with the original owner. A fence
still blocks the submitting worker for every accepted loop.

Dynamic byte selection failed differential checks on RADV. Specializing
on the full selector vectors and checking them before reuse passed 144
offline GPR/LS comparisons over 18 loops, plus live Botzone checks covering
19 distinct loops (`vkspan-bot`, 40 intervals, 132.34/142.83/146.16 ms,
7.556 flips/s, 6.84 low). No real motion 5370 input was observed. Replay
with `python3 tests/compute_replay.py DIR mlaa motion_blur depth_of_field
horizontal_blur vertical_blur` and separately `python3 tests/compute_replay.py
OTHER_DIR upsample` (DoF and Upsample share the fixture prefix 5668).
This checks kernel state, not full-frame parity.

### Campaign decision

Ryzen 5600G / RADV RENOIR, isolated warm headless route above. `vkspan`
order a1/b1/c1/c2/b2/a2; `vkmotion` b1/a1/a2/b2. Each row pools 2 × 100
intervals. Times in ms/interval; CPU sums overlapping threads. GPU timestamps
cover the instrumented graphics buffers, not the separate compute queue.

| Variant | Flips/s / low | Mean/p95/p99/max | Worker CPU/queue | Unlock | FIFO wall/CPU/link | GPU/busy | Draws | Submit/fence/NV0039 | Parks ≥90 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| vkspan-a CPU | 7.574/5.93 | 132.02/157.91/165.95/171.24 | 780.63/48.82 | 22.65 | 97.17/70.79/31.14 | 20.04/23.5% | 1522 | 7.48/26.52/1.29 | 0 |
| vkspan-b ≥128 | 7.262/5.80 | 137.70/164.44/171.00/173.26 | 791.85/44.91 | 29.71 | 98.12/70.98/35.65 | 19.83/25.9% | 1520 | 7.62/27.22/1.31 | 0 |
| vkspan-c ≥1 | 4.444/3.68 | 225.00/246.47/260.19/272.19 | 902.24/21.89 | 133.08 | 87.57/64.19/133.07 | 19.68/39.8% | 1522 | 6.89/24.17/1.20 | 200 |
| vkmotion-a CPU | 7.575/5.36 | 132.01/159.86/169.06/195.22 | 784.40/51.53 | 23.59 | 97.55/71.12/30.99 | 20.14/23.6% | 1518 | 7.45/26.69/1.32 | 0 |
| vkmotion-b motion only | 7.485/5.74 | 133.60/162.03/169.15/174.53 | 787.38/48.35 | 24.27 | 97.58/71.09/31.98 | 19.98/23.9% | 1523 | 7.53/26.60/1.27 | 0 |

No trace/CPU losses or parks ≥250 ms. Major fault totals by row: 3, 48,
47, 0, 12. All 13 parallel paths published in both C runs. Keep disabled:
worker CPU and Unlock waits increased. Even the independent synthetic
96-tile Upsample benchmark took 146.75 µs AVX2 vs 255.65 µs GPU with sync,
420.63 µs with copies. Investigate batching at the producer/consumer
boundary before removing the per-loop fences; preserving LS is required.

## Checking persistent scene blur

The renderer now publishes the 320×180 R32F depth-derived pass (MAIN
offset `0x01A1C000` in the captured campaign) before releasing the RSX
label. Previously the surface publication path only accepted RGBA8. The SPUs
read stale data, and the 640×360 effects layer obscured the 1280×720 scene.
R32F requires a byte swap per scalar, independent of the ARGB channel map.

In two diagnostic runs, at verified scene snapshots 60 and 140, the fraction
of half-resolution source pixels with alpha ≥253 went from 100% in both
samples to 28.1% and 9.9% respectively. These are separate runs, not
pixel-locked replays. A clean 720p campaign with the original DoF and MLAA
confirmed visible detail (40 intervals, 7.505 RSX flips/s, 133.24 ms mean,
155.21 ms p95, 167.92 ms p99, no dropped events). This is a correctness
check, not a speedup claim.

F4 cycles the radius used for the 36-tap depth-of-field gather. The setting
is latched once per job; allow a complete new frame after a change. Compare
the same static scene using distant geometry and close edges, not HUD text.
The default is 100%. At 50% the radius is shifted right by one; at 0% the
original zero-radius path selects the source pixels. Only the extracted
radius changes, not the stored alpha, the subsequent composition or DMA.
If disabling the gather makes no difference, inspect the intermediate
buffers, motion blur and upsampling before attributing the issue to DoF.

Eight archived campaign rows had the same input radius byte (75) in all
1,248 samples. These are adjacent startup samples, not evidence that an
entire multiplayer scene uses constant depth. `python3 tests/test_dof.py
<fixture-dir>/5248-*.ls` compares the lifted and SIMD gather at all three
settings and checks the zero-radius result against the source pixels.

## Unlock tail latency after SPU drain optimization

`c86d8df`, 5600G, warm no-video campaign, isolated HDD0, tmpfs capture and
HDD1, `--prime build/bot-nav/spirv --tmp-hdd1 --cpu -n 100`. Each row pools
two runs with `campaign_table.py --pool`; Unlock is attributed FIFO wait
per interval, not job duration. A/B order a1,b1,b2,a2 except `ebpost`
(b1,a1,a2,b2). No lost trace or CPU samples, major faults or FIFO parks
≥90 ms. Transfer byte counts unavailable.

| Capture prefix | Unlock ms | Mean/p95/p99/max ms | Flips/s / 1% low | FIFO CPU ms | GPU ms | Draws |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| unlock-a | 25.61 | 132.05/156.37/165.93/175.36 | 7.573 / 5.86 | 68.20 | 20.01 | 1523.3 |
| unlock-b | 23.91 | 131.73/156.50/164.24/168.92 | 7.592 / 5.97 | 69.29 | 20.01 | 1520.6 |
| jmpost-a | 26.13 | 132.60/159.05/165.20/167.48 | 7.541 / 6.00 | 68.60 | 20.00 | 1521.3 |
| jmpost-b | 24.81 | 135.32/161.36/170.60/173.13 | 7.390 / 5.81 | 71.26 | 20.03 | 1519.6 |
| ebpost-a | 25.44 | 132.57/158.32/173.53/184.24 | 7.543 / 5.59 | 68.72 | 19.95 | 1520.7 |
| ebpost-b | 25.51 | 133.45/157.52/164.61/169.27 | 7.494 / 5.94 | 70.04 | 19.99 | 1520.6 |

`unlock` varied `PS3_K3_POST_WAKE=0/1` alone. Median PUT completion to
resume fell from 2.056/2.080 to 0.019/0.018 ms. Both individual p99s rose
despite the improved pooled p99. Keep optional given the small throughput
change and added FIFO CPU. No change to the PUT or barrier.

`jmpost` compared SSE4.1 with `-march=znver3` for the six post WWS jobs
listed in `tests/test_gfx_lifts.py`; `ebpost` targeted only 0117EB00.
The latter reduced that job's CPU from 10.50/10.41 to 7.49/7.71 ms per
interval (1,200 jobs/run). Both experiments slowed the whole frame.
Reverted both; `ebpost-default` restored the original build (100 intervals,
135.31/161.02/169.65 ms, 7.391 flips/s, 5.55 low, Unlock 26.89 ms).
CTest 3/3; 22,752 leaf comparisons across 711 entries, not full scene parity.

`python3 profiling/post_dependency.py 100 build/captures/unlock-a1`
now ranks complete matched waits and reports stages for the longest 10%.
In a1/a2, 48.272/44.531 ms of 50.113/46.820 ms elapsed before selection.
Upsample accounted for 8.237/8.595 ms and MotionBlur 6.701/6.401 ms by
last dispatch, including gaps. Profile actual body execution and scheduling
in those windows before attributing that time to either kernel.

### Motion Blur and Upsample in the slowest waits

On `552bb23`, `post_dependency.py` now measures the union of traced body
spans per effect before selection in the same slowest 10% of matched links.
Effects can overlap. In `unlock-a1/a2` Motion Blur covered 5.803/5.846 ms
and Upsample 5.498/5.519 ms per slow link. No instrumented post body covered
16.155/15.150 ms. This includes uninstrumented work, not necessarily idle
workers. Next trace `01181E80` and `01188280`: together they were the last
dispatch during 4.240/4.317 ms of those gaps.

Same isolated warm route and flags as above, 100 intervals each in
a1/b1/b2/a2 order per experiment. Pooled raw intervals; CPU is aggregate
body time per interval for the effect under test. No lost samples, major
faults or ≥90 ms FIFO parks. Transfer byte counts unavailable.

| Prefix | CPU / Unlock ms | Mean/p95/p99/max ms | Flips/s / 1% low | FIFO CPU / GPU ms | Draws | Submit/fence/NV0039 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| motion-conv-a | 18.79 / 24.71 | 132.76/156.94/170.79/178.56 | 7.532 / 5.64 | 68.32 / 19.91 | 1521.6 | 7.33/27.16/1.32 |
| motion-conv-b | 17.62 / 24.83 | 133.78/160.90/175.92/187.44 | 7.475 / 5.41 | 69.75 / 19.97 | 1522.0 | 7.44/27.33/1.35 |
| upfix-a | 11.97 / 25.30 | 134.75/161.12/169.32/170.25 | 7.421 / 5.88 | 70.63 / 19.94 | 1521.5 | 7.57/27.83/1.38 |
| upfix-b | 10.89 / 24.39 | 133.40/157.84/170.72/180.65 | 7.496 / 5.62 | 69.36 / 19.85 | 1523.0 | 7.50/27.34/1.29 |

`motion-conv` isolated the existing AVX2 conversion path in Motion Blur
5258/5700 only (6,400 jobs/run). Both means worsened. Removed temporary
selector and rebuilt; CTest passed 3/3 before and after. `test_blurs.py
motion_blur` passed 7M FP lane and 1,536 GPR/LS comparisons.
`upfix-a1` ran restored defaults. `upfix-b` set `PS3_K3_UPSAMPLE_FIXED=1`
only (17,900 jobs/run). All 16 captured states matched in replay, but the
pooled 1% low worsened and b1 peaked at 180.65 ms. Keep opt-in.

### Measuring 01181E80 and 01188280 directly

On `361f221`, add stack/link-matched body spans for both jobs. The
100-interval `post2-inventory` recorded 800 and 600 bodies at 4.14 and
2.44 aggregate CPU ms/interval. Its 2,374 major faults preclude using
136.93/164.15/171.83 ms as a warm baseline. The slowest tenth of matched
Unlock waits still had 13.57 ms/link without an instrumented post body.

`-DK3_ZEN3_POST_81E80=ON` requires `K3_ZEN3_POST=ON` and enables experimental
row loops 4C68 and 54C8. The lifted initial test handles empty rows. Only the
channel-free back edges use the private LS kernels. Signed integer comparison
keys flush exponent zero and retain exponent 255. `PS3_K3_POST_81E80=0`
selects the lifted loops in the same Zen 3 object. Clear the build option
with `cmake -S . -B build -U K3_ZEN3_POST_81E80` to restore the SSE4.1 object.

Same isolated warm campaign route as above. `row81` ran a1,b1,b2,a2 at
100 intervals each, runtime switch 0 vs 1 within the Zen 3 build.
`rowbuild` ran b1,a1,a2,b2 at 150 each, SSE4.1 vs Zen 3 with kernels, no
runtime override. Percentiles pooled per variant. Body CPU and attributed
Unlock wait are ms/interval; coverage is union wall ms/matched link.

| Prefix | CPU / coverage / Unlock | Mean/p95/p99/max ms | Flips/s / low | FIFO CPU / GPU ms | Draws | Submit/fence/NV0039 ms | Major faults 1/2 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| row81-a | 2.85 / 0.955 / 25.20 | 136.72/163.20/178.89/188.47 | 7.314 / 5.44 | 71.64 / 20.20 | 1521.9 | 7.58/27.30/1.42 | 2/10 |
| row81-b | 1.04 / 0.390 / 24.59 | 135.50/159.53/172.86/175.14 | 7.380 / 5.73 | 72.07 / 20.25 | 1518.8 | 7.50/27.29/1.41 | 64/3 |
| rowbuild-a | 4.04 / 1.391 / 30.02 | 132.08/161.08/172.09/210.07 | 7.571 / 5.30 | 67.69 / 18.70 | 1423.1 | 6.76/24.52/1.44 | 9/3 |
| rowbuild-b | 1.05 / 0.431 / 30.02 | 132.87/160.21/170.28/176.32 | 7.526 / 5.76 | 68.82 / 18.64 | 1425.7 | 6.69/24.15/1.37 | 21/16 |

Keep off: body CPU fell in every pair but both build comparisons lost
throughput. Worst `rowbuild-a1` interval (#56) had a 33.13 ms Unlock wait
and no major fault. `row81-restored` (150, default) ran 130.34/158.62/166.01
ms, 7.672 flips/s, 5.87 low, 29.88 ms Unlock and zero major faults. No
lost trace/CPU samples or FIFO parks ≥90 ms. Transfer byte counts unavailable.
Next correlate Upsample dispatch gaps with worker scheduling and DMA.

CTest 3/3, 22,752 leaf comparisons, 9M lane comparisons and 1,024 synthetic
row checks (GPR, LS, MXCSR). For private replay, set `PS3_K3_CAPTURE_KERNELS`
to a fresh directory with the option enabled, then run
`K3_REPLAY_ROWS=/path/to/fixtures python3 tests/test_blurs.py k3_wws_01181e80`.
`row81-replay` (40 intervals, 7.710 flips/s, 129.70/147.04/152.32 ms)
matched eight 54C8 captures against the lifted rows; no real 4C68 samples
were captured. This does not establish full-frame parity.

## What releases Gfx.Post.Unlock?

Run `python3 profiling/post_dependency.py 100 build/captures/warm-integrated-resume`
on a [campaign capture](performance.md). In this BCUS98234 1.00 trace,
97 waits could be matched to `Unlock` (`4226AC02`). For each queue entry,
the profiler checks the preceding 8-byte slot in the same enqueue lifetime,
matches the committed decrement to the barrier counter, then follows selection,
entry, the actual PUT to the parked FIFO link and consumer resumption.

| Boundary | Median |
| --- | ---: |
| RSX parked until resumption | 28.441 ms |
| Parked until worker selection | 26.570 ms |
| Counter reaches zero to barrier retirement | 3 µs |
| Barrier retirement to worker selection | 1 µs |
| Selection to entry / entry to PUT | 10 / 10 µs |
| PUT duration | below reporting precision |
| PUT completion to consumer resumption | 1.991 ms |

The adjacent barrier used `1484E460` in 97/97 matches. The last dispatch
seen on the worker committing zero was Upsample in 96 cases and WWS
`01204800` in one. Matching the body return on the decrementing worker,
within its last `jm_post` dispatch, confirmed all 96 Upsample cases with a
median of 6 µs from return to zero. The last observed Upsample return preceded Unlock entry
by a median 21 µs. These are observations, not fixed addresses to bypass.
The FIFO must wait for the producer, including the final guest-visible writes.
The wake-up delay after publication is distinct from the cost of the PUT.
The frame clock normally sleeps for 4 ms between drains. Earlier matched
40-interval runs with `PS3_K3_POST_WAKE=1` cut median post-PUT latency from
2,012 to 16 µs (40 and 38 matched waits) but only changed throughput from
5.438 to 5.446 flips/s. The signal remains optional.

Five workers ran post bodies concurrently at peak. Of the pre-selection
window, 11.981 ms per link had no instrumented body active. This includes
unclassified work and is not a measurement of idle cores. Upsample occupied
4.133 ms and depth of field 2.902 ms per link. Whole-window aggregate CPU
per interval was 40.15 ms for MLAA, 19.14 for motion blur, 16.87 for depth
of field, 12.03 for Upsample, 4.11 for vignette and 2.31 for horizontal blur.
The trace also identifies vertical blur and transpose. CPU across workers,
wall occupancy and independent medians cannot be added.

## Native boundaries

[Guerrilla's SPU case study](https://guerrilla-games.com/media/News/Files/GDC09-vanderLeeuw-KZ2SPUsCaseStudy.pdf)
describes low-resolution RSX buffers in XDR and SPU post-processing in
Killzone 2. The [rendering notes](https://www.guerrilla-games.com/media/News/Files/GDC09_Valient_Rendering_Technology_Of_Killzone_2_Extended_Presenter_Notes.pdf)
explain why out-of-order display-list construction still requires fences
before reusing a block. These are architectural references, not evidence
for a particular Killzone 3 counter. The public Project Helghast code
reviewed here targets Killzone 3:
[job registration](https://github.com/undecuple/project-helghast/blob/150d0d907b31aea3c371322e8b19276875c65969/port/spu/kz3_native_jobs.c),
[row kernels](https://github.com/undecuple/project-helghast/blob/150d0d907b31aea3c371322e8b19276875c65969/port/spu/kz3_native_post.c)
and [DoF](https://github.com/undecuple/project-helghast/blob/150d0d907b31aea3c371322e8b19276875c65969/port/spu/kz3_native_dof.c).
Their job boundaries and differential replay are useful references. Visari
derives loop shapes from its own revision and checks all registers and local
store, including temporaries. Existing AVX2 DoF batching and saturated blend
run on the owning worker. No frame copy or nested worker pool is required.

The experimental resident Vulkan path gathers 96 tiles. It currently needs
4,768,128 input bytes versus 3,686,400 bytes for the composed scene, still
publishes the CPU result through MFC and dispatches after Unlock. Earlier
40-interval captures measured 39.27 ms of Unlock waiting with AVX2 blending
and 39.53 ms with scene compute added. This does not justify migrating more
work across the CPU/GPU boundary until guest readers can be accounted for.

### Checking DMA lifetimes

For a separate diagnostic capture, set `PS3_FTRACE_MEMORY=12910400:13800000`
and use `python3 profiling/post_memory.py <capture> 12`. This range is
specific to the observed scene. Instrumentation adds overhead; do not use
these traces as throughput controls. The profiler distinguishes NV0039
source reads from destination writes, handles overlapping rows read-first
and tracks recorded atomic line commits separately.

Reanalysis of `event-copymap` found 135,804 Upsample-tagged PUTs in 12
intervals. For the 1280×720 target, all 44,236,800 bytes went first to a
texture lookup, then to a recorded NV0039 overwrite. The median time from
the final scene PUT to Unlock was 40.95 µs. The observation does not cover
PPU reads, copies whose destination is outside the trace range, or events
not instrumented by the recording build. The resident LS signature may
also differ from the consumer of a prefetched buffer. Keep guest publication
and reservation notifications intact.

## Single-source byte shuffles

Experiment `a07c1be` (reverted in `fe75bbf`): when both operands of SPU
`SHUFB` are the same register, selector bit 4
cannot change the source. `up_shuffle_one` uses one `PSHUFB` for the data,
adjusts byte order within each word and adds the special selector bytes
derived from a zero vector. This extends the MLAA specialization to the
dynamic-mask Upsample, depth-of-field and motion-blur loops. It does not
change two-source permutations, fixed masks, DMA or the job scheduler.

```sh
python3 tests/test_trio.py
python3 tests/test_blurs.py motion_blur depth_of_field mlaa
python3 tests/test_dof.py
python3 tests/test_upsample_replay.py /path/to/private/fixtures
```

The checks cover all 256 selector values, both conversion settings for DoF
and motion blur, 6,144 Upsample register/local-store comparisons and 1,024
complete gather rows. Replay checks eight captured states per loop; the
timed region excludes copying and verification. In one before/after run
the generic `5368` batch took 4.94 / 4.55 µs and `5668` took 2.33 / 2.12 µs.
These small batches measure local arithmetic, not frame throughput.

| Warm capture | Flips/s | Mean / p95 / p99 ms | 1% low | FIFO CPU / links ms | GPU ms / busy | Draws |
| --- | ---: | --- | ---: | --- | --- | ---: |
| `post-reference40` | 7.359 | 135.88 / 149.87 / 159.37 | 6.27 | 70.194 / 30.061 | 20.844 / 22.2% | 1,305.2 |
| `post-shuffle40-resume` | 7.386 | 135.40 / 151.59 / 176.46 | 5.67 | 70.927 / 28.734 | 21.011 / 22.4% | 1,305.2 |

Both runs had 7,160 Upsample, 3,840 DoF and 2,560 motion-blur jobs with
no trace or CPU sample losses. Their aggregate CPU per interval changed
from 12.42 / 18.93 / 20.53 to 12.55 / 18.79 / 20.31 ms respectively.
The 0.48 ms mean difference is inconclusive. The slowest variant interval
included a 35.38 ms LightProbes wait, so the p99 regression cannot be
attributed solely to the new permutation. Keep the original path.

## Locating the remaining post work

`profiling/post_dependency.py` partitions the wall time with no traced post
body active at each dispatch boundary. In `warm-integrated-resume` the
largest such category followed `43C3F002` (2.555 ms/link). In the two
shorter captures it accounted for 2.246 and 2.484 ms/link. This is a
search hint, not a measurement of execution. Of the CPU samples in named
functions of this overlay in `post-reference40`, 215 of 217 landed in
`5610`. The job's visual effect has not been independently identified.

The new hook records entry at `4030` and both restored returns, checking
the worker's signature, stack and guest link via the WWS tracing helpers.
`post-body40` recorded 40 complete jobs (2.83 ms CPU per interval,
2.168 ms wall occupancy per matched link). This build predates Zen 3
specialization of this translation unit; use a same-binary control below
to isolate the new loop.
Inside `5610`, the loop at `5A60` performs 209 local-store reads, 240
integer multiply or multiply-add operations, 48 float-to-integer conversions
and five vector stores per iteration. The first trip through the test at
`711C` can skip it entirely. The native path starts only on the back edge,
checks private LS ownership, preserves access order and restores MXCSR.
It keeps the separate trampoline and every channel operation outside the loop.

`python3 tests/test_blurs.py k3_wws_01184580` checks one million signed
conversion lanes against `spu_cflts`, including overflow and exponent 255,
then compares all registers and LS bytes for 512 synthetic rows with
random selectors, wrapped writes and varying iteration counts. One run
measured 42.866 ms lifted and 27.497 ms native thread CPU for the batch,
excluding state copies and comparison. This is a synthetic test, not a
campaign speedup.

### Same-binary comparison

With `K3_ZEN3_POST=ON`, set `PS3_K3_POST_5A60=0` for the lifted loop or
`1` for the native loop. Both modes use the same compiler target. Use
separate capture directories and a fixed private SPIR-V cache:

```sh
for mode in 0 1; do
    capture="build/captures/post-5a60-ab$mode"
    PS3_K3_POST_5A60=$mode python3 profiling/campaign.py "$capture" \
        --qa .local/qa --prime "$PRIME" -n 40 --cpu --tmp-hdd1 || break
    python3 profiling/post_dependency.py 40 "$capture"
done
python3 profiling/campaign_table.py build/captures/post-5a60-ab{0,1}
```

| Metric, 40 warm intervals | `post-5a60-ab0` | `post-5a60-ab1` |
| --- | ---: | ---: |
| Complete jobs | 40 | 40 |
| Job CPU mean / median / p95 (ms) | 2.841 / 2.682 / 4.036 | 1.500 / 1.273 / 2.346 |
| Job wall occupancy per matched link (ms) | 2.505 | 1.234 |
| Median parked time (37 matches each, ms) | 20.327 | 20.317 |
| Median PUT completion to resumption (ms) | 2.320 | 2.452 |
| RSX flips/s / 1% low | 7.298 / 6.19 | 7.510 / 6.42 |
| Mean / p95 / p99 (ms) | 137.02 / 152.35 / 161.66 | 133.15 / 150.09 / 155.87 |
| FIFO wall / thread CPU / link waits (ms) | 101.741 / 70.164 / 31.624 | 98.324 / 68.733 / 31.150 |
| GPU command buffers (ms) / busy | 20.879 / 22.1% | 20.949 / 20.8% |
| Draws per interval | 1,304.2 | 1,306.5 |
| Submit / host fence / NV0039 (ms) | 6.997 / 30.863 / 1.478 | 7.147 / 29.059 / 1.376 |
| Present finish (ms) / host presents | 0.758 / 68 | 0.772 / 68 |
| Links ≥90 ms / lost trace events / lost CPU samples | 0 / 0 / 0 | 0 / 0 / 0 |

The same five worker slots shared these jobs over the run, one job per
interval on average. CPU sampling confirmed execution inside `up_5A60`
only in the enabled capture. The control had one major fault on a render
device mapping in interval 39, not the slowest interval. The enabled run
had none. The 47% drop in job CPU is much clearer than the change in
frame rate: the median Unlock wait barely moved and fence waits varied.

### Sustained check and decision

The 100-interval pair reversed the order (native first). All four captures
used build ID `5664dfb68a4631f390ba3e9815d1fde9880bfadc`, guarded stacks,
the same warm SPIR-V seed and temporary HDD1. Each long capture recorded
exactly one `01184580` body per interval, distributed across five workers.

| Metric, 100 warm intervals | `post-5a60-long0` | `post-5a60-long1` |
| --- | ---: | ---: |
| Job CPU mean / median / p95 (ms) | 2.510 / 2.136 / 4.101 | 1.516 / 1.354 / 2.214 |
| Job wall occupancy per matched link (ms) | 2.236 | 1.368 |
| Median parked time (96 matches each, ms) | 28.435 | 28.449 |
| Median PUT completion to resumption (ms) | 1.470 | 1.871 |
| Unlock wait per interval (ms) | 27.98 | 26.92 |
| RSX flips/s / 1% low | 7.224 / 5.61 | 7.300 / 5.70 |
| Mean / p95 / p99 (ms) | 138.42 / 164.85 / 176.00 | 136.99 / 159.66 / 171.83 |
| FIFO wall / thread CPU / link waits (ms) | 101.188 / 74.581 / 33.285 | 100.944 / 74.190 / 32.233 |
| GPU command buffers (ms) / busy | 20.163 / 21.0% | 20.222 / 21.1% |
| Draws per interval | 1,519.3 | 1,522.3 |
| Submit / host fence / NV0039 (ms) | 7.106 / 27.144 / 1.373 | 7.146 / 26.938 / 1.348 |
| Present finish (ms) / host presents | 0.817 / 176 | 0.800 / 173 |
| Links ≥90 ms / lost trace events / lost CPU samples | 0 / 0 / 0 | 0 / 0 / 0 |
| Major fault samples | 0 | 3 |

The native job used **39.6% less CPU** and occupied 0.868 ms less of each
matched link on average. The full interval improved by 1.43 ms in this
pair. The median parked time remained essentially unchanged. The writer
average includes all intervals and is not the median over matched waits.
These measurements support keeping the faster arithmetic, not skipping
the barrier or claiming a fixed frame-rate gain across scenes.

Linux now selects the native path in Zen 3 post builds. Set
`PS3_K3_POST_5A60=0` to compare with the original, or configure
`-DK3_ZEN3_POST=OFF` to exclude the specialization at build time.

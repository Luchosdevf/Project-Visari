# Campaign and Botzone measurement notes

See [native renderer measurements](native-renderer.md) for `nrab`, `nridx`,
`nrfast`, `nrrev` and private command, index and texture replay coverage.

## Draw analysis, step attribution and fiber stalls (base `263bb15`)

Linux, no CMake build type, launcher FXAA, isolated no-video QA route,
temporary HDD1, `build/bot-nav/spirv` seed unless specified. Times in ms
per RSX flip interval. CPU and wait columns overlap. Interactive rate
unmeasured. 30 distinct frames/s requires a 33.33 ms budget.

### Draws and synchronization

`drawopt-a/b` ABBA, 100 intervals each. A: original unoptimized shader
analysis (`-DK3_OPT_RSX_PROGRAMS=OFF`); B: `-O2` for the two decompilers
only. Sizing and input analysis still run on pipeline hits.

| Mode | Flips/s / low | Mean/p95/p99/max | Worker CPU/queue | FIFO wall/CPU/link | Submit/fence/NV0039 | GPU/busy | Draws |
| --- | --- | --- | --- | --- | --- | --- | --- |
| A | 9.925/7.95 | 100.76/117.59/125.42/125.92 | 613.85/49.50 | 78.64/59.60/18.65 | 3.38/18.07/1.60 | 19.46/26.9% | 1521 |
| B | 10.079/7.97 | 99.21/117.93/124.17/126.55 | 606.65/49.23 | 72.96/54.07/22.61 | 3.35/17.97/1.55 | 19.40/26.9% | 1520 |

Pipeline lookup 8.06 → 3.62, vertex fetch/layout 13.70 → 12.38.
Staging 18.71–18.73 MiB. No major fault samples or lost events. More
link wait absorbed much of the CPU benefit. Keep B for lower FIFO CPU;
p95 and max did not improve. Eight Vulkan readbacks matched between
separately built reference and optimized hosts with isolated caches.

`drawlarge` BAAB (100 each) queued one 1–4 MiB upload per lane per batch.
Four synchronous submissions disappeared but waits moved to other flushes.
Fence 17.94 → 18.00; mean/p95/p99 99.12/117.72/121.69 →
99.96/118.72/123.80. Removed. `drawrecover` 99.25/117.93/126.76.
`profiling/post_edges.py build/captures/rep-post 12 --coverage --gaps`
counts untagged bytes including partial GETs. DoF read 612,928 and 286,560
bytes with no traced write in the 64 KiB regions at 130B0000 and 130A0000.
Keep guest publication; tracing does not cover all writers or readers.

### Interpreter

`drawinterp-11`: `SPU_INTERP_STATS=1`, then `python3 profiling/interp_inventory.py
CAPTURE ELF --frames 40`. Event 46 samples every 256 steps. Gameplay
shares 010F2180 21.9%, 01140F00 16.4%, 010E4380 11.4%, 011EC280 4.7%.
The latter led the whole log. These are signature candidates, not CPU
fractions; the separate whole-log check matched instruction bytes for
all four. Step sampling off for timings.

* `drawspu` 1823/1855/1887/1951/2047 and reverse (40 each): means
  99.18/97.55/99.09/98.97/97.11. `drawlong` BAAB and `drawrev` ABBA
  (100 each) 1823 → 2047: 99.61/117.89/122.50 → 98.80/119.33/125.53,
  low 8.02 → 7.74. Reject the combined set for worse tails.
* `drawsingle` BAAB and `drawconfirm` ABBA (100 each, same binary within
  each series, fiber tracing off). Three major fault samples in
  `drawconfirm-1823-0`, retained. No ≥90 ms parks or lost events.

| Mask | Flips/s / low | Mean/p95/p99/max | Worker CPU/queue | Interpreter | FIFO wall/CPU/link | Submit/fence/NV0039 | GPU/busy | Draws |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| 1823 | 10.122/8.03 | 98.80/117.04/121.25/126.67 | 605.96/46.60 | 38.85 | 72.03/53.09/23.09 | 3.37/18.00/1.59 | 19.35/26.8% | 1520 |
| 1855 | 10.232/8.07 | 97.74/117.21/122.13/126.08 | 596.37/45.90 | 26.84 | 72.25/53.46/22.15 | 3.38/18.05/1.58 | 19.43/27.2% | 1520 |

Select 1855 (add 010F2180) for lower worker CPU and lower mean in all
four pairs. Small p95/p99 increases; no tail improvement claimed. Staging
18.72–18.86 MiB. `drawfinal-default` without overrides 98.50/115.36/118.33,
one major fault sample. `drawfinal-light` without CPU sampling or detailed
RSX profiling 96.09/112.28/114.56; draw and present counts unavailable.
CTest 4/4, 33,792 SPU leaf comparisons and pinned SDK replay passed.

### Distinct images and Botzone

Use `PS3RECOMP_VK_COMPARE_RGB=1` with RSX profiling and
`profiling/campaign_table.py --pool CAPTURE`. Event 10 compares consecutive
completed RGB readbacks ignoring alpha. This adds CPU work; use separately.
`drawrgb-11`: 40/64 presentations changed (10.040/s). A changed pixel
does not establish a new simulation step.

Use `PS3_K3_TRACE_FIBERS=1` and `profiling/fiber_waits.py CAPTURE N`.
Event 47 spans a complete yield including other fibers. Optional memory
watches identify overlapping writes; event 38 covers the entire atomic
line, event 39 is only an attempt. Neither establishes a wakeup.

* `bot-drawfiber` (100, 1855, 11600000:11C00000) deployed. Interval 18
  took 487.53 including 369.04 of shader builds; the cache gained 392
  files. Interval 23 included a 263.97 FIFO park, with 5DE04 attempting
  publication 1.31 before resume. `bot-counter` (100, 14700000:14780000)
  had a 240.73 yield on 14E2E98C outside the watch, overlapping 203.88
  of a park on 11A90828. `bot-counter-wide` (60, 1823, 14000000:15000000)
  had a maximum complete yield of 25.24.
* Seeded subsequent runs from `bot-drawfiber/spirv`. Rejected
  `bot-fiber-seed` (100, 1,213,762 dropped events). `bot-fiber-short`
  and `bot-fiber-repeat` (60 each, wide watches) observed maximum yields
  of 43.30 and 27.30. Shorter yields sometimes ended within 0.16 of
  PPU store attempts from 003348D4. No equivalent evidence for long ones.
* `bot-drawfinal` (100, RGB + fiber tracing, no memory watches) deployed:
  100/170 changed, 8.599/s, 116.29/135.28/161.25, max 366.10, low 2.73.
  A 241.04 yield on 14B111EC overlapped 207.04 of a 284.19 FIFO park.
  Different spawns and draw counts preclude comparing cache performance.
  Identify the counter producer during a long stall before tuning scheduling.

## FP16 upload and WWS dispatch (base `b1f5708`)

Warm campaign, launcher FXAA, isolated QA HDD0, temporary HDD1, same
`build/bot-nav/spirv` seed, CPU sampling. `phase2-end` ABBA, 100 intervals
each, one binary. A sets `PS3_RSX_VECTOR_FP16=0 PS3_RSX_DIRECT_TEXTURE_UPLOAD=0
PS3_K3_GFX_LIFTS=783`; B uses defaults. All times in ms/interval.

| Mode | RSX flips/s / low | Mean/p95/p99/max | Worker CPU/queue | Interpreter | FIFO wall/CPU/link | Submit/fence/NV0039 | GPU/busy | Draws |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 9.334/7.26 | 107.13/126.02/134.20/141.29 | 658.05/49.13 | 62.70 | 83.42/63.97/20.07 | 3.46/18.42/1.57 | 19.66/25.7% | 1520 |
| B | 9.889/7.74 | 101.12/119.24/124.51/132.32 | 618.35/48.00 | 37.25 | 77.89/59.05/19.85 | 3.43/17.89/1.47 | 19.45/26.7% | 1520 |

Texture decode/upload 11.06 → 6.97, CPU decode 3.61 → 0.95, staging
1.23 → 0.11. Staging payload 18.71–18.73 MiB, feedback 95.34 MiB,
depth 25.69 MiB. Host presents 337 → 325. No lost events, major fault
samples or ≥90 ms parks. Worst B included a 29.65 ms LightProbes link.
These are headless flip intervals, not presentation FPS.

### Screening and decision log

* `vkcost` 01233210, 40 each: control, descriptor reuse, state dedup,
  batched clears averaged 105.76/105.83/107.00/106.69. One major fault
  sample in 0-0. Clears cut GPU command buffers from ~129 to 116 but
  increased link wait. Keep all three opt-in.
* `texmap-local/main` (12 each, watched ranges C0000000:D0000000 and
  11600000:12000000): 2,603 distinct 512-byte addresses in the latter
  trace including warmup. `texlimit` BAAB, 100 each, restricted MAIN
  0xBA 512-byte textures to 256 LRU slots. Mean/p95/p99 107.91/126.62/133.13
  → 107.31/126.65/131.84. 15 major fault samples in 02 and two in 11.
  Staging 18.71 → 18.66 MiB but decode/upload 11.82 → 12.11. Removed.
* `texfp` 00/10/11/11/10/00, 100 each (FP16, direct). Mean/p95/p99
  106.39/128.17/134.62 → 104.71/123.45/132.43 → 104.13/121.43/128.18.
  Decode/upload 12.06 → 8.84 → 7.10. Enable both. Swap bytes within
  components without floating-point conversion. Keep the existing
  fallback for unsupported layouts and texture dumps. CTest 4/4 including
  2,560 pitched cases, eight Vulkan readbacks equal with direct off/on,
  residency and scene fixtures and pinned SDK replay passed.
* `texlift` 783/799/1807 then reversed, 100 each. Baseline, 01191700,
  0104E880: 106.94/128.26/140.93, 104.53/122.99/129.03,
  101.49/121.79/124.69. Retained 72 ms runnable delay in 783-5.
  `liftmatch` 1807/1823/783 then reversed, 100 each. 783 → 1807 → 1823:
  103.80/123.67/132.56 → 101.94/119.73/127.24 → 101.97/120.41/127.08.
  Interpreter 62.44 → 51.08 → 37.22; total worker CPU 637.60 → 632.70
  → 625.09. Select both for lower CPU. 33,792 differential leaf checks,
  including 9 and 34 entries respectively; not whole-overlay equivalence.
* `limit` 8/16/4/scene then reversed, 40 each. Report submits 46.39,
  36.74 and 65.06; mean 100.23, 100.76 and 101.39. Retain eight:
  sixteen slowed both pairs and worsened tails. Removed limit experiment.
  Mapped direct scene composition (eight reports) reduced staging 18.98
  → 15.46 MiB in run 3 but averaged 102.01 ms. Leave optional.
  `phase2-check` (40, report watches plus verify modes) matched 6,164
  queued publications without observed pending accesses, 16 Motion Blur
  and 16 DoF states and ≥64 mapped scene frames. Keep guest publication.

### Botzone

`bot-texlift-watch` (60, mask 1823, `PPU_WWATCH=11800000`,
`PPU_WWATCH_LEN=0x400000`, `PPU_WWATCH_MAX=2`,
`PS3_FTRACE_MEMORY=11800000:11c00000`) reached deployment. 45/49
non-SPU parks matched unique PPU 5DE04 continuation attempts. In the
255.65 and 150.19 ms parks the attempts were only 2.63 and 3.80 ms
before resume. Neither interval had a major fault; five samples elsewhere.
`profiling/cpu_samples.py` now reports concurrent symbols for complete
≥90 ms parks. Replay with matching ELF symbols found 166 and 53 samples
in PPU fiber polling at 000C3864, concurrent with SPU arithmetic. Trace
the producer of the polled values before changing scheduling.
`bot-phase2-default` (60, no watches) deployed, 8.962 flips/s,
111.58/129.00/166.56 ms, 6.00 low, 1,885 draws, no major faults or
≥90 ms parks. One smoke run cannot establish a stall fix.

## FIFO producers with bounded reports (base `00443b4`)

All series: warm FXAA campaign, isolated QA HDD0, temporary HDD1,
`--launcher-aa --prime build/bot-nav/spirv --cpu`, 100 intervals per run.
In `repq-native-14`, 67/69 matched geometry waits exposed 6.43 ms of
production and 3.54 ms queued vs 0.13 ms in the final writer body per
interval. Unlock waited a median 13.27 ms before selection vs 9 µs from
entry to PUT. Target the upstream work, not the actual stores.

`K3_PB_SELECTORS` replaces PB.Geometry variable byte rotates and aligned
word insertion masks with constant tables. No change to dispatch, DMA,
labels or synchronization. `fifo-pb` BAAB (unused Skinning trial compiled
but disabled), then `fifo-isolate` ABBA after removing that trial. A is
OFF, B ON. Compare within each build series. Timings in ms/interval.

| Series | PB CPU A → B | Mean/p95/p99 A → B | Low A → B | Flips/s A → B |
| --- | --- | --- | --- | --- |
| fifo-pb | 20.76 → 14.71 | 113.28/135.78/140.16 → 107.25/127.98/139.37 | 7.07 → 6.48 | 8.827 → 9.324 |
| fifo-isolate | 19.75 → 14.51 | 108.73/127.16/135.94 → 108.65/129.72/137.54 | 6.74 → 7.14 | 9.197 → 9.204 |

Across 400 intervals each, worker CPU/queue 675.41/64.59 → 660.77/54.84,
PB selection CPU 20.26 → 14.61, FIFO wall/CPU/link 85.66/65.43/21.78 →
83.32/63.69/21.42, submit/fence/NV0039 3.63/18.83/1.65 → 3.51/18.53/1.59.
Skinning links 7.17 → 6.11 and LightProbes 5.27 → 4.82, but Unlock
8.97 → 9.87. GPU 19.97/25.0% → 19.78/24.9%, 1520 draws, staging
18.71 → 18.72 MiB, feedback/depth unchanged at 95.34/25.69 MiB.
Mean/p95/p99/max 111.01/133.20/140.16/151.48 → 107.95/129.17/139.37/168.87,
low 6.90 → 6.79. Retained 14 major fault samples in `fifo-pb-13`;
the worst frame hit shader library page waits. No lost traces or CPU
samples. No major faults in the isolated series. Enable on native 5600G
for repeatable CPU reduction, not a repeatable throughput claim. All 16
rotate selectors, 2,048 CWD cases and 33,792 leaf comparisons passed;
CTest 3/3. With default configuration `fifo-pbwake-d1/d4` measured
14.41/14.28 PB CPU ms.

Other trials:

* `fifo-skin` ABBA, guarded fixed SHUFB selectors in 53F8/5868/5D48:
  eight offline states each matched, 2,048 randomized GPR/LS comparisons
  passed. Skinning CPU 33.82 → 31.19, mean/p95/p99 113.21/140.50/153.99
  → 108.68/129.22/136.91. Control 04 had a 222.38 ms frame and one major
  fault in a different interval. `fifo-cross-10-0` failed before the
  campaign marker, cause unknown. Retry order 10/00/11/11/00/10 (fixed
  selectors, post wake): 00 → 10 reduced Skinning CPU 33.51 → 31.39 but
  107.58/126.09/130.31 → 108.48/127.01/134.28; 11 gave
  108.22/126.41/131.83. Removed the selector trial.
* With PB selectors enabled, `fifo-pbwake` ABBA then `fifo-pbrev` BAAB
  compared default vs `PS3_K3_POST_WAKE=1`. First series median post-PUT
  delay 1.90–2.19 → 0.022 ms. Mean 106.73 → 105.68 then 107.04 → 107.34.
  Pooled mean/p95/p99/max 106.89/125.61/134.21/147.73 →
  106.51/125.63/132.11/138.10, 9.355 → 9.389 flips/s, low 7.19 → 7.37.
  One major fault sample in `fifo-pbrev-d2`. Unlock 9.34 → 8.25 but
  total link wait 19.73 → 20.18. Keep wake optional. Investigate work
  preceding Unlock selection, especially overlapping Upsample jobs.

## Linux Vulkan report default (base `02acd7a`)

Enable bounded reports to reduce per-report submissions, based on the
783 BAAB below and manual play (user-reported 15–20 presentation FPS).
`repq-default-d1`, warm isolated FXAA campaign with `rep-full` watches,
no report override, 40 intervals: 46.20 report submits vs 178.82 in
`repq-check0`. All 6,164 queued reports matched in order with no observed
pending accesses. Keep watching for uninstrumented readers.
Diagnostic only: 9.091 RSX flips/s, low 7.13, mean/p95/p99/max
109.99/130.54/140.21/140.21 ms, worker CPU 663.65, FIFO wall/CPU/link
77.34/56.01/29.04, submit/fence/NV0039 3.23/19.99/1.49, GPU 20.43
(23.4%), 1,298 draws, 129.73 MiB feedback, 26.04 MiB depth per interval.
67 host presents, no major fault samples. CTest 3/3 passed.

## Native WWS consumers and bounded reports (base `3078a69`)

Same isolated FXAA campaign as below. `phase-final` ABBA, 100 intervals
each, same ELF. A restores both previous settings (`PS3_K3_GFX_LIFTS=263
PS3RECOMP_VK_BATCH_FEEDBACK=0`); B has no overrides. This measures the
combined default, not the contribution of any one feature. Report grouping
was **off**. The independent trials follow. Timing units: ms/interval.

| Mode | Flips/s / low | Mean/p95/p99/max | Interpreter CPU | Worker CPU/queue | FIFO wall/CPU/link | GPU/busy | Draws | Submit/fence/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 8.350/6.55 | 119.76/141.53/146.73/157.10 | 97.35 | 700.73/57.54 | 96.38/69.80/20.38 | 20.46/24.9% | 1520 | 7.45/26.56/1.66 |
| B | 8.963/7.03 | 111.57/132.57/137.56/144.29 | 67.00 | 662.17/50.46 | 91.81/68.51/16.27 | 20.48/26.2% | 1523 | 6.35/23.14/1.65 |

Feedback 95.34 and depth 25.69 MiB each, staging 18.70 → 18.73 MiB.
310 → 329 host presents, no lost samples, major faults or ≥90 ms parks.
The slowest B interval included a 38.71 ms LightProbes link. These are
headless RSX flips, not interactive FPS.

`select` 0123443210, 40 each, feedback enabled. Mean times: baseline
114.86, direct transform stream 115.39, resident mesh 118.84 (despite
~8 MiB reuse), mask 775 113.01, mask 271 111.66. Leave transform and mesh
opt-in. `lift-main` order 271/775/263/263/775/271 at 100 each:

| Mask | Added vs 263 | Interpreter CPU | Mean/p95/p99/max | Flips/s / low |
| --- | --- | --- | --- | --- |
| 263 | none | 97.46 | 117.05/137.98/145.45/157.62 | 8.544/6.44 |
| 271 | 01031280 | 82.22 | 111.80/131.34/138.10/139.27 | 8.945/7.19 |
| 775 | 01041100 | 82.19 | 116.05/136.76/144.46/153.73 | 8.617/6.64 |

Kept 775's 165.44 ms runnable delay outlier. `lift-both` ABBA at 100
each, 271 → 783: interpreter 82.63 → 66.55, worker CPU 693.66 → 665.90,
mean/p95/p99 113.37/133.20/138.52 → 111.51/128.46/132.09,
8.821 → 8.968 flips/s. Enable both existing verified native lifts.
33,792 differential leaf checks across 1,056 entries, including 26
01031280 and 37 01041100 entries. This is not full image equivalence.

### Bounded `PS3_K3_REPORT_BATCH=1`

Hold at most eight mapped, aligned, type-1 MAIN geometry reports from
single 0x41800 packets. Wait for both Vulkan lanes before publication.
Exclude observed PPU clock slots, unrelated contexts, semaphore, control,
transfer and drain boundaries. The conservative ZPASS value is unchanged.
Timestamps are generated at retirement, not at issue. Range selection
does not rule out other readers. These trials predate the Linux Vulkan
default change; use `PS3_K3_REPORT_BATCH=0` to reproduce the reference.

`repq-check0/1`, 40 watched intervals: 7,925 reports each; order varied
even between independent reference runs. Compare each queued event to
publication within the same run instead. `repq-order` (263) and
`repq-final-order` (783), 100 each with the `rep-full` watches: 19,565
queued of 23,929 reports each, FIFO offsets, types and destinations in
order, no observed pending overlaps. Median/max latency 61.86/790.66
and 63.15/1493.94 µs. Earliest observed DMA reads after publication
72.10 and 57.60 ms. No claim for unobserved memory accesses.

`repq-long` ABBA and `repq-reverse` BAAB, mask 263, 100 per run, pooled
400 per mode. Report submits fell from ~219 to ~50 per interval. Two
major fault samples in reverse-11. `repq-native` BAAB with 783, 100 each.

| Mask / batch | Mean/p95/p99/max | Flips/s / low | FIFO wall/CPU/link | Submit/fence/NV0039 | GPU / draws |
| --- | --- | --- | --- | --- | --- |
| 263 / 0 | 117.28/139.41/145.22/151.35 | 8.527/6.74 | 91.22/67.74/22.55 | 6.22/23.34/1.61 | 20.29/1521 |
| 263 / 1 | 113.18/137.19/147.39/167.96 | 8.836/6.43 | 79.33/60.45/30.85 | 3.40/18.00/1.55 | 19.33/1519 |
| 783 / 0 | 113.67/134.84/142.09/143.79 | 8.797/6.99 | 93.05/69.30/17.23 | 6.37/23.43/1.67 | 20.64/1521 |
| 783 / 1 | 107.57/124.60/129.59/137.07 | 9.296/7.40 | 81.42/61.99/22.88 | 3.42/18.46/1.56 | 19.71/1520 |

Grouping increased link waits in both configurations and hurt 263's
tail. `rbot` six Botzone smoke captures (60 each; 263/0, 783/0, 783/1,
then reversed) all reached deployment. Different objectives, positions
and 944–1761 draws per interval preclude pooling. Worst intervals
354–822 ms, each with a long unidentified FIFO producer. Four major
fault samples in run 0 and one in run 2. Investigate those writers.

Clean SDK patch replay, CTest 3/3, FIFO fixture under ASan and six
Vulkan residency variants including two-lane retirement passed. With
ASan on the Vulkan TU, LeakSanitizer reported a 128-byte allocation
in an unloaded module; all six passed with loader and RADV kept loaded.
This does not explain the earlier interactive allocator abort.
`phase-grid` (12, verify only) matched 16 Motion Blur and 16 DoF states
and ≥32 mapped direct scene frames. Preserve CPU publication until the
remaining producer, reader and aliasing gaps are resolved.

## Vulkan feedback and report inventory (base `8e37a72`)

Warm isolated FXAA campaign, `--launcher-aa --qa .local/qa --prime
build/bot-nav/spirv --tmp-hdd1 --cpu`. `fbtrial` screened
`PS3RECOMP_VK_BATCH_FEEDBACK` in order 012210 at 40 intervals per run.
Mean ms for 0/1/2 were 114.74/113.62/118.63; mode 2 paid up to 94.66 ms
aggregate runnable delay. No major fault samples. Retest `fbmain` in
order 1001 at 100 each after rebuilding with diagnostic hooks inactive.

| Mode | Flips/s / low | Mean/p95/p99/max | Worker CPU/queue | FIFO wall/CPU/link | GPU/busy | Draws | Submit/fence/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 0 | 8.491/6.71 | 117.78/139.59/146.28/149.78 | 694.07/49.02 | 95.76/69.56/18.94 | 20.35/25.8% | 1519 | 7.21/26.37/1.72 |
| 1 | 8.617/6.76 | 116.05/140.29/145.10/149.50 | 686.97/49.51 | 89.97/67.06/22.65 | 20.25/25.5% | 1520 | 6.12/22.77/1.59 |
| fbdefault-d1 | 8.405/6.81 | 118.98/140.89/145.97/146.83 | 698.38/53.99 | 93.90/70.59/21.82 | 20.37/25.3% | 1520 | 6.33/23.08/1.69 |

Mode 1 records ordered snapshots in the batch. Same 95.34 MiB feedback
and 25.69 MiB depth readback per interval, 9.00 → 0.85 ms feedback wall,
359 → 307 timed GPU batches. Some savings moved into link waits; p95
slightly worse and the default run did not reproduce the mean gain.
Enabled for the repeatable submission and fence reduction. No lost samples,
major fault samples or ≥90 ms parks. Eight cold/warm Vulkan scenes matched
exactly; six residency variants, GCM flip/transform/report tests and CTest
passed. The earlier interactive tcache abort was detected during queue
submission from a colour clear; no origin established by headless tests.

Diagnostic `rep-watch` (12), `rep-map` (40) and `rep-full` (40):
`PS3_FTRACE_MEMORY=11614000:11650400 PPU_RWATCH=11614000,0x3c400`
for the last run, then `python3 profiling/report_edges.py 40 CAPTURE`.
7,925 type-1 MAIN reports in 440 slots. First observed scalar reads
(63 publications, LR 64874) were confined to timestamp slots, minimum
771.62 µs. DMA GETs (5,936 publications, signature 43ce2202) read whole
16-byte reports, minimum 74.35 ms. These probes cannot exclude direct
pointers, vector accesses, concurrent writes or earlier consumers.
`profiling/interp_inventory.py CAPTURE ELF` verifies sampled 16-byte sites
against the pinned input. `rep-post` ranked 011EC280 first across the
whole run including boot; this does not establish gameplay CPU share.

## SPU interpreter diagnostics (base `0053475`)

`K3_SPU_TRACE_GATE` checks once per interpreter invocation whether any
diagnostics are active. The dispatch loop can skip the individual checks
but still counts instructions and tests the execution budget and native
handoff. A = OFF, B = ON. Isolated warm FXAA campaign, temporary HDD1,
`build/bot-nav/spirv` seed, CPU sampling, interpreter tracing disabled.
`tracegate-a1/b2/b3/a4` (40 intervals each) reduced sampled interpreter
CPU from 110.03 to 90.99 ms/interval and mean time from 117.53 to 114.77 ms.

`tracewide-b1/a2/a3/b4` reversed order (100 each). Pooled intervals per
mode; `tracegate-default` cleared the CMake override. Times in ms.

| Mode | Flips/s / 1% low | Mean/p95/p99/max | Interpreter CPU | Worker CPU/queue | FIFO wall/CPU/link | GPU/busy | Draws/interval | Submit/fence/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 8.322/5.91 | 120.16/145.70/160.63/176.57 | 113.80 | 728.53/49.81 | 93.79/68.11/23.48 | 20.11/25.3% | 1521 | 7.29/25.77/1.53 |
| B | 8.508/6.30 | 117.54/141.82/155.92/161.41 | 94.90 | 692.27/51.29 | 94.96/68.86/19.48 | 20.20/25.7% | 1520 | 7.25/26.28/1.60 |
| Default | 8.582/6.38 | 116.52/138.89/151.62/156.71 | 94.64 | 682.67/48.43 | 94.52/68.40/18.86 | 20.19/26.0% | 1519 | 7.21/26.34/1.61 |

No lost CPU or trace samples, major fault samples or ≥90 ms FIFO parks
in the long and default runs. Transfer bytes unavailable. The longest A
interval included a 29.02 ms Skinning park. Fence and runnable waits rose
slightly, but interpreter CPU and mean time fell in all four pairs.
Verified clean SDK patch replay, three handoff configurations including
trace step caps, 33,792 leaf comparisons across 1,056 entries and CTest 3/3.

Rejected two independent SIMD byte-move/FI trials before this test.
PB.Geometry selection CPU fell from 20.22 to 15.43 ms/interval but mean
time rose in both `pbbytes` (ABBA, 40 each, 117.45 → 120.01 ms; five major
fault samples in a1) and `pbwide` (BAAB, 100 each, 120.62 → 122.29 ms).
Kept the additional 99 PB leaf tests. WWS 01039000 (`geo39`, ABBA, 40
each) barely changed job CPU (6.76 → 6.68 ms) and increased mean time
from 118.62 to 119.19 ms. Both jobs retain their prior implementations.

## WWS 011CC280 SIMD (base `d2cf6a6`)

Reuse the geometry byte moves and integer FI interpolation in 011CC280
(`4376BE02`), keeping 01104A00 and Skinning enabled. The verified lift
contains 560 variable rotates and 77 FI operations. `-DK3_GFX_CC280=OFF`
is A; ON is B. Rebuilt between modes, warm isolated FXAA campaign with
CPU sampling, same populated shader seed, temporary HDD1. The preliminary
`ccbyte-a1/b2/b3/a4` runs (40 each, 400 calls/run) reduced job CPU
10.00 → 9.03 ms/frame but not mean/p95/p99: 121.08/141.64/147.93 →
121.34/143.78/148.52 ms, 8.259 → 8.241 flips/s, low 6.76 → 6.73.
Retained b2 with 30.16 ms fence waits and 87.03 ms worker queue.

`cclong-b1/a2/a3/b4` reversed order, 100 intervals and 1,000 calls/run.
`cc280-default` cleared the CMake override. Times in ms per interval.

| Mode | Flips/s / low | Mean/p95/p99/max | Job CPU | Worker CPU/queue | FIFO wall/CPU/link | GPU ms/busy | Draws/presents total | Submit/fence/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 8.013/5.85 | 124.80/154.07/159.07/178.25 | 11.58 | 757.90/54.01 | 96.49/70.77/25.32 | 20.30/24.5% | 1519/310 | 7.19/25.84/1.58 |
| B | 8.244/6.18 | 121.30/150.17/159.23/163.97 | 10.07 | 717.20/55.25 | 94.50/68.40/23.69 | 20.17/25.0% | 1520/316 | 7.28/26.02/1.55 |
| Default | 8.446/6.67 | 118.40/146.27/149.14/149.99 | 10.07 | 706.42/44.36 | 93.30/67.92/22.08 | 20.17/25.6% | 1521/157 | 7.11/25.71/1.53 |

Draws are per interval; presents are totals. Matched geometry parks:
217/236 A, 192/204 B, 100/105 default. The longest A interval included
a 57.21 ms Skinning park. No dropped traces, major fault samples or
≥90 ms parks. Transfer bytes unavailable. Job CPU fell in all four
pairs. Whole-frame gains varied; long-run p99 was essentially flat,
and worker queue and fence time rose slightly. Enabled for native 5600G
geometry builds on the strength of the repeatable local reduction.

Regenerated and verified the pre-hook digest. CTest 3/3. The leaf
differential harness now uses the overrides for both geometry overlays:
30,624 comparisons across 957 entries, including 33 entries in 011CC280.
A separate local check matched 1M vectors for FI, ROTQBY, SHLQBY and
ROTQMBY against the SDK helpers, exercising every low-byte shift input.
The branching 5CB8 routine remains outside leaf coverage; further work
there needs state comparisons across its calls and returns.

## Geometry byte moves (base `2d39b49`)

With Skinning conversions active, enable the existing geometry SIMD
helpers for WWS 01104A00 only. Its lift contains 2,310 variable byte
rotates. `-DK3_GFX_BYTES=OFF` restores the reference under geometry
tuning. Regenerated the overlay from the verified input, checked the
pre-hook digest and applied the hook. `tests/test_gfx_lifts.py` applies
the overrides only to the affected leaves, after the interpreter:
30,624 comparisons across 957 leaves total. CTest 3/3.

Warm isolated FXAA campaign, CPU sampling, same populated shader seed.
`gfxbytes-a1/b2/b3/a4` (40 each): 8.260 → 8.280 flips/s, mean/p95/p99
121.07/139.22/149.02 → 120.78/143.92/146.44 ms, 1% low 6.71 → 6.83.
Job CPU dropped from 15.93 to 11.94 ms but p95 rose. Reversed order
with `gfxlong-b1/a2/a3/b4` (100 each, 400 job calls per run):

| Mode | Flips/s / low | Mean/p95/p99/max ms | Job CPU / matched queue | Worker CPU/queue | FIFO wall/CPU/link | GPU ms/busy | Draws | Submit/fence/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 7.892/5.48 | 126.71/155.29/167.11/183.48 | 18.73/5.34 | 747.87/58.97 | 98.16/71.74/25.48 | 20.22/24.2% | 1520 | 7.21/26.36/1.63 |
| B | 8.108/6.12 | 123.33/148.89/157.30/168.78 | 13.37/4.55 | 735.23/49.26 | 95.85/70.20/24.42 | 20.08/24.6% | 1520 | 7.15/25.71/1.54 |
| `gfxbytes-default` (100) | 8.099/5.81 | 123.48/148.99/160.05/172.09 | 13.60/4.61 | 731.83/53.72 | 94.83/69.36/25.40 | 20.07/24.7% | 1521 | 7.12/25.69/1.49 |

Matched geometry parks: 210/223 A, 189/207 B and 100/110 after clearing
the CMake override. No major fault samples, trace losses or ≥90 ms parks.
Transfer bytes unavailable. Job CPU fell in all four pairs. Enabled on
native 5600G geometry builds. The largest control pause affects the
tail comparison. Do not add gains from separately measured series.

## Skinning conversions (base `160d992`)

Linux `PS3_K3_SKIN_CONVERT=0` keeps the original SIMD loop. With native
geometry enabled, 5868 now uses RTZ signed/unsigned conversions and a
saturating Q31 conversion. No changes to job selection or publication.
Discarded a separate broadcast specialization: 53F8 improved but 5868
slowed (roughly 34 → 37 µs). Conversion-only 5868 replay on eight private
states, 200 timed calls per state, ABBA twice: 34.23 → 28.17 µs. All
GPR/LS bytes matched. `tests/test_blurs.py k3_wws_skinning` passed 3M
conversion lane checks and 2,048 full state checks; CTest 3/3.

Warm isolated FXAA campaign with CPU samples. `skinq-a1/b2/b3/a4`
(40 each): 8.306 → 8.400 flips/s, 120.40/140.23/147.31 →
119.05/138.47/140.54 ms, low 6.79 → 7.12. Skinning CPU 23.15 → 21.79 ms.
First pair mean was 0.33 ms slower. `skinfull-b1/a2/a3/b4` reversed
the order with 100 intervals each. Results below include both pairs.

| Mode | Flips/s / low | Mean/p95/p99/max ms | Skinning calls / CPU ms per frame | Worker CPU/queue | FIFO wall/CPU/link | GPU ms/busy | Draws | Submit/fence/NV0039 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 8.128/6.02 | 123.04/147.16/161.59/166.57 | 42,517 / 34.60 | 747.55/52.57 | 95.66/69.70/24.26 | 20.26/24.9% | 1521 | 7.17/25.92/1.54 |
| B | 8.197/6.36 | 122.00/147.97/154.01/159.90 | 42,514 / 32.68 | 727.82/50.13 | 95.58/69.97/23.52 | 20.17/25.0% | 1522 | 7.19/25.80/1.54 |
| `skin-default` (100) | 8.111/6.41 | 123.29/149.05/155.84/156.00 | 21,260 / 31.92 | 727.65/47.52 | 94.01/68.83/25.69 | 20.04/24.6% | 1519 | 7.04/25.50/1.49 |

Skinning CPU fell in every pair and without the override. The small
end-to-end difference is less consistent; p95 rose in the long comparison.
No trace drops, major fault samples or ≥90 ms parks. Transfer bytes
unavailable. Next examine byte permutations in WWS 01104A00.

## Geometry queue and wake screening (base `d55e5c4`)

`profiling/geometry_dependency.py` now intersects the pre-PB and queued
windows with measured bodies on the eventual producer and claimant.
It separates the PUT span from subsequent wake latency. All-worker
overlap is concurrent worker time, not additional frame time. Reject
overlapping bodies on one worker rather than double-counting. Uncovered
time may include uninstrumented work, scheduling or synchronization.

Warm isolated campaign, launcher FXAA, CPU sampling, same cache seed and
temporary HDD1. A = current defaults; B = one trial. Each short row pools
80 intervals per mode (40 per capture; p99 is max); `geomlong` pools 200
per mode. Prefixes below use `-a1/-b2/-b3/-a4` or `-b1/-a2/-a3/-b4`.

| Series / order | Flips/s A → B | Mean/p95/p99 ms A → B | Low A → B | Worker CPU A → B ms | Link A → B ms |
| --- | --- | --- | --- | --- | --- |
| wwsmgr ABBA | 8.421 → 8.260 | 118.75/138.41/143.28 → 121.07/138.38/142.02 | 6.98 → 7.04 | 702.35 → 712.92 | 26.19 → 28.19 |
| geomwake BAAB | 8.024 → 8.128 | 124.62/145.89/150.00 → 123.04/142.45/150.87 | 6.67 → 6.63 | 757.47 → 728.61 | 28.02 → 27.22 |
| geomlong ABBA | 7.995 → 7.953 | 125.08/149.94/157.83 → 125.74/153.42/159.35 | 6.07 → 6.20 | 740.49 → 742.97 | 26.94 → 26.67 |
| wws120 ABBA | 8.368 → 8.297 | 119.50/137.74/145.29 → 120.53/138.50/151.38 | 6.88 → 6.61 | 717.39 → 719.58 | 28.16 → 26.57 |
| fxeb BAAB | 8.419 → 8.277 | 118.77/135.71/144.53 → 120.81/139.17/152.48 | 6.92 → 6.56 | 703.69 → 726.56 | 26.53 → 26.83 |

Removed all four candidates. Zen 3 targeting of `pm_wwsjob`, `01204800`
and `0117EB00` failed to improve whole frames. The last reduced job CPU
12.35 → 9.70 ms but lost both pairs, as in the earlier MLAA trial.
The targeted wake signalled only a matching parked EA after a successful
geometry PUT. In `geomlong`, wake fell 2.24 → 0.09 ms, but geometry parks
rose 233 → 264 (214 → 245 matched) and matched queue time rose 5.86 →
7.09 ms. Maximum 168.29 → 163.20 ms. FIFO wall/CPU 95.25/70.04 →
95.57/70.09, submit/fence/NV0039 7.13/25.54/1.48 → 7.12/25.61/1.55 ms,
GPU 20.03/24.3% → 20.02/24.2%, 1521 draws in both. Transfer bytes
unavailable. In controls, 4.61 of 5.86 queue ms overlapped measured
claimant work, led by Skinning (1.64) and 01104A00 (1.19). Investigate
those bodies next rather than treating queue delay as idle time.

Rebuilt defaults, CTest 3/3. `tests/test_gfx_lifts.py` now includes
01204800: 30,624 comparisons across 957 leaves against SPU words.
`wws-recovery` (40): 8.402 flips/s, 119.02/132.64/156.93 ms, low 6.37,
FIFO wall/CPU/link 90.25/61.97/25.66, CPU/queue 694.90/62.34,
submit/fence/NV0039 6.82/28.17/1.72 ms, GPU 20.95 ms/23.8%, 1,302 draws.
No major fault samples, dropped traces or ≥90 ms parks in these series.

## PB.Geometry producer (base `09527dc`)

`python3 profiling/geometry_dependency.py 100 build/captures/pbg-default`
splits matched link waits at PB selection and descriptor publication.
Event 31 covers selection to next selection, not pure body time (event 32).
Require a spanning interval on the enqueue worker; older captures without
PB timing report unresolved time. The first analysis of `pbg-a1` looked
for event 32 and was corrected offline. A link's final writer is not
necessarily responsible for the entire stall.

Tested `-DK3_ZEN3_PB=OFF` (A) versus `ON` (B), changing only compiler
target for the producer, retaining runtime AVX2 helpers and FP contraction
off. Warm isolated campaign, launcher FXAA, CPU samples, temporary HDD1,
same shader seed. `pbg-a1/b1/b2/a2` (40 each) gave 8.212 → 8.478 flips/s,
121.78/137.19/142.33 → 117.95/134.85/146.51 ms mean/p95/p99; low
7.03 → 6.83. Each p99 was one maximum. Longer BAAB (`pbg-b3/a3/a4/b4`,
100 each) covered more draws; compare only within the series.

| Mode | Flips/s / low | Mean/p95/p99/max ms | FIFO wall/CPU/link | Worker CPU/queue | GPU ms/busy | Draws | Submit/fence/NV0039 | Presents |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| A | 7.960/6.03 | 125.63/149.87/159.59/166.49 | 96.75/71.06/25.81 | 743.04/51.37 | 20.10/24.3% | 1521 | 7.18/25.73/1.63 | 315 |
| B | 8.103/6.49 | 123.41/146.65/150.88/157.20 | 95.99/69.58/24.44 | 734.67/56.57 | 20.19/24.7% | 1522 | 7.29/26.12/1.65 | 312 |
| Default, 100 | 8.169/6.25 | 122.42/151.96/158.22/159.93 | 94.35/68.33/24.64 | 721.91/51.61 | 20.06/24.7% | 1519 | 7.17/25.99/1.62 | 165 |

Matched 203/213 A and 196/202 B geometry parks. Producer/queue/final
body exposure was 10.41/5.63/0.18 → 9.70/5.32/0.15 ms per frame.
PB selection CPU per complete interval fell from 21.29 to 20.55 ms.
Worker queue and fence time increased; the faster mean held in all four
pairs, but tail gains varied. No dropped traces, major fault samples or
≥90 ms parks. A local differential replay of 1,721 straight-line
register/LS fragments (32 random states each) matched all GPR and LS
bytes; this excludes channels, control flow and full-scene visual checks.
CTest 3/3. Enabled under geometry tuning on native 5600G builds;
`pbg-default` cleared the CMake override. Next isolate the pre-selection
delay and queue backlog without changing publication order.

Interactive measurements count host presentations, including repeats.
The headless tables instead count **decoded RSX flips** in instrumented,
headless Vulkan runs on the [test machine](../README.md#test-environment).
They do not measure X11 presentation latency, monitor refreshes or player input.
Numbers are individual observations; differences between runs are not error bars.

## Interactive campaign and Botzone

### Windowed campaign, level 6i (`ee5853a`)

Run `PS3_K3_HUD_TRACE=1 ./scripts/native.sh 6i >build/window-6i.log 2>&1`.
The Ryzen 5 5600G test machine used integrated Vega graphics, RADV,
1280×720 Vulkan, FXAA, 100% DoF, Zen 3 geometry and post kernels,
`K3_POST_COMPUTE=ON`, guarded fibers and the no-video view. All 11,104
shader records hit the disk cache. Start with the first HUD timestamp
after the player confirms control in the opening campaign. Stop at the
first presentation at least 60 seconds later. Exclude the interval ending
at the starting timestamp, which began before the sample.

| Capture | Intervals | Duration | Presentation FPS | Mean / p95 / p99 (ms) | 1% low | Longest (ms) | Over 250 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `window-6i` | 1,205 | 60.014 s | 20.08 | 49.80 / 100.88 / 108.58 | 5.17 FPS | 1148.15 | 1 |

The interval sum agreed with the monotonic endpoint difference to within
0.01 ms. The slowest 13 intervals include the stall ending 4.82 seconds
into the sample. The frame clock recorded 1,146 ms in presentation, with
0.81 ms of presenter CPU over the HUD gap and no major faults. This
localizes the delay but does not identify its cause. The earlier 6h
4.22 s campaign gap did not recur in this window. No unique-frame or
simulation rate was measured. This run did not cover Botzone.
See [the profile breakdown](native-renderer.md) for separate paired
headless comparisons and isolated kernel measurements.

### Historical samples

Both historical samples used the same running build (`301824c` with the HUD logging
added in `1402963`), manual input, no-video disc view, 1280×720 Vulkan
window, 100% DoF and guarded fibers. Each window started after the player
confirmed control and ended at the first presentation past 60 seconds.
The last campaign interval lasted 1.90 s and is included in full.

| Capture | Intervals | Duration | Presentation FPS | Mean / p95 / p99 (ms) | 1% low | Longest (ms) | Over 250 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `campaign-live` | 704 | 61.004 s | 11.54 | 86.65 / 168.61 / 220.44 | 2.06 FPS | 1902.21 | 4 |
| `bot-live` | 630 | 60.064 s | 10.49 | 95.34 / 207.43 / 370.29 | 1.66 FPS | 927.11 | 16 |

Run `PS3_K3_HUD_TRACE=1 PS3_K3_GUARD_FIBERS=1 ./scripts/run.sh .local/no-video 2>build/hud.log`.
The launcher defaults to tracing window presents when stderr is redirected.
F3 hides the overlay without interrupting the trace. Set `PS3_K3_HUD_TRACE=0`
to opt out, or `PS3_VERBOSE=1` for per-wait and repeated GCM handler logs.
Select consecutive `[hud]` intervals during gameplay
using monotonic `t` in seconds and `ms` since the previous HUD call. Check
for gaps and DoF changes. Divide the interval count by the summed duration;
use nearest-rank percentiles and invert the mean of the slowest 1% of
intervals, rounding the count up (eight for campaign, seven for Botzone).

These are host presentation timings, not unique RSX flips or display scanout.
Logging can add overhead. CPU, GPU and FIFO stage timings were not captured
in these samples. The earlier approximate 5.5 FPS campaign report and
15 FPS Botzone peak were not measured under this protocol.

## Reproduce a capture

Use a separate no-video disc view and a copy of a locally prepared HDD0 that
reaches the campaign with the expected menu state. A fresh save or a different
language, prompt or loading time may invalidate the timed route. No save or
shader cache is distributed.

```sh
python3 tools/disc_view.py "$DISC" .local/qa/disc
cp -a /path/to/private-hdd0-template .local/qa/hdd0
python3 profiling/campaign.py build/captures/cold --qa .local/qa --cold -n 40
python3 profiling/campaign.py build/captures/warm --qa .local/qa \
    --prime build/captures/cold/spirv -n 40
python3 profiling/campaign_table.py build/captures/cold build/captures/warm
```

Use a new capture name each time. The script copies HDD0, creates an isolated
HDD1 and forces headless Vulkan. `--tmp-hdd1` uses scratch space on `/dev/shm`
instead of the filesystem. Timed pad input is confined to this QA workflow.
`--cold` starts empty application and Mesa shader caches and disables
prewarming. It does not evict the system file cache. For warm comparisons
use the same populated `--prime` directory, executable settings, scene and
HDD template. The profiler records the mode, binary identity and trace data.

`--cpu` requests per-thread `perf_event_open` sampling and major page-fault
addresses. Availability depends on Linux permissions. `K3_SAMPLE_TEXT=1`
also records executable mappings that acquired present pages. These are
candidate pages, not proof of execution or disk I/O. Only symbolize a capture
using its own executable. `profiling/vk_sync.py`, `campaign_brief.py` and
`worker_window.py` accept the interval count followed by capture directories.

In campaign the first flip after the eighth NV0039 transfer is the start
marker. Botzone additionally waits for the deployment window below. N+1
distinct flips give N intervals. The timed harness terminates the process
after the trace is written; this is not a normal game exit. Reject incomplete
traces or an unexpected route. Keep stalls in the distribution. At 40 or 100
intervals, the 1% low describes **one sample**. Start with 40 and repeat
promising changes at 100 or more.

## Offline Botzone and depth packing

Run `python3 profiling/campaign.py build/captures/bots --qa .local/qa
--botzone --tmp-hdd1 --cpu -n 100` with the prepared profile. Verify
`route.ppm` manually: the timed route expects Corinth Highway, Warzone,
eight Recruit bots and deployment before the 175 s trace window. Button
acknowledgements alone cannot verify deployment. Spawn and objectives vary.

With `PS3_RSX_VECTOR_Z16=0` versus the AVX2 path (now enabled on supported
CPUs), depth packing fell from 4.290 to 1.992 ms in Botzone and 7.049 to
3.764 ms in campaign over 100 intervals each. Botzone mean/p95/p99 went
from 135.63/161.32/170.14 to 133.60/148.32/152.03 ms, but draws differed
(1004 vs 1098). A separate 40-interval AVX2 run included a 638.68 ms
interval. Campaign went from 139.35/166.80/180.95 to 136.70/160.84/165.09 ms.
The vector conversion matched the scalar reference for 2,068,480 pixels.

## Full texture checks

With libxxhash available, the engine uses XXH3-64 for the in-memory full
texture mutation check. `PS3_RSX_XXH3=0` selects word FNV. The sparse
check, check frequency, texture spans and upload rules are unchanged.
Eight Vulkan fixtures matched byte for byte on cold and warm runs.

Warm headless runs, 100 intervals each, zero dropped trace events:

| Route / hash | MiB checked/frame | Check ms | Mean/p95/p99 ms | RSX flips/s | 1% low | Draws/frame |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Campaign FNV | 43.89 | 6.129 | 136.02/162.64/170.37 | 7.352 | 5.79 | 1522.0 |
| Campaign XXH3 | 43.89 | 3.705 | 134.61/160.97/167.46 | 7.429 | 5.83 | 1520.7 |
| Botzone XXH3 | 48.37 | 3.969 | 143.63/163.61/167.08 | 6.962 | 5.74 | 1886.6 |
| Botzone FNV | 41.80 | 5.868 | 128.05/147.49/161.58 | 7.809 | 5.94 | 924.5 |

The Botzone objectives and views differed, so only the check cost per MiB
is informative here. The first FNV Botzone attempt reached deployment but
recorded zero flips in the trace window; the table uses its retry.

## Mapped depth with Z16 packing enabled

`f9b9c93`, warm campaign, 100 intervals per run with CPU sampling. Test
whether packing from mapped Vulkan memory saves a staging copy on the
critical path. `PS3_RSX_MAPPED_DEPTH=0` (A) versus `1` (B); 25.69 MiB
read and 16.36 MiB packed per interval. All times in ms per interval.

| Capture | Read / pack | Mean / p95 / p99 | Flips/s / 1% low | FIFO CPU / link wait | GPU commands |
| --- | ---: | ---: | ---: | ---: | ---: |
| depth-map-a1 | 6.27 / 3.79 | 136.68 / 159.43 / 174.46 | 7.316 / 5.59 | 72.65 / 32.50 | 20.26 |
| depth-map-b1 | 3.22 / 4.16 | 145.01 / 198.23 / 220.05 | 6.896 / 4.38 | 73.32 / 34.89 | 20.56 |
| depth-map-b2 | 2.91 / 3.87 | 136.22 / 161.34 / 175.97 | 7.341 / 5.58 | 70.85 / 34.98 | 19.81 |
| depth-map-a2 | 6.18 / 3.74 | 136.57 / 161.49 / 169.54 | 7.322 / 5.68 | 72.50 / 32.59 | 20.28 |

All eight Vulkan fixtures matched cold and warm. No lost events or CPU
samples. Despite faster readback, link waits grew in both comparisons and
the first mapped run had a worse tail. Leave off. Investigate SPU execution
instead of assuming the saved copy determines the flip interval.

## Interpreter targeting and vector readback

Same `f9b9c93` setup as the mapped-depth series, mapped mode off. Each
series starts with the preceding series' last reference run. All samples
cover 100 warm campaign intervals with CPU sampling and no lost events.

First, only `spu_interp.c` changed from SSE4.1 to `-march=znver3` with
FP contraction off. The differential fixture matched 2,097,152 operand
pairs and 40,448 instruction pairs, and handoff tests passed. Estimated
aggregate interpreter CPU increased in both pairs. Removed this build
experiment; the existing Zen 3 post-processing and geometry flags remain.

| Capture | Interpreter CPU ms | Mean / p95 / p99 ms | Flips/s / 1% low |
| --- | ---: | ---: | ---: |
| depth-map-a2 | 131.06 | 136.57 / 161.49 / 169.54 | 7.322 / 5.68 |
| zen-interp-b1 | 145.02 | 137.12 / 163.10 / 178.41 | 7.293 / 5.38 |
| zen-interp-b2 | 146.64 | 136.99 / 163.33 / 167.24 | 7.300 / 5.73 |
| zen-interp-a2 | 129.65 | 137.09 / 161.94 / 168.13 | 7.295 / 5.63 |

Next, `PS3_RSX_VECTOR_READBACK=1` (B) enables the SDK's AVX2 double-precision
Z24S8 packing and direct conversion of whole ARGB rows. `0` (A) restores
scalar Z24S8 and in-place color conversion followed by a copy. Z16 packing
remained enabled. Each campaign run packed 16.36 MiB per interval.

| Capture | Pack ms | Mean / p95 / p99 ms | Flips/s / 1% low | FIFO CPU / link wait ms | GPU command ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| zen-interp-a2 | 3.812 | 137.09 / 161.94 / 168.13 | 7.295 / 5.63 | 72.76 / 32.96 | 20.16 |
| vec-rb-b1 | 2.295 | 134.94 / 159.10 / 168.28 | 7.411 / 5.68 | 70.36 / 34.06 | 20.03 |
| vec-rb-b2 | 2.223 | 137.16 / 163.53 / 166.45 | 7.291 / 5.73 | 72.00 / 34.78 | 19.86 |
| vec-rb-a2 | 3.829 | 137.87 / 161.14 / 170.64 | 7.253 / 5.80 | 72.45 / 34.75 | 20.07 |
| vec-rb-default | 2.285 | 136.35 / 162.29 / 166.88 | 7.334 / 5.69 | 67.32 / 38.96 | 19.79 |

Enabled on AVX2 hosts: packing and mean interval improved in both pairs;
tail changes were mixed. Eight Vulkan scenes matched byte for byte cold
and warm. CTest `readback` compares both depth formats and color conversion
across widths 1–1280, including unaligned destinations and tail guards.

`vec-rb-bot` verified deployment with the new default in Botzone. 100
intervals: 6.511 flips/s, 153.58 / 166.94 / 171.71 ms, 5.73 flips/s low,
1,579.2 draws, 1.394 ms packing 10.33 MiB, 50.93 ms FIFO CPU, 86.39 ms
link wait and 10.53 ms GPU command time. No matched spawn control; this
does not establish a Botzone gain. Investigate the 42.11 ms of unattributed
link waiting before tuning the interpreter further.

## Botzone link attribution and SPU dispatch

On `86187c0`, `bot-pub-watch` added `PPU_WWATCH=11800000`,
`PPU_WWATCH_LEN=0x300000`, `PPU_WWATCH_MAX=2` and
`PS3_FTRACE_MEMORY=11800000:11b00000` to the warm 100-interval Botzone
route with CPU sampling. Run `python3 profiling/fifo_parks.py 100
build/captures/bot-pub-watch` to correlate non-SPU-tagged waits with
unique continuation store attempts at the same address from LR `5DE04`.
95/99 matched, accounting for 14.350 of 15.407 ms/interval. The other
four addresses were outside the watch range. The median attempt-to-resume
delay was 1.969 ms (1.797 ms/interval summed). A store attempt does not
prove commit. This observation does not retroactively assign the untraced
42.11 ms in `vec-rb-bot`. Leave FIFO scheduling and barriers unchanged.
The diagnostic run recorded 6.987 flips/s, 143.12/157.10/160.86 ms mean/p95/p99
and a 5.81 flips/s low. Do not compare its timing with uninstrumented runs.

The same profile attributed 18.12 aggregate CPU ms/interval to
`spu_task_launch_check`. Retest `K3_OPT_SPU_DRAIN` in isolation: compile
`spu_drain.c` and `spu_lockstep.c` at `-O2` (B) versus the empty-build-type
reference (A). No extra Vulkan batching or memory watch. Same no-video
campaign, warm shader seed, copied HDD0, tmpfs HDD1, `--cpu -n 100`.

| Capture | Launch check CPU ms | Mean / p95 / p99 ms | Flips/s / 1% low | FIFO CPU / link ms | GPU commands ms | Draws |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| drain-a1 | 18.45 | 135.18 / 159.55 / 176.29 | 7.398 / 5.44 | 68.91 / 35.69 | 20.09 | 1521.1 |
| drain-b1 | 11.31 | 132.84 / 154.20 / 163.81 | 7.528 / 6.05 | 69.26 / 32.48 | 19.92 | 1520.7 |
| drain-b2 | 11.08 | 133.21 / 157.94 / 162.65 | 7.507 / 5.95 | 68.38 / 34.50 | 20.06 | 1521.2 |
| drain-a2 | 18.13 | 136.44 / 162.94 / 175.76 | 7.329 / 5.67 | 69.01 / 36.80 | 20.10 | 1519.5 |
| drain-default | 11.02 | 132.18 / 156.97 / 162.57 | 7.565 / 5.76 | 68.34 / 33.46 | 20.06 | 1519.3 |
| drain-bot | 10.80 | 142.37 / 164.30 / 174.95 | 7.024 / 5.52 | 58.59 / 64.49 | 13.03 | 1864.8 |

Enable by default: both campaign pairs improved mean and tail latency.
CPU estimates sum across workers. No lost samples, major faults or FIFO
parks ≥90 ms in these six captures. CTest passed 3/3 and the SDK handoff
fixture passed 32 cases at `-O2`. The last two runs used the default after
clearing the cache override. Botzone verified deployment only; the objective
differed. Its interpreter still accounted for 231.75 aggregate CPU ms per
interval. Next, identify the hot interpreted images before lifting more jobs.

## Native scene jobs after SPU drain optimization

On `909467f`, `interp-bot-inventory` (100 Botzone intervals,
`SPU_INTERP_STATS=1`) identified KdTree and WWS 01191700. All 1,402 and
319 sampled instruction blocks respectively matched the local ELF. These
are sampled hot pages, not CPU shares. The leaf differential fixture passed
22,176 comparisons across 693 entries, not a whole-scene equivalence test.

Warm isolated campaign with `--prime build/bot-nav/spirv --tmp-hdd1 --cpu`,
no interpreter stats. `kd-` changed only `PS3_K3_KDTREE` (A=0, B=1);
`wws16-` changed only `PS3_K3_GFX_LIFTS` (A=263, B=279). Both used
a1/b1/b2/a2 at 100 intervals each; KdTree also ran b3/a3/a4/b4 at 150
each. Pool raw intervals per variant, including outliers:

```sh
python3 profiling/campaign_table.py --pool build/captures/kd-a[1-4]
python3 profiling/campaign_table.py --pool build/captures/kd-b[1-4]
```

Use matched routes and window lengths across variants. The table reports
per-run stage timings; pooling also reads `frame.ftrace` or its `.zst`
archive (requires `zstd`). No trace or CPU sample losses or campaign
FIFO parks ≥90 ms. Transfer byte counts unavailable.

| Variant | N | Flips/s | Mean / p95 / p99 / max ms | 1% low |
| --- | ---: | ---: | ---: | ---: |
| kd-a | 500 | 7.595 | 131.66 / 158.66 / 169.71 / 176.83 | 5.81 |
| kd-b | 500 | 7.712 | 129.66 / 154.42 / 170.33 / 199.29 | 5.57 |
| wws16-a | 200 | 7.540 | 132.63 / 157.22 / 166.14 / 173.09 | 5.85 |
| wws16-b | 200 | 7.549 | 132.47 / 158.85 / 164.18 / 169.84 | 5.91 |

KdTree improved all four means, with 1,756/1,756 native bodies timed.
The worst interval (`kd-b4` #59) coincided with 13 major faults including
RADV mappings and no recorded link wait. `kd-b1` also lost tail performance
without major faults. In Botzone `kd-bot-b1` then `kd-bot-a1` ran 800 jobs
each over 100 intervals. Interpreter CPU fell from 233.24 to 161.74 ms per
interval, plus 24.45 ms native body CPU. Means of 148.42 vs 136.06 ms
include two reference parks (520 and 365 ms); no sustained gain inferred.

WWS 01191700 reduced aggregate interpreter CPU from 130.58 to 110.33 ms
with roughly one job per interval, but p95 rose in both pairs. Keep both
jobs opt-in. Investigate `Gfx.Post.Unlock` waits in the slow campaign
intervals, separately from driver residency.

## Worker cost and wait displacement

Starting at `0f28c2d`, retest candidates for lower CPU cost even when
throughput is flat. `host_stalls.py` sums sampled Linux schedstat runtime
and runnable delay across game threads in the flip window, prorating samples
at the edges. These are estimates: short-lived tasks can be missed. Neither
sum is wall time. `campaign_table.py` prints both, or `-` for older reports.

Warm isolated campaign, `--qa .local/qa --prime build/bot-nav/spirv
--tmp-hdd1 --cpu -n 150`, capture in tmpfs. Each `eff-` prefix below ran
a1/b1/b2/a2 except `bundle` (b1/a1/a2/b2). `tree` also ran b3/a3/a4/b4.
Use `python3 profiling/campaign_table.py --pool build/captures/eff-bundle-a[12]`
and repeat with `b[12]`. Timing in ms per RSX interval, percentiles pooled.

| Prefix | CPU/queue | Unlock | FIFO wall/CPU/link | Submit/fence/NV0039 | GPU / draws | Mean/p95/p99/max | Flips/s / low |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| tree-a | 779.64/47.29 | 31.12 | 90.94/66.99/36.50 | 6.63/24.15/1.45 | 18.47/1425 | 131.38/157.72/174.01/188.51 | 7.611/5.63 |
| tree-b | 773.69/48.81 | 29.65 | 91.66/67.59/35.20 | 6.70/24.25/1.43 | 18.59/1422 | 130.59/156.50/167.01/185.16 | 7.657/5.73 |
| poll-a | 773.40/43.97 | 30.77 | 91.04/67.20/35.45 | 6.66/24.10/1.45 | 18.51/1425 | 130.66/156.89/165.78/172.50 | 7.654/5.86 |
| poll-b | 815.08/48.08 | 31.61 | 92.33/68.44/36.60 | 6.74/24.05/1.50 | 18.49/1425 | 132.96/156.53/162.78/179.07 | 7.521/5.75 |
| up-a | 767.30/43.86 | 28.69 | 91.34/67.74/35.06 | 6.62/23.84/1.30 | 18.48/1426 | 130.19/156.82/168.91/173.28 | 7.681/5.82 |
| up-b | 763.88/44.43 | 28.49 | 90.70/67.24/34.95 | 6.64/23.73/1.29 | 18.37/1425 | 129.46/156.59/165.87/174.46 | 7.725/5.85 |
| wws-a | 787.87/44.34 | 29.13 | 90.81/67.46/36.64 | 6.51/23.54/1.31 | 18.36/1424 | 131.27/160.12/166.16/178.06 | 7.618/5.71 |
| wws-b | 769.54/45.97 | 28.25 | 90.53/66.90/36.14 | 6.57/23.83/1.27 | 18.45/1426 | 130.54/156.70/164.36/183.50 | 7.660/5.84 |
| bundle-a | 814.70/48.05 | 31.39 | 90.93/67.43/38.31 | 6.56/23.68/1.27 | 18.33/1424 | 133.24/161.25/170.06/174.46 | 7.505/5.78 |
| bundle-b | 777.36/43.77 | 29.29 | 90.57/67.25/36.53 | 6.59/23.63/1.33 | 18.42/1425 | 130.97/161.46/168.38/178.73 | 7.635/5.76 |

- `tree`: enable `PS3_K3_KDTREE` on Linux. CPU fell in three of four
  current pairs and all four earlier `kd` pairs. Keep b1 in the totals:
  it used 820.24 ms CPU and lost throughput. `poll` independently tested
  `PS3_SPU_LOCK_POLL=1` against 0 on the previous defaults; reject it.
- `up`: enable `PS3_K3_UPSAMPLE_FIXED` on top of KdTree. At 26,850 jobs
  per run, Upsample CPU fell from 12.09/11.88 to 10.96/10.96. Verified 6,144
  GPR/LS comparisons including altered selectors, 16 captured states and
  22,752 WWS leaf comparisons. `wws` tested mask 279 against 263 on top of
  both defaults. Keep 263: CPU rose in pair 1 and fence waits rose in both.
- `bundle`: both switches explicitly 0 versus both unset. CPU fell by
  5.95 and 68.75 ms; the high a2 baseline contributes most of the pooled
  reduction. Queue, FIFO link and fence waits fell on average. GPU time
  rose 0.09 ms, NV0039 0.06 ms; no consistent tail gain. No major faults
  in up, wws or bundle. Tree and poll had 29 and 6 respectively. No lost
  trace or CPU samples or FIFO parks ≥90 ms. Transfer sizes unavailable.
- `eff-defaultbot-b1`: verified offline deployment with both defaults, 100
  intervals at 7.350 flips/s, 136.06/156.74/163.34 ms, 5.50 low, one major
  fault. No Botzone speedup inferred. Investigate worker variability before
  enabling other kernels, particularly `01181E80`: reanalysis of `rowbuild`
  shows higher aggregate CPU in both pairs despite lower body cost.

## Selected measurements

### SPU interpreter handoff, warm caches

The following matched runs used guarded fiber stacks, temporary HDD1,
`PS3_RSX_VERTEX_BATCH=1`, `PS3RECOMP_VK_REUSE_READBACK=1` and
`PS3_SPU_IMAGE_CACHE=1`. These were overrides at the time and are now Linux
defaults. Set each to `0` to restore its reference path. Both
builds decoded operands on use. Only `K3_SPU_REJOIN_LIMIT` changed.

| Metric | `warm-zen-inline` (off) | `warm-zen-bound` (on) |
| --- | ---: | ---: |
| Intervals | 100 | 100 |
| RSX flips/s | 6.843 | 7.052 |
| Mean / p95 / p99 (ms) | 146.14 / 174.59 / 180.86 | 141.80 / 164.48 / 177.11 |
| 1% low (flips/s) | 5.39 | 5.52 |
| FIFO wall / thread CPU (ms) | 103.346 / 76.142 | 106.188 / 78.473 |
| Guest FIFO link wait (ms) | 39.223 | 31.672 |
| Vulkan command buffers (ms) | 20.092 | 20.240 |
| Device-wide GPU busy | 21.6% | 22.7% |
| Draws per interval | 1,517.2 | 1,521.4 |
| CPU submit / fence wait (ms) | 7.300 / 26.879 | 7.628 / 27.715 |
| NV0039 transfers (ms) | 1.386 | 1.428 |
| Present finish (ms) / host presents (total) | 0.752 / 168 | 0.807 / 175 |
| Link waits ≥90 / ≥250 / ≥1,000 ms | 0 / 0 / 0 | 0 / 0 / 0 |
| Lost trace events / CPU samples | 0 / 0 | 0 / 0 |

The mean improved by 4.34 ms. Aggregate sampled `spu_lookup` CPU fell from
30.14 to 11.02 ms per interval. FIFO thread CPU increased, so the whole-frame
gain should not be attributed to a faster FIFO. Geometry link waiting fell
from 13.22 to 3.59 ms, while the post-processing unlock wait rose from 25.96
to 28.09 ms.

The second capture spent 46.659 ms in texture/feedback processing, moved
25.69 MiB of depth data per interval and spent 7.111 ms packaging depth for
guest memory. The fence and transfer stages overlap other work. **Do not add
these timings.** Vulkan timestamps cover measured command buffers. GPU busy
comes from device-wide Linux sysfs samples, not shader occupancy.

### Integration checks before the post-processing experiments

| Capture | Intervals | Flips/s | Mean / p95 / p99 (ms) | 1% low | FIFO CPU (ms) | Draws/interval |
| --- | ---: | ---: | --- | ---: | ---: | ---: |
| `warm-visari` | 100 | 6.616 | 151.14 / 177.79 / 188.03 | 5.27 | 96.246 | 1,520.0 |
| `warm-staging` (+ readback reuse) | 100 | 6.759 | 147.95 / 178.33 / 187.27 | 5.34 | 90.027 | 1,522.6 |
| `warm-vertices` (+ vertex batching) | 100 | 6.932 | 144.27 / 173.96 / 181.46 | 5.39 | 77.146 | 1,517.9 |
| `warm-images` (+ SPU image cache) | 100 | 7.031 | 142.23 / 166.35 / 172.69 | 5.67 | 77.942 | 1,520.9 |
| `warm-integrated-resume` (defaults) | 100 | 7.153 | 139.80 / 162.31 / 176.99 | 5.65 | 76.180 | 1,519.7 |
| `cold-integrated` (clean export) | 40 | 6.005 | 166.52 / 329.31 / 596.87 | 1.68 | 110.225 | 1,306.3 |

Reuse reduced depth processing from 10.712 to 6.001 ms. Batching reduced
vertex preparation from 25.427 to 12.941 ms. The integrated warm run reused
37.33 MiB of readback storage per interval; this is not a count of bytes
avoided on the bus. The last two warm rows test the same settings, so their
difference is not an additional optimization. The shorter cold run checks
startup and campaign entry only. See [post-processing](post-processing.md)
for the subsequent experiment.

### Earlier cold-cache comparison

| Capture | N | Flips/s | Mean / p95 / p99 (ms) | 1% low | Draws/interval |
| --- | ---: | ---: | --- | ---: | ---: |
| `cold-gfx-reference` | 60 | 4.021 | 248.71 / 441.51 / 755.13 | 1.32 | 1,571.8 |
| `cold-gfx-default` | 60 | 4.415 | 226.52 / 428.16 / 694.60 | 1.44 | 1,569.3 |

This older comparison combined three graphics overlays with depth-of-field
batching and offsets. It does not isolate one technique and is not the cold
counterpart of `warm-zen-bound`.

### Short experiments and stalls

Two 40-interval runs with the same executable accepted 864 KiB of text
prefetch advice in the second run and measured 136.99 versus 137.26 ms.
Neither recorded a major fault in the measured window. That result cannot
establish that prefetch prevents stalls. Additional MLAA kernels reduced
sampled MLAA CPU from 19.61 to 12.86 ms, but the interval mean was 138.05 ms.

An earlier capture included a 3,691.73 ms interval with a 3,541.75 ms wait on
a FIFO link. Other traces showed workers blocked in filesystem and page-in
paths. Moving HDD1 to tmpfs reduced observed blocked file operations without
improving mean throughput in the matched 100-interval pair (6.171 versus
6.120 flips/s). Neither a single storage cause nor a universal fix is known.

Comparisons are meaningful within a matched pair. Changing the interval count
changes the scene mix: the short route often issues about 1,300 draws per
interval, compared with about 1,520 in the longer route. A 30 FPS budget is
33.33 ms and a 60 FPS budget is 16.67 ms. Both remain targets.

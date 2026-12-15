# Native renderer — Early Proof of Concept

## Manual cumulative profile (base `c749245`)

Run `./scripts/native.sh 5` from the project root after rebuilding the
Linux executable. The default disc view is `.local/no-video`; an optional
second argument selects another disc root. This is an interactive launch
using the normal save directory, menus and controller. No pad script or
checkpoint selection is injected. Close the game before changing level.

| Level | Adds to the previous level |
|---|---|
| 0 | Reference renderer, FXAA by launcher default, batched reports |
| 1 | Hybrid transforms and U16 compaction, direct state writes in selected non-executing windows; retain the RSX mirror |
| 2 | Publish complete 32-bit color rows from completed Vulkan staging memory without an intermediate host image |
| 3 | Reuse unchanged own-target snapshots; up to 128 retired texture slots within the existing 64 MiB budget |
| 4 | Direct mapped scene composition, paired blur jobs and eligible parallel motion/DoF loops (`K3_POST_COMPUTE=ON`, Zen 3 post and Vulkan) |
| 5 | Register 01140F00 and 010E4380 native overlays, with PB selector tables when enabled; mask 2047 |
| 6 | One helper shares vertex decoding in 256-vertex chunks on prepared draws with at least 2048 vertices and 128 KiB output |
| 6b | Same as 6, with temporary serial decoding after missed wakeups or long joins |
| 6c | Same as 6b, plus Vulkan occlusion queries for single-quad light proxies |
| 6d | Same as 6c, plus one fragment texture descriptor snapshot per draw |
| 6e | Same as 6d, plus a fast SPU launch check |
| 6f | Same as 6e, plus direct SPU function lookup (experimental) |
| 6g | Same as 6f, plus bounded PAUSE backoff on contested reservation locks |
| 6h | Same as 6g, plus grouped arithmetic checks in Skinning and LightProbes |
| 6i | Same as 6h, with a 2 ms outer FIFO wait after the first flip |

### Campaign startup and FIFO cadence (base `1c301b0`)

The 6h interactive log showed a 4,220.7 ms presentation gap about 14.6 s
after the first FXAA scene copy. WAIT_SIGNAL also occurred without gaps.
No causal attribution yet. `PS3_K3_HUD_TRACE=1` now records process I/O,
major faults, CPU and presenter CPU on window gaps >=250 ms, plus long
frame-clock stages (`[hud-stall]`, `[frame-stall]`). These are elapsed
times including scheduling delays, not exclusive CPU times.

Isolated warm no-video campaign, `--cpu --launcher-aa -n 240`, seed
`build/bot-nav/spirv`. Use temporary HDD1 except `start-disk` and
`final-6i`. Times in ms. Compare within rows only. Controls omitted
the tested variable. No measured gameplay interval reproduced the gap.

| Trial | Flips/s | Mean/p95/p99/max | 1% low | Presents |
| --- | --- | --- | --- | --- |
| `start-disk` → `visari-start-ram` | 11.621 → 11.463 | 86.05/106.49/114.43/116.70 → 87.24/109.63/118.01/121.94 | 8.67 → 8.33 | 379 → 387 |
| `visari-poll` d1/12/13/d4, 4 → 1 ms | 11.260 → 11.466 | 88.81/109.45/115.04/119.48 → 87.22/110.50/117.47/129.96 | 8.58 → 8.20 | 782 → 911 |
| `visari-two` 11/d2/d3/14, 4 → 2 ms | 11.329 → 11.457 | 88.27/110.11/118.21/124.12 → 87.28/107.23/116.61/122.37 | 8.29 → 8.38 | 792 → 867 |
| `visari-prefault` d1/12/13/d4, 2 ms plus executable prefault | 11.513 → 11.445 | 86.86/107.63/113.73/117.20 → 87.37/107.50/113.12/119.26 | 8.65 → 8.60 | 856 → 868 |

Reject RAM as a general fix despite removing four blocked cache write
samples, 1 ms for tail latency, and prefault (313,560 KiB, 16.2–16.3 ms)
for lower throughput. Retain 2 ms opt-in (`PS3_K3_FIFO_FAST_POLL=1`),
same tick scheduling and guest synchronization. FIFO wall/CPU/link
61.58/44.81/23.22 → 62.02/45.19/22.77, submit/fence/NV0039
3.04/16.21/1.32 → 3.05/16.20/1.31, GPU 17.67/26.85% → 17.76/27.2%,
~1,285 draws, 14.24–14.26 MiB uploads, 64.58 MiB feedback. Four major
fault samples in poll-12, two in two-d2. No trace or CPU sample losses.
Host presents are not unique frames. `final-6i` with HUD tracing: 11.497
flips/s, 86.98/107.89/112.24/113.73, low 8.87, 429 presents. The final
FIFO stage included the synchronous 8,600,378-span QA dump (4,872 ms
stage, outside measurement); no such dump in the interactive log.
CTest 7/7. Check the interactive startup again before promotion.

### Geometry kernels (base `839d13c`)

`./scripts/native.sh 6h` enables `PS3_K3_GEOMETRY_BATCH=1` (6g: 0).
In the AVX2 kernels, accumulate four independent magnitude maxima up
to the first local-store write. Preserve RTZ and zero canonicalization.
On exceptional results, restore the current iteration's live inputs and
resume the checked kernel before any store. Keep the checked suffix,
including any loads that may alias earlier stores. 5868 requires the
existing Skinning conversion path.

Private offline replay, eight captured states per Skinning loop, ABBA
twice with geometry SIMD and conversions on, thread CPU µs/call.
Grouped checks alone (200 calls/state) moved 5868 from 22.23 to 20.52.
With single-source shuffles, vector shifts and unsigned conversion
(800 calls/state), 53F8 16.51 → 14.30, 5868 22.03 → 18.99. Leave
5D48 unchanged (4.45 → 4.46) and omit unmeasured 5F38. Synthetic
zero-data 4638, 64–512 iterations, 5.86 → 5.57; no captured timing.
`PS3_K3_GEOMETRY_BATCH=1 python3 tests/test_blurs.py k3_wws_skinning
k3_wws_01100f00 mlaa` passed 2,560 geometry and 2,048 MLAA state
comparisons plus 3M conversion checks. CTest 7/7 passed. Opt-in pending
interactive testing; no whole-job, FIFO wait or frame-rate claim.

### Reservation contention (base `9d1cf5f`)

`./scripts/native.sh 6g` sets `PS3_K3_LOCK_BACKOFF=1` (6f: 0).
After a failed exchange, issue 2, 4, then at most 8 PAUSE instructions
per retry to reduce cache line traffic. Same acquire/release and reservation
operations; an explicit `PS3_SPU_LOCK_POLL=1` takes precedence.

Warm isolated campaign, no videos, temporary HDD1, launcher FXAA, CPU
sampling, `build/bot-nav/spirv`. Pre-change `reservebase-d1` (100):
10.751 flips/s, mean/p95/p99/max 93.01/110.98/116.14/117.13 ms, low 8.54.
Compare only within each series, controls omitted the override.
`reserve-11/d2/d3/14` BAAB (100 each) rejected a 32-pause cap:
10.742 → 10.850 flips/s, mean/p95/p99/max 93.09/110.63/117.16/118.16
→ 92.17/111.53/115.78/122.26 ms, low 8.48 → 8.20. Lock CPU 16.18 →
15.43 ms; the worst interval included a 28.90 ms geometry link.

`reserve8-d1/12/13/d4` ABBA (150 each), 8-pause cap: 11.154 → 11.164
flips/s, mean/p95/p99/max 89.65/108.77/115.07/123.07 →
89.58/108.40/114.90/118.55 ms, low 8.47 → 8.52. Sampled lock CPU
14.29 → 13.66 ms, FIFO wall/CPU/link 61.90/44.48/24.38 →
61.33/44.07/24.81, submit/fence/NV0039 3.10/16.70/1.28 →
3.11/16.55/1.28, GPU 18.03/26.65% → 17.85/26.5%, ~1,310 draws,
490 → 494 presents. Uploads 14.75–14.89 MiB, feedback/depth 69.38/25.47
MiB. One major fault in `reserve8-13` interval 34 (83.85 ms), retained.
All five inputs acknowledged per run; no lost samples or ≥90 ms parks.
Pinned SDK replay, SPU context registry fixtures and CTest 7/7 passed.
Keep experimental: mixed pairs and higher link wait. No interactive or
pixel comparison. Investigate the geometry waits in intervals 5–7.

### FIFO producer dispatch (base `52f50a4`)

Warm isolated no-video campaign, temporary HDD1, `build/bot-nav/spirv`,
launcher FXAA, CPU sampling, 100 intervals per capture. Compare within
each series only. `launch-d1/12/13/d4` ABBA tested 6d vs
`PS3_K3_FAST_LAUNCH=1`: avoid inactive diagnostics and impossible stack
resets for policy steps or depth-zero nonzero PCs. Keep step accounting,
PC history, live flow watches, interrupts and all FIFO publication points.
`directspu-11/d2/d3/14` BAAB tested 6e vs the SDK's existing
`PS3_SPU_DIRECT_LOOKUP=1`. Controls omitted the tested variable.

| Metric (ms unless specified) | 6d → 6e | 6e → 6f |
| --- | --- | --- |
| Sampled launch / lookup CPU respectively | 12.42 → 8.07 | 11.70 → 5.92 |
| FIFO wall/CPU/link | 65.53/46.37/25.57 → 65.01/46.09/24.52 | 64.89/46.01/24.86 → 65.27/46.33/24.25 |
| Mean/p95/p99/max | 94.53/112.06/116.80/120.86 → 92.90/111.37/119.21/124.43 | 93.16/109.36/113.41/116.46 → 92.97/109.69/114.61/125.06 |
| Flips/s and 1% low | 10.579/8.39 → 10.765/8.10 | 10.734/8.64 → 10.757/8.16 |
| Submit/fence/NV0039 | 3.35/18.35/1.26 → 3.28/18.15/1.28 | 3.36/18.21/1.27 → 3.31/18.12/1.27 |
| GPU/busy | 19.62/26.95% → 19.57/27.15% | 19.58/27.15% → 19.50/27.25% |
| Draws per interval / total presents | 1398/329 → 1393/326 | 1397/328 → 1395/331 |

Five acknowledged inputs each, uploads 15.20–15.21 MiB and feedback
95.34 MiB per interval. No sampled major faults, trace/CPU losses or
≥90 ms parks. Both candidate maxima included a wait at 11A50878
without a matched writer and a geometry wait at 11A60BB4. Investigate
that pair before promotion. Keep both opt-in: worse tail latency, no
interactive or pixel comparison. Pinned SDK replay and CTest 7/7 passed.

### Draw texture descriptors (base `b23966c`)

`./scripts/native.sh 6d` sets `PS3_K3_DRAW_TEXTURES=1` instead of 0 (6c).
Decode the sixteen fragment texture registers once for pipeline analysis
and binding; keep guest data, resource lookup and invalidation live.
`txcheck` used `verify` for 12 intervals and compared each reused descriptor
against a fresh decode without mismatch. CTest 7/7 and pinned SDK replay passed.

Warm isolated campaign, no videos, temporary HDD1, `build/bot-nav/spirv`,
launcher FXAA and CPU sampling. ABBA 60 intervals each: `txdesc-01`
(pre-change build), `txpair-11`, `txpair-12`, `txpair-03`. Pipeline lookup
3.82 → 3.60 ms (2.64 → 2.49 µs/draw), texture binding 25.16 → 25.33 ms.
Pooled 10.219 → 10.250 flips/s; mean/p95/p99/max 97.86/117.03/127.44/129.47
→ 97.56/116.16/122.33/123.70 ms, 1% low 7.78 → 8.13. Presents 191 → 190.
FIFO wall/CPU/link 69.06/47.54/25.62 → 68.65/47.62/25.74 ms, fence
20.54 → 20.21, NV0039 1.26 → 1.26 ms, GPU 21.85 → 21.54 ms,
busy 27.2 → 26.6%, ~1,446 draws and 15.65–15.67 MiB uploads per interval.
All five inputs acknowledged, no dropped trace/CPU samples or sampled major
faults. Keep opt-in: small overall difference, no pixel or interactive
comparison. Recheck FIFO producer waits in longer runs.

### Light visibility (base `ed90e72`)

`./scripts/native.sh 6c` enables `PS3_K3_LIGHT_VISIBILITY=1`. In `nr-tex`,
149 clear/report intervals contained a single quad with LEQUAL testing,
no color mask and no depth writes. Returning visible unconditionally can
allow hidden emitters to produce flares. Measure only this pattern with
a real depth attachment, consume each query once, and return zero only
for a completed query with no passing samples. Retain 0xffff for visible
or unknown results. This is binary visibility, not exact sample counting.
The eight-report bound, timestamps and publication after GPU completion
remain in place. Reset groups of 32 outside render passes in a 256-slot pool.

Isolated warm campaign, no videos, temporary HDD1, launcher FXAA,
`build/bot-nav/spirv`. Initial `light-6b` missed the gameplay marker;
`light-postref` reached it. In a separate diagnostic build, `light-control`
and `light-ref` measured queries but kept all proxies visible (6b and
6b-postref). Both showed bright spots on the cabin floor and characters.
`light-depth` used zero for occluded proxies and removed those spots
(60 intervals each). Captures are private and not frame-locked.

Final `light-6c`: 150 intervals, every third presentation dumped, 106
distinct consecutive samples saved, zero lost trace events. The same
floor and torso artifacts were absent in the matched view. The log
reported 18,389 occluded of 24,576 measured before trace completion,
including startup. No clear black coat flash reproduced. Check later
campaign scenes and any missing visible lights before promotion.
Diagnostic only: 10.715 flips/s, 93.33/113.40/120.63 ms mean/p95/p99,
8.14 low, 251 presents. FIFO wall/CPU/link 60.06/43.32/22.80 ms,
submit/fence 3.00/16.28 ms, GPU 17.91 ms/25.5%, 1,310 draws. No
worker CPU samples or interactive rate comparison. SDK patch replay
and the GCM and draw fixtures passed.

Manual level 6 after `56f1f49`: clean exit, occasional FPS drops, no
reported graphical issues. The log does not attribute the drops. Compare
`./scripts/native.sh 6b` with `6` in the same scene. Level 6b skips the next
8 eligible helper wakeups after an unclaimed job, 32 after a join of at
least 100 µs or 128 after a join of at least 1 ms. It always finishes
the current draw first. `[vertex-backoff]` reports sampled decisions.

Manual campaign report (`589bfe2`, 6b): intermittent black flashes on
other characters' coats and apparent bloom through walls and floors.
The log shows late helper starts and slow joins, not a causal link to
either visual issue. Compare the same checkpoint, camera and movement;
record each symptom independently. No automated runs for this report.

| Argument to `scripts/native.sh` | Change relative to 6b |
|---|---|
| `5` | Serial vertex decode, including no helper backoff |
| `6b-postref` | Remove the stage 4 compute profile, keeping FXAA |
| `6b-snapshot` | Disable retained feedback and restore the original image pool |
| `6b-fullhash` | Full guest texture hashes on each frame's first cache check; does not detect all within-frame writes |
| `0` | Reference for issues that persist across profiles |

Manual startup failure (`92eb4bc`, level 6): SIGABRT during `cellPadInit`
in SDL2-compat `SDL_NumJoysticks`. The core had no vertex helper thread,
no pending work and a zero chunk cursor. Serialize Linux controller access
and Vulkan event pumping as a mitigation; earlier heap corruption is still
possible. Default to level 5 pending manual confirmation.

Manual level 5 feedback (`634b772`): higher FPS peaks, no observed visual
issues. No sustained FPS or percentile measurements. Level 6 uses the same
FIFO owner for all Vulkan calls and lets it finish without waiting for an
unclaimed job. Compare with level 5 for stutter and geometry errors.
No automated gameplay or differential results for this profile. The previous
2047 timing tails and scene composition costs are reasons to keep these
levels opt-in. Use the preceding level to isolate a regression. The normal
launcher does not select these levels. This is still a hybrid implementation:
draw execution, unsupported packets, guest-visible transfers, some post jobs
and SPU scheduling remain on the existing paths.

Linux x86-64, base `a71ee2b`. `scripts/run.sh --renderer hybrid` opts into
two synchronous substitutions. The default is `legacy`. The custom FIFO
walker is a separate setting; `--fifo legacy` bypasses its packet path.

* Directly consume aligned transform packets in the known MAIN arena,
  one big-endian word at a time. Retain the dispatch bank and command
  mirror. Fall back on read diagnostics, crossing a mapping boundary or
  an unsupported method. No report, semaphore or draw is deferred.
* Compact single-base U16 indices while reading them. Keep restart cuts in
  occurrence space and retain the first occurrence of each vertex. The
  contiguous case without restarts avoids a branch per occurrence.
  `PS3_K3_FUSED_INDEX=0` isolates transforms in hybrid mode.

## Private diagnostics

Use a fresh directory under `build/` and an isolated no-video QA root:

```sh
PS3_K3_RENDERER=hybrid python3 profiling/campaign.py build/captures/sample \
  --capture-stream --launcher-aa --qa .local/qa --prime build/bot-nav/spirv \
  --tmp-hdd1 --cpu -n 12
frame=build/captures/sample/frame.vsr
build/visari-replay "$frame" "$frame.tex"
build/visari-indices "$frame.idx"
```

Add `--botzone -n 40` for the alternate route. The runner invokes both
checks. Between the fourth and fifth eligible FIFO flips it saves local
ABI data (including private game content) with exclusive creation and mode
0600. Keep all three files together and private. Use the same SDK build.
Do not use these runs for throughput measurements: they include file I/O
and disable fused index collection during the recorded interval.

* `.vsr`: initial and final dispatcher state with callbacks removed, plus
  up to 1,048,576 normalized method writes. Compare against the SDK after
  every substituted block and against the captured final state.
* `.idx`: up to 64 MiB of eligible references after restart filtering.
  Compare both unique prefixes and occurrence maps. Worker throughput is
  for independent immutable inputs only; live draws remain ordered.
* `.tex`: up to 128 MiB of input and output from tightly packed 2D/face
  uploads. Recompute layouts and compare decoded bytes. Cache hits, volume
  uploads and resident render targets are outside this check.

These are component replays. Full Vulkan frame replay still needs shader,
vertex and attachment data, resource versions, transfers and ordered guest
publications. Dispatcher equality alone cannot establish pixel equivalence.

## Campaign results

720p headless, launcher FXAA, isolated HDDs, warm shader seed, CPU sampling.
Each leg has 100 intervals. Numbers are flips, not interactive frame rates.

| Experiment | flips/s | mean/p95/p99 ms | 1% low | max ms |
|---|---:|---:|---:|---:|
| `nrab` legacy | 10.065 | 99.36/119.33/125.37 | 7.07 | 147.64 |
| `nrab` transforms | 10.127 | 98.75/115.51/121.59 | 8.08 | 125.06 |
| `nrfast` + `nrrev` transforms | 10.055 | 99.45/118.53/124.78 | 7.77 | 133.01 |
| `nrfast` + `nrrev` transforms and fused indices | 10.269 | 97.38/115.95/121.54 | 8.09 | 125.02 |

`nrab` ABBA reduced FIFO CPU from 53.58 to 52.35 ms. The first fused loop
(`nridx`, BAAB) was nearly neutral at 98.10 vs 98.04 ms. Specializing the
contiguous run (`nrfast` ABBA, `nrrev` BAAB) reduced vertex preparation
from 11.90 to 8.37 ms. FIFO CPU fell from 53.51 to 49.61 ms while link
wait rose from 23.07 to 24.98 ms. GPU time remained around 19.5 ms.
These measurements overlap. The largest remaining CPU-side group in
`nrrev-14` was textures/feedback (25.15 ms including 5.70 ms of waits).

## Differential checks (`b32945e`)

The recorded interval is a correctness sample, not a timing sample.
`nr-tex` used a 12-interval campaign route; `nr-tex-bot` used 40 intervals
and showed deployed Botzone gameplay. Both used hybrid, launcher FXAA,
`build/bot-nav/spirv`, temporary HDD1 and CPU samples.

| Capture | Methods | Transform packets | U16 references / unique | Levels / decoded bytes |
|---|---:|---:|---:|---:|
| `nr-tex` | 133559 | 7974 | 789561 / 383634 | 253 / 21133368 |
| `nr-tex-bot` | 163479 | 7127 | 1256922 / 653094 | 332 / 17898416 |

All three comparisons matched. The campaign texture data also matched
with `PS3_RSX_VECTOR_FP16=1` in the replay process. Flipping one bit in
the last decoded level caused rejection at method 133308. The earlier
`nr-ref`, `nr-bot`, `nr-index` and `nr-bot-index` samples covered the
dispatcher and, for the latter two, U16 remapping only.

CTest passed 7/7, including restart and contiguous draws, and the pinned
SDK regenerated identically. Eight synthetic Vulkan readbacks matched
with fused indices toggled. They do not establish coverage of the fast
path in every scene. Keep hybrid opt-in until guest publications and
rendered attachments can be compared on the same recorded gameplay inputs.

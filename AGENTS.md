# Project Visari development guide

Linux x86-64 only. Target Killzone 3 BCUS98234 1.00. Keep public documentation
in English and describe the project as an **Early Proof of Concept**. Use
[README.md](README.md) for scope, [docs/build.md](docs/build.md) for setup and
[docs/architecture.md](docs/architecture.md) for translation boundaries.

## Before changing code

- Inspect `git status -sb`, the current revision, local build options and
  running sessions. Preserve user changes, saves and the original disc.
  Do not stop, restart or inject input into a user's interactive session.
- Read [the measurement log](docs/performance.md) and
  [post-processing notes](docs/post-processing.md) before repeating work.
  State the bottleneck, proposed change, reference path and rejection criteria.
- Maintain code in `src/`, `src/policy/` and `src/hooks/`. Regenerate from
  verified inputs; never hand-edit a lift as the lasting fix. SDK changes
  belong in `sdk/patches/` or `sdk/overlay/` (see [sdk/README.md](sdk/README.md)).
  Patches apply in filename order. Test against the pinned revision in a
  fresh tree, not just the developer's already-patched SDK.

## Measurement and optimization loop

1. **Build and run a baseline.** Follow the README for initial generation.
   For incremental work run `cmake --build build --parallel 4` and
   `ctest --test-dir build --output-on-failure`. After an interrupted link,
   check `readelf -d build/Killzone3Recomp` before running. Use the no-video
   disc view and manual input for interactive testing. Keep original MLAA
   and 100% DoF. F3 toggles the HUD; F4 is a diagnostic.
2. **Capture performance.** Use the isolated route below. Report interactive
   presentation FPS separately from RSX flips/s and host presents. Record
   mean/p95/p99 interval, 1% low, longest pauses, CPU samples, FIFO CPU/wall,
   link and fence waits, transfers, draw count, GPU command time and device
   busy when available. Report missing data explicitly. Never sum overlapping
   waits, worker CPU times or CPU and GPU wall times as a frame duration.
3. **Identify the limiting work.** Inspect `profile.txt`, `stalls.txt`,
   `faults.txt`, `cpu.txt` when available, and `runtime.log`. Correlate the
   slow interval with FIFO producers, WWS jobs, residency, page faults and
   host scheduling. A busy function may be off the critical path.
4. **Change one variable.** Prefer native C/C++ and low-level reductions in
   dispatch, allocation or copying. Consider guarded SIMD and Vulkan compute
   only where measured. Keep a selectable reference. Avoid unrelated tuning,
   reduced resolution, skipped effects or speculative synchronization changes.
5. **Rebuild and replay.** Use identical disc revision, HDD0 template, shader
   cache seed, driver, build flags, instrumentation, route and interval count.
   Run serially, use a fresh capture directory each time, and reverse A/B
   order on repeat pairs. Separate cold starts from warmed runs.
6. **Compare results.** Check lost events, major faults, input acknowledgements,
   scene, draw counts and transfer sizes first. Compare both end-to-end timing
   and the affected stage normalized by work. Keep outliers and failed attempts
   in the record. A peak FPS value is not evidence of a sustained gain.
7. **Promote only validated changes.** Require repeatable benefit, differential
   correctness, no observed regressions and a run with the override removed.
   Test scalar tails, alignment, exceptional values, real fixtures and the
   affected scenes. Compare pixels and guest-visible memory where relevant.
8. **Keep inconclusive work opt-in.** Document the switch, default, reference
   command, measured result and open question. `K3_OPT_SPU_DRAIN`,
   `K3_OPT_PPU_VM` and `K3_OPT_PPU_VMX` are off by default. FXAA and
   `PS3_K3_SCENE_COMPUTE=1` are experiments, not fidelity baselines.
9. **Revert regressions.** Undo only the offending change if it loses
   performance, corrupts pixels, introduces errors or reduces stability.
   Rebuild and confirm recovery. Never discard unrelated work.
10. **Record every trial.** Append a concise English entry to
    `docs/performance.md` or the relevant subsystem log. Include revision,
    hypothesis, route, configuration, capture IDs, interval count, before/after
    metrics, failures, correctness evidence, decision and next question.
    Keep raw traces and machine-specific paths private.

## Isolated captures

Prepare `.local/qa/disc` with `python3 tools/disc_view.py "$DISC" .local/qa/disc`
and a self-contained copy of a known working HDD0 at `.local/qa/hdd0`.
Never point QA writes at interactive saves. Automated input is restricted to
headless QA. The runner copies HDD0 and creates a fresh HDD1. Check available
disk and `/dev/shm` space. Use the same populated `--prime` for both runs.

```sh
# Example: compare the reference and accelerated full texture hash.
PS3_RSX_XXH3=0 python3 profiling/campaign.py build/captures/ref \
    --qa .local/qa --prime build/spirv-cache --tmp-hdd1 --cpu -n 100
PS3_RSX_XXH3=1 python3 profiling/campaign.py build/captures/trial \
    --qa .local/qa --prime build/spirv-cache --tmp-hdd1 --cpu -n 100
python3 profiling/campaign_table.py build/captures/ref build/captures/trial
```

This example requires libxxhash at configure time. `--cpu` uses Linux perf
events; check permissions and sample loss. Add `--botzone` to both commands
with new capture names for offline play. Verify deployment in `route.ppm`;
spawn, objective and camera can differ. Reject invalid windows rather than
classifying a menu, loading screen or stalled run as gameplay.

## Correctness and publication

- Preserve PPU and SPU live state, LS bytes, float semantics, DMA visibility,
  reservations, labels, draw order and real GPU completion. Keep
  `GCM_FIFO_PARK_RESYNC=0`; skipping a self-jump lost a semaphore release.
  Do not bypass PUT or `Gfx.Post.Unlock`. Preserve R32F endianness and pitch.
- Keep changes reversible and scoped. Review `git diff --cached --check`,
  `git diff --cached --stat` and the actual staged content. Inspect the whole
  outgoing history, including binary objects and symlinks. `.gitignore` does
  not protect already tracked files.
- Never publish game files, translations, firmware, keys, saves, screenshots,
  shader binaries, private fixtures, credentials, crash dumps or local builds.
  Keep upstream notices. Publish only explicitly authorized refs; never push
  private development branches or mirror a working repository.

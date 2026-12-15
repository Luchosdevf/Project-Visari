# ps3recomp integration

Base: [`sp00nznet/ps3recomp` at `a6d76c895f77eb30b90a806c830544e61821b77f`](https://github.com/sp00nznet/ps3recomp/tree/a6d76c895f77eb30b90a806c830544e61821b77f).
The [MIT notice](LICENSE.ps3recomp) applies to the upstream code, including the
adapted project scaffold. This repository does not assign a license to game data.

`tools/prepare_sdk.py` fetches the commit into a temporary repository, checks out
that exact revision, applies the patches with `git apply --index`, copies the
overlay and regenerates the SPU decoder tables and two compute shader headers.
The final `.local/ps3recomp/` directory appears only after all steps succeed.
`--from-git` reads the selected commit, not local uncommitted changes.

| Input | Responsibility |
| --- | --- |
| `patches/runtime.patch` | HLE, guest memory, threading, I/O, controller support and tracing |
| `patches/spu.patch` | SPURS, interpreter, lifter, DMA, overlays and coherency |
| `patches/zzz-trace-gate.patch` | Group inactive interpreter diagnostics and test both dispatch paths |
| `patches/zzzz-report-trace.patch` | Trace MAIN reports, watched scalar loads, RSX copies and guest readback rows; test report layout |
| `patches/zzzzz-report-batch.patch` | Bounded MAIN report grouping with explicit Vulkan completion |
| `patches/zzzzzz-fp16-rows.patch` | SSSE3 byte swaps for pitched linear FP16 texture rows |
| `patches/zzzzzzz-interp-samples.patch` | Timestamped SPU step samples and PPU fiber event IDs |
| `patches/zzzzzzz-present-rgb.patch` | Optional RGB comparisons on completed Vulkan readbacks |
| `patches/video.patch` | GCM, RSX command processing, vertex/texture paths and Vulkan |
| `patches/video_r32f.patch` | Publish scalar depth results to guest memory before label release |
| `patches/visari-session.patch` | Revisioned font-library initialization, optional disc probes and GCM handler diagnostics |
| `patches/window-hud.patch` | Window overlay, presentation timing and diagnostic controls |
| `patches/xxh3.patch` | Optional full-span texture mutation checks with libxxhash |
| `patches/zz-post-compute.patch` | Optional independent compute queue and shaderInt64 capability for post loops |
| `patches/tests.patch` | Regression coverage in the SDK's test harnesses |
| `overlay/` | New headers, compute shader sources and test files absent from the base |

For maintenance, keep extensions in `overlay/` at their upstream-relative
paths. Export changes to existing SDK files with a path-scoped
`git diff --full-index HEAD -- <paths>` in the private checkout. Keep generated
decoder tables and compiled shader headers out of the patches. Check patch
application against a fresh base before replacing a local checkout. Never stage
the entire SDK worktree.

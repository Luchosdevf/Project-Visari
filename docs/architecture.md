# Runtime architecture

## From disc to native executable

The executable contains compiled host functions corresponding to addresses in
one guest revision. It still loads the user's ELF to populate guest memory.
The original data, program descriptors, import stubs and virtual addresses
remain significant after translation.

```text
PPU translation + guest memory
    │  calls, HLE imports and SPURS queue operations
    ▼
WWS manager → resident SPU overlays ⇄ interpreter
    │  DMA, labels, reservations and command publication
    ▼
RSX FIFO consumer → draw/texture preparation → Vulkan command buffers
    │                                            │
    └──────────── guest-visible results ◀─────────┘
```

### Translation boundaries

The PPU loader identifies 40,477 procedure descriptors and 376 firmware imports.
The lifter bounds executable code at `0xDFBBD4`, below the read-only data region.
The resulting function count includes branch targets and mid-function entry
wrappers. These are not 63,608 independently identified source-level routines.

The automatic SPU inventory reports `complete=false` for this revision.
Seventeen entries register through `build_spu_workloads.py`. For indices 10–14,
`tools/policies.py` handles four Havok workloads and Edge Inflate separately.
It detects functions in bounded executable ranges, preserving distinct local-store
addresses across gaps. The manager, those five workloads and 44 WWS jobs account
for 50 policy translation units. Compilation does not imply every overlay is active.

`tools/lift_gfx.py` validates eleven job digests. The order defines the
`PS3_K3_GFX_LIFTS` mask, evaluated in a constructor before `main`. A value of
`0` uses the interpreter for that set. The Linux default `1855` selects bits
0, 1, 2, 3, 4, 5, 8, 9 and 10. `1823` omits 010F2180.
`783` also omits 01191700 and 0104E880.
`263` restores the earlier set without 01031280 and
01041100. Signatures and registration data are generated from the local
image. The dispatcher must recognize the currently resident image, not just
an address that was valid before a DMA.

Linux also registers `Gfx.Scene.KdTree` independently of this mask. Set
`PS3_K3_KDTREE=0` before launch for the interpreted reference. With the Zen 3
post kernels, `PS3_K3_UPSAMPLE_FIXED=1` selects precomputed permutations only
after checking all selector bytes. A mismatch uses the dynamic path, as does
`PS3_K3_UPSAMPLE_FIXED=0`.

### Maintaining local edits

`src/hooks/*.hook` stores native adaptations without checking in the underlying
translation. `tools/generate.py` rejects a mismatched base hash before making
any edit. An `@@ offset count` line consumes `count` lines at the zero-based
`offset` in the **original** file; text up to the next marker is inserted there.
Offsets must be non-overlapping and ordered. For example, `@@ 3 0` inserts after
the first three lines. Changes to earlier inserts do not shift later coordinates.

The PPU hooks rename five guest fiber implementations, add a guarded FXAA call
site and trace successful conditional stores. SPU hooks add instrumentation
and call native kernels at specific loop boundaries. Change implementations
in `src/policy/` whenever possible. When updating the SDK, review differences
before changing a hook hash. Regenerate in a new directory and run the
appropriate differential tests.

## Runtime invariants

- `src/ppu_fibers.cpp` preserves the guest stack, native call frames and
  dispatch state across fiber switches. `src/spurs_queue.cpp` adapts queue
  initialization and signaling to the title's data layout.
- Native SPU loops operate on private local stores. Watchpoints, probes and
  incompatible policy state select the original path. A valid fast path must
  preserve all live registers, local-store bytes, control flow and FP behavior.
- The interpreter decodes operands in the selected handler. A per-image upper
  bound excludes impossible handoffs. Channel and service operations capable
  of changing residency refresh the bound. It is not a positive cache of LS
  instructions or addresses.
- The custom FIFO consumer retains command order, GET, labels, references,
  transfers and real fences. A jump to its own address can be waiting for a
  producer. `GCM_FIFO_PARK_RESYNC=0` preserves that wait: skipping one lost a
  semaphore release on a cinematic path. Use `--fifo legacy` for comparison.
- The Vulkan backend uses two in-flight lanes and batches up to 32 commands
  where synchronization permits. Feedback, guest-visible depth and reports
  still require ordered completion. Compute and pooling reduce conversion
  and allocation work without removing those dependencies.

## Boundaries of the proof of concept

The frame clock, HLE and interpreter remain active during gameplay. Whole-scene
GPU residency is experimental: retaining the image on the GPU still duplicated
CPU composition and required DMA in the tested path. A faster individual kernel
can move waiting to another producer. This is why the project checks both
local equivalence and complete frame intervals before promoting an experiment.

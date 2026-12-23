# Mac / iPhone native Metal 4 shared-core migration receipts

The traditional macOS app is not this migration's native Metal 4 target. The
unification target is the Mac play-test and iPhone play-linked entry points.
Architecture, correctness, and supported real-game FPS are independent
acceptance gates. A shared symbol or successful SDK compile is not evidence
that both game builds execute that path. Each staged migration retains a
commit-level rollback point, publishes no game content, and keeps AOT and
offline Metal 4 only.

| Stage | Production link / live branch | Evidence and outstanding gates |
|---|---|---|
| 0 Baseline | Plan-only main 4639d1b and exact audited Air source d3a9619 were merged as 0afdf8e. Original build artifacts are unchanged. | iPhone B15 A1/A3 and diagnostic B16/B17 are independent; B17 has no device execution evidence. Do not combine their timings. |
| 1 Ordered tiled writeback | Screen transfer waits for the producing GPU, keeps ordered contiguous runs, sends an accepted prefix from shared runtime_memory.c to MetalReplay's physical index. Same source in both SDKs. | 10 native/host tests, prior iPhone missing-selector check now passes; real CPU partial write, protect-page and Metal alias/gap/remap proof. Production SDK Screen checks and native symbol check on both. Whole-game invocation counters and signed iPhone device test remain separate. |
| 1 Admission and retirement | Physical Metal 4 commits converge in MetalSubmit.h: direct game segments, recorder batches, copy/readback and drawable. UIKit closes the same admission gate as actual enqueue; device feedback works separately. | Real M2 two-buffer/one-batch proof plus software pause race; iPhone SDK source passes. Recorder remains unavailable to iPhone pending real VideoOut and resource proof; lifecycle is not yet a device acceptance. |
| 2 Resources, geometry, PSO | Baseline files listed in the plan; CPU/GPU draw-to-draw legality requires real parity and device capability checks. | Pending; no accuracy or timing inferred. |
| 3 Recorder/Replay and VideoOut | Preserve separate B16 diagnostic branch, keep synchronous control until old/new source-slot dependency is verified. | Pending. |
| 4 Pacing and frame evidence | Game new draws, changed pixels and presented drawable feedback remain separate. | Pending; Mini physical 30 Hz does not validate 60 Hz. |
| 5 Defaults/CI | Track feature receipt for compilation, linking and execution independently; no unsupported feature masquerades as a successful fallback. | Pending. |

## Writeback receipt and rollback

- Old Mac branch: grouped up to 256 disjoint row-major runs; old iPhone:
  one run per write and one replay invalidation at a time. No new allocations,
  GPU dispatch, waits, numerical or mip/layout behavior have been introduced.
- The shared function keeps the VMA read lock across stores; each VMA and
  writable protection are checked. Overlapping runs remain in their original
  order. Screen invalidates only the successful prefix, then reports a
  failure. The generation receipt is read **inside** that lock, so an unrelated
  map before acquisition does not falsely age the stores.
- Physical invalidation checks true runs, not holes in their covering range.
  If the VA mapping actually moved after the stores, old physical ownership
  cannot be inferred from the new VA. Conservatively invalidate cached
  regions instead of preserving stale aliases; this never writes unrelated
  bytes, revives a failed run or publishes guest completion.
- Regression: ordered case functions in mac_transfer_runs.m, test_mac_window.c,
  and ios_timeline.m. Full test command:
  python3.12 -B -m unittest -v test_mac_transfer_runs test_mac_window test_ios_timeline
  from tests/. The predecessor was plan-only 4639d1b. Whole-game timing and
  signed binary linking are later gates, not included in these host tests.

## Actual queue admission

MetalSubmit.h admits only at the physical queue call and installs one
lifecycle feedback action for the whole submission, even when there are
multiple logical command buffers. Foreground waits release both the admission
and lifecycle state locks, and cannot hold the recorder residency lock.
Signals and drawable enqueue steps adjacent to an admitted direct commit are
inside the same short gate. No scene callback waits for GPU completion; late
feedback updates just its own physical invocation. The existing recorded Mac
terminal still awaits its recorder enqueue and then signals on the original
queue. Do not enable the mobile recorder until that terminal VideoOut edge is
shared and verified, or infer physical presentation from this test.

Metal 4 exposes no equivalent of the legacy per-buffer waitUntilScheduled
method in the checked SDK. This implementation stops future enqueue at
deactivation and preserves callbacks; an actual iPhone background/reactivation
test remains necessary to verify driver scheduling and no drawable starvation.
Reference: [Apple: background Metal GPU access](https://developer.apple.com/documentation/metal/preparing-your-metal-app-to-run-in-the-background).

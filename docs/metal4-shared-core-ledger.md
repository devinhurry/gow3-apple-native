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
| 0 Baseline | Started from plan-only main 4639d1b. Physically used newer iPhone lineage must be integrated from its audited source before claiming equality. | iPhone B15 A1/A3 and diagnostic B16/B17 are independent; do not mix their sources, shaders or timings. |
| 1 Ordered tiled writeback | Screen transfer waits for the producing GPU, keeps ordered contiguous runs, sends an accepted prefix from shared runtime_memory.c to MetalReplay's physical index. Same source in both SDKs. | 10 native/host tests, prior iPhone missing-selector check now passes; real CPU partial write, protect-page and Metal alias/gap/remap proof. Production SDK Screen checks and native symbol check on both. Whole-game invocation counters and signed iPhone device test remain separate. |
| 1 Admission and retirement | Existing direct and recorded families; join actual commit admission and audit signals before enabling iPhone recorder. | Pending the dedicated stage. |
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

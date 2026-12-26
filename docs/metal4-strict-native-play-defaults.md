# Strict shared Metal 4: default policy

Based on ab0e6cd. Bring the existing Mac defaults to iPhone Play. Preserve normal Mac behavior, the non-Play probe and platform adapters.

- Mobile Play installs the native exact-color request before UIKit creates the screen. The existing Apple5 and per-surface checks still decide eligibility; invalid or unsupported requests fall back to legacy. Explicit launch values win.
- Install long-pass split 64 before Replay first reads the vendor policy. It remains overridable. This is the Mac M2 value and does not change the separate encoder-boundary cut, resolve, visibility or image quality.
- Play uses the existing GNM QoS scheduler hint, not a hard priority. VideoOut reuses the Mac queue attribute with the same explicit 0 override. The pthread setter's original error response is retained. Phone scheduling and thermal effects still require device observation.
- Both Play SDKs default to the existing Mac -O3 for translated guest C, with the same strict floating-point and alias flags. G3_AOT_OPT=1/2/3 still wins; G3_MAC_AOT_OPT remains Mac-only. The non-Play phone probe keeps -O1. Use G3_AOT_OPT=1 for older capture comparisons.
- Both SDKs select the same submission and uniform reuse limits from Metal's recommended working set. Residency, eviction, depth bounds and texture modes keep their existing device checks. Optional GPU/index/material experiments, query switches and extra merges keep their independent defaults.
- The mobile entry logs environment requests, Replay logs the effective cached split, Screen logs the Apple5 decision, and AOT receipts identify actual compiler flags. None of the startup tests by themselves proves gameplay, frame rate or background recovery on a phone.

## Replay budgets, 2026-12-26

| Recommended GPU working set | Pending submissions | Read-only uniform snapshots by default | Default sampled texture budget |
| --- | ---: | --- | --- |
| Below 10 GiB | 3 | Off | 192 MiB |
| 10 GiB to below 12 GiB | 6 | On | 192 MiB |
| At least 12 GiB | 512 | On | Derived from the GPU memory policy |

The M2 Air reported 12,713,115,648 bytes. A guest frame can seal several
query and VideoOut submissions. The middle tier allows the worker to begin
the next group while earlier submissions retire. It leaves the display ring,
fence dependencies and command buffer boundaries unchanged. See Apple's
[command buffer guidance](https://developer.apple.com/library/archive/documentation/3DDrawing/Conceptual/MTLBestPracticesGuide/CommandBuffers.html)
for the CPU and GPU scheduling tradeoff. The limits above are local choices.

`G3_UNIFORM_SNAPSHOTS=0` or `1` overrides the default. Reuse requires an
eligible read-only binding and matching bytes within the same encoder.
Shared buffer windows cache the retained Metal buffer's CPU and GPU bases
and length. Each lookup still resolves the guest mapping, and a submission
retains the old window even if another lookup replaces the cache entry.

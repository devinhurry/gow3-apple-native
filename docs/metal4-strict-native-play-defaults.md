# Strict shared Metal 4: default policy

Based on ab0e6cd. Bring the existing Mac defaults to iPhone Play. Preserve normal Mac behavior, the non-Play probe and platform adapters.

- Mobile Play installs the native exact-color request before UIKit creates the screen. The existing Apple5 and per-surface checks still decide eligibility; invalid or unsupported requests fall back to legacy. Explicit launch values win.
- Install long-pass split 64 before Replay first reads the vendor policy. It remains overridable. This is the Mac M2 value and does not change the separate encoder-boundary cut, resolve, visibility or image quality.
- Play uses the existing GNM QoS scheduler hint, not a hard priority. VideoOut reuses the Mac queue attribute with the same explicit 0 override. The pthread setter's original error response is retained. Phone scheduling and thermal effects still require device observation.
- Both Play SDKs default to the existing Mac -O3 for translated guest C, with the same strict floating-point and alias flags. G3_AOT_OPT=1/2/3 still wins; G3_MAC_AOT_OPT remains Mac-only. The non-Play phone probe keeps -O1. Use G3_AOT_OPT=1 for older capture comparisons.
- Device-driven memory and capabilities remain: 12 GiB working-set threshold for uniform caching/in-flight limits, residency/eviction budgets, Apple families for depth bounds and texture modes. Optional GPU/index/material experiments, query switches and extra merges keep their independent defaults. Preserve mobile sandbox, active-time and commit admission, UIKit/AppKit, and recovery paths.
- The mobile entry logs environment requests, Replay logs the effective cached split, Screen logs the Apple5 decision, and AOT receipts identify actual compiler flags. None of the startup tests by themselves proves gameplay, frame rate or background recovery on a phone.

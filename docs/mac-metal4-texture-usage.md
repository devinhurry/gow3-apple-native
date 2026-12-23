# Mac Metal 4 texture usage experiment

Local, independently disabled experiment based on main `af7384b` (plan-only
child of `9e35026`). Full CUSA01740 on M2 mini. Do not publish the diagnostic
app, game inputs, outputs, or generated shaders. iPhone behavior is unchanged.

## Scope and mode controls

| Mode | Behavior | Boundary |
| --- | --- | --- |
| `legacy` (A, default) | Existing descriptor usage | No policy change; game unchanged when no switch is set. |
| `exact-color` (B) | Original aeb0f2d concept, narrower verified prerequisites | Only Apple5, private 2D/2DMSAA BGRA8 linear/sRGB 1×/2×, one mip/slice, exactly ShaderRead|RenderTarget plus baseline PFV. Other features keep existing usage. |
| `adaptive` (C) | Same B eligibility plus live source/resolve epoch checks and a guarded usage-upgrade transaction for the supported private, single-sample view case | Current GNM geometry, sampling and resolve names only request the same BGRA layout when minimally allocated. A signed run can therefore produce no storage upgrades; a controlled private-array fixture forces and verifies the actual transaction. No legal scenario is added to game inputs. |

Mac runner `--texture-usage legacy|exact-color|adaptive`, with mutually
exclusive legacy alias `--exact-color-views` for B. Inherited overrides are
cleared and the requested/actual mode, measured allocation counts, fallback
reason and physical window association are logged. Only the instantiated
resource descriptor proves mode selection; it does not prove implemented
compression. Streamed counters do not add synchronous GPU waits.

## Source and lifecycle mapping

- [Exact slice and reference table](../packaging/ios/third_party/nxnative/README.md):
  public `0c679a982d70d043a5d824ca625557f18e237d4c`,
  `nvn_mtl.m` blob `f19bfd6843d5bbd4a2c655b294b784edf5336772`;
  `nvn_owner.m` blob `b93d7c85bf5101f03b5c82c619749031c7049ba5`.
  The 20-line format helper is copied verbatim; the tested exact pair and
  same-format cases, including BC pairs, are queries, not a claim that BC
  is optimized or that all formats can create an arbitrary Metal view.
- `Screen.m::surface:` and `TextureUsage.h`: actual format, existing
  dimensions, safe multiplication and host/guest sample count, storage,
  depth, Apple5, usage; generation/physical validation stays with replay.
  `Geometry.inc` accepts only the BGRA pair on primary/second before any
  new encoder; ambiguous formats are errors, not color-space changes.
  There is no cross-layout operation between primary/secondary binding.
- `Material.inc` and `G3Screen::colorView`: existing sampler rules; the
  adaptive resolve cache verifies the actual source object, render-write
  epoch and existing physical registration. Loading is still ordered; a
  snapshot used on an encoder is held even if a later texture is rebound.
  The surface used as a mask then recreated at the same real VA obtains a
  view of the previous object before removal; subsequent target creation
  is separate, with the prior view pinned. No globally trusted lookup of
  old pixels. Existing feedback copy, exposure, mirror and shader images
  remain different paths. Swizzled derivatives are read-side only:
  Metal removes RenderTarget from their returned `usage`.
- `TextureUpgrade.h` and `SurfaceMap.h`: resolve actual parent and
  sample/mip/slice/swizzle, preflight the entire replacement and legal
  view; finish conflicting pass on the same queue before copying valid
  private 2D/2D-array mip/slice content. The caller checks the existing
  physical-index registration, content and mapping epoch around encoding;
  the producer updates preflighted owned slots without growing the map,
  invalidates derived resolves, and pins both generations/old views in
  the copy flight until real GPU completion even when publication fails.
  Recorded batches keep their own references. Existing device/resource
  alias barriers, guest CPU reads, DMA, query/labels and completion order
  remain in effect; no extra waiting on the hot draw path.
- Do not unify separate partial-range overlaps by guest VA or object shape.
  Never expand native texture types without validated size/layout. The
  GNM cube, 3D/BC assets, depth/stencil X32, integer transfer, buffer/IOSurface,
  GPU image write/atomic, client readback, VideoOut and display-ring
  capabilities retain the previous paths. In particular, preserve the
  1×1 shared exposure, VideoOut buffer transfer of exact integer bytes
  and stale-content protections. No NVN packaged textures, sparse map,
  zero initialization of unknown contents, or resolved-sample backfill.

## Validation boundary

A/B outputs are from a signed, same-binary replay with 720p default 2×,
no generated frames, inputs and code fixed where measurable. The exact
workload fixture is separate: both modes process the same 720p geometry,
attachment A/Bs, post-sample, and repeated clear/load-store expectations,
with per-sample and output equality checked before steady GPU timing.
Existing 1×/2× legacy color fixture and forced private-array upgrade checks
verify specific scenarios under Metal API Validation, not entire games.
Changed adjacent pictures are not a cross-run equality check. A display
drawable timestamp at 30 Hz is not proof of 60 Hz physical acceptance.

Local evidence folder: `$BASE/mac-full/nxnative-texture-usage-20261223/`.
The build and replay commands are `build-mac.zsh` and `replay.zsh`.
Retained per-run `before/after` records are observational environmental
notes, not proof about the cause of GPU or thermal drift.

# Gaia first-battle shadow loss: stencil Replace wrote TESTVAL instead of OPVAL

Date: 2026-12-26. Branch: `exp/shadow-stencil-opval` (from main `a987175`).
Status: root cause located and validated in the Mac experiment host by mask
pixel counts; **not yet visually accepted** (no battle screenshot showing the
projection moving with the character) and **not yet device-verified** on
iOS 540p. Do not merge to main until both are done.

## Root cause

GCN stencil state carries two values per face in `c[0x10c]` (front) /
`c[0x10d]` (back): `STENCILTESTVAL` in the low byte (compare operand) and
`STENCILOPVAL` in the top byte (the value a Replace op writes).

Metal has only one stencil reference value, used both as the compare
operand and as the Replace write value. `g3ApplyDraw`
(`packaging/ios/DrawState.h`) always set the reference to TESTVAL.

In the Gaia first battle the depth prepass marks the ground with
TESTVAL=0xff (three producer classes: 0xff ×5 draws, 0x81 ×10, 0x01 ×81;
OPVAL is 1 for all, pass op = Replace, compare = Always). The ground
therefore ended up marked 0xff instead of 1. The shadow receiver
(`3af97853811d0c07_0`) tests stencil `Greater, ref=95, mask=95`, which
rejects exactly the 0xff class — every pixel the shadow should land on.
The shadow mask stayed all-lit (255) and no contact shadow appeared.

## Evidence chain (Mac experiment host, capture43 checkpoint)

Experiment directory on the Air:
`/Volumes/Example/GOW3/_build/gaia-producer-evidence-offline/`
(deterministic blind pad injection via `drive-blind.py`; no extra Store,
no pass splitting, no full readback, no added GPU wait).

1. Producer side is fine: before the receiver reads slot 1 (2048²
   Depth32Float_Stencil8, root 13, generation 468, compare LessEqual),
   2110 same-root depth writes had already landed, generation writes
   growing (2→289→396→685→792). Atlas texel stats: ~2.8% caster depth in
   (0, 0.44], 82% clear 1.0, 15% zero tiles.
2. Channel mapping is fine: the shadow factor is written to mask B and
   the D2 consumer reads B (`shader_r_swizzle=4`). Forcing compare=Never
   blackens ~4% of B, so the sampling path reaches the mask.
3. Receiver PS disassembly + compute-kernel reproduction of its UV/ref
   math predicts ~39k shadow pixels; the real mask was all 255.
   Constant perturbations (ref+10, pixX−500, pixY−500) changed nothing.
4. Debug PS (same bindings/interpolation, t/pixX/pixY/ref encoded into
   mask channels): t sampling, pix and constant base are all correct;
   the predicted in-bounds pixels lie outside the stencil-covered area.
   attr0 perspective interpolation is harmless here (attr.z/w are linear
   in x/y for the fullscreen quad).
5. A/B chain (same checkpoint, bench autosample):

   | Experiment | Shadow mask pixels |
   |---|---|
   | Baseline | 0 (all 255) |
   | Widen OOB limits c16/c17 | 0 |
   | Mask clear to 0 | 0 (blend is MIN; clear 1 is correct) |
   | Receiver stencil Always | 38,930 (reproduction: 38,954) |
   | Receiver compare GreaterEqual | 42,730 (diagnostic only) |
   | **Producer reference = OPVAL** | **38,999 (reproduction: 39,013)** |

   The OPVAL row changes no receiver state; it is the fix.

Also found and fixed in the experiment host only (separate, not the shadow
cause): aux `logical_image_sizes` written 2 words early (word 34 vs the
shader's word 36; zero fallback to physical size made it harmless here),
and sampler border hard-mapped to ClampToZero ignoring guest
ClampBorder/White. Both deserve their own main changes with regression;
neither restored the shadow when fixed alone.

## Fix on this branch

`packaging/ios/DrawState.h`, `g3ApplyDraw`, per face:

- If any stencil op (fail/zpass/zfail) maps to Metal Replace (guest ops
  2/3/4, see `g3Stencil` in `Geometry.inc`) **and** compare is Always,
  the reference value is OPVAL (`c[0x10c]>>24` / `c[0x10d]>>24`).
  TESTVAL is unused by an Always compare, so nothing is lost.
- Otherwise the reference stays TESTVAL.
- Conflict case (compare != Always, Replace present, TESTVAL != OPVAL)
  cannot be expressed with one Metal reference. It keeps TESTVAL
  (compare correct, write wrong) and logs a throttled census line
  `stencil-replace-conflict census=N face=… compare=… test=… opval=…`
  (powers of two). If the census ever fires in real scenes, revisit
  (split pass or shader-side stencil write).
- Back face only takes the OPVAL path when back-face state is enabled
  (`control & 128`); otherwise previous behaviour is preserved.
- The receiver compare is **not** changed. GreaterEqual would also admit
  the 0xff class and destroy the guest's material classification.

`Screen.m` `resolveDepth` / fullscreen transfer also uses a Replace
stencil state with `setStencilReferenceValue:draw->stencil`; that is a
host-internal transfer where the reference *is* the intended written
value (guest stencil clear/transfer value), so OPVAL semantics do not
apply there. No change.

Impact: every draw with stencil Replace + Always compare now writes OPVAL
instead of TESTVAL (previously the wrong value). Mac and iOS share this
path. Regression needs: first-battle mask count, normal gameplay
screenshot, other stencil-heavy scenes, and the conflict census staying
silent.

## Not yet verified

- Visual acceptance: same camera/action before/after screenshots with the
  character projection visibly following movement/light. Bench autosample
  captured a loading icon, not the battle.
- iOS 540p device run (this branch's experimental IPA, shaders `21c732`
  unchanged).
- Whether the 0xff/0x81/0x01 classes have guest meaning beyond this scene
  (inferred: producer writes 1 uniformly; TESTVAL only feeds the
  producer's own compare, unused here).

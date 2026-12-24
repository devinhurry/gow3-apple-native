# Air recovery, source only

Base 5bb1f24 (Build 27); independent branch, no release change. The original
Mini-only commits and sealed 1560 AOT inputs were not present on Air; the
executable, game payload and graphics libraries are not part of this branch.
This branch reconstructs only the address/slot and first-packet evidence gate
as an offline CPU fixture, never as dispatch admission.

- Prior 18:9 Mini runtime proof was 1440×720, pitch 1536, with separate
  720×360 and dual-source receipts; these do not transfer to 19.5:9.
- Prior 19.5:9 Mini proved three real 1560×720 slots at pitch 1664, initial
  tile10 color-only rectangle, and one offscreen full overwrite under
  Load/Store sentinel. Not a game boot or follow-on half/depth/MSAA proof.
- Prior genuine AJM-init-only boot faulted without an attributable PC.
  Static caller points to a writable guest image global, not a stack.
  Subsequent exact lease build only linked on Mini; this branch doesn't
  claim it ran or reconstruct its privately pinned AOT inputs.
- Air has local full/compact/opening volumes and graphics, but these names
  do not establish equality with the Mini 1560 AOT or its shader pins.
  The original extended and local ambient-added images were not found in
  the Air inventory. On Mini the locally rebuilt candidate preserved 157
  digests and added only the exact original EXEC ambience file, accepted
  by B27's headless reader; never shipped or phone-verified. Keep any
  future exact candidate local, and require matching input identities.

## Exit ordering recovery

The Mini one-shot initially reached the exact rectangle but guest-side stop
could terminate it before the ordered host writer returned. The Air recovered
gate refuses late and duplicate packets, and has a bounded wait for an already
admitted writer only. Its native ARM64 fixture verifies stop-first, admitted
worker completion, duplicate rejection and timeout. No host producer or
dispatch wiring is enabled on Air without the exact 1560 profile/inputs.

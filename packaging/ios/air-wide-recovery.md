
### Air native one-shot (isolated, no window or sound)

The sealed 1560-only ARM64 host linked 37 authenticated AOT objects and the
local stock shader library `b190249a2654be30028920a1bd86ef45f2574fd26a571bf5448d4fad3f140fa2`.
Host `058a853054ed0494b5397a7a9e85b21592755d549929ab42d7202e0ef42b1b46`,
source `ee358e4`, ran once; it prepared Metal 4 and allocated three 1560×720
VideoOut targets (pitch 1664), without modifying any input. It stopped at
`scePadInit` (libScePad import 220) before any accepted draw or flip.
No pixel result and no scene progression were recorded. The raw receipt and
link command are retained alongside private local test output on Example.
The local ROM header contains 3928 index entries; its exact index SHA checks are
unchanged. A first preflight rejected an incorrect expected count without
launching the executable; the one guest run took 1.494 s.

The follow-up link `--virtual-pad` uses only the existing Play ABI's neutral
virtual state and controller capabilities. It never probes host controllers
or sends input/actions. Output writes use the existing protected guest mapping
path; a closed handle cannot be reopened in this single-run lab, and vibration
and unrecognized imports remain unsupported. The known graphics gate still
checks the original libraries/functions, 1560 backing and 16-byte stock binding,
then compares every pixel against the nonzero pre-draw sentinel and exact
zero post-draw output only after ordered completion. No follow-up run is
authorized by building this alternative. If an unrelated unsupported import
wins before the draw, that is a stop, not permission to emulate additional
services. A passed rectangle would still not validate depth/resolve/first
battle, 18:9 rendering, iPhone or extended story.

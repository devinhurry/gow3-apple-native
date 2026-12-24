# GOW3 iOS true internal profile (not a supported release setting)

Prototype adapts existing authored full/half guest raster operands using the
same substitution as the desktop profile builder. This affects guest-native
VideoOut and its own UI, not the final iOS drawable. The 960x540 variant has
five width and seven height operands and a half-size data pair (480x270),
retains the known 720p arena, and leaves the 60 engine and 7104 MiB DMEM intact.
Both intro writes are retained. The source executable and modules must
match the authorized local release. No protected bytes are distributed.

Mini: 17 file-backed signature writes, checked bounds, no relocation or
overlap, and byte-identical 720p reconstruction. Same 37 generated AOT units,
four differed after the same vector/no-poll transformations. No derived
bytes were retained. This is AOT generation, not a compiled alternate
application, live rendering, or GPU proof.

Next, build an immutable local 540 profile and verify actual viewport,
scissor, MSAA color+depth, half target and output at a fixed iOS drawable.
Compare in-game UI/post-processing, query and CPU readback against stock
720 with identical inputs. Game-baked UI also changes resolution; the
UIKit HUD and output remain separate. Do not claim scene-only scale.
Do not relax checked_profile or add the unverified choice to the menu.
A production selector needs separate pinned boot+AOT pairs and a namespaced
AOT table; share the ROM/graphics pack only if compatible and measure size.

## Immutable proof link and live opening matrix

The optional private profile output regenerates runtime patches.bin too:
reusing 720p runtime patches would overwrite the baked 540p literals. Both
the proof generator and special linker validate the runtime table against
the exact sealed boot image. The default linker still refuses non-720p.

The diagnostic-only Play link passes the intended dimensions at build time.
Release packaging does not set the experimental selector. Indexed and
fullscreen traces record actual texture/depth/MSAA and draw dimensions.
The headless Mini control also renders the final display shader into an
independent Metal target; this is GPU evidence, not CAMetalDrawable or iPhone
presentation evidence.

All three fresh-start Mini runs mounted the same ROM and graphics volume,
loaded 16,041 functions, and completed the same 500 flips without an error:

| Native guest VideoOut registration | Final offscreen Metal presentation | Result |
| --- | --- | --- |
| 1280x720, pitch 1280 | 1280x720 | pass |
| 960x540, pitch 1024 | 1280x720 | pass |
| 1280x720, pitch 1280 | 960x540 | pass |

These opening captures alone are not a scene correctness or battle claim.
Both iPhoneOS arm64 and Mac proof executable links succeeded. No IPA and no
physical phone execution.

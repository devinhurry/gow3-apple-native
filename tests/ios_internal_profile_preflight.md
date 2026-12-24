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

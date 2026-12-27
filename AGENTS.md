# God of War III — macOS ARM64

This repository maintains the Apple Silicon port. Report and discuss issues at
https://github.com/xPXavierx/gow3-macos-arm64/issues. The upstream projects are
credited in docs/CREDITS.md; their platform support does not certify this port.

Read README.md for player setup, packaging/macos/launcher/COMMUNITY.md for app
packaging, and packaging/macos/native/README.md for runtime/renderer builds.
Keep game-derived data, generated game C/libraries and user saves out of Git.
Test native ARM64 execution, preserve textures/readback and record rendered FPS
separately from generated/presented FPS.

Keep Mac and iPhone Play logic and defaults as consistent as possible. Share
the implementation and apply optimizations to both targets. When an OS API,
device capability or measured resource limit requires different behavior,
isolate the difference, document why and verify both paths.

When FPS is actually measured on a `main` version, append the result to
[the main FPS ledger](docs/main-fps-ledger.md). This is a record of measurements,
not a requirement to test every commit or release or to schedule a test. Keep
cold, warm, control, and repeat runs separate. Record the date, exact source and
build, device/OS when known, game/scene/input anchor, actual render settings
(resolution, MSAA, frame generation and relevant options), metric, sample size,
and evidence. Distinguish new renders, pixel changes, guest flips and display
feedback; label an unpaired smoke test as such. Keep experiments in their own
records unless the exact tested source lands unchanged on `main`, and document
that provenance. Never infer missing results or commit raw private/game data.

After making changes, always commit and push the completed work. Keep unrelated
local changes out of the commit.

For iOS, including its Mac replay test, translate GNM/PM4 directly to native
Metal 4. Use Metal 4 command queues, encoders, argument tables and residency
for game draws and presentation. Never link or fall back to Vulkan, MoltenVK
or Metal 3. Prefer offline shader conversion. For missing or incompatible
draw shaders, allow first-use compilation from the current GNM program and
bindings through Metal 4. Keep guest CPU execution AOT. Preserve the draw
and report unsupported work without substituting or skipping shaders.
Do not publish a diagnostic build as playable. Use public installation with
no installation password for requested Pgyer releases.

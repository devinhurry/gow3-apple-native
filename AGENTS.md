# God of War III — macOS ARM64

This repository maintains the Apple Silicon port. Report and discuss issues at
https://github.com/xPXavierx/gow3-macos-arm64/issues. The upstream projects are
credited in docs/CREDITS.md; their platform support does not certify this port.

Read README.md for player setup, packaging/macos/launcher/COMMUNITY.md for app
packaging, and packaging/macos/native/README.md for runtime/renderer builds.
Keep game-derived data, generated game C/libraries and user saves out of Git.
Test native ARM64 execution, preserve textures/readback and record rendered FPS
separately from generated/presented FPS.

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

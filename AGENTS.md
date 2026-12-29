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

## Public repository privacy

- Never commit credentials, API keys, tokens, webhooks, signing keys,
  certificates, provisioning profiles or private distribution links.
- Keep personal email addresses out of commits. Use a noreply Git identity.
- Never hardcode personal usernames, device IDs, private network addresses,
  local volume names or machine-specific paths. Use environment variables,
  external configuration or generic examples.
- Apply these rules to source code, documentation, tests, logs and commit
  messages. Check staged changes before committing.
- Public social media accounts and QQ numbers are allowed.

## Storage and directory management

Apply these rules to Mac and iPhone builds, worktrees, experiments, diagnostics
and scripts run outside the checkout. Preserve the [launcher's data paths](packaging/macos/launcher/COMMUNITY.md),
including portable `GOW3-Data/`. Never use player data as scratch space.

### Directory layout

- Record the absolute game root for each dump/version in local configuration
  outside Git. Prefer the existing external volume. Before writing, verify the
  resolved path, mounted volume identity, write access and free space including
  working headroom. Stop on failure. Never silently switch disks, recreate a
  missing mount point or put outputs in iCloud Desktop or Documents.
- Reuse existing directories under the game root. Keep originals, extracted
  inputs, mods, saves and releases separate from disposable outputs. Reuse the
  main build roots (`_macos-arm64-build/`, `_ios-arm64-build/`) where applicable.
  Follow the [Play build layout](packaging/ios/PLAY.md) for Mac replay too.
  Keep AOT objects, Metal libraries and compiler caches separate by target SDK.
  Share verified inputs only when game version, hashes and build receipts match.
- Keep only the primary checkout under `~/projects/`. Never create linked
  worktrees for this repository anywhere under `~/projects/`, including hidden
  directories and temporary build checkouts. Check `git worktree list` first.
  Reuse a suitable worktree or create one in `~/Worktrees/gow3-macos-arm64/`.
  Use `git worktree move` to relocate idle worktrees that must be kept.
  Put branch outputs under `_build/<branch-id>/`
  and one-off runs under `_build/experiments/<task-id>/`. Explicitly direct
  temporary extraction, signing, DerivedData, tool caches and logs to the
  intended directories. Keep local configuration, keys and generated files
  out of Git.
- Record each experiment's purpose, process, directory identity, start time,
  status and expiry. Keep baselines, variants, isolated test saves and captures
  together. Do not duplicate a game, shader library or cache for A/B tests.
  Limit raw captures to 120 seconds by default and retain only the relevant
  sample. Never archive an entire rolling capture stream. Save logs, concise
  results and reproducibility details outside the scratch directory before cleanup.

### Migration and cleanup

- Preview moves, copies and deletions first. Stop affected writers. Move within
  a volume. Across volumes, keep the source until content hashes and updated
  references verify. Resume interrupted migrations from the recorded plan.
  Remove verified obsolete paths without leaving compatibility symlinks or
  duplicate caches.
- Clean only confirmed task-owned files. Never follow symlinks or delete a
  tree based on its name or age alone. Protect saves, keys, unique caches,
  active inputs, published assets and referenced dependencies. Leave unknown
  ownership or references for review. Count hard links once by device and inode
  and check actual freed space with `df` on APFS.
- Remove successful experiment scratch data immediately. Retain failed,
  cancelled or interrupted scratch data for at most 48 hours. Keep successful
  build and run logs for 3 days, failure logs for 7, performance logs for 14
  and crash logs for 30. Reclaim reproducible intermediates after 7 idle days.
  Keep the two latest verified deliveries per version and platform with their
  graphics dependencies, plus pinned or referenced builds. Preserve reports
  and verification receipts.
- Remove idle linked worktrees as soon as their HEAD is an ancestor of `main`,
  including historical and detached build checkouts. No waiting period applies.
  Verify ancestry with `git merge-base --is-ancestor <commit> main` and check
  for active processes and dependencies. Skip unmerged, active, locked or dirty
  trees, pending Git operations, untracked files and unreviewed ignored files.
  Use only non-forced `git worktree remove`. Keep branches and commits.
  Remove isolated outputs once their references and retention rules allow.
- Test storage changes against reruns, failure, cancellation, concurrent use,
  offline volumes, shared hard links and live references. Report what was
  retained, removed or left for review.

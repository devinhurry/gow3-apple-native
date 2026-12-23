# GOW3 iOS error panel: scope and validation

Runtime stop is terminal once guest boot has unwound. No production drawing,
shader, query, compute or memory dependency is treated as safe to skip.
A recoverable producer must own a paused operation and supply a valid resume
callback. No recovery is inferred from a label. Choosing a new image after a
preflight error remains a separate launcher action.

Copy places only the report on the pasteboard; Export writes that same UTF-8
text under Documents/ErrorReports in the game folder in Files, only on a tap.
It never uploads. Report includes build, allowlisted host reason and, for
rejected shader layouts, stage/program IDs and known cause. Unknown host
strings do not become public error details. Repeated taps for one report reuse
its file; different reports do not overwrite one another.

Air validation: App.m, Screen.m and MobileLog.c compiled for arm64 iOS 26.
test_ios_mobile_log.py covers redaction, first failure per stage, reset and
bounded buffer; test_ios_geometry_diagnostics.py covers classification.
ios_error_panel_sim.m is a standalone UIKit app, not linked into the game.
Its test driver exercises actual controls on an isolated iPhone Duo simulator
(iOS 27.1), including presentation deferred by inactive scene / existing
modal, terminal with no Continue, pasteboard content, exported file bytes,
deduplication, a recoverable fixture's one-shot continuation and invalidation
of a stale Continue button by a terminal failure. Its success marker in its
own Documents is 'PASS 2'. No changes to game saves, assets, cache or physical
device were required. No physical game/IPA regression or FPS claim.

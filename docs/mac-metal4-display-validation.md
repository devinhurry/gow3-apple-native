# Mac Metal 4: measure VideoOut and Drawable presentation separately

A successful source flip, a pixel-different scanout copy and a confirmed
AppKit window presentation are different events. As logged on the Mini,
battle 114 changed all 660 compared game-output pictures (58.577/s). Its
historical callbacks reported 338 positives and approximately 30/s. Battle
126 and 130–133 had complete 660-picture comparisons but no positive
Drawable timestamp in the sampled window. In battle 125 the trace switched
from positive callbacks to a long run of zero timestamps and back. These
logs cannot prove physical 60 Hz, identify a cause of occlusion, or associate
an old callback with the exact game picture shown.

## Evidence in a new run

Add `--display-trace` to a normal `tests/mac_battle.py run --window …`
command and use a play-test linked from a revision that supports that flag.
This is a diagnostic run: the extra log lines are opt-in and should not be
mixed into clean renderer A/B timing. The harness does not activate another
app, drive the foreground, or change the display settings.

- `Mac drawable enqueue … source=N screen=E` is captured during enqueue
  while the exact selected presentation-ring picture is still protected by
  the render-side ring monitor. The producer advances that picture once per
  successful VideoOut copy, matching the VideoOut output number. A repeated
  drawable can reference a picture already selected by another drawable.
- The asynchronous callback supplies the same drawable ticket, not the
  producer's current output number. The parser joins the records even when
  callbacks are out of order. No callback and a reported zero time are
  different conditions. Duplicate lines, repeated source pictures,
  timestamp collisions and conflicting/orphan records remain visible.
- Screen epochs use AppKit's screen ID and reported maximum refresh rate
  and visibility. Unknown screen information is null. These values identify
  the window environment at enqueue; they do not measure physical scanout,
  exact panel refresh, or which game scene pixels changed.
- `display.presented_per_second` is cadence over *distinct positive*
  Drawable timestamps, from first to last positive timestamp. Read it
  alongside `confirmed_source_outputs / expected_source_outputs`,
  `missing_drawable_feedback` and zero timestamps. It is not a full-window
  rate when the evidence has gaps. `source_coverage_complete` means the
  expected VideoOut ordinals have presentation evidence; it does not prove
  60 FPS or prove pixel uniqueness. Legacy arrival-tagged logs stay labeled
  legacy and cannot provide source coverage.
- `run_ok` and `measurement_complete` still describe the renderer and
  sampling integrity, not presentation. Audit the display report separately.

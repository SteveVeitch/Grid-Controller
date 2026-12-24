# Epic 2 - Product features: implementation blueprint

- Date: 2026-12-24. Planning pass over `main` at `5111574` (clean tree).
- Scope: the five Epic 2 workstreams (W1-W5) named in the brief, each grounded in
  an open `deferred-work.md` entry, a spec gap or a ledger residual.
- Out of scope: the owner calls Q-a / Q-b / Q-c, the A9 waiver confirmation,
  the story-28 layout confirmation (F153 / F155-F156), the mic legs F25-F30,
  the mockup refresh, the 27-G tick-body extraction, a retrospective pass over
  stories 16-22, and the device-only streamer re-measure itself (it is an owner
  leg of story 33, not work done here).
- Status of this document: a plan. No code, test, manual, story file,
  `stories.yaml` or `sprint-status.yaml` was edited while it was written.
- Every line number below is at `5111574`. Every count is the story-28 gate:
  core 371 / 564,644, UI 194 / 7,508, ctest 4/4, parity ratchet 1,854.

---

## 0. Corrections to the brief, verified facts and computed findings

### 0.1 Corrections (these change what a story has to do)

1. **W4 (a) has no defect to fix.** `deferred-work.md:405-407` (the "region
   start after a long silent walk" entry) was RETRACTED two entries later at
   `:408-410` ("NOT A DEFECT - retracted": the reproduction had passed the
   tempo command's arguments in the wrong order and derived the region start
   from `bar * floor(barLength)` instead of `Transport::barStartSamples`), and
   the owner's audible observation was closed at `:423-425` (the repeats were
   the 4-bar Steps pattern, proven by muting the pads). The passing test
   `tests/EngineTests.cpp:8122` "story 15: a real-length source in a 4-bar
   region at bar 17 plays once, then silence" is the regression guard, with a
   12-bar silent tail pinned. Story 33 therefore records a ledger closure and
   adds one subcase (the owner's actual gesture: locate, then play); it does
   not "fix" line 406.
2. **Synchronous prefill at play and locate already exists.**
   `EngineApply.cpp:57-66` and `:114-117` call `reanchorStreamers()`,
   `refreshRegionRows()` and `serviceStreamers()` inside the play and locate
   handlers. The brief's "(b) synchronous prefill before play" is done. What
   remains is where that prefill POINTS after a backward locate (finding F2
   below) and the idle-track rewrite (finding F3).
3. **"Service before AND after a doc command" is already the loop's shape.**
   `runEngineLoopOnce` (`Engine.cpp:635-671`) drains AT MOST ONE command per
   pass (`drainCommands`, AD-22 "at most once, by sequence") and then services
   the streamers, so every command already has a service pass before and after
   it. A stall can only come from ONE long apply. Story 33 measures that
   instead of adding a redundant call.
4. **The Fold7 pane is 24 px shorter than the brief's numbers.** Story 28's
   status line made the strip block 96 px (`MainView.h:835-840`). Unfolded:
   804 - 48 (safe area) - 96 - 48 (tabs) = 612 px pane, 604 px for a pane's
   content (`pane.reduced (4)`). The ledger's 624 px editor height
   (`deferred-work.md:450`) is pre-story-28. Cover (409 x 795 logical): 603 px
   pane, 595 px content. This blueprint pins at 748 x 604 and 401 x 595 (and
   355 wide where a width matters).
5. **The melodic card now overflows one zone earlier.** Melodic content height
   is 280 + 82 x zones (derived from `ProgramEditor.h:168-472`; it reproduces
   the ledger's 362 / 526 / 608 / 690 for 1 / 3 / 4 / 5 zones). At 604 px the
   card fits to 3 zones (526); 4 zones (608) is 4 px over; 5+ is well over.

### 0.2 Computed findings (NOT run - verify first, the story-28 "V1" pattern)

**F1 - Program editor value cells overlap at cover width.**
`ProgramEditor::Geometry::compute` (`ProgramEditor.h:192-204`): the six value
columns share `width - 12 - nameCellW(160) - rightCellsW(200)` at a 36 px
floor. At 355 px (347 px content) the middle is negative, so the six cells are
36 px each (6 x 38 = 228 px) starting after the 160 px name cell and ending at
x = 394, past the 335 px row and over the choke/mute cells, which start at
x = 135. At 401 px the same overflow is 13 px. The zone rows
(`zoneValueCell`, `:348-362`) have the same shape (4 x 38 px cells in a 119 px
space). No test sizes the Program editor below 748 px (grep of `tests/` for
`paramCellW` / `zoneValueCell` at 355 or 401: no hits). If F1 is real, the
Program tab's cells overlap on the cover today, which breaks CAP-14's "every
v1 capability is reachable on the cover". Story 32 phase 0 pins it before
anything is designed around it.

**F2 - a backward locate's synchronous prefill fills the OLD position.**
`TrackStreamer::service` (`TrackStreamer.cpp:165-175`) anchors at
`origin = max (rtCursor, playheadTransport)` and resets the fill only on a
BACKWARD origin move. `applyTransportLocateCommand` calls `reanchorStreamers()`
and then `serviceStreamers()` (`EngineApply.cpp:114-117`) BEFORE the RT has
applied the locate, so `rtCursor` is still the old position. For a backward
target the origin is the old cursor: the synchronous prefill rewrites the old
position's blocks. The RT then jumps; the next 1 ms service sees the backward
move and starts filling at the target while the RT is already reading it. The
first blocks at the target are stale or absent (one counted underrun each).
This matches the ledger's "first buffer after play / locate(0)+play" residue
(`deferred-work.md:482`, `:490`). The forward case is fine (the origin is the
target).

**F3 - an idle track's ahead-fill is rewritten every millisecond.**
The reset condition at `TrackStreamer.cpp:167` is
`origin < lastOrigin_ || lastOrigin_ < 0 || ! activeRowValid_`. While a track's
playhead is in silence more than one lookahead before its next region, the walk
never activates a row, so `activeRowValid_` stays false and EVERY service call
sets `fillPos_ = origin` and rewrites the whole lookahead (up to 187 blocks of
silence per track per millisecond, each block's epoch flipping odd then even).
Blocks the RT is about to read are repeatedly marked "writing". This is a
candidate for the run-to-run-variable drops on region tracks before their first
region and for the acceptance leg's case B. It is also pure wasted work.

**F4 - the Sample editor's button row overflows at cover width (by the same
method).** `SampleEditor.h:185-189`: five cells at fixed offsets
(88 + 88 + 72 + 88 + 88 = 424 px) in a row under 340 px wide at 355 px. The
ASSIGN cell starts at x = 336. Verify in story 37 phase 0.

**F5 - the Arrange header hint is invisible on the cover.**
`ArrangeTimeline.cpp:39-42` paints the hint in
`header.withTrimmedLeft (300).withTrimmedRight (116)`: at 347 px wide that
rectangle is negative, so the only place that explains the lane gestures
paints nothing on the cover.

### 0.3 Conventions carried into every story

- Gate per commit: `build-windows.bat test` with
  `CMAKE_BUILD_PARALLEL_LEVEL=2` (ctest 4/4: `gc_core_tests`, `gc_ui_tests`,
  `manual_source_check`, `shell_twin_parity_check`); then `build-fold7.bat`
  (assembleDebug, compile only) after any commit touching `ui/`, `core/` or
  `shells/`. Close the Windows client before building.
- Goldens: `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa`
  unchanged in every story. No story here changes the render path: the golden
  scenario authors no regions and no pattern edits that Epic 2 touches.
- Container stays v12 in every story (decisions in 34 and 38 say why).
- Adding a command (story 38): class in its domain header under `core/undo/`,
  one `rebuild...Record` in `core/undo/DocCommandFactory.cpp`, one row in
  `kDocCommandRecordHandlers` (the story-26 map, `deferred-work.md:612-614`).
- Adding an engine command kind (story 34): `CommandKind` in
  `EngineCommands.h`, one private `apply<Kind>Command` declared in
  `Engine.h` and defined in `EngineApply.cpp`, one `case` in the `applyCommand`
  switch in `Engine.cpp`.
- Shell glue: new logic goes in `ui/ShellOrchestration.{h,cpp}`
  (`gc::ui::shell`) and its names are added to `EXTRACTED_TO_UI` in
  `scripts/shell_twin_parity.py`. A shell gets a one-line forward or a
  platform call only. `RATCHET_MAX_IDENTICAL_LINES` is 1,854 and
  `MIN_SHARED_PAIRS` is 149; a story that adds identical twin lines without
  lowering the ceiling FAILS ctest.
- Manual: the master `docs/manual/GridController-User-Manual.md` changes in
  the SAME commit as the user-facing code (the pre-push guard). Every new
  ALL-CAPS literal painted in `ui/` is written verbatim in the master (the
  generator's label rule, `scripts/generate_manual.py:107-125`). ASCII only.
- ui-framework changes: direct edits to `ui-framework.md` plus a spec memlog
  entry. `SPEC.md` changes only through memlog + `bmad-spec` re-derive.
- Next free ids: stories 29+; hands-check rows W144+ and F159+; spec memlog
  entry 138; architecture memlog entry 61.
- Story 28 is still `review` with owner legs open. Epic 2 stories do not
  depend on its confirmation, but stories 30, 31 and 32 re-pin pane geometry
  and must use the story-28 heights (604 / 595), not the older 624.

---

## 1. Story breakdown

**Eleven stories, ids 29-39.** Each is one reviewable commit series with one
frozen-intent block. Splitting rule: a story never mixes a core/engine change
class with a user-facing UI change class unless the UI is the only consumer
(stories 34 and 35 are split on exactly that line).

| Story | Title | Workstream | Commits | Depends on | Independent? |
|---|---|---|---|---|---|
| 29 | Redo control on the transport strip | W1 | 3 (29.1 telemetry, 29.2 gesture + manual, 29.3 bookkeeping) | none | yes |
| 30 | Length drag reach: pattern LEN steppers and the step LEN axis | W1 | 2 (30.1 pattern LEN, 30.2 step LEN) | none | yes |
| 31 | Arrange cover reach: scroll bar and resize grip | W3 | 2 (31.1 grip + hit order, 31.2 scroll bar) | none | yes |
| 32 | Program editor cover layout and vertical viewport | W3 | 4 (32.0 spike, 32.1 viewport, 32.2 compact rows, 32.3 manual) | none | yes |
| 33 | Streamer fill stability (locate prefill, idle rewrite, underrun record) | W4 | 4 (33.1 telemetry, 33.2 F3, 33.3 F2, 33.4 stress + ledger) | none | yes (core only) |
| 34 | Project store: several named projects (core + engine) | W2 | 3 (34.1 store + registry, 34.2 switch + engine command, 34.3 rename/duplicate/delete) | none | yes |
| 35 | Project browser (UI + shells) | W2 | 3 (35.1 overlay, 35.2 shell glue, 35.3 manual) | 34 | no |
| 36 | Steps grid display polish | W5 | 2 (36.1 markers, 36.2 manual) | none | yes |
| 37 | Sample editor: zoom, readouts and trim steppers | W5 | 4 (37.0 spike, 37.1 peaks + zoom, 37.2 readouts + steppers + cover row, 37.3 manual) | none | yes |
| 38 | Pattern file: format and import command (core) | W5 | 2 (38.1 format, 38.2 command) | none | yes |
| 39 | Pattern file: save and load (UI + shells) | W5 | 3 (39.1 store UI, 39.2 platform export/import, 39.3 manual) | 38 | no |

**Recommended order: 33, 29, 30, 36, 31, 32, 37, 34, 35, 38, 39.**

Rationale:

1. **33 first.** It is the only core engine story and the only one whose
   verdict needs a device session (the release acceptance leg). Starting it
   first lets the owner legs run while the UI stories land. It has no
   dependency and cannot break a UI story.
2. **29, 30, 36 next.** Three small, independent Steps/strip stories. They
   share test files (`SequencerTests.cpp`, `PadGridTests.cpp`) but no code, so
   they can also run in parallel in separate worktrees.
3. **31 and 32** are the two cover-reach stories. Both start with a
   measurement commit so a wrong computed finding costs one commit, not a
   story.
4. **34 before 35, 38 before 39.** In each pair the core story is `[no-manual]`
   and fully headless-tested; the UI story adds the surface and the manual.
   Keeping them apart keeps the push-guard exemption honest.
5. **37 late** because it is the most optional polish (the ledger has no open
   sample-editor entry; F4 is the only defect class).

Suggested parallel tracks (no shared files): track A = 33; track B = 29 -> 30
-> 36; track C = 31 -> 32; track D = 34 -> 35; track E = 38 -> 39 -> 37.
Tracks B and C both touch `ui/MainView.h` only through tests; tracks A and D
both touch `core/engine/Engine.h` (A: streamer code, D: one command kind), so
merge A before D starts 34.2 or rebase D.

---

## 2. Per-story plans

### Story 29 - Redo control on the transport strip (W1)

Ledger: `deferred-work.md:396-398` (redo has no UI surface; the stack persists
redo entries; six buttons; the cover has no room for a seventh).
Grounded facts: `Engine::redoLastDocCommand()` exists (`Engine.h:210`,
`Engine.cpp:374`, handler `applyRedoDocCommand` at `EngineApply.cpp:467`), so
no engine work is needed beyond publishing availability.

#### Scope

- One redo per gesture (AD-10) from the transport strip on every device.
- The Undo cell paints its availability and the redo hint.
- Non-goals: a seventh button (it does not fit, decision D29-a); a redo
  history list; redo for project-level operations (story 34's operations stay
  non-undoable, like reset).

#### Decisions

- **D29-a (default): the redo gesture is a press-and-hold on Undo (350 ms),
  at every width.** A seventh 48 px cell would take the right reserve from
  296 to 344 px: at 355 px the tempo cell (51 px today) would not fit at
  all, and at 748 px the message slot shrinks from 102 px to 54 px
  (`MainView.cpp:72-96`), which story 28 just restored. Splitting the 44 x 64
  cell into two halves gives 31 px targets, below 44 dp. A hold is an
  established gesture in this app (the Session clip hold, `SessionGrid.h:302`,
  350 ms) and is one model on every device (ui-framework section 1).
- **D29-b: with a hold available, Undo fires on RELEASE, not on press.** A
  press that is released before 350 ms is one undo; a press held to 350 ms is
  one redo and the release does nothing. Undo cannot stay on press, because a
  hold would then be "undo, then redo". Release-fired buttons are the JUCE
  norm; rapid tapping keeps working (each release fires). A release outside
  the cell cancels the gesture.
- **D29-c: availability comes from telemetry, never from a message-thread
  read of the stack.** `UndoStack::redoDepth()` reads a deque the engine
  thread mutates. The engine frame already publishes `docRevision` from the
  engine thread (`Engine.cpp:2656`); two more ints ride the same publish.
- The hint is painted as mixed-case text (`hold: Redo`), so it is a readout,
  not a control label; the word `Redo` is also painted alone while a redo
  fires (the active flash), which gives the manual's `**Redo**` a literal.

#### File plan

**29.1 Telemetry (commit `feat(engine): publish undo and redo depth in the telemetry frame` [no-manual])**

- `core/engine/Telemetry.h`, `struct EngineTelemetryFrame` (beside
  `resetGeneration`, line 600): add `std::int32_t undoDepth = 0;` and
  `std::int32_t redoDepth = 0;`. The frame is trivially copyable; two ints
  keep it so.
- `core/engine/Engine.cpp`, `publishEngineTelemetry()` (the site that sets
  `feed.docRevision = controller_.undo().revision()`, about line 2656): also
  set `frame.undoDepth = controller_.undo().depth(); frame.redoDepth =
  controller_.undo().redoDepth();` on the same thread, same statement group.
- `tests/EngineTests.cpp`: one case "story 29: the telemetry frame carries
  the undo and redo depth" - push two doc commands, assert (2, 0); undo once,
  assert (1, 1); redo, assert (2, 0); push a third, assert (3, 0) (a new
  command clears the redo side).

**29.2 Gesture, paint and shell feed (commit `feat(ui): redo by holding Undo` - WITH the manual)**

- `core/Constants.h`: add `inline constexpr int kHoldGestureMs = 350;` beside
  the transport constants (near line 352), with a comment naming the Session
  clip hold as the same value. `ui/SessionGrid.h:302` keeps its constant but
  asserts equality to it in a `static_assert` (no behaviour change).
- `ui/MainView.h`:
  - `class MainView` gains `private juce::Timer` and `void timerCallback()
    override`.
  - `Listener` gains `virtual void mainViewRedoPressed() {}` (defaulted: the
    story-22 pattern, so test recorders keep compiling).
  - `TransportState` gains `int undoDepth = 0; int redoDepth = 0;` and BOTH
    join `setTransportState`'s equality test (`MainView.h:222-236`) - without
    that a depth change never repaints.
  - New private state: `bool undoPressArmed = false; bool undoHoldFired =
    false; juce::Point<float> undoPressStart;`
  - `mouseDown` (`MainView.h:478-480`): the `TransportButton::undo` case no
    longer calls the listener. It sets `undoPressArmed = true`,
    `undoHoldFired = false`, stores the position and calls
    `startTimer (kHoldGestureMs)`.
  - New `mouseUp` override: if `undoPressArmed`, `stopTimer()`; when
    `! undoHoldFired` and the release is inside `transportButtonCell (undo)`
    and within 10 px of the press (`Sequencer::Geometry::tapSlopPx`'s value;
    a local `static constexpr float pressSlopPx = 10.0f`), call
    `listener.mainViewUndoPressed()`. Clear both flags and repaint.
  - `timerCallback()`: `stopTimer()`; if `undoPressArmed`, set
    `undoHoldFired = true`, call `listener.mainViewRedoPressed()`, repaint.
  - New public readouts for the tests: `bool undoHoldPending() const`,
    `bool undoHoldActive() const` (true while `undoHoldFired`).
- `ui/MainView.cpp`, the button paint loop (`:223-226`): the undo case paints
  `Pad::detailText` for the label when `transport.undoDepth == 0`. Under the
  label, in 10 px `detailText`, paint `"hold: Redo"` when the cell is at
  least 48 px tall (it is 64 px at every width), in `Pad::text` while
  `undoHoldFired`; when `transport.redoDepth == 0` the hint is painted at
  50 % alpha (there is nothing to redo). While `undoHoldFired` the label
  itself reads `"Redo"`.
- `ui/ShellOrchestration.h` / `.cpp`: add
  `void fillHistoryCells (MainView::TransportState& state, const
  engine::EngineTelemetryFrame& frame)` (sets the two depths). Both shells'
  tick calls it where `fillStreamCells` is called today. Add
  `fillHistoryCells` to `EXTRACTED_TO_UI`.
- `shells/windows/main.cpp` and `shells/android/SpikeUi.cpp`:
  `void mainViewRedoPressed() override` beside `mainViewUndoPressed`
  (`main.cpp:3906-3916`): `if (engine == nullptr) return; if (auto status =
  engine->redoLastDocCommand(); ! status.ok) services.log (warning, "redo
  refused: " + status.reason);`. This is a new identical twin pair (6 lines);
  lower nothing, but note it in the parity commit message (1,854 becomes
  1,860 - raise `RATCHET_MAX_IDENTICAL_LINES` is NOT allowed; instead put the
  body in `shell::redoLastDocCommand (Engine&, IPlatformServicesPort&)` and
  forward to it, so the twin stays a one-line forward).
- `scripts/shell_twin_parity.py`: `EXTRACTED_TO_UI` += `fillHistoryCells`,
  `redoLastDocCommand`.

**29.3 Bookkeeping** - section 3.

#### User-facing inventory

| Item | Value |
|---|---|
| Gesture | Press **Undo** and release within 350 ms: one undo (as before). Press and hold **Undo** for 350 ms: one redo; the release does nothing. |
| Readout | `hold: Redo` under the Undo label; dimmed when there is nothing to redo. `Undo` dimmed when there is nothing to undo. The label reads `Redo` while a redo fires. |
| Limit | One redo per hold. A hold with an empty redo side does nothing (the engine refuses with "nothing to redo"; the strip shows no refusal - the dimmed hint already said so). |
| Undoability | Not applicable (undo and redo are the history). |

#### Manual impact

| Location | Change |
|---|---|
| `# 2. Ideas and words` -> `## Undo` (line 83) | Replace "There is no redo control." with: "To redo a step you undid, press and hold **Undo** for about a third of a second. Each hold redoes one step. The hint under the Undo label is dimmed when there is nothing to redo." |
| `# 10. Transport and timing` -> `## Undo` (line 428) | Rename the section to `## Undo and Redo`. Add: "Undo acts when you release the button. Press and hold it for about a third of a second to redo the last undone step instead; one hold is one redo. A new edit clears the redo steps." |
| `# 1. Getting started` -> `## Touch gestures: tap, hold, drag, pinch` (line 21) | Add hold on Undo to the list of holds (the Session clip hold is the other). |
| `# 15. Controls glossary` -> `## Transport strip` (line 512) | After the six buttons: "**Undo** also redoes: press and hold it for one redo." |

Generator checks: `**Undo**` already resolves; `**Redo**` resolves against the
literal `"Redo"` in `ui/MainView.cpp`. No new ALL-CAPS literal is painted.

#### Tests and gate

| File | New cases |
|---|---|
| `tests/EngineTests.cpp` | "story 29: the telemetry frame carries the undo and redo depth" |
| `tests/ShellOrchestrationTests.cpp` | "fillHistoryCells copies both depths" |
| `tests/PadGridTests.cpp` | "story 29: a short press on Undo fires undo on release and nothing on press"; "story 29: a 350 ms hold fires redo once and the release fires nothing"; "story 29: a release outside the cell cancels"; "story 29: the hold hint is dimmed with no redo and Undo is dimmed with no undo" (pin via the fed state and a `undoHintDimmed()` readout); "story 29: the transport cells are unchanged at 748 / 401 / 355 px" (the existing six-cell pin must not move) |
| owner legs | W144, F159 (section 4) |

Golden impact: none (no render-path change).

---

### Story 30 - Length drag reach (W1)

Ledger: `deferred-work.md:399-401` (pattern LEN drag: 1 step per 4 px, 16 to
64 is 192 px of upward travel from a cell near the top of the pane) and
`:569-571` (step LEN: same-notch residuals; the axis is 2 px per percent to
100, then 8 px per whole sixteenth to 6400).
Grounded facts: `ui/Sequencer.cpp:659-669` (both drags), `:873-925` (the LEN
axis: 200 px to one sixteenth, then 63 x 8 px, then the natural notch - 712 px
end to end), `Sequencer.h:453-460` (the LEN cell is 120 px at x 6; SWING is
120 px at x 130; the rest of the row is empty).

#### Scope

- Pattern length reachable in a few taps at every width.
- The step LEN axis reachable end to end within a thumb swipe.
- Non-goals: changing the LEN tap toggle (device-verified F151); changing the
  first 200 px of the step LEN axis (W134's pinned distances); auto-repeat.

#### Decisions

- **D30-a: the pattern LEN cell gains two 44 px stepper cells to its right,
  `-` and `+`, that move through a ladder of lengths.** The ledger offers
  three options. Steppers are this app's settled answer to the same reach
  problem (the SpanCard START/LENGTH and RegionCard steppers, story 17 and the
  W87 fix); they are visible, they need no travel, and the row already has
  97 px of empty space at 355 px. The cells are 44 px wide (not 48) so the
  row fits at 355 px: LEN 6..126, SWING 130..250, `-` 254..298, `+`
  302..346, inside the 349 px content edge.
- **D30-b: the ladder is { 4, 8, 16, 32, 64 }.** `+` moves to the smallest
  ladder value greater than the current length; `-` to the greatest ladder
  value less than it. From 64, `+` is inert; from 4 or less, `-` is inert
  (painted dimmed, the tempo drawer's bound rule). Any other length (17, 48)
  is still set by the drag. One `SetPatternLengthCommand` per tap; a tap that
  would not change the value issues nothing.
- **D30-c: above one bar the step LEN axis quantises to whole beats.** Today
  100..6400 % steps by whole sixteenths at 8 px each. New axis: 1..100 % at
  2 px per percent (unchanged, 200 px); 100..1600 % in steps of 100 at 8 px
  (unchanged, 15 notches); 1600..6400 % in steps of 400 (one beat) at 8 px
  (12 notches, 96 px); natural one notch above (424 px). The whole legal
  range fits in 424 px instead of 712 px. Values between two notches (a
  recorded 233, 570, 1796) are untouched by a drag that stays in their notch
  (`lengthAfterDrag`, the A7 rule) and play unchanged.
- D30-d: the drag rate for pattern LEN is unchanged (1 step per 4 px). The
  ledger's worry (upward travel from the top of the pane) is answered by the
  steppers, not by a faster drag.

#### File plan

**30.1 Pattern LEN steppers (commit `feat(ui): pattern length steppers [with manual]`)**

- `ui/Sequencer.h`:
  - `Geometry`: `static constexpr int lenStepperW = 44;` and
    `juce::Rectangle<int> lengthMinusCell() const` -> `{ 250 + gap, bankRowH +
    gap, lenStepperW, settingsRowH }`; `lengthPlusCell()` -> 18 px further
    right (`250 + gap + lenStepperW + gap`). Check the two rects end at or
    before `6 + width - 12` at 355 px in a test.
  - New static pure helpers (public, for tests):
    `[[nodiscard]] static int ladderUp (int length) noexcept` and
    `static int ladderDown (int length) noexcept` over
    `static constexpr int kLengthLadder[5] = { 4, 8, 16, 32, 64 };` (put the
    ladder in `core/Constants.h` as `kPatternLengthLadder` with a
    `static_assert` that it is ascending and inside 1..64, so the core owns
    the numbers - AD-8).
- `ui/Sequencer.cpp`:
  - `mouseDown` (before `geometry.lengthCell()`, line 426): the minus and
    plus cells call `listener.sequencerLengthSet (ladderDown/Up
    (pattern.length))` unless the result equals `pattern.length`.
  - `paint` (after the SWING cell, line 77): fill both cells `buttonIdle`,
    draw `-` and `+` in the mono face, `Pad::detailText` when the move is
    inert (the `Sequencer::paint` tempo-drawer idiom).
- `tests/SequencerTests.cpp`: "story 30: the LEN steppers sit in the settings
  row inside the pane at 355, 401 and 748 px and are 44 px wide and tall";
  "story 30: + and - walk the length ladder and issue one command per tap";
  "story 30: + at 64 and - at 4 are inert and issue nothing"; "story 30: an
  odd length (17) steps to 32 and 16".

**30.2 Step LEN axis (commit `feat(ui): beat-quantised LEN axis above one bar [with manual]`)**

- `ui/Sequencer.cpp`, the anonymous-namespace axis constants (`:877-886`) and
  the three axis functions (`:888-911`): add
  `kLengthAxisBeatPx = kLengthAxisSixteenthPx` and split the mapping at
  `kLengthAxisOneBar = kLengthAxisPercentEnd + 15 * kLengthAxisSixteenthPx`
  (320 px). `lengthDragAxis` and `lengthFromDragAxis` take the beat segment
  above it. `lengthAfterDrag` is unchanged (it composes the two).
- `tests/SequencerTests.cpp`: extend the A7 pure-helper case with "story 30:
  the LEN axis reaches 6400 % within 424 px and natural within 424 px";
  "story 30: above one bar the axis lands on whole beats (2000, 2400, ...
  6400)"; "story 30: values up to 1600 % keep the whole-sixteenth notches
  (100, 200, ..., 1600)"; "story 30: a recorded 1796 survives a drag that
  stays in its notch". The existing story-21 drag-distance cases (56 -> 58,
  900 whole-sixteenth) must pass UNCHANGED - they live below 1600 %.

#### User-facing inventory

| Item | Value |
|---|---|
| Control | Two stepper cells right of SWING in the Steps settings row: `-` and `+`. Labels are the glyphs `-` and `+` (not ALL-CAPS labels). |
| Range | Pattern length 1 to 64 steps. Ladder 4, 8, 16, 32, 64. |
| Default | Pattern length 16. |
| Inert | `+` at 64; `-` at 4 or below. Painted dimmed; issues nothing. |
| Step LEN | Drag: 1 to 100 % at 2 px per percent; above 100 % in whole sixteenths to 1600 %; above 1600 % in whole beats (400 %) to 6400 %. Natural is the top notch. Tap still toggles natural and the last set length. |

#### Manual impact

| Location | Change |
|---|---|
| `# 4. Steps` -> `## Pattern settings: LEN and SWING` (line 171) | After the drag sentence add: "Two stepper cells sit right of SWING: tap **-** or **+** to move the length through 4, 8, 16, 32 and 64 steps. Each tap is one undoable step. A stepper that cannot move further is dimmed." |
| `# 4. Steps` -> `## The step editor: VEL, PROB, RATCH, LEN, STEP, DEL` (line 157) | Replace "A drag sets the value; a tap toggles between FULL and the last set length." with: "Drag up for a longer step: the first 100 percent moves in 1 percent steps, above that the drag moves in whole sixteenths up to one bar, then in whole beats up to 6400 percent. A tap toggles between FULL and the last set length." |
| `# 15. Controls glossary` -> `## Steps` (line 526) | "- Banks, settings **LEN** and **SWING**, and the length steppers **-** and **+**." |

`**-**` and `**+**` are single characters; the generator treats `**NAME**`
tokens as labels only when they contain two adjacent capitals, so they pass
as plain text. If the generator disagrees, write them without bold.

#### Tests and gate

Listed per commit above. Golden impact: none. Owner legs W145, F160.

---

### Story 31 - Arrange cover reach: scroll bar and resize grip (W3)

Ledger: `deferred-work.md:432-434` (opened), `:591-593` (story 24's lane
viewport closure; F153 open). Remaining conditions, read from the code:
(F5) the header hint is invisible on the cover; the lane scroll handle has no
painted affordance (`ArrangeTimeline.cpp:68-219` paints no scroll bar); the
selected region's resize edge is hit at the right of the WIDENED rect
(`ArrangeTimeline.h:1374-1384`) but nothing is painted there (regions paint no
edge; spans do, `ArrangeTimeline.cpp:201-203`); the painted `X` is dead for a
region narrower than 44 px (`:1366-1373` requires `rawRect.getWidth() >=
minHitW`, while the paint draws it unconditionally at `:159-165`).

#### Decisions

- D31-a: the selected region's resize grip is PAINTED where it is HIT - an
  8 px amber cell at the right edge of the widened hit rect, joined to the
  block by a 1 px amber line (the W88 lesson: a handle the eye cannot find is
  a handle the hand cannot use).
- D31-b: hit testing for regions runs in three passes - (1) the selected
  region's remove zone and grip, (2) raw rects (later regions first), (3)
  widened rects. What is painted amber is what a touch there does. A
  neighbour under the grip stays reachable on its own body outside the 22 px
  strip.
- D31-c: the remove zone is live whenever it is painted. The width condition
  goes.
- D31-d: a 4 px scroll bar on the name column's right edge, with a thumb at
  least 44 px tall, appears whenever the lane stack is taller than the lane
  viewport (card open, or a short window). Amber while dragged.
- D31-e: on widths where the header hint does not fit, the header paints a
  short hint instead: `drag names to scroll` when the lanes scroll, otherwise
  nothing. The full hint stays at 748 px and wider.
- Non-goals: changing card heights; span (clip) gestures, which keep their
  current zones; a zoom for the timeline.

#### File plan

**31.1 Grip and hit order (commit `fix(ui): paint and prioritise the region resize grip [with manual]`)**

- `ui/ArrangeTimeline.h`:
  - `Geometry`: add `juce::Rectangle<int> regionGrip (juce::Rectangle<int>
    rawRect, int laneIndex) const` returning the right 8 px of
    `hitRect (rawRect, laneIndex)`.
  - `mouseDown` regions loop (`:1357-1396`): restructure to the three passes
    of D31-b using two loops over `feed.regionRecords` (descending) plus the
    selected-region pass first. Remove the `rawRect.getWidth() >=
    Geometry::minHitW` condition on the remove zone.
  - Keep `spanCard`/`regionCard` child handling first (`:1317`).
- `ui/ArrangeTimeline.cpp` regions paint (`:159-165`): draw the grip
  (`Pad::tierActive` fill on `geo.regionGrip`) and the connector line for the
  selected, non-dragged region whenever the grip is not already inside the
  raw rect.
- `tests/SessionTests.cpp`: "story 31: the region resize grip is painted
  where it is hit" (the hit rect of the grip centre starts a resize at
  748 x 604 and 355 x 595 for a 4-bar region); "story 31: the selected
  region's X is live for a 2 px region"; "story 31: the grip wins over a
  neighbouring region's widened rect"; "story 31: a neighbour's raw body
  still selects the neighbour".

**31.2 Scroll bar and short hint (commit `feat(ui): Arrange lane scroll bar and cover hint [with manual]`)**

- `ui/ArrangeTimeline.h`, `Geometry`: `bool lanesScrollable() const` =
  `maxLaneScroll() > 0`; `juce::Rectangle<int> laneScrollTrack() const`
  (x = `nameW - 4`, y and height = `laneViewport()`); `juce::Rectangle<int>
  laneScrollThumb() const` (height = `jmax (44, viewport.h * viewport.h /
  laneStackHeight())`, y proportional to `laneScroll`).
- `ui/ArrangeTimeline.cpp`: after the lanes loop and before the playhead,
  paint the track in `Pad::rowStripe` and the thumb in `detailText`
  (`tierActive` while `laneScrollDrag_`). In the header, when
  `width - 416 < 120` (the full hint's rectangle is too small), paint the
  short hint of D31-e in `geo.header().withTrimmedLeft (116).withTrimmedRight
  (116)` instead of the long one.
- `tests/SessionTests.cpp`: "story 31: the scroll bar appears only when the
  lanes scroll and its thumb is at least 44 px tall" (region card open at
  748 x 604: track 140 px, thumb 56 px; no card: no bar); "story 31: the
  thumb follows the lane scroll"; "story 31: the cover header shows the short
  hint and the wide header the long one".

#### User-facing inventory

| Item | Value |
|---|---|
| Control | Resize grip: an amber bar at the right of the selected region. Drag it to change the region's length in whole bars. |
| Control | `X` at the left of the selected region: removes the region (no confirmation; one undo restores it). |
| Readout | Lane scroll bar on the track-name column when the lanes do not all fit. Drag the track names to scroll. |
| Hint | Cover header: `drag names to scroll`. Wide header: unchanged. |

#### Manual impact

| Location | Change |
|---|---|
| `# 8. Arrange` -> `## Lanes, spans and regions` (line 306) | Add: "The selected region shows an amber bar at its right edge. Drag that bar to change its length in whole bars; on the overview a short region's bar sits a little to the right of the block and is joined to it by a thin line. The `X` at the left of the selected region removes it." |
| `# 8. Arrange` -> same section (the story-24 scroll paragraph) | Add: "When the lanes do not all fit, a scroll bar appears on the track-name column. Drag the track names, or the bar, to move through the tracks." |
| `# 12. Folding, the cover screen and the system bar` -> `## The cover screen` (line 470) | Add: "In Arrange the header shows a short hint, drag names to scroll, because the full hint does not fit." |
| `# 15. Controls glossary` -> `## Arrange` (line 551) | Add "- Lane scroll bar on the track-name column; the selected region's amber resize bar." |

`drag names to scroll` is mixed case: a readout, not a label.

#### Tests and gate

Listed above. Golden impact: none. Owner legs W146, F161 (F153 stays open
until run).

---

### Story 32 - Program editor cover layout and vertical viewport (W3)

Ledger: `deferred-work.md:449-451` (the 5+ zone residual: "needs a vertical
viewport (the Mixer's story-17 precedent)").
Grounded facts: section 0.1 item 5 and finding F1. The Mixer precedent is
`MainView.h:195-206` and `:620-628` (a `juce::Viewport` with a 44 px bar,
vertical only, `ScrollOnDragMode::never`, content height =
`Mixer::contentHeight()`).

#### Decisions

- **D32-a: the Program editor is hosted in a vertical-only `juce::Viewport`
  with the Mixer's exact configuration**, on the Program tab and on wide
  Perform's inspector. The content height is a pure function
  `ProgramEditor::contentHeight()` so the geometry lays out at full height.
  No drag-to-scroll (the editor is full of vertical drags).
- **D32-b (gated on F1): below 646 px of width the editor uses a compact row
  layout.** 646 px is the narrowest width at which six 44 px value cells fit
  beside the 160 px name cell and the 200 px right cells. Compact rows are the
  Mixer's answer to the same problem (compact below 1160 px). In a compact
  row the name and the three right-hand cells share one 44 px line, the
  "upper" value cells take a second 44 px line and the "lower" cells a third.
  Every cell is then at least 44 x 44 px. Expanded rows do not change.
- **D32-c: expanded value cells stay 24 px tall.** That is a pre-existing gap
  against the 44 dp rule (the layer row is 52 px and its cells are half of
  it) on every device including the Fold7 unfolded. Fixing it doubles the
  expanded card's height. It is recorded as an owner call (Q-e), not changed
  here.
- D32-d: the scrollbar takes 44 px of width only when the content is taller
  than the viewport (the Mixer's behaviour). At cover width a melodic program
  with 4+ zones therefore lays out at 303 px of content width; the compact
  layout of D32-b is designed for that width too (smallest cell 44 px).
- Non-goals: changing the key-zone strip, the band strip or the source card;
  the Perform-tab inspector's width.

#### File plan

**32.0 Spike (commit `test(ui): pin the Program editor's cell rects at cover widths [no-manual]`)**

- `ui/ProgramEditor.h`: add a public test seam
  `struct CellRects { juce::Rectangle<int> name, choke, mute, remove; juce::Rectangle<int> value[10]; };`
  and `CellRects layerCellRects (int layer) const` / `zoneCellRects (int
  zone) const` that return the existing accessors' rects.
- `tests/PadGridTests.cpp`: "story 32 spike: Program editor cell rects at
  748 / 401 / 355 px" - record the rects and assert, for each pair of cells
  in one row, `! a.intersects (b)`. This is EXPECTED TO FAIL at 401 and 355
  if F1 is real (mark it `doctest::may_fail` in the spike commit only). If it
  passes, F1 is wrong: delete the compact-row phase (32.2) and ledger the
  result. Stop condition.

**32.1 Viewport (commit `feat(ui): vertical viewport for the Program editor [with manual]`)**

- `ui/ProgramEditor.h`: `[[nodiscard]] int contentHeight() const` - for a
  melodic program `280 + 82 * zones` (the formula of section 0.1 item 5,
  derived from the geometry's own constants: `headerH + gap + zones * (rowH +
  gap) + addRowH + gap + (zones * keyRowH + keyAxisH) + gap + sharedRowH +
  gap + (sourceWaveH + gap + sourceLoopH)`), for a drum program the drum
  card's bottom (`muteActivityRow().getBottom()`), minimum 1.
- `ui/MainView.h`:
  - New member `juce::Viewport programViewport;` configured exactly like
    `mixerViewport` (`:199-205`): `setScrollBarsShown (true, false, true,
    false)`, `setScrollBarThickness (44)`, `setSingleStepSizes (44, 44)`,
    `setScrollOnDragMode (never)`.
  - The constructor adds `programEditor` through the viewport instead of
    directly (`addChildComponent (programViewport);
    programViewport.setViewedComponent (&programEditor, false);`). The
    editor's own `addAndMakeVisible (programEditor)` line (`:189`) is
    removed; `programEditor.setVisible` calls become
    `programViewport.setVisible`.
  - New `fitProgramToViewport()` beside `fitMixerToViewport()`; the
    `programEditor.onContentHeightChanged` callback calls it.
  - `layoutPanes`: the Program tab and the wide-Perform inspector set the
    viewport's bounds and call `fitProgramToViewport()`; the hidden layout on
    narrow Perform (`:667`) sets the editor's size directly (it is never
    shown there).
- `tests/PadGridTests.cpp`: "story 32: contentHeight is 362 / 526 / 608 / 690
  for 1 / 3 / 4 / 5 zones"; "story 32: with five zones the source loop strip
  is reachable by scrolling at 748 x 604" (assert
  `programViewport.getMaximumVisibleHeight() + programEditor.contentHeight()
  - visible >= sourceLoopStrip().getBottom()` through a
  `programScrollMax()` readout on `MainView`); "story 32: the drum card at
  four layers does not scroll at 748 x 604".

**32.2 Compact rows (commit `feat(ui): compact Program editor rows below 646 px` - only if the spike confirms F1 [with manual])**

- `ui/ProgramEditor.h`, `Geometry`:
  - `static constexpr int compactMaxWidth = 646;` and a `bool compact` field
    set in `compute`.
  - `rowArea (layer)`: height `compact ? (3 * rowCompactH + 2 * gap) : rowH`
    with `rowCompactH = 44`. In compact mode:
    `nameCell` = the row's first line minus 60 + 60 + 56 px and three gaps;
    `chokeCell` / `muteCell` / `removeCell` take those three cells on the
    first line; `paramCell (layer, param)` puts params up to `resonance` on
    line two (six equal cells) and the rest on line three (four cells).
  - The zone rows follow the same shape: `zoneNameCell`, `zoneRemoveCell` on
    line one, the four key/band cells on line two, tune and the loop pair on
    line three. `sharedCell` uses two lines of four.
  - Every later accessor (`addRow`, `bandStrip`, `muteActivityRow`,
    `zoneAddRow`, `keyStrip`, `sharedCard`, `sourceCard`) already derives
    from the rows' bottoms, so they move down by construction.
- `ui/ProgramEditor.cpp`: the paint code reads the accessors; the cell
  labels must fit a 54 px cell (`drawFittedText` with the 0.7 floor, the
  story-21 PROB fix idiom).
- `tests/PadGridTests.cpp`: "story 32: at 355 and 401 px every Program cell
  is at least 44 x 44 px and no two cells of one row intersect" (drum, four
  layers; melodic, five zones); "story 32: at 748 px the expanded layout is
  byte-identical to before" (pin the four-layer drum row rects from the
  spike's 748 record); "story 32: the compact drum card scrolls at 401 x 595
  and its mute chips are reachable".

**32.3 Manual** - the table below (same commit as 32.1 and extended in 32.2).

#### User-facing inventory

| Item | Value |
|---|---|
| Control | Scroll bar (44 px) at the right of the Program tab when the card is taller than the pane. |
| Layout | Below 646 px wide (the cover), each layer or zone is three lines: name with CHOKE, MUTE and the remove cell; then the first row of value cells; then the second. |
| Unchanged | DRUM / MELODIC chip, Out chip, `+ Add layer`, `+ Add zone (up to 8)`, the band and key strips, the shared filter and envelope, the source card with LOOP IN / LOOP OUT. |

#### Manual impact

| Location | Change |
|---|---|
| `# 5. Program` -> `## Layers and their controls` (line 198) | Add: "If the card is taller than the pane, a scroll bar appears at the right; drag it to reach the lower controls." |
| `# 5. Program` -> `## Melodic zones` (line 214) | Add: "With four or more zones the card scrolls; the shared filter, the envelope and the source card are below the zones." |
| `# 12. Folding, the cover screen and the system bar` -> `## The cover screen` (line 470) | Add (only with 32.2): "On the cover each Program layer or zone is shown on three lines so that every cell stays at least 44 px." |
| `# 15. Controls glossary` -> `## Program` (line 532) | Add "- Scroll bar when the card is taller than the pane." |

#### Tests and gate

Listed per commit. Existing `PadGridTests.cpp` Program cases read the
geometry dynamically (the ledger's note at `:451`), so they should not need
literal updates; any that do are a finding for the triage log. Golden impact:
none. Owner legs W147, F162.

---

### Story 33 - Streamer fill stability (W4)

Ledger: `:473-475`, `:477-479`, `:481-483`, `:485-487`, `:489-491` (the
accepted residue: first buffer after play, transition windows, the end
handoff; "to close it fully would need ... a streamer service priority/cadence
change and/or a transition-handoff fix"), `:493-495` (intermittent
non-activation on device), `:497-499` (the headless repro passes), `:505-507`
(closed by decision; the full-zero fix is this task). Correction 0.1 item 1
applies to the ledger's line 406.

#### Scope

- Make the ahead-fill stable when a track is idle (F3).
- Make a locate's synchronous prefill fill the locate TARGET (F2).
- Record where each underrun happens and how long a doc apply takes, so the
  device re-measure can tell a startup transient from a boundary.
- A deterministic stress test that fails before and passes after.
- Non-goals: changing the render path (golden unchanged); a larger ring
  (owner call Q-f); the RT copy path; the acceptance harness.

#### Decisions

- **D33-a: a transport op re-anchors exactly once.** `TrackStreamer::reanchor()`
  sets a new `reanchorPending_` flag; `service()` resets `fillPos_` to the
  origin when `origin < lastOrigin_ || lastOrigin_ < 0 || reanchorPending_`
  and clears the flag. `activeRowValid_` no longer takes part in the reset
  condition. An idle track's ahead-fill then survives between service calls
  and its blocks stay stable.
- **D33-b: the locate prefill is anchored at the target.** `service()` takes
  the origin as an explicit parameter: `service (fs, cachePaths, rows, count,
  originSample, rateHz, tempoMilliBpm)`. `Engine::serviceStreamers()` keeps
  computing `originSample = max (rtCursor-of-the-streamer, playhead)` for the
  1 ms pass (unchanged behaviour) and a second overload
  `serviceStreamersAt (std::int64_t originSample)` is used only by
  `applyTransportLocateCommand`, with `originSample =
  command.positionSamples`. The AD-20 rule "never behind the RT cursor" is
  kept for the steady state and deliberately relaxed for the one synchronous
  pass whose purpose is to fill the place the RT is about to jump to. The
  old-position blocks that lie inside the target window are rewritten before
  the jump; the RT is still playing the old position for at most one buffer,
  so at most one sub-block there can read a block mid-write. That is the
  trade: one possible gap just before a jump against a certain gap after it.
- D33-c: telemetry gains two numbers per track: the playhead (in samples) of
  the first and the last underrun counted. Zero when none. The RT counts
  underruns in `mixInto`; it publishes the cursor there, so it can store the
  transport position of the count into two plain atomics.
- D33-d: the engine logs one line when a single doc command apply exceeds
  50 ms (`kSlowApplyLogMs` in `Constants.h`), naming the op label and the
  duration. No behaviour change.
- D33-e: the partial-block commits at a region boundary (a block committed
  stable with only its silence half written, `TrackStreamer.cpp:277-283` and
  `:349-355`) are measured, not changed. 33.1 adds a debug-only counter of
  partial commits; if the device run shows a torn or partial read at a
  boundary, the fix is its own commit: write the straddling block in one
  begin/commit pass.
- Golden: unaffected by construction (no regions in the scenario; the RT copy
  path is unchanged).

#### File plan

**33.1 Telemetry and slow-apply log (commit `feat(engine): underrun positions and slow-apply diagnostics [no-manual]`)**

- `core/Constants.h`: `inline constexpr int kSlowApplyLogMs = 50;`.
- `core/engine/Telemetry.h`, `TrackAudioRow`: add `std::int64_t
  firstUnderrunSample = 0; std::int64_t lastUnderrunSample = 0;` (the
  struct stays trivially copyable; `operator==` default covers them).
- `core/engine/TrackStreamer.h` / `.cpp`: two `std::atomic<std::int64_t>`
  members set in the three `underruns_.fetch_add` sites (`:414`, `:522`,
  `:630`) - `first` only when it was 0; `stateRow()` copies them.
- `core/engine/EngineApply.cpp`, `applyDocCommandCommand`: time the apply
  with `std::chrono::steady_clock`; log when above the constant.
- `core/engine/Engine.cpp`, `applyCommand` dispatcher: nothing (the handler
  owns the timing).
- `tests/EngineTests.cpp`: "story 33: an underrun publishes its first and
  last playhead sample" (drive `mixInto` over a never-written block span at a
  known position).

**33.2 Idle re-anchor (commit `fix(engine): an idle streamer keeps its ahead-fill [no-manual]`)**

- `core/engine/TrackStreamer.h`: `bool reanchorPending_ = false;` (producer
  side).
- `core/engine/TrackStreamer.cpp`: `reanchor()` sets it; the reset condition
  in `service()` per D33-a.
- `tests/EngineTests.cpp`: "story 33: an idle track's blocks are not
  rewritten between service calls" (new test accessor `std::uint32_t
  blockEpoch (int blockIndex) const` and `int rewritesSinceReset()`; two
  service calls with an unmoved cursor must leave every epoch even and
  unchanged); the story-19 repro at `:8187` and the story-15 cases stay
  green; the golden stays `affb3e0eddf2a747`.

**33.3 Locate prefill at the target (commit `fix(engine): a locate prefills at its target [no-manual]`)**

- `core/engine/TrackStreamer.h` / `.cpp`: `service()` signature per D33-b
  (the `playheadTransport` parameter is renamed `originSample` and used
  directly; the internal `max` moves to the caller).
- `core/engine/Engine.h` / `Engine.cpp`: `void serviceStreamersAt
  (std::int64_t originSample);` (private); `serviceStreamers()` becomes a
  one-line caller with the steady-state origin.
- `core/engine/EngineApply.cpp:114-117`: the locate handler calls
  `reanchorStreamers(); refreshRegionRows(); serviceStreamersAt
  (command.positionSamples);`.
- `tests/EngineTests.cpp`: "story 33: a backward locate during playback
  finds the target's first block already filled" (play into bar 4, queue a
  locate to bar 1, run ONE engine pass, pull the next buffer: the first
  frames at the target match the source and the track's underrun count did
  not move - fails before 33.3); subcase of the story-15 bar-17 case: "...
  and after a locate to bar 13 then play" (the owner's gesture; the ledger
  closure of correction 0.1 item 1).

**33.4 Stress test and ledger record (commit `test(engine): streamer stress under an engine stall [no-manual]`)**

- `tests/EngineTests.cpp`: "story 33: a region track survives a scripted
  engine stall up to the lookahead without an underrun" - eight tracks, one
  region each (the story-19 geometry: bars 0/2/4/6/8), play, then pull k
  buffers WITHOUT running the engine loop (k = the lookahead in buffers minus
  one): assert zero underruns on every region track; pull one more buffer
  than the lookahead: assert exactly one underrun per region track (the
  counter is honest). Second case: "story 33: after a stall the fill catches
  up without a second underrun".

#### User-facing inventory

None. The lane's `N DROP` readout is unchanged. No manual change
(`[no-manual]` on every commit).

#### Manual impact

None. The device record goes to the ledger and the story file.

#### Tests, gate and owner legs

| Item | Value |
|---|---|
| Golden | `affb3e0eddf2a747` and both export goldens unchanged |
| ARM64 | `engine_tests` re-run on the Fold7 (the streamer cases run on device) |
| Owner leg F163 | Three RELEASE runs of the plain acceptance leg at the story-33 build. Record per track: underruns, first/last underrun playhead. Target: A1/A2 strict zero. If drops remain, classify each by its first-underrun playhead: before the first region start (fill), at a region boundary (handoff), or after a slow apply (the log line names the op). |
| Honest record | Whatever remains is written to `deferred-work.md` with the numbers. Do not amend the acceptance claim again in this story. |

---

### Story 34 - Project store: several named projects, core and engine (W2)

Gap: today each shell opens ONE fixed path (`shells/windows/main.cpp:2675`
`ui-grid.gcp`; `shells/android/SpikeUi.cpp:1518` `grid-ui.gcp`; the autosave
is named `autosavePathFor`, `ProjectController.cpp:23-33`, beside it in the
app-data root). CAP-1's intent says "create, open, save, and autosave a
project" but the app cannot hold two.

#### Scope

- A projects directory with one file and one autosave per project.
- An active-project pointer so launch reopens the last project.
- Controller operations: list, create, switch, rename, duplicate, delete.
- One engine command that switches projects with the story-22 reset's
  teardown and verdict.
- Migration of today's single project.
- Non-goals: a doc "name" field (D34-b); importing or exporting projects
  through the platform picker (the backup story stays "copy the folder");
  undo for project operations; folders.

#### Decisions

- **D34-a: storage.** `<appData>/projects/<name>.gcp` and its autosave
  `<appData>/projects/<name>.gcp-<hash>.autosave`; the registry
  `<appData>/projects.json` = `{ "format": 1, "active": "<name>", "recent":
  ["<name>", ...] }`. All are logical paths through `IFileAccessPort`, which
  already has everything needed on both platforms (`enumerate`, `rename`,
  `remove`, `exists`, `entryType`: `IFileAccessPort.h:58-83`). The shell
  creates the directory (the file port has no mkdir - the library store
  precedent, `ProjectController.h:124-127`).
- **D34-b: a project's name is its file stem.** Letters, digits, `-` and `_`,
  1 to 32 characters, unique ignoring case. No doc field, no container bump:
  the container is about content (AD-9), a name is storage, and a doc field
  would need v13 plus a migration for something the file system already
  owns.
- **D34-c: the autosave becomes a sibling of its project file.** Today
  `autosavePathFor` puts it in the app-data root. With several projects in a
  directory, a sibling is the only rule that keeps a backup a folder copy.
  The hash of the full path stays in the name.
- **D34-d: switching saves the outgoing project as an AUTOSAVE, never as a
  project write.** The user did not ask for a save; the save state stays
  honest (AUTOSAVED on return).
- **D34-e: the open project cannot be deleted.** Open another first. The
  refusal names that. It avoids a delete-and-switch compound with a failure
  in the middle.
- **D34-f: a new project is written at once**, like the reset does
  (`ProjectController.cpp:416-465`), so the list never shows a project that
  has no file.
- **D34-g: the switch is one engine command (`CommandKind::projectOpen`).**
  The engine thread is the single doc mutator while running. Its handler
  does what the reset handler does, in the A2 order: try the controller
  FIRST; only on success clear engine state; bump `resetGeneration` so both
  shells re-seed every mirror; a refusal leaves everything untouched.
- **D34-h: migration is idempotent and fails soft.** At first launch, when
  `projects/` holds no `.gcp` and the legacy project or its autosave exists,
  both are renamed into `projects/Project-1.gcp` and its sibling autosave,
  and the registry points at it. If a rename fails the launch proceeds on
  the legacy path exactly as today and logs the reason. The Android
  acceptance harness keeps `grid-acceptance.gcp` where it is.
- `create (path)` on an arbitrary path is unchanged (the console smokes and
  the tests use it).

#### File plan

**34.1 Store, registry and migration (commit `feat(core): projects directory, registry and migration [no-manual]`)**

- `core/Constants.h` (a new "projects store" section): `kMaxProjectNameChars
  = 32`, `kProjectRegistryFormatVersion = 1`, `kDefaultProjectStem =
  "Project-1"`, `kProjectFileSuffix = ".gcp"`,
  `kAutosaveFileSuffix = ".autosave"`.
- `core/project/ProjectController.h` / `.cpp`:
  - Static path helpers: `projectsDirectoryFor (services)`,
    `registryPathFor (services)`, `projectPathFor (services, name)`.
  - `autosavePathFor` (both forms) changes per D34-c.
  - `static bool isValidProjectName (const juce::String&, juce::String&
    outReason)`; `static juce::String nextDefaultProjectName (const
    std::vector<juce::String>& existing)` ("Project-1", "Project-2", ...).
  - `[[nodiscard]] io::PortStatus listProjects (std::vector<juce::String>&
    outNames) const;` (enumerate, keep `.gcp` that is a file, sort
    case-insensitively).
  - `[[nodiscard]] const juce::String& projectName() const;` (the open
    project's stem).
  - Registry: private `juce::String activeProject_; std::vector<juce::String>
    recentProjects_; void loadRegistry(); io::PortStatus writeRegistry();`
    (stage + commit, `project/AtomicFile.h`). Public
    `const juce::String& activeProjectName() const;` loads once.
  - `[[nodiscard]] io::PortStatus migrateLegacyProject (const juce::String&
    legacyLogicalPath);` per D34-h.
  - `[[nodiscard]] io::PortStatus createNamed (const juce::String& name);`
    per D34-f (acquire the lock, write the fresh container through
    `stageAtomicWrite` + `commitStagedWrite`, then the in-memory default
    state, registry active = name).
- `tests/ProjectTests.cpp`: "story 34: project names are validated";
  "story 34: the next default name skips used ones"; "story 34: listProjects
  returns only project files, sorted"; "story 34: the autosave is a sibling
  of its project"; "story 34: migration moves the legacy project and its
  autosave once and is a no-op the second time"; "story 34: a failed
  migration rename leaves both files and reports the reason"; "story 34:
  createNamed writes the file at once and refuses an existing name".
  Update any existing case that pinned the app-data-root autosave location.

**34.2 Switch (commit `feat(engine): switch projects through one engine command [no-manual]`)**

- `core/project/ProjectController.h` / `.cpp`:
  `[[nodiscard]] io::PortStatus switchTo (const juce::String& name);` under
  `serializationMutex_`: refuse when the name is invalid or unknown; when a
  project is open and writable with unsaved changes, `saveTo
  (autosavePathFor (projectPath_), "autosave")`; `close()`; `openOrRestore
  (projectPathFor (...))`; on failure re-open the previous path (the user is
  never left with nothing open) and return the refusal; on success set the
  registry's active and recent list.
- `core/engine/EngineCommands.h`: `CommandKind::projectOpen`; the command
  struct gains `juce::String projectPath;`.
- `core/engine/Engine.h`: `[[nodiscard]] io::PortStatus openProject (const
  juce::String& logicalPath);` (queues the command) and the private handler
  `void applyProjectOpenCommand (EngineCommand&);`
- `core/engine/EngineApply.cpp`: the handler. Extract the post-success block
  of `applyProjectReset` (clear engine-only state, stop at bar 0, the voice
  cut sequence) into `void clearStateForProjectSwap();` and call it from
  both handlers (a pure move for the reset path). Order: controller first.
- `core/engine/Engine.cpp`: one `case` in `applyCommand`.
- `tests/ProjectTests.cpp`: "story 34: switchTo autosaves the outgoing
  project, releases its lock and opens the target"; "story 34: a switch to
  a corrupt project re-opens the previous one and names the reason"; "story
  34: the registry's active project follows the switch".
- `tests/EngineTests.cpp`: "story 34: a project switch clears engine state
  like a reset and bumps resetGeneration"; "story 34: a refused switch
  leaves a pending take and the armed capture intact" (the A2 refusal-path
  case, repeated for the new command).

**34.3 Rename, duplicate, delete (commit `feat(core): rename, duplicate and delete a stored project [no-manual]`)**

- `ProjectController`: `renameOpenProject (newName)` (write the current
  state to the new path through the stage/commit pair, rename the autosave
  to the new sibling name, remove the old project file and its autosave,
  move the lock: acquire new, release old), `duplicateOpenProject (newName)`
  (serialise the live doc and history to the new path; the source stays
  open), `deleteProject (name)` (per D34-e; removes the file, its autosave
  and a stale lock; updates the registry).
- `tests/ProjectTests.cpp`: the rename round trip (save state unchanged,
  the old names gone, the lock moved); duplicate equals the source byte for
  byte; delete refuses the open project and removes a closed one; a failed
  rename removal leaves both files and reports the reason.

#### User-facing inventory

None painted here. The strings are in story 35.

#### Manual impact

None in this story (`[no-manual]`).

---

### Story 35 - Project browser (UI and shells) (W2)

Depends on 34.

#### Decisions

- **D35-a: the Library band's `RESET` cell becomes `PROJECTS`, and RESET
  lives inside the project screen.** The band cannot hold a fifth cell: at
  355 px the search field is already 123 px (`LibraryPane.h` `manualCell()`,
  the story-23 pin of 120 px) and a 72 px cell would leave 51 px. RESET is a
  project-level action, so the project screen is its natural home. The
  story-22 confirmation and the `libraryResetConfirmed` path are reused
  unchanged. Owner call Q-d: if the owner prefers RESET to stay in the band,
  the alternative is a hold on RESET that opens the project screen; the rest
  of this story does not change.
- **D35-b: the project screen is a full-pane overlay owned by `MainView`**
  (the ManualPane precedent: covers the pane, the strip and the tabs; stops
  above the Bluetooth band; a 44 dp dismiss cell; issues no command itself -
  the shells do). It is not an eighth tab.
- D35-c: one list row per project; a tap selects; a five-cell action row
  acts on the selection: OPEN, RENAME, DUPLICATE, DEL, RESET. OPEN is dimmed
  for the open project; RESET is dimmed for any other.
- D35-d: RENAME shows a text field in place of the action row with DONE and
  CANCEL. DUPLICATE names the copy `<name>-2`, `-3` and so on.
- D35-e: DEL asks first, in a danger-token card that is not adjacent to the
  DEL cell, naming the file and what it holds and what is kept.
- D35-f: a refused operation shows the existing card with the title
  `PROJECT REFUSED:` and the reason. An open, create, rename or duplicate
  shows `PROJECTS:` with one line.

#### File plan

**35.1 Overlay (commit `feat(ui): project browser overlay` [with 35.3's manual])**

- New `ui/ProjectPane.{h,cpp}` (`class ProjectPane final : public juce::
  Component`, namespace `gc::ui`): feeds `setProjects (const
  juce::StringArray& names, const juce::String& active)`; state: selected
  name, rename mode, pending delete; a `juce::Viewport` for the list (the
  Mixer configuration); `Listener` with `projectOpenRequested (name)`,
  `projectCreateRequested()`, `projectRenameRequested (newName)`,
  `projectDuplicateRequested()`, `projectDeleteRequested (name)`,
  `projectResetRequested()`.
  Geometry (44 px rows, tokens only): header (title readout `PROJECTS`,
  `NEW` 72 px, `CLOSE` 72 px); action row (five equal cells of at least
  44 px); the list viewport; the rename row (`DONE`, `CANCEL`); the delete
  card (`DELETE`, `CANCEL`).
- `ui/MainView.h`: member `ProjectPane projectPane;` added last-but-one
  (the manual overlay stays topmost); `openProjects()` / `closeProjects()`
  mirroring `openManual()` / `closeManual()` (`:729-747`); the overlay bounds
  follow `manualPane`'s rule (`:720-722`); the `mouseDown` guard gains
  `projectPane.isVisible()`.
- `ui/MainView.h` `Listener`: `projectCreateRequested()`,
  `projectOpenRequested (const juce::String&)`,
  `projectRenameRequested (const juce::String&)`,
  `projectDuplicateRequested()`, `projectDeleteRequested (const juce::String&)`,
  all defaulted `{}`.
- `ui/LibraryPane.h` / `.cpp`: the `RESET` cell is renamed and relabelled
  `PROJECTS` (`resetCell()` becomes `projectsCell()`, same rect); its tap
  calls a new `Listener::libraryProjectsRequested()` instead of opening the
  reset confirmation. The reset confirmation stays exactly as it is and is
  opened from the project screen through `libraryPane.showResetConfirm()`
  (a small public method; the existing cells and listener calls are
  untouched).

**35.2 Shell glue (commit `feat(shells): project operations [with the manual])`**

- `ui/ShellOrchestration.h` / `.cpp`:
  - `void refreshProjectList (const project::ProjectController&, ProjectPane&)`
    (lists through the controller and pushes names + active).
  - `LibraryPane::ImportFeed makeProjectFeed (const juce::String& title,
    const juce::String& line)` (the `makeResetFeed` shape; the titles are
    passed in by the shells as today).
  - `bool judgeProjectOpenVerdict (ResetVerdictPending&, const
    engine::EngineTelemetryFrame&)` = `judgeResetVerdict` (the same
    generation watermark and refusal stamp rule); reuse the type and the
    function under their existing names and document that the project open
    shares them.
- Shells (both, identical): the six listener forwards - create: `controller
  ->createNamed (next)` then `engine->openProject (path)`; open:
  `engine->openProject (projectPathFor (name))`; rename / duplicate:
  controller calls on the message thread (file work under the controller's
  own mutex; no doc mutation), then `refreshProjectList`; delete: controller;
  reset: `showResetConfirm()`. Before an open: commit an open microphone take
  to the library and stop export and import, as `libraryResetConfirmed`
  does (factor that preamble into `shell::quiesceForProjectSwap` so it is
  written once). Verdicts through the existing `serviceResetVerdict` call
  site, which now also reports the project open.
- `scripts/shell_twin_parity.py`: `EXTRACTED_TO_UI` += `refreshProjectList`,
  `makeProjectFeed`, `quiesceForProjectSwap`; lower the ratchet to the new
  measured value.
- Launch: both shells' setup call `migrateLegacyProject (legacyPath)` before
  the exists check, then open `activeProjectName()` (or create the default).

#### User-facing inventory (exact strings)

| Item | String / behaviour |
|---|---|
| Band cell | `PROJECTS` (replaces `RESET` in the Library top band; same position) |
| Header | readout `PROJECTS`; cells `NEW`, `CLOSE` |
| Action row | `OPEN`, `RENAME`, `DUPLICATE`, `DEL`, `RESET` |
| Rename row | text field; cells `DONE`, `CANCEL` |
| Delete card | title `DELETE PROJECT?`; body: `This removes <name>.gcp and its autosave: its pads, patterns, tracks, clips, arrangement, regions, mixer settings and undo history. The sample library is kept.`; cells `DELETE`, `CANCEL` |
| Cards | `PROJECTS:` with one line (`Opened <name>`, `Created <name>`, `Renamed to <name>`, `Copied to <name>`, `Deleted <name>`); `PROJECT REFUSED:` with the reason |
| Name rule | Letters, digits, `-` and `_`; 1 to 32 characters; no two projects with the same name |
| Refusals | `project switch refused: <reason>`; `rename refused: the name '<name>' is already used`; `delete refused: '<name>' is open - open another project first`; an invalid name names the rule |
| Not undoable | Create, open, rename, duplicate and delete are not undo steps. RESET is not undoable (unchanged). |

#### Manual impact

| Location | Change |
|---|---|
| `# 9. Library` -> `## Search and tags` (line 350) | Replace "**RESET**" with "**PROJECTS**" in the band list. |
| `# 9. Library` -> `## RESET` (line 382) | First sentence becomes: "Open **PROJECTS** in the Library top band, select the open project and tap **RESET**. The confirmation titled RESET PROJECT? ..." (the rest is unchanged). |
| `# 13. Files, backup and export` -> `## The project file and autosave` (line 480) | Add: "Projects live in a projects folder inside the app's own storage, one file each, each with its autosave beside it. The app opens the project you used last." |
| `# 13. Files, backup and export` -> new section `## Several projects: PROJECTS` (before `## The sample library on disk`) | The flow: tap **PROJECTS**; the list shows every project with the open one highlighted; tap a project to select it; **OPEN** switches to it (the project you leave is autosaved first); **NEW** creates a project named Project-1, Project-2 and so on and opens it; **RENAME** types a new name, **DONE** applies it, **CANCEL** leaves it; **DUPLICATE** saves a copy named with -2, -3 and so on; **DEL** asks first and removes the project file and its autosave; the open project must be opened away from before it can be deleted; **RESET** is chapter 14. None of these is an undo step. **CLOSE** leaves the screen. The first time the app runs after this change it moves the existing project into the folder as Project-1. |
| `# 13. Files, backup and export` -> `## Backing up and moving a project` (line 494) | "The projects folder and the sample library directory together are the full backup: copy both, ..." |
| `# 2. Ideas and words` -> `## Save and autosave` (line 87) | Add: "Switching to another project autosaves the one you leave." |
| `# 14. Reset project` -> `## Starting over` (line 502) | "open the Library tab, tap **PROJECTS**, select the open project and tap **RESET**" |
| `# 15. Controls glossary` -> `## Library` (line 561) | Top band: search field, **?**, **PROJECTS**, **IMPORT**. Add a `## Projects` group: **PROJECTS**, **NEW**, **OPEN**, **RENAME**, **DUPLICATE**, **DEL**, **RESET**, **DONE**, **CANCEL**, **DELETE PROJECT?**, **DELETE**, **CLOSE**, the card titles **PROJECTS:** and **PROJECT REFUSED:**. |

Generator checks: every ALL-CAPS literal in the inventory table is painted by
`ui/` and written verbatim in the master. `PROJECT REFUSED:` and
`PROJECTS:` are painted in `ui/` (story 35 moves this pair into `ui/`, unlike
story 27's reset titles) so the label scan sees them.

#### Tests and gate

| File | Cases |
|---|---|
| `tests/PadGridTests.cpp` | "story 35: the project overlay covers the pane, strip and tabs, stops above the warning band and blocks what is under it"; "story 35: every project cell is at least 44 px at 355 and 748 px"; "story 35: OPEN is inert for the open project and RESET for any other" |
| `tests/LibraryPaneTests.cpp` | "story 35: the band cell reads PROJECTS at the RESET cell's rect and opens the project screen"; "story 35: the reset confirmation still opens from the project screen" |
| `tests/ShellOrchestrationTests.cpp` | "refreshProjectList pushes names and the active project"; "makeProjectFeed carries its title" |
| owner legs | W148, F164 |

Golden impact: none.

---

### Story 36 - Steps grid display polish (W5)

Grounded facts: `ui/Sequencer.cpp:169-210` paints, per grid cell, the velocity
badge when the cell is at least 24 px wide and the `P` / `R` / `L` badges when
it is at least 26 px wide. At the cover's fit zoom a column is
`(355 - 8 - 12 - 56) / 16 = 17 px` wide, so at the default length NO badge is
visible on the cover until the user zooms. The grid looks up the drum record
only (`findStep`, line 173); a melodic row's slot that holds only note
records paints as empty.

#### Decisions

- **D36-a: markers that fit at every zoom.** When a cell is narrower than
  26 px but at least 6 px, a non-default probability, ratchet or length
  paints a 3 px mark on the cell's top edge: probability in the left third,
  ratchet in the middle third, length in the right third (amber). The text
  badges are unchanged at wider cells.
- **D36-b: a slot with note records is marked in the grid.** On a melodic
  row, a slot that holds one or more note records but no drum record paints a
  3 px bar in the `Pad::text` colour on the cell's bottom edge (the note
  record count beside it when the cell is at least 26 px wide: `N3`).
- D36-c: swing stays where it is (the `SWING` cell and the pattern settings);
  the beat header stays a data display. Nothing else changes.
- The ledger has no entry for this; the choice is recorded here and in a
  memlog `direction` entry.

#### File plan

- `ui/Sequencer.cpp`, the grid loop (`:169-210`): add the two markers of
  D36-a / D36-b. New file-local helpers:
  `bool stepHasNoteRecords (int bank, int pad, int step, const
  project::Pattern&)` (a linear scan of `pattern.steps`, bounded by
  `kMaxPatternSteps`) and `int noteRecordCount (...)`.
- `tests/SequencerTests.cpp`: "story 36: a narrow cell paints the top-edge
  marks for a non-default probability, ratchet and length" (a paint seam
  `Sequencer::cellMarks (row, col)` returning three bools and a note count,
  pinned at the 355 px fit zoom); "story 36: a melodic slot with only note
  records reports its note count and no drum record"; "story 36: a default
  step paints no mark at any width".

#### User-facing inventory

Readouts only (no control): top-edge marks for a non-default probability
(left), ratchet (middle) or length (right); a bottom-edge bar for a slot that
holds notes on a melodic row, with the note count when the cell is wide
enough.

#### Manual impact

| Location | Change |
|---|---|
| `# 4. Steps` -> `## The grid, the beat header, zoom and pan` (line 144) | Add: "A step with a probability, ratchet or length other than the default shows a letter badge at the top of its cell. When the cells are narrow, three small marks along the top of the cell stand for the same three things: probability at the left, ratchet in the middle, length at the right. On a melodic row, a cell that holds recorded notes shows a bar along its bottom edge." |
| `# 15. Controls glossary` -> `## Steps` (line 524) | Add "- Cell marks: badges P, R and L, or three top-edge marks when narrow; a bottom bar for notes." |

#### Tests and gate

As above. Golden impact: none. Owner legs W149, F165.

---

### Story 37 - Sample editor: zoom, readouts and trim steppers (W5)

Grounded facts: `ui/SampleEditor.h` - the waveform is one strip
(`waveBounds`), the handles drag (`Drag::in`, `Drag::out`), the readout
shows frame numbers, the button row is five fixed-width cells (F4). The
ledger has no open sample-editor entry. Mint semantics (AD-19) and the
loop-in-stored-rate rule (`ProgramEditor.h:452-471`) are binding.

#### Decisions

- D37-a: the editor keeps its two jobs (TRIM and NORMALISE, each one mint) and
  gains zoom and fine trim. It does NOT gain loop handles: loop points belong
  to a melodic zone, not to a library entry (they are a zone field in the
  program, in the entry's stored-rate domain). Moving them here would need a
  per-entry field and an index format bump for no new capability.
- D37-b: zoom follows the story-9a rules - pinch on the waveform, drag the
  waveform body to pan, default fits the whole entry, a zoomed-out pinch
  returns to fit. Zoom is UI-transient (AD-24) and never changes the handles.
- D37-c: the shells feed 512 peak buckets per entry (today's count is
  whatever `readPeaks` returns for the editor); the editor draws one min/max
  column per pixel from the visible window's buckets.
- D37-d: four stepper cells move the handles by a fixed step: `IN -`, `IN +`,
  `OUT -`, `OUT +`, one step = 10 ms at the entry's stored rate, rounded to
  whole frames. They change the handles only (UI-transient); TRIM still
  commits once.
- D37-e (gated on F4): below 560 px of width the button row wraps to two
  rows (TRIM, NORMALISE, BACK; TRIG, ASSIGN).
- Non-goals: auditioning the trimmed range (the audition source plays the
  whole entry; a ranged audition is an engine change - ledger it); saving the
  zoom; a loop editor.

#### File plan

**37.0 Spike (commit `test(ui): pin the sample editor's button row at cover widths [no-manual]`)**

- `tests/LibraryPaneTests.cpp`: "story 37 spike: the sample editor's button
  cells fit the pane at 355 / 401 / 748 px" (`may_fail` in this commit). If
  it fails at 355 or 401, F4 is real and 37.2 includes D37-e.

**37.1 Peaks and zoom (commit `feat(ui): sample editor zoom and pan` [with the manual])**

- `ui/SampleEditor.h`: `struct Zoom { double firstFrame = 0.0; double
  framesPerPx = 0.0; };` state `double zoomFirst = 0.0, zoomSpan = 0.0`
  (span 0 = fit); `mouseMagnify` override (the `Sequencer::mouseMagnify`
  pattern: focal frame held under the pinch); `Drag::pan`; `frameAtX` /
  `xAtFrame` map through the window; a 3 px slop so a tap never pans.
  Constants: `kEditorMaxZoomPxPerFrame` so one frame is at most 8 px wide.
- Shells: `readPeaks` for the editor builds 512 buckets (both shells, one
  shared helper in `ui/ShellOrchestration`: `shell::bucketPeaks (const
  std::vector<Peak>&, int count)`); `EXTRACTED_TO_UI` += it.
- `tests/LibraryPaneTests.cpp`: "story 37: frameAtX and xAtFrame round-trip
  at fit and at 4x zoom"; "story 37: a pinch keeps the frame under the
  fingers"; "story 37: a pinch-out returns to fit and never zooms out past
  fit"; "story 37: a drag on the waveform pans and commits nothing".

**37.2 Readouts, steppers, cover row (commit `feat(ui): sample editor readouts and trim steppers` [with the manual])**

- `ui/SampleEditor.h`: the info line shows `IN mm:ss.mmm (frames)`, `OUT
  mm:ss.mmm (frames)`, `LEN mm:ss.mmm`; four 64 px stepper cells in a new
  44 px row under the waveform; `lengthSamples` to seconds uses the entry's
  `sampleRate`. The button row per D37-e when F4 is real.
- `core/Constants.h`: `kSampleEditorStepMs = 10`.
- `tests/LibraryPaneTests.cpp`: "story 37: the steppers move a handle by 10
  ms and never past the other handle or the ends"; "story 37: the readout
  formats frames and seconds" (pure helper `formatFrames`); "story 37: every
  editor cell is at least 44 px at 355 and 748 px"; the existing trim,
  normalise and assign cases stay green.

#### User-facing inventory

| Item | Value |
|---|---|
| Gesture | Pinch the waveform to zoom; drag it sideways to pan; pinch out to fit. |
| Cells | `IN -`, `IN +`, `OUT -`, `OUT +` (44 px tall, 64 px wide) |
| Step | 10 milliseconds per tap |
| Readout | IN and OUT in time and frames; the length between them |
| Unchanged | **TRIM**, **NORMALISE**, **BACK**, **TRIG** / **STOP**, **ASSIGN**; a trim or normalise always makes a new entry and keeps the original |

#### Manual impact

| Location | Change |
|---|---|
| `# 9. Library` -> `## The sample editor: TRIM, NORMALISE, ASSIGN` (line 372) | After the first sentence add: "Pinch the waveform to zoom in and drag it sideways to move along the sample; pinch out to see the whole entry again. Four cells under the waveform, **IN -**, **IN +**, **OUT -** and **OUT +**, move a handle by 10 milliseconds per tap. The readout shows each handle's time and frame and the length between them." |
| `# 15. Controls glossary` -> `## Library` (line 565) | Sample editor line: add **IN -**, **IN +**, **OUT -**, **OUT +**. |

#### Tests and gate

As above. Golden impact: none. Owner legs W150, F166.

---

### Story 38 - Pattern file: format and import command (core) (W5)

What a pattern is here: each bank has its own step records over ONE global
pattern length and swing (the manual: "Banks are edited independently; all
banks share the one pattern length, swing and tempo"). `ApplyStepPresetCommand`
(`DocCommandsPattern.h:469-700`) is bank-scoped and may also set the length,
swing and tempo.

#### Decisions

- **D38-a: one file holds ONE bank's records plus the pattern length and
  swing.** Tempo is NOT in the file: it is a transport setting shared by every
  bank, and a pattern load must not change the song's tempo unasked. Presets
  set the tempo because a genre has one; a saved pattern does not.
- **D38-b: records map to pads by pad index.** The file also stores each
  pad's role name at save time (`kick`, `snare`, ... from the existing
  `roleForName`) as information for the confirmation; it is not used to
  remap. Role remapping stays a possible follow-up.
- **D38-c: importing replaces the target bank's records** (drum and note
  records alike, the whole-bank rule the 2026-12-14 preset fix set) and sets
  the length and swing. One undoable command, all-or-nothing against the
  512-record budget, identity refused.
- D38-d: UTF-8 JSON, ASCII text only, every key required, unknown keys
  refused, 256 KiB cap. No container bump: nothing in the doc changes shape.
- D38-e: the file suffix is `.gcpat`.

#### File plan

**38.1 Format (commit `feat(core): portable pattern file format [no-manual]`)**

- New `core/project/PatternFile.{h,cpp}` (namespace `gc::core::project`):
  - `struct PatternFileStep { int pad, step, note, velocity; std::int64_t
    offset; int probability, ratchet, length, on; }` (the `PatternStep`
    fields; construct one with a `toPatternStep (int bank)` helper).
  - `struct PatternFileData { juce::String name; int length = 16; int swing
    = 50; juce::String padRoles[16]; std::vector<PatternFileStep> steps; }`.
  - `[[nodiscard]] static juce::String serialisePatternFile (const
    PatternFileData&);`
  - `[[nodiscard]] static bool parsePatternFile (const juce::String& text,
    PatternFileData& out, juce::String& outReason);`
  - `[[nodiscard]] static io::PortStatus writePatternFile (io::IFileAccessPort&,
    const juce::String& logicalPath, const PatternFileData&);` (stage +
    commit)
  - `[[nodiscard]] static io::PortStatus readPatternFile (io::IFileAccessPort&,
    const juce::String& logicalPath, PatternFileData& out, juce::String&
    outReason);` (bounded read: refuse a file above the cap before reading).
  - File JSON:
    `{ "format": "grid-controller-pattern", "format_version": 1, "name":
    "<= 32 chars", "length": 16, "swing": 50, "pad_roles": [16 strings, each
    empty or <= 16 chars], "steps": [ { "pad": 0, "step": 4, "note": -1,
    "velocity": 90, "offset": 0, "probability": 100, "ratchet": 1, "length":
    0, "on": 1 }, ... ] }`.
- `core/Constants.h`: `kPatternFileFormatVersion = 1`,
  `kMaxPatternFileBytes = 256 * 1024`, `kMaxPatternFileNameChars = 32`,
  `kPatternFileSuffix = ".gcpat"`, `kMaxPatternFilePadRoleChars = 16`, each
  under a `static_assert` where a relation exists.
- `core/CMakeLists.txt`: the two new files.
- New `tests/PatternFileTests.cpp` (in `gc_core_tests`): "story 38: a
  serialised file parses back to the same data"; "story 38: every missing,
  unknown and out-of-range key refuses naming the field" (one table-driven
  case); "story 38: a duplicate (pad, step, note) refuses"; "story 38:
  non-ASCII bytes refuse"; "story 38: a file above the size cap refuses
  before it is read"; "story 38: an empty step list is a valid file".

**38.2 Command (commit `feat(core): ImportPatternCommand [no-manual]`)**

- `core/undo/DocCommandsPattern.h`: `class ImportPatternCommand final : public
  UndoCommand` modelled on `ApplyStepPresetCommand` (`:469-700`): constructor
  `(int bank, const project::PatternFileData& file)`; `label()` "import
  pattern"; `op()` `"importPattern"`; `record()` = `{ "bank", "before":
  { "length", "swing", "steps": [...] }, "after": { ... } }`; `apply`
  captures the before-state, validates the after-state with the existing
  validators (`isValidPatternStep`, the budget), replaces the bank's records
  in canonical order (`sortStepsCanonical`), sets length and swing, and
  returns the inverse (an `ImportPatternCommand` built from the before-state).
  Refusals: `"refused pattern import: bank "` + out-of-range; `"refused
  pattern import: the pattern would carry N step records (the budget is 512)"`;
  `"refused pattern import: the bank already holds this pattern"`.
- `core/undo/DocCommandFactory.h`: `kDocCommandRecordHandlers` grows to 32
  rows; add `{ "importPattern", &detail::rebuildImportPatternRecord }` at
  the end.
- `core/undo/DocCommandFactory.cpp`: `rebuildImportPatternRecord` (reuse the
  `ApplyStepPresetCommand` record's step validators).
- `tests/ProjectTests.cpp`: update "the factory table has 31 unique ops" to
  32 and add `"importPattern"`; "story 38: an import replaces the bank's
  records and sets length and swing; undo restores exactly"; "story 38: an
  import that equals the bank is refused with nothing changed"; "story 38:
  an import over the budget is refused whole"; "story 38: the import's
  history record round-trips through save, reload and restoreHistory".
- `tests/PatternFileTests.cpp`: "story 38: a file's steps build a command
  that the core accepts" (end to end from text).

#### User-facing inventory

None in this story.

#### Manual impact

None (`[no-manual]`).

---

### Story 39 - Pattern file: save and load (UI and shells) (W5)

Depends on 38.

#### Decisions

- **D39-a: the entry points are two rows at the bottom of the preset
  chooser's first card: `SAVE FILE` and `LOAD FILE`.** The PRESET cell
  already opens a chooser of things that replace the selected bank; a saved
  pattern is the same kind of action. No new cell in the record row (it has
  five; a sixth would be 60 px at 355 px).
- **D39-b: saved patterns live in `<appData>/patterns/<name>.gcpat`**, on
  both platforms, listed by name. The shell creates the directory (the
  projects and library precedents).
- D39-c: SAVE FILE opens a name row (text field, `DONE`, `CANCEL`); the
  default name is `Pattern-1`, `Pattern-2` and so on; the name rule is
  story 34's. An existing name is overwritten only after a danger-token
  confirmation (`OVERWRITE`, `CANCEL`).
- D39-d: LOAD FILE lists the stored files; a tap asks the same question a
  preset asks, through the same rule: no prompt when the file already equals
  the bank (reported `Already matches`), otherwise the overwrite
  confirmation with the built step count. Then ONE `ImportPatternCommand`
  through `executeDocCommand`, watched by the existing preset verdict.
- D39-e: platform export and import of `.gcpat` files reuse the mix export
  and the sample import pickers (Windows `FileChooser`; Android
  `ACTION_CREATE_DOCUMENT` with mime `application/json` and
  `ACTION_OPEN_DOCUMENT`, which already accepts `application/octet-stream`).
  Two cells in the LOAD FILE list card: `EXPORT` and `IMPORT`. If the Android
  create-document call cannot take a mime type without a Java change that
  does not compile on the first try, STOP after 39.1 and ledger the two
  cells: the app-scoped store already works on both devices.

#### File plan

**39.1 Store UI (commit `feat(ui): save and load a pattern file [with 39.3's manual])`)**

- `ui/Sequencer.h` / `.cpp`: the preset card's `PresetCard::families` paints
  two 44 px rows under the family rows; new card states
  `PresetCard::patternSave` (name row) and `PresetCard::patternLoad` (list).
  Feed: `void setPatternFiles (const juce::StringArray& names);`. Listener
  additions (defaulted): `sequencerPatternSaveRequested (const juce::String&
  name)`, `sequencerPatternLoadChosen (const juce::String& name)`,
  `sequencerPatternAlreadyMatches (const juce::String& name)` (returns bool,
  the `sequencerPresetAlreadyMatches` pattern).
- `ui/ShellOrchestration.h` / `.cpp`: `project::PatternFileData
  patternFileFromMirror (const ShellMirrors&, int bank, const juce::String&
  bankName, const SampleNameLookup&)` (records of the bank from
  `patternMirror`, roles from the lookup through `roleForName`);
  `bool planPatternFile (const ShellMirrors&, int bank, const
  project::PatternFileData&)` (before == after over length, swing and the
  sorted bank records - the `PresetPlan` rule); `juce::String
  patternsDirectoryFor (const io::IPlatformServicesPort&)`;
  `void refreshPatternFiles (...)`.
- Shells: the three listener forwards; `refreshPatternFiles` after every
  save; the LOAD commit through `executeDocCommand` and the existing
  `servicePresetVerdict` watcher.
- `scripts/shell_twin_parity.py`: `EXTRACTED_TO_UI` += the four names.
- `tests/SequencerTests.cpp`: "story 39: the preset card shows SAVE FILE and
  LOAD FILE at 44 px at 355 and 748 px"; "story 39: SAVE FILE opens the name
  row and DONE carries the typed name"; "story 39: an untitled save is
  refused in the row"; "story 39: LOAD FILE lists the stored names and a tap
  on the selected one asks the shell whether it already matches".
- `tests/ShellOrchestrationTests.cpp`: "patternFileFromMirror carries the
  bank's records and the pad roles"; "planPatternFile is identity when the
  bank already equals the file".

**39.2 Platform export and import (commit `feat(shells): export and import pattern files through the platform picker` [with the manual])**

- Shells (both, platform halves only): Windows - a `FileChooser` in save mode
  with `.gcpat`, and one in open mode (the export chooser at
  `main.cpp:5835` is the pattern); Android - the mix export's create-document
  path with mime `application/json` and the sample import's open-document
  path (the manifest's `application/octet-stream` filter already admits the
  suffix). The shared bodies (`writePatternFile`, `readPatternFile`, the
  overwrite prompt) live in `ui/ShellOrchestration`.
- `scripts/shell_twin_parity.py`: the two picker bodies go to
  `INTENTIONAL_DIFFERENCES` with the reason "platform picker" (the export
  start precedent); every other new method is shared.

**39.3 Manual** - the table below.

#### User-facing inventory

| Item | String / behaviour |
|---|---|
| Chooser rows | `SAVE FILE`, `LOAD FILE` (in the preset chooser's first card) |
| Save row | text field; `DONE`, `CANCEL` |
| Load list | one row per stored file (its name); cells `EXPORT`, `IMPORT` |
| Confirm | `OVERWRITE`, `CANCEL` (the preset chooser's); `Already matches` (no prompt, no command) |
| Defaults | First name `Pattern-1`; the name rule of story 34 |
| File | One bank's records plus the pattern length and swing; not the tempo; pads by pad number |
| Undo | One load is one undoable step; a save is not a project change |
| Refusals | `pattern not saved: <reason>`; `pattern not loaded: <reason>` (an unreadable file names the first bad field) |

#### Manual impact

| Location | Change |
|---|---|
| `# 4. Steps` -> `## PRESET: starting patterns` (line 184) | At the end add: "The first chooser card also has two rows for your own patterns: **SAVE FILE** and **LOAD FILE**." |
| `# 4. Steps` -> new section `## Saving and loading a pattern file` (before `# 5. Program`) | The flow: tap **PRESET**, then **SAVE FILE**, type a name, tap **DONE**. The file holds the selected bank's steps and the pattern length and swing; it does not hold the tempo. **LOAD FILE** lists the saved patterns: tap one to load it into the selected bank. The steps land on the same pad numbers they were saved on. If the bank already equals the file, nothing changes and the card says so; otherwise a confirmation asks before the bank's records are replaced. One load is one undoable step. In the list, **EXPORT** writes the selected file to a place you choose and **IMPORT** reads a pattern file from one. |
| `# 13. Files, backup and export` -> `## Backing up and moving a project` (line 494) | Add: "Saved pattern files live in a patterns folder inside the app's storage; copy it with the rest." |
| `# 15. Controls glossary` -> `## Steps` (line 524) | Add "- Pattern files: **SAVE FILE**, **LOAD FILE**, **DONE**, **CANCEL**, **EXPORT**, **IMPORT**." |

#### Tests and gate

As above. Golden impact: none. Owner legs W151, F167.

---

## 3. Bookkeeping plan

### 3.1 Keys and files

- `sprint-status.yaml`: under `development_status`, add `epic-2:
  in-progress` and the keys `2-29-redo-control` ... `2-39-pattern-file-ui`
  (the Epic 1 key form `1-<id>-<slug>` with the epic prefix changed; ids
  stay project-wide). Each key gets the same trailing comment style as
  `1-25` .. `1-28` (`sprint-status.yaml:43-46`). Update the header comment
  (lines 1-5) to say stories 29+ live in Epic 2.
- `stories.yaml`: entries `- id: "29"` ... `- id: "39"` with `title`,
  `description`, `invoke_dev_with` (naming this blueprint and the story
  file). Update the header comment (line 3 and 5) to name `epic-2.md`.
- New `_bmad-output/planning-artifacts/epics/epic-2.md` with the epic-1
  frontmatter shape, an Overview that names the five workstreams and their
  ledger anchors, a Requirements Inventory (CAP-1 for stories 34-35, CAP-8 /
  CAP-16 for 30 / 36 / 38-39, CAP-11 for 33, CAP-14 for 31-32, CAP-3 /
  CAP-2 for 37), and `## Story 2.<id>` sections in id order.
- Story files in `_bmad-output/specs/spec-grid-controller/stories/`:
  `29-redo-control.md`, `30-length-drag-reach.md`,
  `31-arrange-cover-reach.md`, `32-program-editor-cover-layout.md`,
  `33-streamer-fill-stability.md`, `34-project-store-core.md`,
  `35-project-browser.md`, `36-steps-grid-display-polish.md`,
  `37-sample-editor-zoom-and-steppers.md`, `38-pattern-file-core.md`,
  `39-pattern-file-ui.md`. Format per `stories/24-epic-1-closeout.md`
  (frontmatter, Intent (frozen), Decisions (frozen), Scope, Acceptance
  criteria, Implementation Notes, Verification, Review Triage Log).
- `epic-1.md`: no story sections change. Add one line to its Status block:
  "Stories 29-39 are Epic 2 (`epic-2.md`)."
- `epic-1-context.md`: not extended (Epic 2 gets its own context when its
  first story starts).
- `HANDOFF.md`: a new "RESUME HERE" block at the top of "Next step" when the
  first Epic 2 story starts, then one line per stamped story.
- `_bmad-output/README.md` "Status at a glance": add the Epic 2 line.

### 3.2 Per-story bookkeeping

| Story | Ledger closures appended to `deferred-work.md` | Spec memlog (next free: 138) | ui-framework | Manual |
|---|---|---|---|---|
| 29 | `:396-398` FIXED (hold = redo) | 138 `direction`: the redo gesture (D29-a) | section 3 Transport bullet: "Undo acts on release; a 350 ms hold on Undo is one redo" | ch. 1, 2, 10, 15 |
| 30 | `:399-401` FIXED; `:569-571` residual (a) restated (unchanged) | 139 `direction`: the length ladder and the beat-quantised LEN axis | section 3 Sequencer bullet: the steppers and the axis | ch. 4, 15 |
| 31 | `:432-434` / `:591-593`: one entry "scroll bar + grip; F153 and F161 still open" | 140 `decision`: the grip is painted where it is hit; the scroll bar | section 3 ArrangeTimeline bullet + section 5 item 13 amended | ch. 8, 12, 15 |
| 32 | `:449-451` RESIDUAL CLOSED (the viewport); F1's outcome (fixed or refuted) | 141 `decision`: the viewport; 142 `decision`: compact rows below 646 px (only if 32.2 lands) | section 3 ProgramEditor bullet; section 5 item 16 (the vertical viewport rule) | ch. 5, 12, 15 |
| 33 | one closure for `:473-507` with the device numbers; one correction record for `:405-410` (the brief's W4 (a)) | architecture memlog 61 `note` (AD-20's one-shot re-anchor and the locate-origin exception); spec memlog 143 `note` | none | none |
| 34 | HANDOFF "one fixed project path" replaced by a pointer to the story | 144 `capability`: several named projects (then `bmad-spec` re-derive: CAP-1 intent and success, and a capability-scope row "Projects: several named projects, rename, copy, delete") | none | none |
| 35 | the story-22 hands-check note (RESET now inside PROJECTS) | 145 `decision`: D35-a | section 3 LibraryPane bullet (the `PROJECTS` cell); section 4: the delete confirmation rule; section 5 item 11 amended | ch. 2, 9, 13, 14, 15 |
| 36 | one note (the polish; no prior entry) | 146 `direction`: the narrow-cell marks | section 3 Sequencer bullet | ch. 4, 15 |
| 37 | F4's outcome; "audition the trimmed range" as a new OPEN entry | 147 `direction`: the editor zoom; loop handles stay in the zone | section 3 (a SampleEditor bullet, new) | ch. 9, 15 |
| 38 | none | 148 `capability`: the pattern file (then re-derive: a capability-scope row "Pattern file: one bank's records, length and swing, as a portable file"; CAP-16's exclusions unchanged) | none | none |
| 39 | one note | none | section 3 Sequencer bullet: the two chooser rows | ch. 4, 13, 15 |

Memlog command (one entry per line):

```
uv run _bmad/scripts/memlog.py append --workspace "_bmad-output/specs/spec-grid-controller" --type <decision|direction|capability|note> --text "..."
```

Re-derive `SPEC.md` with the `bmad-spec` skill after 144 and after 148 (the
only two entries that change a capability). Everything else is a direct edit.

### 3.3 Hands-check rows to add (all OPEN until run)

Windows (`hands-check-windows.md`, next free W144):

- **W144** - Undo / redo: make two edits, tap Undo twice, hold Undo: one step
  returns per hold; the hint is dimmed when there is nothing to redo.
- **W145** - Steps at 355 px: the LEN `-` / `+` steppers walk 16, 32, 64, then
  `+` is dimmed; drag the step LEN from 100 % to 6400 % in one swipe.
- **W146** - Arrange with eight tracks and a region selected: the amber grip
  is where the drag works; with the region card open the scroll bar shows
  and dragging the names moves the lanes.
- **W147** - Program: a five-zone melodic program scrolls to the source card;
  at 355 px no two cells overlap and every cell is at least 44 px.
- **W148** - Projects: PROJECTS, NEW, OPEN, RENAME, DUPLICATE, DEL with its
  confirmation; the relaunch reopens the last project; RESET from the
  project screen.
- **W149** - Steps at the cover's fit zoom: the top-edge marks and the
  note bar are visible.
- **W150** - Library editor: pinch zoom, the four steppers, the readout, at
  355 and 748 px.
- **W151** - Steps: SAVE FILE, LOAD FILE, the overwrite prompt, one undo.

Fold7 (`hands-check-fold7.md`, next free F159): one row per Windows row,
by touch: **F159** (W144), **F160** (W145, cover), **F161** (W146, cover and
unfolded), **F162** (W147, cover and unfolded), **F163** (the story-33
release acceptance runs), **F164** (W148, cover), **F165** (W149), **F166**
(W150, cover), **F167** (W151, cover, and the Android EXPORT / IMPORT cells).

---

## 4. Risks, dependencies, owner calls

### 4.1 Risks and stop conditions

| # | Risk | Mitigation / stop condition |
|---|---|---|
| R1 | F1 or F4 is wrong (the computed overflow is not real on device). | Each starts with a `may_fail` spike commit. If the spike passes, delete the gated phase and ledger the finding as refuted. Cost: one commit. |
| R2 | 29's release-fired Undo feels slower or a hold fires during a quick double tap. | The hold is 350 ms (the Session clip value a device pass already accepted). If the owner reports a mis-fire, raise `kHoldGestureMs` to 500; do not move undo back to press. |
| R3 | 31's grip priority takes a touch meant for a neighbour. | The grip is painted; the neighbour's body outside the 22 px strip still selects it (pinned). If the owner disagrees, the alternative is raw-hits-first, which makes an abutting region's grip unreachable - record the choice either way. |
| R4 | 32's viewport changes the Program tab's hit testing (the editor's drags inside a viewport). | `ScrollOnDragMode::never` (the Mixer's setting); the existing Program gesture cases must pass unchanged; a failed one is a finding, not a test edit. |
| R5 | 33's D33-b rewrites blocks the RT is still reading before a jump. | At most one sub-block before the jump can read a mid-write block. The stress case pins that the steady state is unchanged; the device runs decide. If the device shows a new pre-jump drop, revert 33.3 alone and ledger it. |
| R6 | 33 does not reach strict zero on device. | The story's definition of done is the two fixes, the tests and an honest device record - not zero. Do not amend the acceptance claim in this story. |
| R7 | 34's autosave path change breaks an existing pin or a device's restore. | `ProjectTests` lists every app-data-root pin; migration renames the old autosave; a failed migration falls back to today's path. |
| R8 | 35's D35-a moves a control the owner verified by touch. | Owner call Q-d before 35.1. The default keeps RESET one tap further away but adds no width to the band. |
| R9 | 39's Android create-document needs a Java change. | Stop after 39.1 and ledger EXPORT / IMPORT; the store works without them. |
| R10 | Parity ratchet: a story adds identical twin lines. | Every new shell body goes to `ui/ShellOrchestration` first; the one-line forwards are the only twins. ctest fails otherwise, which is the intended signal. |
| R11 | Android regressions stay invisible until a device session. | `build-fold7.bat` after every Android-touching commit; the F-rows stay OPEN and the story says so. |

Stop conditions that need an owner (never resolved by guessing): any
computed finding that a spike refutes; any refuted test in a story's own
gate; any parity-check failure that would need a raised ceiling.

### 4.2 Dependencies between stories

- 35 needs 34 (the controller API and the engine command).
- 39 needs 38 (the format and the command).
- 30, 31 and 32 pin pane geometry: they use the story-28 heights (604 /
  595) and fail if story 28's layout is later changed. If the owner rejects
  layout L1, re-pin these three.
- 33 and 34 both edit `core/engine/Engine.h`; merge 33 first.
- 29, 30 and 36 share `ui/Sequencer.h` only through tests (29 does not touch
  it); they can run in parallel in separate worktrees.
- 36 and 39 both extend the preset chooser card (`PresetCard`); run 36 first.

### 4.3 Owner calls (recorded, not answered)

- **Q-d (story 35).** Replace the Library band's `RESET` with `PROJECTS` and
  move RESET inside the project screen (the default), or keep `RESET` in the
  band and reach the project screen by holding it?
- **Q-e (story 32).** The Program editor's expanded value cells are 24 px
  tall (half of a 52 px row) on every device. Make them 44 px and double the
  expanded card's height, or accept it?
- **Q-f (story 33).** If the device runs still show drops after the two
  fixes: raise the streamer ring from 96,000 to 192,000 frames (about 6 MB
  to 12 MB for eight tracks) and the lookahead cap with it?
- **Q-g (story 38 / 39).** The pattern file holds one bank, without the
  tempo, and maps steps by pad number. Is that the wanted scope, or should a
  file hold all eight banks?
- **W4 (a).** The brief's "silence-walk to region-start defect" was retracted
  in the ledger; story 33 records the closure and adds the locate-then-play
  subcase. No further action unless the owner hears the W87 sound again with
  the pads muted.

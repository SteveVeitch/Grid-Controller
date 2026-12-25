---
title: 'Story 28 - Chrome honesty cells: output route, device buffer and save state'
type: 'feature'
created: '2026-12-24'
status: 'review'
route: 'dispatch'
baseline_commit: 9087b69
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/implementation-artifacts/epic-1-retro-2026-12-21.md'
  - '{project-root}/_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md'
  - '{project-root}/docs/manual/README.md'
  - '{project-root}/docs/manual/GridController-User-Manual.md'
---

# Story 28 - Chrome honesty cells: output route, device buffer and save state

## Intent (frozen)

As the owner, I want the transport strip's chrome to show the three honesty
readouts `ui-framework.md` section 4 requires and the app has never painted -
the OS output route (replacing the hardcoded `Master`), the granted device
buffer and the autosave/save state - and a refused note move to name its reason
visibly, so that a refusal is never silent and the chrome stops implying
numbers it does not show.

The ONE user-facing story of the structural-hardening series (Epic 1 retro A14,
F17; the story-24 QA note-move residual). Blueprint:
`_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md`
section 2 (story 28.0-28.3) and section 3 (manual impact table). The manual
master changes in the same commit as the chrome. Container stays v12.

## Decisions (frozen)

- **D1 Layout L1 (the blueprint's recommendation, recorded as a UI-framework
  decision; owner confirmation row F155/W140).** A 24 px status line opens the
  transport strip at every width (the strip block becomes 96 px = 24 + 72).
  The status line carries position, sample rate, voice count, the output cell
  (`BT route` in playback-only mode, otherwise `buf X.Xms`) and the save state.
  Line 1's right cell names the classified output route (replacing `Master`);
  line 2 keeps touch latency / REC phase and gives the 110 px freed by the
  voice count to the notice/refusal slot. The compact branch's `mm:ss` band is
  replaced by the status line.
- **D2 Honest numbers.** The buffer readout is ONE granted device buffer
  (`bufferFrames / sampleRate`), labelled `buf`, never "latency": round-trip
  latency is unmeasured (memlog 124). The save state is published by the
  controller (`ProjectController::SaveState`, story 28.1) and painted from the
  shell's transport state; nothing else derives it (AD-24).
- **D3 The note-move refusal (28.3) ships only if the message slot is reachable
  at 748 px and on the cover after L1.** It is fed through the same notice
  mechanism as the assign notice (shell timed, 3 s).
- **D4 Readouts, not controls.** No new tap target, no new gesture, no new
  command; the status line is data display (the 24 px band carries no gesture).

## Scope

- 28.0 `MainView::chromeCells()` test seam + the cell-rect measurement case
  (settles finding V1: the notice slot at 748 px).
- 28.1 (done - commit `9087b69`) `ProjectController::SaveState` + `saveState()`.
- 28.2 `MainView` status line + formatters + `TransportState` fields + the
  shells' feed + the manual master + ui-framework section 3/4/5.
- 28.3 `Sequencer::noteMoveRefusal` + `TransportState::paneRefusalText` +
  the shells' feed + one manual sentence.

## Acceptance criteria

- AC1: The status line shows position, rate, voice count, output (`BT route` or
  `buf X.Xms`, plus the output name on line 1 / on the cover) and save state at
  748 / 401 / 355 px; nothing overlaps and no pane scrolls horizontally.
- AC2: The formatter strings are pinned exactly (`SAVED`, `AUTOSAVED`,
  `UNSAVED`, `READ ONLY`, `buf %.1fms`, `buf --`, `BT: <name>`, `wired output`,
  `output unknown`); `setTransportState` repaints when only a new field changes.
- AC3: The manual master documents every new readout and word; `manual_source_check`
  passes; ui-framework sections 3/4/5 updated; memlog entries appended.
- AC4: Full gate green (ctest 4/4), goldens unchanged, Android compile green;
  hands-check rows W140-W143 and F155-F158 added as OPEN.

## Implementation Notes

### 28.0 spike (finding V1)

The pre-change geometry: at 748 px the data block is 332 px wide and line 2
hands 110 + 110 + 120 = 340 px to voices/latency/phase before the
notice/refusal slot, so the slot is 0 px - the "Already assigned" notice and
every refusal reason were invisible at 748 px and on the cover. L1 fixes it.

### 28.1 Save state (commit `9087b69`)

`ProjectController` gains `enum class SaveState { closed, readOnly, saved,
autosaved, unsaved }` and `saveState(docRevision)`; `revisionAtLastWrite_` is
atomic and `lastWriteWasAutosave_` records whether the last write was an
autosave (`saveTo`, `resetToNewProject`, `loadFrom`, `openOrRestore`). Two
`ProjectTests` cases pin the transitions and the restore source.

### 28.0 Spike result (commit `b1e41fa`)

`MainView::chromeCells()` + a headless case at 748/401/355 px confirmed finding
V1: before the change the notice/refusal slot is 0 px wide at 748 px (110 + 110
+ 120 = 340 px out of a 332 px block) and the compact strip paints neither
data line.

### 28.2 Chrome cells (commit `e36b962`)

- `ui/MainView.h` / `.cpp`: `statusH = 24`, `stripBlockHeight() = 96`; every
  strip-stacking site (pane trim, warning band, drawers, manual overlay, paint)
  uses `stripBlockHeight()`; the buttons and tempo cell stay in the bottom 72 px
  row. The paint draws the status line (position mm:ss.t | rate | N/64 | output
  cell | save state), line 1 (position | rate | output route name) and line 2
  (latency | REC phase | message slot - which regained the 110 px the voice
  count gave up). The compact branch paints the status line only.
- `TransportState` gains `outputRoute`, `outputRouteName`, `bufferFrames`,
  `saveState`; `setTransportState` compares them. Formatters
  `formatOutputRoute` / `formatBufferMs` / `formatSaveState` (public static).
- `ui/ShellOrchestration.*`: `fillStreamCells` (one feed for both shells) and
  `serviceOutputRoute` (the story-18 `applyOutputRoute` body, extracted from
  both shells and given the route/name memory on `ShellMirrors`). Parity
  ratchet 1873 -> 1854, `EXTRACTED_TO_UI` += `applyOutputRoute`,
  `MIN_SHARED_PAIRS` 149.
- Shells: tick feeds `fillStreamCells` with the last route/name and the
  granted `audioPort.currentInfo().bufferFrames`.
- `ui-framework.md` sections 3/4/5 (item 15) and memlog 136-137; manual chapters
  1, 2, 10 (new section "The status line and the readouts"), 11, 12, 15.
- Tests: formatter strings, the state feed, updated strip geometry pins
  (48+96 where the strip block stacks), the V1 regression pin.

### 28.3 Note-move refusal (commit `cc9207e`)

`Sequencer::noteMoveRefusal()` names the refused move (`note move refused: note
N already holds a note at step S`); cleared by a successful move, a grid tap, a
note selection or a bank change. `shell::servicePaneRefusal` latches it into
`TransportState::paneRefusalText` for 30 ticks (3 s); `MainView`'s message slot
priority is notice (amber) -> pane refusal (danger) -> engine refusal (danger).
Manual chapter 4 sentence and ui-framework section 4 updated. One SequencerTests
case.

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 -
  `gc_core_tests` **371 cases / 564,644 assertions**, `gc_ui_tests` **194 /
  7,508**, `manual_source_check` passed, `shell_twin_parity_check` passed
  (149 shared pairs, 119 identical = 1,854 Windows lines, 30 documented
  differences).
- Goldens unchanged: no engine or core-render file changed (ProjectController
  save-state accessor only, story 28.1).
- Android compile gate: `build-fold7.bat` (assembleDebug) green.
- Verification gaps: no headless paint; the status-line text fit is pinned by
  cell widths, not measured glyph widths (the standing text-fit estimate gap);
  `setTransportState` repaint is pinned by state adoption, not a paint count;
  the shells' tick wiring is compile-gated only (no device run).
- Owner legs (adb-driven Fold7 pass 2026-12-25, release build): **F155 P** (status-line half - readouts,
  `SM-F966B` output name, UNSAVED -> AUTOSAVED / SAVED, no overlap), **F156 P** (display-change half - cover
  status line on one row, playback continuous 00:02.0 -> 00:06.4 -> 00:08.8 across `wm size` changes; the
  physical hinge fold is still a human check), **F157** blocked (no Bluetooth hardware), **F158** not driven
  (needs a melodic note record dragged onto an occupied key; headless-pinned). **W140-W143** (Windows) OPEN.

## Review Triage Log

- 2026-12-24 three-lens review (heads `9087b69`..`cc9207e`), diff reviewed:
  - **REV-1 (HIGH) - fixed before commit:** the first 28.2 draft added the
    route/name lines to `applyOutputRoute` in both shells, which raised the
    parity identical-line count above the ratchet (1877 > 1873). Fixed by
    extracting the story-18 handler to `ui/ShellOrchestration`
    (`serviceOutputRoute`), which also lowers the ratchet to 1854.
  - **REV-2 (MEDIUM) - fixed:** `manual_source_check` failed on five new
    ALL-CAPS literals (`SAVED`, `AUTOSAVED`, `UNSAVED`, `READ ONLY`, `BT:`);
    the manual master gained the save-state words (chapter 2), the status-line
    section (chapter 10) and the BT: output name (chapters 11, 15) in the same
    commit.
  - **REV-3 (MEDIUM) - fixed:** the existing geometry pins mirrored the 72 px
    strip block (drawer rows, warning band, manual overlay, pane trim); updated
    to 48+96 in the same commit - every change was the 24 px status line, no
    other pin moved for a different reason.
  - **REV-4 (LOW) - accepted:** the status line's cell widths at 355 px fit the
    pinned strings by width budget (62+62+44+84 = 252 px, leaving 87 px for the
    9-character save word); glyph widths are not measured headlessly.
  - **REV-5 (LOW) - ledgered:** the chrome's `WRITE`-side honesty (an inherited
    `--` when no project is open) has no test through the shell feed.
  - Gate line: ctest 4/4 green, core 371/564,644, UI 194/7,508, goldens
    unchanged, Android compile green.

- 2026-12-24 QA (verification pass, head e165421; no code changed): PASS WITH FINDINGS - story stays review (owner legs W140-W143 / F155-F158 OPEN; not stamped done). Verified: 28.1 two saveState cases (tests/ProjectTests.cpp:6108, :6158); 28.2 formatter/strip/feed cases (tests/PadGridTests.cpp:2813, :2872, :2894); 28.3 case (tests/SequencerTests.cpp:2091). Strings checked against ui/MainView.cpp:40-64 and paint 164-185, 298-330: 'BT route', 'BT: <name>', 'wired output', 'output unknown', 'buf --', 'buf %.1fms', 'READ ONLY', 'SAVED', 'AUTOSAVED', 'UNSAVED', '--' all match. Refusal 'note move refused: note N already holds a note at step S' at ui/Sequencer.cpp:845; message slot shown via transport.paneRefusalText (ui/MainView.cpp:330); 30-tick latch in ui/ShellOrchestration.cpp servicePaneRefusal (lines 286/305/691). Manual chapter map matches the sections (ch1 l.15-17, ch2 l.87-96, ch4 l.167, ch10 l.416-426, ch11 l.452-454, ch12 l.470, ch15 l.514-515) - the story's chapter list is correct. Manual claims verified TRUE: the save words and their amber colours (READ ONLY/UNSAVED amber = tierActive; SAVED/AUTOSAVED not), the '--' no-project dash, the BT route replacing the latency and output cells, the BT: name, output unknown, the note-move refusal and its 3 s latch. FINDINGS (manual wording, reported not edited): (F-1, LOW) docs/manual/GridController-User-Manual.md:422 lists the wide-line output name as the device name, BT: name, or 'output unknown', but ui/MainView.cpp:45 also shows the literal 'wired output' when a wired route has no name - the manual omits it. Suggested wording: 'or wired output when the device has no name'. (F-2, LOW) manual line 470 says 'On the cover the transport strip shows its status line only' and then lists the tempo cell and the six transport buttons below it - self-contradictory; suggested: 'On the cover the status line is the only readout row; the tempo cell and the six transport buttons sit below it.' (F-3, INFO, pre-existing wording) ui-framework.md section 3 Transport (line 64) still lists 'output meter' in the inventory. Frontmatter read 'in-progress' - set to review. Gate figures are the ones recorded at HEAD e165421 (HANDOFF + sprint-status): gc_core_tests 371 / 564,644, gc_ui_tests 194 / 7,508, ctest 4/4 (manual_source_check and shell_twin_parity_check passed). This QA pass did NOT re-run ctest; it re-ran shell_twin_parity.py (+ --self-test) and generate_manual.py, both green.
- 2026-12-24 QA findings FIXED (same day, orchestrator): F-1 manual chapter 10 now names the `wired output` fallback; F-2 manual chapter 12 cover paragraph reworded (the status line is the only readout row; the tempo cell and the six buttons sit below it); F-3 ui-framework section 3 Transport inventory now says "the output route name" instead of "output meter". Also repaired a corrupted line break in the QA verdict text above. Re-run after the fixes: ctest 4/4 green (`manual_source_check` passed), counts unchanged (core 371/564,644, UI 194/7,508).

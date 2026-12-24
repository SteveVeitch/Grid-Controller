# Run: Epic 2 - product features (stories 29-39) - 2026-12-24

## Summary
Started Epic 2 from the recorded gaps: redo UI + length drag reach (29, 30),
Arrangement/Program cover reach (31, 32), streamer fill stability (33),
project management - several named projects + browser (34, 35), Steps grid
display polish (36), sample editor zoom/readouts/trim steppers (37), portable
pattern files - format/command + UI/pickers (38, 39). Eleven stories, 24
feature/test/doc commits, 7 bookkeeping/QA commits. All eleven are `review`:
implementation, tests, manual, bookkeeping and QA are complete; the three-lens
review gate and the owner device legs (W144-W151, F159-F167) are OPEN.
Debug APK installed on the Fold7 (RFCY71NTX8Y) at 7b45dbd, then the release
APK (non-debuggable, 1.0.1 / versionCode 3) installed over it via
`adb install -r` and launched; launch log clean, legacy project migrated to
`projects/Project-1.gcp`, autosave restored (10 undo entries), relink 44
resolved, exclusive AAudio 1536-frame grant.

## Agents

### build (primary orchestrator)
**Tools used:** shell, read, subagent (plan x1, general x12, bmad-test x1, bmad-qa x1), write
**Files changed (highlights):** `_bmad-output/implementation-artifacts/epic-2-blueprint.md`;
all Epic 2 commits below.
**Commands run:** `git status/log/add/commit/push`, `build-windows.bat test`
(CMAKE_BUILD_PARALLEL_LEVEL=2), `build-fold7.bat` / `build-fold7.bat release` / `install`,
`adb devices`, `adb install -r`, `adb logcat -s GridController`.

#### Actions
- Checked out state at 5111574, confirmed clean tree and gate facts, committed the plan.
- Delegated the blueprint to `plan` (1,642 lines): story split 29-39, decisions,
  file-by-file plans, manual impact tables, bookkeeping plan, risks/owner calls.
  Corrections it found: the "silence-walk" defect was retracted (story 33 is the
  two real fixes + closure), synchronous prefill already existed, pane heights are
  604 / 595 after story 28; computed findings F1 (Program cells overlap at cover
  width), F2 (backward locate prefill), F3 (idle track rewrite), F4 (sample editor
  row overflow), F5 (cover Arrange hint invisible).
- Ran the 11 story implementations sequentially as `general` subagents (each read
  its blueprint section, implemented code + tests + manual in the same commits,
  ran the Windows gate and Fold7 assembleDebug, committed, never pushed).
- Ran `bmad-test` audit: all blueprint test cases present (60+ new cases), gate
  green, no code defects; no test commit needed.
- Ran the bookkeeping subagent: story files 29-39, epic-2.md, stories.yaml,
  sprint-status (`epic-2: in-progress`, `2-29`..`2-39` = review), README, spec
  memlog 138-152 + SPEC.md/capability-scope re-derive (named projects; pattern
  file), architecture memlog 61, ui-framework sections, deferred-work closures,
  hands-check rows W144-W151 / F159-F167.
- Ran `bmad-qa`: all 11 PASS on code-read acceptance verification; two manual
  wording defects fixed (ch. 1 `?` pointed at RESET now PROJECTS; ch. 12 short
  Arrange hint is conditional); HANDOFF updated with the Epic 2 resume block;
  gate re-run 4/4.
- Installed the debug build (build-fold7.bat install), then built and installed
  the release build (`build-fold7.bat release` + `adb install -r`), forced
  restart, verified non-debuggable release and clean launch log.
- Wrote this run log; commits and pushes.

#### Narrative
The blueprint's computed findings were verified by unit-tested seams (F1 real:
96/106 overlapping cell pairs at 401/355 px; F4 real: 5-celled row needs 424 px
at 355 px; F2/F3 confirmed by the new EngineTests cases). Every story kept both
the deterministic golden `affb3e0eddf2a747` and the two export goldens unchanged
and the container at v12. Shell-twin parity ratchet dropped 1,854 -> 1,794 as
logic moved into `ui/ShellOrchestration` (EXTRACTED_TO_UI), never raised.

### plan (subagent)
**Tools used:** read, grep, shell, write
**Files changed:** `_bmad-output/implementation-artifacts/epic-2-blueprint.md` (1,642 lines)
**Commands run:** read-only scans of the repo.

#### Actions
- Wrote the Epic 2 blueprint: 11 stories 29-39 in the recommended order 33, 29,
  30, 36, 31, 32, 37, 34, 35, 38, 39; per-story scope, decisions, file-by-file
  plan, exact user-facing strings, manual chapter/section impact, test tables,
  bookkeeping plan, owner calls Q-d..Q-g.
- Recorded corrections to the brief (W4(a) retracted, prefill exists, pane
  heights 604/595) and computed findings F1-F5.

### general (subagents, 11 story implementations)
**Tools used:** read, grep, edit, write, shell (build/test/git), subagent-free
**Files changed (by story):**
- 33: `core/engine/TrackStreamer.{h,cpp}`, `core/engine/Engine.{h,cpp}`,
  `core/engine/EngineApply.cpp`, `core/engine/Telemetry.h`, `core/Constants.h`,
  `tests/EngineTests.cpp`. Commits 8ffd5fa, cb39858, 7be28d9, 0e59df6.
- 29: `core/engine/Telemetry.h`, `core/engine/Engine.cpp`, `core/Constants.h`,
  `ui/MainView.{h,cpp}`, `ui/ShellOrchestration.{h,cpp}`, `ui/SessionGrid.h`,
  `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp`,
  `scripts/shell_twin_parity.py`, `tests/{EngineTests,PadGridTests,ShellOrchestrationTests}.cpp`,
  `docs/manual/GridController-User-Manual.md`. Commits 86c262d, 1e8a581.
- 30: `core/Constants.h`, `ui/Sequencer.{h,cpp}`, `tests/SequencerTests.cpp`,
  manual. Commits bcc994e, 3b9a7f1.
- 36: `ui/Sequencer.cpp`, `tests/SequencerTests.cpp`, manual. Commit 1021117.
- 31: `ui/ArrangeTimeline.{h,cpp}`, `tests/SessionTests.cpp`, manual. Commits
  2c2245a, 6cc0ece.
- 32: `ui/ProgramEditor.{h,cpp}`, `ui/MainView.{h,cpp}`, `tests/PadGridTests.cpp`,
  manual. Commits 4cd898f, 6fadf8a, 90d40cc.
- 37: `ui/SampleEditor.{h,cpp}`, `ui/LibraryPane.{h,cpp}`,
  `ui/ShellOrchestration.{h,cpp}`, `shells/windows/main.cpp`,
  `shells/android/SpikeUi.cpp`, `scripts/shell_twin_parity.py`,
  `core/Constants.h`, `tests/LibraryPaneTests.cpp`, manual. Commits fb5996e,
  c25f612, 9ca8244.
- 34: `core/project/ProjectController.{h,cpp}`, `core/engine/EngineCommands.h`,
  `core/engine/Engine.{h,cpp}`, `core/engine/EngineApply.cpp`,
  `core/Constants.h`, `tests/{ProjectTests,EngineTests}.cpp`. Commits 26510d0,
  69ceae7, c8106c0.
- 35: `ui/ProjectPane.{h,cpp}` (new), `ui/MainView.{h,cpp}`,
  `ui/LibraryPane.{h,cpp}`, `ui/ShellOrchestration.{h,cpp}`,
  `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp`,
  `scripts/shell_twin_parity.py`,
  `tests/{PadGridTests,LibraryPaneTests,ShellOrchestrationTests}.cpp`, manual.
  Commits 7011cc6, b66b659.
- 38: `core/project/PatternFile.{h,cpp}` (new), `core/undo/DocCommandsPattern.h`,
  `core/undo/DocCommandFactory.{h,cpp}`, `core/Constants.h`, `core/CMakeLists.txt`,
  `tests/CMakeLists.txt` wiring, `tests/PatternFileTests.cpp` (new),
  `tests/ProjectTests.cpp`. Commits d4183f6, 70e0b02.
- 39: `ui/Sequencer.{h,cpp}`, `ui/ShellOrchestration.{h,cpp}`,
  `shells/windows/main.cpp`, `shells/android/{SpikeUi.cpp,MainActivity.java}`,
  `scripts/shell_twin_parity.py`,
  `tests/{SequencerTests,ShellOrchestrationTests}.cpp`, manual. Commits 8afaf91,
  7b45dbd.
- (exact file lists are in the per-story commits.)

**Commands run:** `build-windows.bat test` (CMAKE_BUILD_PARALLEL_LEVEL=2) per
story, `build-fold7.bat` assembleDebug per story, `git commit`.

#### Actions
Each subagent implemented its blueprint section, added the blueprint test cases,
updated the manual in the same commit, ran both gates until green, and reported
deviations (recorded in story Implementation Notes and the blueprint-ledger
closures): e.g. 33 `reanchorPending_` also re-anchors on a bounds-version change
and `locateAnchorPending_` clears after the stream position advances; 31
measured card geometry 144/58 (not 140/56); 32 kept `may_fail` through 32.1,
removed in 32.2; 37 landed the F4 wrap in 37.1; 34 added `switchToPath` and
`closeLocked`; 35 enabled RENAME/DUPLICATE for the open project only; 38 added
a `(bank, State before, State after)` constructor; 39 added
`sequencerPatternStepCount` and the Android JNI create-document bridge.

#### Narrative
All stories stayed within their scope: no golden changed, container v12
unchanged, Android compile-checked after every touching commit.

### bmad-test (subagent, TEST phase)
**Tools used:** read, grep, shell (build/test/git)
**Files changed:** none (audit only; no missing cases found)
**Commands run:** `build-windows.bat test` (CMAKE_BUILD_PARALLEL_LEVEL=2).

#### Actions
- Audited every blueprint test table (29-39) against `tests/`; confirmed all
  cases present, `PatternFileTests.cpp` wired in `gc_core_tests`, factory table
  at 32 ops.
- Re-ran the gate: ctest 4/4, `gc_core_tests` 404 / 567,163, `gc_ui_tests`
  249 / 14,349, manual_source_check and shell_twin_parity_check passed.
- Reported no defects or residual test gaps.

### general (subagent, bookkeeping pass)
**Tools used:** read, edit, write, shell (git, uv/python memlog tool), skill
**Files changed:** `_bmad-output/planning-artifacts/epics/epic-2.md` (new),
`stories/29-redo-control.md` ... `39-pattern-file-ui.md` (11 new),
`stories.yaml`, `sprint-status.yaml`, `epic-1.md`, `_bmad-output/README.md`,
`docs/manual`-untouched, `specs/.memlog.md` (138-152), `SPEC.md` +
`capability-scope.md` (bmad-spec re-derive), `ui-framework.md`,
`architecture/.memlog.md` (61), `deferred-work.md` (append),
`hands-checks/hands-check-{windows,fold7}.md`.

#### Actions
- Committed `11cccd8` (memlog, SPEC re-derive, capability scope, ui-framework,
  architecture memlog) and `072b9ac` (story files, epic-2, stories.yaml,
  sprint-status, README, ledger closures, hands-check rows).
- SPEC.md re-derived: CAP-1 now covers several named projects; CAP-8 the
  portable pattern file; capability-scope gains "Projects" and "Pattern file".

### bmad-qa (subagent, QA + handoff)
**Tools used:** read, grep, shell (git diff/show, gate), edit, write
**Files changed:** `docs/manual/GridController-User-Manual.md` (2 wording fixes),
`_bmad-output/HANDOFF.md` (Epic 2 resume block + epic structure).

#### Actions
- Verified acceptance criteria per story by reading code; all 11 PASS.
- Manual spot-check: fixed ch. 1 (`?` cell referenced `**PROJECTS**`), ch. 12
  (cover Arrange hint is conditional). No code defects.
- Bookkeeping sanity: YAML parses, story files present, SPEC/capability-scope
  reflect the two new capabilities, deferred-work appended only, hands-check
  rows appended OPEN.
- Commits `2e4b892` (manual fixes) and `4c570ed` (QA verdict + HANDOFF); gate
  re-run 4/4 after the manual fixes.

## Test Results
`build-windows.bat test` (CMAKE_BUILD_PARALLEL_LEVEL=2) at HEAD 4c570ed:
ctest 4/4 passed - `gc_core_tests` 404 cases / 567,163 assertions;
`gc_ui_tests` 249 cases / 14,349 assertions; `manual_source_check` passed;
`shell_twin_parity_check` passed (164 shared pairs, 132 identical = 1,794
Windows lines, 32 documented differences; ratchet 1,794). Goldens
`affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa` unchanged;
container v12. `build-fold7.bat` assembleDebug green after every touching
commit; release build (`assembleRelease`) BUILD SUCCESSFUL; both installed on
the Fold7 (RFCY71NTX8Y) with a clean launch log.

## Commits
- 213d806 docs(epic-2): implementation blueprint for stories 29-39 [no-manual]
- 8ffd5fa feat(engine): underrun positions and slow-apply diagnostics [no-manual]
- cb39858 fix(engine): an idle streamer keeps its ahead-fill [no-manual]
- 7be28d9 fix(engine): a locate prefills at its target [no-manual]
- 0e59df6 test(engine): streamer stress under an engine stall [no-manual]
- 86c262d feat(engine): publish undo and redo depth in the telemetry frame [no-manual]
- 1e8a581 feat(ui): redo by holding Undo
- bcc994e feat(ui): pattern length steppers [with manual]
- 3b9a7f1 feat(ui): beat-quantised LEN axis above one bar [with manual]
- 1021117 feat(ui): Steps grid narrow-cell marks and note bar
- 2c2245a fix(ui): paint and prioritise the region resize grip
- 6cc0ece feat(ui): Arrange lane scroll bar and cover hint
- 4cd898f test(ui): pin the Program editor's cell rects at cover widths [no-manual]
- 6fadf8a feat(ui): vertical viewport for the Program editor
- 90d40cc feat(ui): compact Program editor rows below 646 px
- fb5996e test(ui): pin the sample editor's button row at cover widths [no-manual]
- c25f612 feat(ui): sample editor zoom and pan
- 9ca8244 feat(ui): sample editor readouts and trim steppers
- 26510d0 feat(core): projects directory, registry and migration [no-manual]
- 69ceae7 feat(engine): switch projects through one engine command [no-manual]
- c8106c0 feat(core): rename, duplicate and delete a stored project [no-manual]
- 7011cc6 feat(ui): project browser overlay
- b66b659 feat(shells): project operations
- d4183f6 feat(core): portable pattern file format [no-manual]
- 70e0b02 feat(core): ImportPatternCommand [no-manual]
- 8afaf91 feat(ui): save and load a pattern file
- 7b45dbd feat(shells): export and import pattern files through the platform picker
- 11cccd8 docs(epic-2): spec memlog, SPEC re-derive, capability scope, ui-framework, architecture memlog [no-manual]
- 072b9ac docs(epic-2): bookkeeping - story files, epic-2, stories.yaml, sprint-status, ledger closures, hands-check rows [no-manual]
- 2e4b892 docs(manual): QA wording fixes for Epic 2
- 4c570ed docs(qa): Epic 2 QA verdict and HANDOFF
- (this commit) docs(run-log): Epic 2 (stories 29-39) session log [no-manual]

## Notes
- OPEN: three-lens review gate on the Epic 2 diff; owner device legs
  W144-W151 / F159-F167 (F163 = story-33 release acceptance runs); owner calls
  Q-d (RESET placement), Q-e (expanded Program value cells), Q-f (streamer ring
  doubling), Q-g (pattern file scope). All defaults implemented and recorded.
- Pre-existing open items untouched: story 28 legs W140-W143 / F155-F158,
  story 24 legs W53 / W137-W139 / F153-F154, F25-F30, Q-a/Q-b/Q-c, A9.
- Device: debug APK installed at 7b45dbd then release APK installed with
  `adb install -r` (same keystore; no uninstall, no data loss). Launch log:
  legacy project migrated to projects/Project-1, autosave restored, 44 assets
  relinked, exclusive AAudio 1536-frame grant.

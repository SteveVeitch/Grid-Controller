# Run: Story 47 - ui/ migration to ui/fw - 2026-12-26

## Summary
Story 47 migrated all 27 shared panes from the toolkit GUI types to the own `ui/fw` framework: 16 scripted substitution commits (D47-b, one per substitution), the hand edits the migration needed (event fields, `gc::String` text with `ToolkitTextBridge` removed from `ui/`, `drawText` ellipses, comments, `std::filesystem` directory create), `AssignPane` rewritten as a painted list with its own Cancel cell, and the `ui/fw` gaps the panes exposed (`Font::plain/bold`, `Rect` setters, `fillAll()`, focus-on-tap, IME selection hooks, Viewport overflow-only bar + visible-area callback, clip-depth restore and a fix for a story-45 `drawText` clip-layer leak). A temporary `shells/common/JuceWindowBridge` hosts `MainView` inside the still-toolkit shell windows (events, wheel, keys, IME, system fonts, pinch, display settle). `gc_ui` now links no toolkit module and `rg -i juce ui` is empty. QA found one gesture regression (the picker lost its ListBox flick-scroll); it was fixed in `d9fe67b` with a regression test. Story 47 is in `review`; the three-lens review gate and owner legs W154/F170 remain open (F168 still open; started by owner instruction).

## Agents

### 🔧 build (primary)
**Tools used:** read (many), edit (many), shell (many), write, subagent (3×)
**Files changed:** `ui/*.h|cpp` (all 27 top-level panes; `AssignPane.h` rewritten), new `ui/fw/All.h`, `ui/fw/{Canvas.h, Component.{h,cpp}, Font.{h,cpp}, Geometry.h, Graphics.{h,cpp}, Root.{h,cpp}, TextEditor.{h,cpp}}`, `ui/CMakeLists.txt`, new `shells/common/JuceWindowBridge.{h,cpp}`, `shells/windows/{main.cpp,CMakeLists.txt}`, `shells/android/{SpikeUi.cpp,CMakeLists.txt}`, `tests/{PadGridTests,SequencerTests,SessionTests,LibraryPaneTests,MixerTests,ManualTests,FwCanvasTests,FwComponentTests}.cpp`, `tests/CMakeLists.txt`, `_bmad-output` records (`47-ui-migration.md`, `sprint-status.yaml`, `deferred-work.md`, architecture `.memlog.md`, `HANDOFF.md`)
**Commands run:** `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`), `gc_ui_tests.exe`, `gc_core_tests.exe`, `ctest`, `build-fold7.bat assembleDebug`, scratch `build-host-spike` configure/build + `--selftest`, `scripts/shell_twin_parity.py`, `rg -i juce ui`, `git add`/`git commit`

#### Actions
- Planned story 47 with the `plan` subagent: per-file substitution + hand-edit map, the `ui/fw` gaps to add first, the painted `AssignPane` design, the `JuceWindowBridge` design for both shells, test migrations and verification numbers.
- Landed the `ui/fw` gaps (`42d2245`): `All.h`; `Font::plain/bold`; `Rect::setX/setY/translate/withTop`; `Point<U>` conversions; `Graphics::fillAll()`; `Canvas::clipDepth()` + depth-based `saveState/restoreState`; fixed the story-45 `drawTextImpl` clip leak (`saveClip` + `reduceClip` + one `restoreClip` leaked a clip layer per drawText and blanked later paint); focus-on-tap in `Root::onPointerDown`; `Component::textForInput/replaceTextForInput/setTextInputSelection` IME bridge; `Viewport` overflow-only bar + visible-area callback + `childBoundsChanged`; `Component` private member renames for `/W4 /WX` C4458. Added 6 fw cases.
- Ran the D47-b substitution series on the 27 `ui/*.h|cpp` as 16 commits (`cb7f00e`..`21cc101`), one per substitution (exact counts per commit logged in the story Implementation Notes).
- Hand edits (`55f6f56`): `event.eventWallMs`, `event.pointerIndex`, `toolkitText`/`fromToolkitText` → `gc::String` (244 sites) and 16 `ToolkitTextBridge.h` includes removed, `dontSendNotification` → `false`, `Font::getStringWidthInt`, `MainView::ProgramViewport` subclass deleted (gc::Viewport final), filesystem directory create in `ShellOrchestration.cpp`, explicit `, true` on 178 `drawText` calls, toolkit comments reworded; fixed compile gaps found iterating (`setX/setY`, `fillAll()`, drag-distance scalar sites, float→int screen x).
- Rewrote `ui/AssignPane.h` (`66c0008`) as a `gc::Viewport` + painted `ListBody` with name/hash rows, pointer-up choice, pane-painted Cancel cell and test seams.
- Migrated the 6 UI test suites and CMake (`947870d`): `gc::MouseEvent` aggregate helpers, `gc::Image`/`gc::Graphics` pixel sites, painted-picker seams, installed GDI test fonts in the doctest main, `ProjectViewFixture` shows its root, `gc_ui_tests` links `gc_toolkit_bridge` + `juce_core` for the still-toolkit fixtures, `gc_ui` loses `juce_gui_basics`/`gc_toolkit_bridge`.
- Added the temporary `shells/common/JuceWindowBridge` and wired both shells (`4346ebe`): MainView/Root host, dirty rect → `juce::Image`, callAsync frames, <=50 ms poll timer, pointer/wheel/key forwarding, TextInputTarget IME selection/replace, GDI / AFontMatcher fonts, Android `forwardPinch` + display-settle `syncFrame`. Fixed an Android clang unused function and private-base conversion on `make_unique`.
- Wrote records (`d887076`): story 47 `review` + Verification/Implementation Notes, sprint status, deferred-work deviations, architecture memlog, HANDOFF (via QA).
- Fixed the QA finding (`d9fe67b`): restored drag-to-scroll (flick) on the picker's ListBody in root coordinates (8 px slop, drag never chooses), added `AssignPane::listScrollY()` seam and regression case; re-ran the full gate + Android compile gate; recorded the QA fix and HANDOFF updates (`55a7ed5`).

#### Narrative
All work carried `[no-manual]` because no control, label, gesture, default, range, refusal or workflow was allowed to change; the manual master was untouched. The migration surfaced two real framework defects (the `drawText` clip-layer leak and the missing focus-on-tap), both fixed and tested. QA's currency check found that the picker's flick-scroll had been silently lost; restoring it on the pane's ListBody kept `gc::Viewport`'s D46-d no-drag policy and satisfied the manual's "A vertical flick scrolls a list". Two observations were ledgered, not fixed: IME indices are code points vs UTF-16, and the Project list's pre-existing `never` drag mode means manual line 27 was already wrong for that list.

### 📋 plan (plan)
**Tools used:** read/search (story file, blueprint, ui/fw sources, panes' toolkit usage survey, CMake, shells host code, tests, manual rules)
**Files changed:** none (returned the file-by-file blueprint)
**Commands run:** read-only inspection

#### Actions
- Produced the exact execution plan (C0-C7): framework gap table (G1-G8), substitution order and counts, hand-edit list (H1-H13 incl. the `toolkitText` discovery), AssignPane painted-list design + test descent sites, test/CMake migration plan, JuceWindowBridge class design + shell edits, verification numbers and risks.
- Identified that `toolkitText`/`fromToolkitText` in `ui/` (and the gui include count) had to be removed for AC3, and that `gc::Font` lacked `plain/bold`.

#### Narrative
The blueprint enabled executing the migration without re-deriving; its predicted defects (Font constants, missing Rect methods, missing Viewport bar policy, focus-on-tap, IME selection) all materialised and were fixed in the framework-gaps step.

### 🔍 bmad-qa (glm-5.3-flash)
**Tools used:** shell (git diff/log, test binaries, ctest, rg), read, edit (`HANDOFF.md`)
**Files changed:** `_bmad-output/HANDOFF.md`
**Commands run:** `git diff --stat e944b89..HEAD -- docs/manual`, `gc_ui_tests.exe`, `gc_core_tests.exe`, `ctest --test-dir build`, `rg -i juce ui`, `git log`

#### Actions
- Verified AC1 (378/43,635 re-run, count rose), AC3 (`rg -i juce ui` 0; `gc_ui` links only `gc_core` + `gc_stb_truetype`), AC4 (ctest 4/4, goldens asserted, Android CMake coherent), AC2 mechanics (manual untouched, `[no-manual]`), and inspected the AssignPane rewrite, bridge, fw additions/clip fix, CMake and test migrations.
- Found the defect: the picker lost ListBox flick-scroll while the manual promises "A vertical flick scrolls a list" and the chooser scrolls by touch; story is `[no-manual]` so it FAILed pending a fix or a manual edit. Noted the Project list's pre-existing `never` mode; noted the IME code-point vs UTF-16 indices as minor.
- Updated `HANDOFF.md` with the story-47 status, the QA FAIL, and next-step changes.

#### Narrative
QA's currency/gesture lens was the only failure; the orchestrator chose to restore the gesture rather than change the manual, and the fix (`d9fe67b`) with its regression case closed the finding. The three-lens review gate remains owed before any `done` stamp.

## Test Results
✅ ctest 4/4 passed (2026-12-26 at `55a7ed5` / gate at `d9fe67b`)
- `gc_core_tests`: 503 cases / 569,364 assertions passed (unchanged)
- `gc_ui_tests`: 379 cases / 43,647 assertions passed (was 371 / 43,598; +6 fw gap cases, +1 drawText clip-leak regression, +1 QA flick-scroll case)
- `manual_source_check`: passed
- `shell_twin_parity_check`: passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences)
- `build-fold7.bat assembleDebug`: BUILD SUCCESSFUL on RFCY71NTX8Y (device not modified)
- Story-41 spike Windows `--selftest`: 6/6 pass (scratch `build-host-spike` deleted)
- `rg -i juce ui`: 0 matches; `docs/manual` diff empty; goldens unchanged

## Commits
- `42d2245` feat(epic3): story 47 - ui/fw gaps for the pane migration: Rect::withTop/translate, Point conversions, viewport bar policy, childBoundsChanged, focus-on-tap, IME range bridge, All.h
- `cb7f00e`..`21cc101` refactor(epic3): story 47 - substitution 1/16..16/16 (one per D47-b substitution)
- `782a2c4` feat(epic3): story 47 - ui/fw additions found by the pane migration (Font::plain/bold, Rect setters, fillAll(), clip-depth restore and drawText clip leak fix, focus-on-tap, IME selection, viewport policy, Component member renames)
- `55f6f56` refactor(epic3): story 47 - hand edits in the migrated panes (event fields, gc::String text, viewport subclass, filesystem directory create, drawText ellipses, comments)
- `66c0008` refactor(epic3): story 47 - AssignPane painted list with its own Cancel cell
- `947870d` test(epic3): story 47 - ui CMake drops the GUI module and toolkit bridge; UI tests move to gc::MouseEvent/gc::Image, painted picker seams and test fonts
- `4346ebe` feat(epic3): story 47 - temporary JuceWindowBridge hosts the migrated MainView in both shells
- `d887076` docs(epic3): record story 47 implementation, verification and deviations
- `d9fe67b` fix(epic3): story 47 QA - restore drag-to-scroll (flick) on the assign picker's painted list
- `55a7ed5` docs(epic3): story 47 QA record, flick-scroll fix ledger and HANDOFF
- (this commit) docs(epic3): story 47 session run log

## Notes
- F168 (story 41 owner leg) is still OPEN; story 47 was started by owner instruction with F168 open. Owner legs W154 and F170 remain open.
- Three-lens review gate not yet run (Triage Log "(none yet)"); no `done` stamp.
- Ledgered observations: IME/text indices are code points vs UTF-16; the Project list's `ScrollOnDragMode::never` predates story 47, so manual line 27 was already wrong for that list (story 51/owner call).
- Next story: 48 (blocked on F168).

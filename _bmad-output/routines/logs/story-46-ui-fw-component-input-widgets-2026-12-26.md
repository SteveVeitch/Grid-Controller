# Run: Story 46 - ui/fw part 2: component tree, input and widgets - 2026-12-26

## Summary
Story 46 landed the own component tree, pointer/keyboard delivery, timers, posted work, TextEditor and Viewport in `ui/fw/`, plus the rewritten `Root` + `Root::Backend` on `Font::loadSystemFonts()`. Story 41's spike root was pinned as `SpikeRoot` (include/type-only edits) so its selftest stays runnable. 61 new cases in `tests/FwComponentTests.cpp` pin every D46-c delivery rule and AC2; the full Windows gate (ctest 4/4, core 503/569,364, UI 371/43,598) and the Android `assembleDebug` compile gate are green, and QA verified the ACs. Story 46 is in `review`; the three-lens review gate is still owed before any `done` stamp.

## Agents

### 🔧 build (primary)
**Tools used:** read (12×), edit (12×), shell (13×), write (11×), subagent (3×)
**Files changed:** `ui/fw/MouseEvent.h`, `ui/fw/Component.{h,cpp}`, `ui/fw/Timer.{h,cpp}`, `ui/fw/TextEditor.{h,cpp}`, `ui/fw/Viewport.{h,cpp}`, `ui/fw/Root.{h,cpp}`, `ui/fw/SpikeRoot.{h,cpp}` (renamed from Root/Root.cpp), `ui/fw/SpikeCard.{h,cpp}`, `ui/fw/Graphics.{h,cpp}`, `ui/CMakeLists.txt`, `tests/FwComponentTests.cpp`, `tests/CMakeLists.txt`, `shells/windows/Win32Host.cpp`, `shells/android/AndroidHost.cpp`, `_bmad-output/specs/spec-grid-controller/stories/46-ui-fw-component-input-widgets.md`, `_bmad-output/implementation-artifacts/sprint-status.yaml`, `_bmad-output/implementation-artifacts/deferred-work.md`, `_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/.memlog.md`, `_bmad-output/HANDOFF.md`
**Commands run:** `$env:CMAKE_BUILD_PARALLEL_LEVEL=2; .\build-windows.bat test`, `.\build\tests\gc_ui_tests.exe` (+ `-ts="story 45 fw canvas"`, `-ts="story 46 fw component"`), `.\build\tests\gc_core_tests.exe`, Windows `build-host-spike` configure/build + `--selftest`, `build-fold7.bat assembleDebug`, `git add`/`git commit`

#### Actions
- Planned story 46 through the `plan` subagent: exact `ui/fw/` API surface, delivery/paint/timer/focus semantics, Root/Backend shape, spike pinning choice and 61-case test plan.
- Wrote `MouseEvent.h`, `Component.{h,cpp}`, `Timer.{h,cpp}`, `TextEditor.{h,cpp}`, `Viewport.{h,cpp}` and the rewritten `Root.{h,cpp}`; added `Graphics::getClipBounds()`; connected the new sources in `gc_ui`.
- Pinned story 41's spike root as `SpikeRoot` (`git mv`, class rename, include/type-only edits in `SpikeCard`, `Win32Host`, `AndroidHost`); `gc_fw_spike` compiles no story-46 file and `GC_HOST_SPIKE` stays OFF by default.
- Fixed three test/behaviour issues found by the first gate run: default component visibility is hidden until `addAndMakeVisible`/`setVisible(true)` (Root makes its root component visible), the visibility-changed test setup and dirty-rect union expectation.
- Fixed the Android clang compile error (`Root::Options` default member initialiser used in a default argument) with an explicit `Options()` constructor; rebuilt `assembleDebug` green.
- Wrote the story Verification/Implementation Notes, `sprint-status` row (`review`), architecture memlog note, `deferred-work.md` story-46 entry and `HANDOFF.md` status/next-step updates; committed as `1c15079` (code+tests) and `abd7f7f` (records), both `[no-manual]`.

#### Narrative
There were no user-facing surface changes (no pane uses the framework yet, manual untouched), so every commit carries `[no-manual]` and the manual master was not edited. The plan's O1 opacity hint was implemented as a single-rect full-cover suppression (`ownPaintSuppressed`) rather than a multi-rect hole cut and ledgered. Story 41's spike was pinned rather than ported so the story-41 measurements stay runnable (selftest 6/6). QA noted one non-blocking observation: an empty-space pointer-down does not update double-click bookkeeping, so taps across an intervening empty down can still fire `mouseDoubleClick` - re-check when story 47 wires the panes.

### 📋 plan (plan)
**Tools used:** read/search (story, blueprint, ui/fw, panes' Component/Timer/TextEditor/Viewport usage, CMake, spike wiring, test conventions)
**Files changed:** none (returned a file-by-file blueprint)
**Commands run:** read-only inspection

#### Actions
- Produced the exact file-by-file blueprint for story 46: API signatures for MouseEvent/Component/Timer/TextEditor/Viewport/Root, delivery semantics, the five-method Backend + systemFont, test cases covering AC1/AC2 and the ledger list.
- Confirmed two toolkit behaviours from the pinned tree (mouseUp has no button pressed; double click follows the second up) and chose to pin the story-41 spike as `SpikeRoot`.

#### Narrative
Its blueprint drove the implementation and the test cases directly; the one deviation (O1 full-cover suppression) was recorded in the story notes and ledger.

### 🧪 tests (in-orchestrator, no separate bmad-test dispatch)
**Tools used:** write/edit (`FwComponentTests.cpp`, CMake), shell (build/ctest/test binaries)
**Files changed:** `tests/FwComponentTests.cpp`, `tests/CMakeLists.txt`
**Commands run:** `$env:CMAKE_BUILD_PARALLEL_LEVEL=2; .\build-windows.bat test`, suite filters on `gc_ui_tests`

#### Actions
- Wrote 61 cases in `TEST_SUITE ("story 46 fw component")`: tree/geometry, visibility/opacity, hit testing, capture/AC2, per-pointer streams (32-pointer cap), MouseEvent fields, double click, dirty rect/paint order/origins, timers, posted work, focus/keys/text input, TextEditor editing/touch/paint, Viewport range/thumb/wheel.
- Ran the full Windows gate to green: ctest 4/4, `gc_core_tests` 503/569,364, `gc_ui_tests` 371/43,598 (61 new / 338 assertions).

### ✅ bmad-qa (glm-5.3-flash)
**Tools used:** shell (git diff, test binaries, ctest), read, edit (HANDOFF), git commit
**Files changed:** `_bmad-output/HANDOFF.md`
**Commands run:** `git diff --name-only e2da470..HEAD -- ui docs/manual`, `.\build\tests\gc_ui_tests.exe` (+ suite filter), `.\build\tests\gc_core_tests.exe`, `ctest --test-dir build`

#### Actions
- Verified AC1-AC4 against `git diff e2da470..HEAD`, inspected both tests and implementation (Root capture/hit-test/paint walk, Component visibility/focus, Timer re-arm/reentrancy, TextEditor code-point caret/word select, Viewport thumb/wheel), confirmed no top-level `ui/*.h|cpp` or manual changes, confirmed the deviations ledger and `review` status.
- Appended the Story 46 QA bullet to `HANDOFF.md` and committed it as `c1ac3a0` (`[no-manual]`).

#### Narrative
QA found no blocking defect: AC1-AC4 PASS, manual untouched, all commits `[no-manual]`. One non-blocking observation (double-click bookkeeping not reset by an empty-space down) is recorded for story 47.

## Test Results
✅ ctest 4/4 passed (2026-12-26)
- `gc_core_tests`: 503 cases / 569,364 assertions passed (unchanged)
- `gc_ui_tests`: 371 cases / 43,598 assertions passed (265 existing + 45 story-45 + 61 new; suite filter `-ts="story 46 fw component"` = 61 / 338)
- `manual_source_check`: passed
- `shell_twin_parity_check`: passed
- `build-fold7.bat assembleDebug`: BUILD SUCCESSFUL on RFCY71NTX8Y
- Story-41 spike Windows `--selftest`: 6/6 pass

## Commits
- `1c15079` feat(epic3): story 46 - ui/fw component tree, input, timers, TextEditor, Viewport and Root [no-manual]
- `abd7f7f` docs(epic3): record story 46 implementation, verification and deviations [no-manual]
- `c1ac3a0` docs(epic3): story 46 QA record and HANDOFF [no-manual]
- (this commit) docs(epic3): story 46 session run log [no-manual]

## Notes
- Story 46 is `review`; the three-lens review gate is still owed before any `done` stamp.
- Next story: 47 (`ui-migration`) is gated on **F168** (story 41: 16 fingers, pinch, physical hinge fold, display move).
- Ledgered deviations: spike pinned as `SpikeRoot`; process-wide `TimerRegistry`; opaque clip = full-cover suppression; additive Component/Viewport/TextEditor API beyond blueprint 1.2; no `mouseMove`/`ListBox`/multi-line/shift-select; `Backend::post` callbacks dropped at shell shutdown.
- No manual change; `[no-manual]` on all commits.

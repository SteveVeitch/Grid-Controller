# Run: Story 45 - ui/fw part 1: canvas and text - 2026-12-26

## Summary
Story 45 landed the own drawing framework in `ui/fw/` (Colour, Geometry, Justification, Canvas, Image, TextCache, Font, Graphics) on the vendored stb_truetype, with the stb implementation moved into a one-TU `gc_stb_truetype` library shared with the story-41 spike card. 45 new pixel cases in `tests/FwCanvasTests.cpp` pass; the full Windows gate (ctest 4/4, core 503/569,364, UI 310/43,260) and the Android `assembleDebug` compile gate are green, and QA verified the ACs. Story 45 is in `review`; the three-lens review gate is still owed before any `done` stamp.

## Agents

### 🔧 build (primary)
**Tools used:** read (8×), edit (18×), shell (18×), write (14×), subagent (3×), skill (1×)
**Files changed:** `ui/fw/FwMacros.h`, `ui/fw/Colour.h`, `ui/fw/Geometry.h`, `ui/fw/Justification.h`, `ui/fw/Canvas.{h,cpp}`, `ui/fw/Image.h`, `ui/fw/TextCache.{h,cpp}`, `ui/fw/Font.{h,cpp}`, `ui/fw/Graphics.{h,cpp}`, `ui/fw/StbTruetype.cpp`, `ui/fw/SpikeCard.cpp`, `ui/fw/SpikeCanvas.h`, `ui/fw/PixelBuffer.h`, `ui/CMakeLists.txt`, `_bmad-output/specs/spec-grid-controller/stories/45-ui-fw-canvas-text.md`, `_bmad-output/implementation-artifacts/sprint-status.yaml`, `_bmad-output/implementation-artifacts/deferred-work.md`, `_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md`, `_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/.memlog.md`, `_bmad-output/HANDOFF.md`
**Commands run:** `cmake --build build --target gc_ui` (via a scratch bat with vcvars), `$env:CMAKE_BUILD_PARALLEL_LEVEL='2'; .\build-windows.bat test`, `.\build\tests\gc_core_tests.exe`, `.\build\tests\gc_ui_tests.exe`, `.\build-fold7.bat assembleDebug`, Windows `build-host-spike` configure/build + `--selftest`, `git add`/`git commit`

#### Actions
- Read the story file, Epic 3 blueprint sections 0.3/1.2/1.3/4, the story-41 `ui/fw/` sources and the CMake wiring; confirmed the stb_truetype stack row already existed from story 41.
- Wrote the `ui/fw/` framework: `Colour.h` (ARGB8888, `withAlpha`, `contrasting`), `Geometry.h` (`Point/Rect/LineSeg`), `Justification.h`, `Canvas.{h,cpp}` (clip stack, dirty rect, floor-division blend), `Image.h`, `TextCache.{h,cpp}` (8-bit glyph cache keyed by face/pixel height/codepoint), `Font.{h,cpp}` (injectable system-font loader, per-pair files, fallback chain in `loadReport`), `Graphics.{h,cpp}` (blueprint 1.2 surface, text layout/ellipsis/squeeze, AA lines, clip/save-restore, `setScaleFactor`/`setOrigin` for story 46).
- Added `ui/fw/StbTruetype.cpp` in a new one-TU `gc_stb_truetype` library linked by `gc_ui` and the spike card; removed the `STB_TRUETYPE_IMPLEMENTATION` define from `SpikeCard.cpp`; wired `ui/CMakeLists.txt` with the stb external-include flags.
- Fixed two compile issues found in the first `gc_ui` build: renamed `Image`'s backing member (collided with the `canvas()` accessor) and an over-broad header regex replace.
- Committed the code in three `[no-manual]` commits (`81a3a94`, `b42de8e`, `a35413b`), ran the full gate (incremental rebuild after a test-comment tweak), ran the Android `assembleDebug` gate on RFCY71NTX8Y and the Windows spike selftest (6/6, scratch dir deleted).
- Wrote the story Verification/Implementation Notes, `sprint-status` row (`review`), spine stack row, architecture memlog note, `deferred-work.md` entry and `HANDOFF.md` status/next-step updates; committed as `08b7327` (`[no-manual]`).

#### Narrative
There were no user-facing surface changes (panes untouched, manual untouched), so every commit carries `[no-manual]` and the manual master was not edited. The one file beyond the frozen D45-a list (`StbTruetype.cpp`) was necessary because the Android spike build links `gc_ui` and `gc_fw_spike` into one shared library, which would duplicate the stb symbols; it is ledgered in `deferred-work.md` along with the other implementation deviations. The rendering semantics the panes depend on (blend formula, float-rect rounding, AA lines, text box layout, ellipsis and squeeze, font fallback) were pinned in code and matched by the new tests.

### 📋 plan (plan)
**Tools used:** read/search (repo discovery across story file, blueprint, ui/fw, shells' systemFont, core/base String, CMake, tests), write (final blueprint only)
**Files changed:** none (returned a file-by-file blueprint)
**Commands run:** read-only inspection

#### Actions
- Produced the exact file-by-file blueprint for story 45: file list, API shapes, pinned rendering semantics, font load/fallback policy, test plan (45 cases), gate commands/counts, deviations to ledger and risks.
- Identified five facts the story file did not state (stb implementation must move out of the spike card, test font helper needed, `SpikeCanvas` stays, `contrasting` one-arg usage, ARGB8888 not ARGB8880).

#### Narrative
The plan subagent (glm-5.4-high) froze the implementation surface and semantics before coding. Its blueprint drove the implementation and the test prompt directly.

### 🧪 bmad-test (hy4-flash)
**Tools used:** write/edit (tests + CMake), shell (build/ctest/test binaries)
**Files changed:** `tests/FwTestFonts.h`, `tests/FwTestFonts.cpp`, `tests/FwCanvasTests.cpp`, `tests/CMakeLists.txt`
**Commands run:** `$env:CMAKE_BUILD_PARALLEL_LEVEL='2'; .\build-windows.bat test`, `.\build\tests\gc_ui_tests.exe -ts="story 45 fw canvas"`, `-tse="story 45 fw canvas"`

#### Actions
- Wrote the Windows GDI `GetFontData` test-font helper (Verdana / Verdana Bold / Lucida Console) and 45 pixel cases in `TEST_SUITE ("story 45 fw canvas")`; added them to `gc_ui_tests` with `gdi32` on WIN32.
- Ran the full Windows gate: ctest 4/4, `gc_core_tests` 503/569,364, `gc_ui_tests` 310/43,260, `manual_source_check` + `shell_twin_parity_check` green.

#### Narrative
All tests passed first run with no implementation bugs found; the agent flagged two prompt-wording clarifications (opaque-black blend result `0xFF808080` vs transparent `0x80808080`; `pixelHeightForFont` rounds half up so 12.2 -> 12 and 12.6 -> 13, pinned via 12.2==12.4 and 12.6==12.9). The 265 pre-existing UI cases are unchanged.

### ✅ bmad-qa (glm-5.3-flash)
**Tools used:** shell (git diff, rg, test binaries, ctest), read, edit (HANDOFF), git commit
**Files changed:** `_bmad-output/HANDOFF.md`
**Commands run:** `git diff --name-only 740c265..HEAD -- ui`, `.\build\tests\gc_ui_tests.exe -tse="story 45 fw canvas"`, full `gc_ui_tests.exe`, `ctest --test-dir build`

#### Actions
- Verified AC1-AC4 against `git diff 740c265..HEAD`, spot-checked the pixel assertions, confirmed no `ui/*.h|cpp` or manual changes, confirmed the deviations ledger and the `review` status.
- Appended the Story 45 QA bullet to `HANDOFF.md` and committed it as `a0b7f0e` (`[no-manual]`).

#### Narrative
QA found no defect: AC1-AC4 PASS, manual untouched, all commits `[no-manual]`, three-lens review gate still owed so story 45 stays `review`.

## Test Results
✅ ctest 4/4 passed (2026-12-26)
- `gc_core_tests`: 503 cases / 569,364 assertions passed (unchanged)
- `gc_ui_tests`: 310 cases / 43,260 assertions passed (265 existing + 45 new; suite filter `-ts="story 45 fw canvas"` = 45 / 28,717)
- `manual_source_check`: passed
- `shell_twin_parity_check`: passed
- `build-fold7.bat assembleDebug`: BUILD SUCCESSFUL on RFCY71NTX8Y
- Story-41 spike Windows `--selftest`: 6/6 pass

## Commits
- `81a3a94` feat(epic3): story 45 - ui/fw Colour/Geometry/Justification/Canvas/Image + stb TU [no-manual]
- `b42de8e` feat(epic3): story 45 - Font/TextCache/Graphics on stb_truetype [no-manual]
- `a35413b` test(epic3): story 45 - FwCanvasTests pixel cases and Windows test-font helper [no-manual]
- `08b7327` docs(epic3): record story 45 implementation, verification and stack row [no-manual]
- `a0b7f0e` docs(epic3): story 45 QA record and HANDOFF [no-manual]

## Notes
- Story 45 is `review`; the three-lens review gate is still owed before any `done` stamp.
- Next story: 46 (`ui/fw` part 2: Component tree, input, widgets) - it will rewire `Root` to `Font::loadSystemFonts()` and needs fonts installed in `gc_ui_tests` (reuse `tests/FwTestFonts`).
- Ledgered deviations: `StbTruetype.cpp`/`gc_stb_truetype` (one file beyond D45-a), `drawFittedText` clamps maxLines to 1, kern-table-only kerning (Android Roboto has none), Android sans-bold resolves to regular Roboto, `FontFileLoader` descriptor out-param.
- No manual change; `[no-manual]` on all commits.

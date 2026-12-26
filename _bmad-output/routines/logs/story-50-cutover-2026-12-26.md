# Run: Story 50 cutover (delete the toolkit, records, MIT licence) — 2026-12-26

## Summary
Story 50 (Epic 3 P4) was planned, implemented, built and verified end-to-end. The old toolkit is gone from every build file and the test tree, `no_juce_check` is a passing ctest (5/5), the licence is MIT with matching `THIRD-PARTY-NOTICES.md`, and all records (spine, memlogs, `SPEC.md` re-derive, README, epics, HANDOFF, deferred-work) were updated. A fresh detached worktree with an empty fetch directory configured, built and passed ctest 5/5 fetching only doctest (AC2 machine evidence); AC4 (F171) remains open on the Fold7. Story 50 is in `review`, three-lens gate not yet run.

## Agents

### 🔧 build (primary)
**Tools used:** read (8×), grep/glob (4×), edit (25×), shell (20×), write (5×), skill (2×), subagent (1×)
**Files changed:** `tests/TestSupport.h`, `tests/*.cpp` (12 files), `CMakeLists.txt`, `ui/CMakeLists.txt`, `tests/CMakeLists.txt`, `shells/android/CMakeLists.txt`, `scripts/no_juce_check.py` (new), `LICENSE`, `THIRD-PARTY-NOTICES.md` (new), `README.md`, `.gitattributes`, `tests/fixtures/epic3/README.md`, `tests/fixtures/epic3/json/vars-indented.json`, `tests/fixtures/epic3/json/container-pushes-indented.json` (deleted `ToolkitTextBridge.h`, `tests/tools/CaptureTool.cpp`), `_bmad-output/planning-artifacts/architecture/.../ARCHITECTURE-SPINE.md`, architecture/spec `.memlog.md`, `_bmad-output/specs/spec-grid-controller/SPEC.md`, `_bmad-output/planning-artifacts/epics/epic-1.md`, `_bmad-output/specs/spec-grid-controller/stories/50-cutover.md`, `_bmad-output/implementation-artifacts/sprint-status.yaml`, `_bmad-output/implementation-artifacts/deferred-work.md`, `_bmad-output/HANDOFF.md`
**Commands run:** `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`) ×3, `gc_core_tests.exe`, `gc_ui_tests.exe`, `python scripts/no_juce_check.py --self-test`, `python scripts/no_juce_check.py --root .`, fresh worktree configure/build/ctest (`%TEMP%\gc-w155`), `build-fold7.bat assembleDebug`, `uv run _bmad/scripts/memlog.py append` ×4, git commits

#### Actions
- Read the frozen story and Epic 3 blueprint; delegated the file-by-file plan to the `plan` subagent.
- Rewrote 12 test files + `tests/TestSupport.h` off toolkit types via a one-off Python pass and hand edits (new `gc::testsupport::TestFile`, `std::mt19937`, atomic suffix counter, `loadFileAsData`/`overwriteWithBytes`).
- Removed the toolkit fetch/defines/module loops from root CMake, dropped `gc_toolkit_bridge` and `gc_capture_epic3`, deleted `ToolkitTextBridge.h` and `tests/tools/CaptureTool.cpp`, bumped Android CMake floor to 3.28.
- Wrote `scripts/no_juce_check.py` (scan set, pruning, self-test) and registered ctest `no_juce_check`.
- Replaced `LICENSE` with MIT, wrote `THIRD-PARTY-NOTICES.md`, updated README and fixtures README.
- Updated spine, epics, memlogs (arch 72, spec 161-163), re-derived `SPEC.md`; updated story file, sprint-status, deferred-work, HANDOFF.
- Ran fresh-worktree AC2 evidence; fixed two fresh-clone issues it surfaced (manual master `eol=lf`, CRLF indented JSON fixtures); ran Android `assembleDebug` gate.

#### Narrative
The blueprint's key finding was that the test tree was the real work (13 files still used toolkit types), so the first commit moved all test fixtures onto a test-only `TestFile` helper with the full gate still 4/4 before the toolkit was unlinked. The fresh-clone AC2 run exposed two pre-existing checkout issues on Windows (`core.autocrlf=true`): the manual master became CRLF and `generate_manual.py` failed on 0x0d, and the two indented JSON fixtures were committed LF while `gc::Json` emits CRLF, failing 3 cases; both were fixed in small `[no-manual]` commits and the fresh worktree then passed 5/5 with only doctest fetched. The device was screen-off/locked, so AC4 F171 stays open with the compile gate green.

## Test Results
✅ `build-windows.bat test` ctest 5/5 — `gc_core_tests` 509 cases / 569,454 assertions; `gc_ui_tests` 390 cases / 43,813 assertions; `manual_source_check` passed; `shell_twin_parity_check` passed; `no_juce_check` passed (325 files). Fresh worktree at `d369c12`: 5/5 (same counts), `.fetch` only `doctest-{build,src,subbuild}`. Android `build-fold7.bat assembleDebug`: BUILD SUCCESSFUL (26 s). `no_juce_check --self-test`: PASS. Goldens `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa` unchanged (asserted in passing suite). Manual master untouched.

## Commits
- `ee8bde6` test(epic3): story 50 - test fixtures off the toolkit types [no-manual]
- `9eace49` build(epic3): story 50 - delete the toolkit from CMake, the bridge header and the story-40 capture tool [no-manual]
- `1e694a5` docs(epic3): story 50 - MIT licence, THIRD-PARTY-NOTICES.md, README, no_juce_check ctest [no-manual]
- `cd06d60` build(epic3): story 50 - keep the manual master LF on checkout for fresh-clone builds [no-manual]
- `d369c12` test(epic3): story 50 - commit the CRLF JSON fixtures the writer emits (fresh-clone fix) [no-manual]
- records commit (story 50 file, sprint-status, HANDOFF, deferred-work, spine/memlogs/SPEC/epic-1)

## Notes
- Story 50 is in `review`; the three-lens review gate is still owed (Triage Log "(none yet)").
- Owner legs OPEN: W155 (fresh-clone leg; machine evidence recorded) and F171 (Fold7 release build, three acceptance runs 0 underruns each, ARM64 `engine_tests` + `appfs_adapter_tests`, 24-bit export null vs Windows, relink 0 missing — device was screen-off/locked this session).
- Ledgered: `ui/fw/Spike*`/`gc_fw_spike`/`GC_HOST_SPIKE` and the duplicate Windows option were left in place (story's ui/ shells/ not-touched list; candidate story 51); the test-tree scope deviation; stale memlog ids; `no_juce_check` build-dir pruning.
- Device unchanged (still the story-49 debug APK); release rebuild before hand-off.

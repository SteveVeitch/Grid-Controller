---
title: 'Story 50 - Cutover: delete the toolkit, fix the records and the licence'
type: 'refactor'
created: '2026-12-25'
status: 'review'
route: 'dispatch'
baseline_commit: e944b89
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-3-blueprint.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/HANDOFF.md'
---

# Story 50 - Cutover: delete the toolkit, fix the records and the licence

## Intent (frozen)

As the owner, I want the old toolkit gone from the build and every record
to describe the project as it now is, so the source can be shared under a
permissive licence with nothing left that contradicts it.

Epic 3 phase P4 (blueprint section 2). Depends on stories 48 and 49.
`[no-manual]`.

## Decisions (frozen)

- **D50-a:** delete from the root and Android `CMakeLists.txt`: the
  toolkit fetch, `JUCE_*` cache variables, the module header treatments,
  the module-source loops and `juce_recommended_config_flags`. The build
  floor is CMake 3.28 (already the root's `cmake_minimum_required`).
- **D50-b:** new ctest `no_juce_check` (`scripts/no_juce_check.py`): fails
  if `juce` (any case) appears in `core/`, `ui/`, `shells/`, `tests/`,
  `scripts/`, any `CMakeLists.txt`, `build-*.bat`, `README.md`,
  `THIRD-PARTY-NOTICES.md` or `LICENSE`.
- **D50-c:** records: ARCHITECTURE-SPINE stack table (the new rows; the
  old toolkit row removed; "WASAPI exclusive via" the own port), AD-1
  ("the shared UI tree in `ui/`"), AD-12 (the reactivation note without
  the toolkit name), AD-14 ("shared, no store"), the build row, the
  structural seed comment, the deferred MP3 note; architecture memlog
  decision 62 and spec memlog decision 158 plus the `ui-framework.md`
  section 3 wording and a `bmad-spec` re-derive; `README.md` lines 16, 97,
  99, 208; `epic-1.md` and `epic-2.md` keep their historical mentions and
  each gain one line pointing at `epic-3.md`.
- **D50-d:** `LICENSE` changes from GNU GPL v3 to MIT - Q-i answered 2026-12-25,
  copyright line `Copyright (c) 2026 Steve Veitch`. New
  `THIRD-PARTY-NOTICES.md` lists doctest, minimp3, miniz and stb_truetype
  with their licences and versions.
- **D50-e:** the story-40 capture tool is deleted; the fixtures stay.

## Scope (file by file)

- `CMakeLists.txt`, `shells/android/CMakeLists.txt`, `core/CMakeLists.txt`,
  `ui/CMakeLists.txt`, `shells/windows/CMakeLists.txt`, `tests/CMakeLists.txt`.
- New `scripts/no_juce_check.py`; `tests/CMakeLists.txt` registers it.
- `README.md`, `LICENSE`, new `THIRD-PARTY-NOTICES.md`.
- `_bmad-output/planning-artifacts/architecture/.../ARCHITECTURE-SPINE.md`
  and its `.memlog.md`; `_bmad-output/specs/spec-grid-controller/.memlog.md`,
  `ui-framework.md`, then `SPEC.md` by re-derive.
- Deleted `tests/tools/` capture target (or its case).
- `HANDOFF.md`: the architecture line, the build facts, the next free ids.

## Acceptance criteria

- AC1: `no_juce_check` passes and ctest is 5/5; case counts not lower;
  goldens unchanged.
- AC2: A fresh clone configures and builds from an empty build directory
  and an empty fetch cache (W155): nothing of the old toolkit is fetched.
- AC3: The stack table lists every dependency with its version and
  licence, and `THIRD-PARTY-NOTICES.md` matches it.
- AC4: F171 on the Fold7: three acceptance runs with 0 underruns each, the
  ARM64 `engine_tests` and `appfs_adapter_tests` runs, a 24-bit export
  that nulls against the Windows export, relink 0 missing.

## What is NOT touched

`core/`, `ui/`, `shells/` source, the manual, user-visible behaviour.

## Implementation Notes

Implemented 2026-12-26 (commits `ee8bde6`, `9eace49`, `1e694a5`, `cd06d60`, `d369c12` plus the records commit; all `[no-manual]`).

- **Tests off the toolkit types (scope deviation, unavoidable under D50-b):** 13 test files changed (`TestSupport.h`, `CoreTests`, `PackImporterTests`, `StepPresetTests`, `StepLengthTests`, `ProjectTests`, `LibraryTests`, `EngineTests`, `ExportTests`, `PatternFileTests`, `AcceptanceScenarioTests`, `ShellOrchestrationTests`, `EngineSanitizerTests`). New test-only `gc::testsupport::TestFile` in `tests/TestSupport.h` (std::filesystem file verbs over a `gc::String`, lexical joining through `gc::Path`, no implicit conversion so every missed site was a compile error). `juce::Random` replaced by `std::mt19937` (CoreTests) and a static `std::atomic<int>` counter (PackImporterTests); `juce::MemoryBlock`/`juce::FileOutputStream` replaced by `TestFile::loadFileAsData`/`overwriteWithBytes`; comments naming the old toolkit in tests reworded.
- **Build files:** root `CMakeLists.txt` drops the toolkit fetch, cache variables, module header treatments, module `-isystem` and `SYSTEM` loop, and the non-MSVC module-source `-w` loop (doctest fetch + external include kept). `ui/CMakeLists.txt` drops `gc_toolkit_bridge`. `tests/CMakeLists.txt` drops `gc_toolkit_bridge` + `juce::juce_core` from both test link lists and deletes the `gc_capture_epic3` target; the repo-root include stays for `shells/common/ShellFiles.h`. `shells/android/CMakeLists.txt` floor 3.26 -> 3.28. `ToolkitTextBridge.h` and `tests/tools/CaptureTool.cpp` deleted; the story-40 fixtures stay.
- **`no_juce_check` (D50-b):** `scripts/no_juce_check.py` (stdlib only, `--root`, `--self-test`, `--verbose`) scans `core/`, `ui/`, `shells/`, `tests/`, `scripts/`, every `CMakeLists.txt` and `build-*.bat`, `README.md`, `THIRD-PARTY-NOTICES.md`, `LICENSE`; prunes build/vcs/gradle/cache dirs; excludes itself; strips the permitted `no_juce_check` token before matching case-insensitively. Registered as ctest 5 in `tests/CMakeLists.txt`; `--self-test` PASS.
- **Licence and notices (D50-d):** `LICENSE` is MIT (`Copyright (c) 2026 Steve Veitch`). New `THIRD-PARTY-NOTICES.md` lists doctest 2.4.12 (MIT), minimp3 (CC0-1.0), miniz 3.1.2 (MIT) and stb_truetype v1.28 (MIT or public domain, dual) with versions, commits, locations and licence texts, plus the build/test tool rows; matches the spine stack table (stb_truetype row corrected from "MIT-0" to "MIT or public domain, at the user's choice").
- **README:** lines 16, 97, 99, 208 updated; `tests/fixtures/epic3/README.md` regenerated in the past tense (capture tool deleted).
- **Records (D50-c):** spine lines 30 (AD-1 "the shared UI tree in `ui/`"), 96 (AD-12 device-reactivation note without the toolkit name), 202 (stack row: former toolkit removed in Epic 3), 206 (stb licence wording), 239 (structural seed), 273 (UI toolkit internals resolved), 276 (MP3 decoder note -> minimp3). Architecture memlog decision 72 appended. Spec memlog 161 (cutover decision) + self-validate pass 1/2 events appended; `SPEC.md` re-derived (dependency constraint past tense). `ui-framework.md` was already toolkit-neutral (spec memlog 163, story-45/47 edits) - no edit needed. `epic-1.md` gained its pointer line to `epic-3.md` at the overview; `epic-2.md` already had one (line 245).
- **Fresh-clone fixes surfaced by AC2 (W155 machine run):** (1) `.gitattributes` now pins `docs/manual/GridController-User-Manual.md text eol=lf` - with `core.autocrlf=true` a fresh checkout produced CRLF in the manual master and `generate_manual.py` failed on the 0x0d byte. (2) The two indented JSON fixtures (`json/vars-indented.json`, `json/container-pushes-indented.json`) were committed LF while `gc::Json` writes CRLF, so a fresh checkout failed 3 `gc_core_tests` cases; their committed bytes are now the CRLF the writer emits (matches the existing `tests/fixtures/epic3/.gitattributes` `* -text`). Both fixes are `[no-manual]`.

### Deviations / open observations

- Test files changed beyond the frozen scope list (F1 in planning): unavoidable for D50-b/AC1 - see above.
- `ui/fw/Spike*`, `gc_fw_spike`, `GC_HOST_SPIKE` and `shells/windows/CMakeLists.txt`'s duplicate option were NOT retired (the story's "What is NOT touched" lists `ui/` and `shells/` source); nothing uses them and they contain no toolkit token. Candidate for story 51.
- Memlog ids in the frozen decisions were stale (architecture decision 62 / spec 158): appended at the tail (architecture 72, spec 161-163); the ui-framework mention (158 in the old numbering, entry 160 counting the header) was already done.
- `no_juce_check` emits false positives on local `build-asan/`-style trees unless pruned; the script prunes any `build*`/`cmake-build-*`/`out`/`bin`/`obj`/`dist`/`captures`/`.vs`/`.cxx`/`__pycache__` directory.
- AC4 device leg F171 was NOT run: the attached Fold7 was screen-off/locked and the release build + three acceptance runs + 24-bit export null + relink need the owner's unlock and time. `build-fold7.bat assembleDebug` compile gate was re-run green after deleting `shells/android/app/.cxx` (BUILD SUCCESSFUL, 26 s). Device still carries the story-49 debug APK; W155 and F171 stay OPEN for the owner.

## Verification

- Windows gate 2026-12-26 (`build-windows.bat test`, `CMAKE_BUILD_PARALLEL_LEVEL=2`, at `d369c12`): ctest **5/5** (gc_core_tests, gc_ui_tests, manual_source_check, shell_twin_parity_check, no_juce_check); `gc_core_tests` **509 cases / 569,454 assertions**; `gc_ui_tests` **390 cases / 43,813 assertions** (counts unchanged); goldens `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa` asserted inside the passing suite; manual master byte-identical to baseline (`git diff` over the story range empty).
- `python scripts/no_juce_check.py --self-test` PASS; `python scripts/no_juce_check.py --root .` PASS - 325 files scanned, no toolkit mentions.
- **AC2 machine evidence (W155):** fresh detached worktree of `d369c12` at `%TEMP%\gc-w155`, configured with `-G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_BASE_DIR=<wt>\.fetch` (empty dir), built 208 targets, ctest **5/5** (gc_core_tests 509/569,454; gc_ui_tests 390/43,813; manual/twin/no_juce green); `.fetch` contained only `doctest-{build,src,subbuild}` - nothing else fetched. Re-run at HEAD `2bbb263` after the records/QA commits: fresh worktree, empty fetch dir, 208 targets built, ctest **5/5**, `.fetch` only `doctest-{build,src,subbuild}`.
- Android compile gate: `shells/android/app/.cxx` deleted, `build-fold7.bat assembleDebug` -> BUILD SUCCESSFUL in 26 s.
- Goldens/container: container stays v12; no user-facing change (manual untouched).

## Acceptance criteria record

- **AC1: PASS** - `no_juce_check` passes, ctest 5/5, case counts unchanged, goldens asserted.
- **AC2: PASS (machine evidence; W155 owner leg OPEN)** - fresh worktree + empty fetch dir configures, builds and passes 5/5; only doctest fetched.
- **AC3: PASS** - stack table lists every dependency with version + licence; `THIRD-PARTY-NOTICES.md` matches it (doctest 2.4.12 MIT, minimp3 CC0-1.0, miniz 3.1.2 MIT, stb_truetype v1.28 MIT/public domain; former toolkit row removed).
- **AC4: OPEN (F171 owner leg)** - needs the Fold7 release build, three acceptance runs (0 underruns each), ARM64 `engine_tests` + `appfs_adapter_tests`, 24-bit export null against the Windows export and relink 0 missing; not run this session (device locked). Compile gate green.

## QA record (2026-12-26, `c91d1f5` + fresh run at `2bbb263`)

- **AC1 PASS:** ctest 5/5 (re-run), `gc_core_tests` 509/569,454, `gc_ui_tests` 390/43,813, goldens asserted, `no_juce_check --self-test` and root scan PASS (325 files); `rg -i juce core ui shells tests scripts` empty outside the permitted `no_juce_check` spelling.
- **AC2 PASS on machine evidence; W155 owner leg OPEN:** fresh detached worktree at `d369c12` (and re-run at HEAD `2bbb263`) built 208 targets and passed 5/5 with only `doctest-*` fetched; `.gitattributes` manual `text eol=lf` and CRLF indented JSON fixtures verified via `git cat-file`.
- **AC3 PASS:** spine stack rows 201-206 and `THIRD-PARTY-NOTICES.md` agree (doctest 2.4.12 MIT, minimp3 CC0-1.0, miniz 3.1.2 MIT, stb_truetype v1.28 MIT or public domain); old toolkit row removed; `LICENSE` MIT `Copyright (c) 2026 Steve Veitch`.
- **AC4 OPEN:** F171 not run (device locked); `build-fold7.bat assembleDebug` green recorded by dev.
- **Manual currency:** `docs/manual` diff empty across `9551c07..2bbb263`; all commits `[no-manual]`; no user-facing behaviour changed.
- **Records:** D50-c/D50-e verified (spine, arch memlog 72, spec memlog 161-163 and `SPEC.md` re-derive, epic-1 pointer, capture tool + `ToolkitTextBridge.h` deleted with fixtures kept, `TestFile` rewrite, deferred-work story-50 entry, sprint-status, Triage Log "(none yet)").
- Non-blocking: each indented JSON fixture has a single trailing LF among its CRLF lines (the gate passes on these bytes; `stripOneTrailingNewline` removes it); Spike residue ledgered for story 51; three-lens review gate still owed - no `done` stamp.

## Review Triage Log

- (none yet)

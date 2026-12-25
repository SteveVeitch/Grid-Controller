---
title: 'Story 50 - Cutover: delete the toolkit, fix the records and the licence'
type: 'refactor'
created: '2026-12-25'
status: 'backlog'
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
- **D50-d:** `LICENSE` changes from GNU GPL v3 to the licence the owner
  names in Q-i (default MIT, with the owner's name and year). New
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

## Verification

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` (ctest 5/5).
- `build-fold7.bat release` with a device attached, then
  `scripts/run-fold7-acceptance.ps1`.

## Risks

- Owner call Q-i unanswered: the `LICENSE` edit waits for the answer; the
  rest of the story does not.

## Review Triage Log

- (none yet)

---
title: 'Story 26 - God-file split: DocCommands by domain and Engine::applyCommand handlers'
type: 'refactor'
created: '2026-12-24'
status: 'done'
route: 'dispatch'
baseline_commit: 6c09f10
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-1-retro-2026-12-21.md'
  - '{project-root}/_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

# Story 26 - God-file split: DocCommands by domain and Engine::applyCommand handlers

## Intent (frozen)

As the owner, I want the two god-files the retro measured (A11: `DocCommands.h`
~6,052 lines including the 1,628-line record factory; `Engine::applyCommand`
749 lines / 29 cases) split into per-domain units, and the duplicated constants,
`divFloor`, step comparator and raw hex colours put in one home each, so that
the next command, effect or engine change touches a small file instead of a
6,000-line one.

Pure mechanical restructuring: zero behaviour change, no container-format
change, no command/record/factory semantic change, every validator rule and
refusal text identical, every golden identical. Raised from the Epic 1
retrospective of 2026-12-21 (A11, F12/F13). Blueprint:
`_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md`
section 2 (story 26.1-26.5). No user-facing change; every commit carries
`[no-manual]`.

## Decisions (frozen)

- **D1 Move, never rewrite.** Every body moved verbatim; the only edits are
  includes, deleted definitions replaced by the one helper, and compiler
  hygiene (`juce::ignoreUnused` for the two payload-less handlers and the
  single-op factory rebuilders). Where a `break;` inside an `applyCommand` case
  exits the switch it became `return;`; the 12 `break;` statements inside loops
  (7 cases) stayed `break;` (a scope-aware token walk decided each one).
- **D2 One entry point.** `DocCommands.h` stays the umbrella (every existing
  `#include "undo/DocCommands.h"` keeps working); the 30 command classes live in
  ten per-domain headers; the factory is `DocCommandFactory.{h,cpp}` with the
  31-row op table.
- **D3 One home for helpers.** `kMinPersistedTempoMilliBpm` in `Constants.h`;
  `gc::core::divFloor` in `core/MathOps.h`; `stepOrderLess` /
  `sortStepsCanonical` in `core/project/PatternStepOrder.h`; engine-internal
  helpers shared by Engine.cpp/EngineApply.cpp in `core/engine/EngineInternal.h`.
- **D4 Colours.** Raw hex literals map to the existing `PadUiColours` tokens or
  equal-ARGB alpha variants; `AssignPane.h` stays the token source.

## Scope

- 26.1 `Constants.h` (+ `kMinPersistedTempoMilliBpm`), `core/MathOps.h`,
  `core/project/PatternStepOrder.h`; one helper used in DocCommands,
  Transport, Sequencer, StepPresets; two `CoreTests` cases.
- 26.2 `core/undo/DocCommands{Support,Transport,Pattern,Record,Mixer,Track,Library,Program,Clip,Region}.h`;
  `DocCommands.h` umbrella; `core/CMakeLists.txt`.
- 26.3 `core/undo/DocCommandFactory.{h,cpp}`; two `ProjectTests` cases.
- 26.4 `core/engine/EngineInternal.h`, `core/engine/EngineApply.cpp`, 29
  handler declarations in `Engine.h`, `applyCommand` dispatcher in `Engine.cpp`.
- 26.5 raw hex colours in `ui/{LibraryPane,Mixer,ProgramEditor,SampleEditor,ArrangeTimeline}.cpp`
  and `ui/SessionGrid.h`; one `PadGridTests` case.

## Acceptance criteria

- AC1: `gc_core_tests` and `gc_ui_tests` pass with only the new helper/table/
  colour cases added; golden `affb3e0eddf2a747` and both export goldens
  unchanged; `manual_source_check` and `shell_twin_parity_check` pass (ctest
  4/4); `build-fold7.bat` (assembleDebug) green.
- AC2: `DocCommands.h` is a small umbrella; the factory is table-driven with 31
  unique ops; `Engine::applyCommand` is a switch over 29 handlers.
- AC3: No duplicated `divFloor`, step comparator, unit-range constant or raw
  colour literal remains outside its one home (a grep proves it).

## Implementation Notes

- 26.1: `kMinPan`/`kMaxPan` already existed in `Constants.h` - the DocCommands
  copies were shadowed and are deleted. `kMinLevelPercent`/`kMaxLevelPercent`
  became `kMinLevel`/`kMaxLevel`; `kMinTempoMilliBpm` became
  `kMinPersistedTempoMilliBpm`. `divFloor` bodies were byte-identical; one
  `gc::core::divFloor` now serves Transport, Sequencer and QuantiseCommand.
- 26.2: ten headers in `core/undo/`; the factory stayed in `DocCommands.h` for
  this commit so the diff was a pure move.
- 26.3: 25 `detail::rebuild*Record` functions; 6 of them serve two ops
  (`addTrack`/`removeTrack`, `addAsset`/`removeAsset`, `setPatternLength`/
  `setSwing`, `setCountInBars`/`setQuantiseStrength`, `addClip`/`removeClip`,
  `addRegion`/`removeRegion`); `setPadAssignment` (the legacy op) is its own
  row preserving the original single-op branch. `juce::ignoreUnused (op)` was
  added to each function (MSVC C4100).
- 26.4: `applyCommand` keeps the original case order. The loop-break walker
  kept 12 breaks in 7 cases (`clipStateSet`, `padProgramPreviewSet`,
  `mixerPreviewSet`, `trackMuteSet`, `trackSoloSet`, `mixerSendPreviewSet`,
  `insertPreviewSet`); a blind break-to-return conversion was caught by the
  engine tests and fixed by the walker before the commit. `applyUndoDocCommand`
  and `applyRedoDocCommand` carry `juce::ignoreUnused (command)`.
- 26.5: 19 literals replaced across 5 .cpp files and SessionGrid.h; the
  `AssignPane.h` token definitions are untouched.

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 -
  `gc_core_tests` **369 cases / 564,614 assertions**, `gc_ui_tests` **169 /
  7,032**, `manual_source_check` passed, `shell_twin_parity_check` passed.
- Golden `affb3e0eddf2a747` (29,184 samples) and both export goldens
  (`0x87a86aeb5a008909`, `0x1e4528859f1d50fa`) unchanged.
- Android compile gate: `build-fold7.bat` (assembleDebug) green after the core
  and ui commits. No device leg (no Fold7 attached) - owner-owed: install and
  touch the app to confirm nothing audible/visible changed.
- No new behaviour exists to test: the evidence is the unchanged test counts
  plus the new helper/table/colour pins.

## Review Triage Log

- 2026-12-24 three-lens review (heads `2c49f39`..`3834d0f`), diff reviewed:
  - **REV-1 (HIGH) - fixed before commit:** the 26.4 extraction converted every
    `break;` to `return;`, including loop breaks inside seven cases; the
    track-mute handler then returned before `applyTrackFlagsToDesired()` and the
    engine tests caught it. A scope-aware token walker preserved the 12 loop
    breaks; re-run green with the golden unchanged.
  - **REV-2 (MEDIUM) - fixed:** MSVC C4100 (`/W4 /WX`) on unreferenced `op`
    (factory rebuilders) and `command` (undo/redo handlers) -
    `juce::ignoreUnused` added.
  - **REV-3 (LOW) - accepted:** the split's header includes are broader than
    strictly needed per domain (each includes UndoCommand.h's set); harmless,
    and every header compiles standalone.
  - **REV-4 (INFO):** `ProgramPatch` stayed in `DocCommandsLibrary.h` next to
    `RemoveAssetCommand` (its only consumer) instead of the Program header -
    cleaner contiguous move; recorded in the ledger include map.
  - **REV-5 (INFO):** no behaviour change; the three goldens and the full test
    counts are the verification.
  - Gate line: ctest 4/4 green, core 369/564,614, UI 169/7,032, goldens
    unchanged, Android compile green.

- 2026-12-24 QA (verification pass, head e165421; no code changed): PASS. Behaviour check: every one of the 567 distinct string literals in git show bcb1034:core/undo/DocCommands.h is present in the new core/undo, core/engine and core/project sources (0 missing), so no refusal or validator text changed. Core diff confined to stories 26 and 28.1 (ProjectController.* is 28.1; Transport/Sequencer/StepPresets are divFloor/sortStepsCanonical substitutions only, verified). kCurrentFormatVersion = 12 (core/project/ProjectDoc.h:187). Test claims present: CoreTests divFloor + stepOrderLess helper cases; ProjectTests factory table cases (31 ops, unknown-op refusal); PadGridTests colour-token case. Findings: (LOW, fixed) frontmatter read 'in-progress' - set to done. Gate figures are the ones recorded at HEAD e165421 (HANDOFF + sprint-status): gc_core_tests 371 / 564,644, gc_ui_tests 194 / 7,508, ctest 4/4 (manual_source_check and shell_twin_parity_check passed). This QA pass did NOT re-run ctest; it re-ran shell_twin_parity.py (+ --self-test) and generate_manual.py, both green.

---
title: 'Story 39 - Pattern file: save and load (UI and shells)'
type: 'feature'
created: '2026-12-24'
status: 'review'
route: 'dispatch'
baseline_commit: 5111574
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-2-blueprint.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/docs/manual/README.md'
  - '{project-root}/docs/manual/GridController-User-Manual.md'
---

# Story 39 - Pattern file: save and load (UI and shells)

## Intent (frozen)

As the owner, I want to save the selected bank's pattern to a file and load a
saved pattern back into the selected bank from the PRESET chooser, and to
export or import a pattern file through the platform picker, so that the
pattern file is usable by touch on both devices.

Epic 2 workstream W5 (depends on story 38). Blueprint: `epic-2-blueprint.md`
section 2 story 39. Container stays v12.

## Decisions (frozen)

- **D39-a:** the entry points are two rows at the bottom of the preset
  chooser's first card: `SAVE FILE` and `LOAD FILE` (no sixth record-row cell).
- **D39-b:** saved patterns live in `<appData>/patterns/<name>.gcpat` on both
  platforms, listed by name; the shell creates the directory.
- **D39-c:** `SAVE FILE` opens a name row (text field, `DONE`, `CANCEL`);
  default name `Pattern-1`, `Pattern-2`, ...; the name rule is story 34's; an
  existing name is overwritten only after a danger-token confirmation
  (`OVERWRITE`, `CANCEL`).
- **D39-d:** `LOAD FILE` lists the stored files; a tap asks the preset's
  question through the same rule: no prompt when the file already equals the
  bank (reported `Already matches`), otherwise the overwrite confirmation with
  the built step count. Then ONE `ImportPatternCommand` through
  `executeDocCommand`, watched by the existing preset verdict.
- **D39-e:** platform export/import of `.gcpat` files reuses the mix export
  and sample import pickers (Windows `FileChooser`; Android
  `ACTION_CREATE_DOCUMENT` with mime `application/json` and
  `ACTION_OPEN_DOCUMENT`). Two cells in the LOAD FILE list card: `EXPORT` and
  `IMPORT`.

## Scope

- `ui/Sequencer.{h,cpp}`: `patternSave` / `patternLoad` card states, chooser
  rows, name row, list, `setPatternFiles`, listener queries/callbacks.
- `ui/ShellOrchestration.{h,cpp}`: `patternFileFromMirror`, `planPatternFile`,
  `patternsDirectoryFor`, `refreshPatternFiles`, shared write/read/overwrite
  bodies.
- Both shells: three listener forwards, `refreshPatternFiles` after a save,
  the platform pickers; Android `MainActivity`/JNI bridge for
  `ACTION_CREATE_DOCUMENT` (`application/json`) and `ACTION_OPEN_DOCUMENT`.
- Tests in `tests/SequencerTests.cpp` and `tests/ShellOrchestrationTests.cpp`;
  manual `# 4`, `# 13`, `# 15`; ui-framework section 3 Sequencer; memlog 148.

## Acceptance criteria

- AC1: The preset card shows `SAVE FILE` and `LOAD FILE` at 44 px at 355 and
  748 px; `SAVE FILE` opens the name row and `DONE` carries the typed name; an
  untitled save is refused in the row.
- AC2: `LOAD FILE` lists the stored names; a tap on the selected one asks the
  shell whether it already matches; an already-matching file shows `Already
  matches` with no prompt and no command; otherwise `OVERWRITE` / `CANCEL` with
  the built count.
- AC3: `patternFileFromMirror` carries the bank's records and the pad roles;
  `planPatternFile` is identity when the bank already equals the file; one
  load is one undoable step; a save is not a project change.
- AC4: `EXPORT` and `IMPORT` work through the platform pickers on Windows; the
  Android pickers are wired and compile-checked.
- AC5: Manual and ui-framework updated; parity and manual checks green.

## Implementation Notes

- **Commits:** `8afaf91` feat(ui): save and load a pattern file (with manual);
  `7b45dbd` feat(shells): export and import pattern files through the platform
  picker (with manual).
- **Deviations from the blueprint:**
  - Added listener query `sequencerPatternStepCount` beyond the blueprint's
    three.
  - The LOAD FILE list shows the rows that fit the card (no scroll).
  - An imported file whose name is already stored replaces it without an extra
    prompt.
  - Save/load results render in the preset card's status block.
  - 39.2 landed fully, including the Android `MainActivity` / JNI bridge for
    `ACTION_CREATE_DOCUMENT` (mime `application/json`) and
    `ACTION_OPEN_DOCUMENT`.
  - Parity ratchet 1,847 -> 1,794, with extra extractions:
    `pushProgramsToViews`, `sequencerNoteMoved`, `pushPresetKitReport`,
    `servicePresetVerdict` -> `servicePresetResult`; the new
    `EXTRACTED_TO_UI` names plus two `INTENTIONAL_DIFFERENCES` entries
    ("platform picker").
- Manual: `# 4` PRESET / new "Saving and loading a pattern file" section,
  `# 13` patterns folder, `# 15` glossary; ui-framework section 3 Sequencer.
- Owner call recorded: **Q-g** (pattern file one bank / no tempo).

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences;
  ratchet 1,794).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; no device run.
- Verification gap: the shell glue and the Android picker bridge were compile-gated at story time; the device
  pass below exercises them by touch.
- Owner leg **F167** (Fold7, cover, including the Android `EXPORT` / `IMPORT` cells): **P** 2026-12-25
  (adb-driven touch on the release build) - `SAVE FILE` (default `Pattern-1`) -> `pattern saved`; `LOAD FILE`
  list; already-matches -> `pattern already matches bank 0 - no command issued`; overwrite prompt
  `OVERWRITE BANK 0?` / `Pattern-1: 0 step(s) replace 1 record(s).` -> `pattern loaded ... ONE undoable command`,
  status `Loaded Pattern-1`; one Undo restored the bank; `EXPORT` via the system "Save to" picker wrote
  `Pattern-1.gcpat` (the provider appends `.json` for the JSON mime: `Pattern-1.gcpat.json`, 307 B); `IMPORT`
  via the open picker logged `pattern imported: 'Pattern-1'`.
- Owner leg **W151** (Windows): OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- Three-lens review gate: NOT run yet.
- Owner device legs: F167 PASSED 2026-12-25; W151 OPEN.
- Status: `review`.

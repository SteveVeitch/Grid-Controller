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

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff:
  - **REV-1 (HIGH) - fixed:** emitPatternSave/emitPatternLoad cleared presetResult AFTER calling the shell
    listener; both shells run synchronously and push the result, so Saved / Not saved / Already matches /
    Not loaded were wiped and never painted. presetResult is cleared before the listener and the stage is
    set first. Test with a synchronous listener added.
  - **REV-2 (MEDIUM) - fixed:** the LOAD FILE hit loop and paint used different row limits (a hidden row was
    tappable and the status block overlapped a row). One patternListLimit(withStatus) drives both; the list
    shrinks when a result block is shown.
  - **REV-3 (MEDIUM) - fixed:** name collisions were compared case-sensitively (saving pattern-1 beside
    Pattern-1 on Windows silently replaced it). Default names, overwrite prompts and save reuse the
    case-insensitive match and the canonical stored name; import existence checks are case-insensitive.
  - **REV-4 (MEDIUM) - fixed:** IMPORT silently overwrote a stored pattern with the same embedded name;
    it now refuses visibly and keeps the stored file. Manual updated; test added.
  - **REV-5 (MEDIUM) - fixed:** a corrupt/unreadable stored file produced a bogus "0 step(s)" overwrite
    prompt; patternShellStepCount returns -1 and the UI skips the prompt (the load path shows the read
    refusal). Test added.
  - **REV-6 (MEDIUM) - fixed:** EXPORT success gave no on-screen result and EXPORT with no selection was a
    silent no-op; a new exported outcome paints Exported <name> with the destination file, and the
    no-selection tap reports Not saved with a reason. Manual updated.
  - **REV-7 (MEDIUM) - fixed:** the Windows export wrote in place through PlainFsAdapter (open(write)
    deletes the target first); patternShellExportTo has an atomicDestination path (temp+flush+rename) used by
    the Windows shell, tested. Android keeps the direct SAF bind. A failed SAF bind now pushes a visible
    refusal card. Also the Windows export appends .gcpat if omitted and the import filter accepts
    *.gcpat;*.gcpat.json; Android create uses application/octet-stream (no .json suffix) and open accepts
    text/plain/any type (device check owed).
  - **REV-8 (MEDIUM) - fixed:** the name TextEditor never took keyboard focus and kept it when hidden;
    openPatternSave grabs focus + selects, hiding gives it away.
  - **REV-9 (MEDIUM) - fixed:** patternShellLoad overwrote an active pending apply; it now refuses visibly
    while a preset/pattern is pending. (Revision-watermark misattribution ledgered.)
  - **REV-10 (LOW) - fixed:** the refusal card showed the duplicated "pattern not loaded: pattern not
    loaded: ..." text; the display strips the log prefix. refreshPatternFiles now filters invalid stems and
    the listed-names helper is tested (vacuous refresh test replaced).
  - **REV-11 (LOW) - ledgered:** more than the visible rows (~10) cannot be reached (no scroll/paging);
    SAVE/LOAD shell bodies still lack a headless MainView test; Android JNI ExceptionCheck/Activity-recreation
    hardening for the picker state is not done. Each ledgered.
  - **REV-12 (LOW) - fixed (docs):** manual chapters 4/9/13/15 and the ui-framework Sequencer entry describe
    the card's result words, the select-then-EXPORT flow, the import refusal and the format name rule.
- Owner device legs: F167 PASSED 2026-12-25 (Android re-check owed for the MIME/import-filter fixes);
  W151 OPEN. Status review.
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

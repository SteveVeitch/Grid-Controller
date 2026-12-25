---
title: 'Story 38 - Pattern file: format and import command (core)'
type: 'feature'
created: '2026-12-24'
status: 'review'
route: 'dispatch'
baseline_commit: 5111574
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-2-blueprint.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

# Story 38 - Pattern file: format and import command (core)

## Intent (frozen)

As the owner, I want one bank's pattern (its step records plus the pattern
length and swing) saved to a portable file and loaded back into a bank as one
undoable edit, so that patterns can move between projects and devices.

Epic 2 workstream W5 (core only; `[no-manual]`). Blueprint:
`epic-2-blueprint.md` section 2 story 38. Container stays v12 (nothing in the
doc changes shape).

## Decisions (frozen)

- **D38-a:** one file holds ONE bank's records plus the pattern length and
  swing. Tempo is NOT in the file (a transport setting shared by every bank; a
  pattern load must not change the song's tempo unasked).
- **D38-b:** records map to pads by pad index. The file also stores each pad's
  role name at save time (`roleForName`) as information for the confirmation;
  it is not used to remap.
- **D38-c:** importing replaces the target bank's records (drum and note-keyed
  alike) and sets length and swing: ONE undoable `ImportPatternCommand`,
  all-or-nothing against the 512-record budget, identity refused.
- **D38-d:** UTF-8 JSON, ASCII text only, every key required, unknown keys
  refused, 256 KiB cap. No container bump.
- **D38-e:** the file suffix is `.gcpat`.

## Scope

- New `core/project/PatternFile.{h,cpp}`: `PatternFileStep`, `PatternFileData`,
  `serialisePatternFile`, `parsePatternFile`, `writePatternFile`,
  `readPatternFile`.
- `core/Constants.h`: `kPatternFileFormatVersion = 1`,
  `kMaxPatternFileBytes = 256 * 1024`, `kMaxPatternFileNameChars = 32`,
  `kPatternFileSuffix = ".gcpat"`, `kMaxPatternFilePadRoleChars = 16`.
- `core/undo/DocCommandsPattern.h`: `ImportPatternCommand`; factory row in
  `DocCommandFactory.{h,cpp}` (`kDocCommandRecordHandlers` grows to 32).
- New `tests/PatternFileTests.cpp`; cases in `tests/ProjectTests.cpp`.
- Spec: memlog 148 capability + `bmad-spec` re-derive (SPEC.md CAP-8 extended;
  capability-scope.md Pattern file row + post-v1 paragraph).
- Non-goals: all-bank files, role remapping, tempo in the file.

## Acceptance criteria

- AC1: A serialised file parses back to the same data; an empty step list is a
  valid file; non-ASCII bytes refuse; a file above the size cap refuses before
  it is read.
- AC2: Every missing, unknown and out-of-range key refuses naming the field;
  a duplicate (pad, step, note) refuses.
- AC3: An import replaces the bank's records and sets length and swing; undo
  restores exactly; an import equal to the bank is refused with nothing
  changed; an import over the budget is refused whole.
- AC4: The import's history record round-trips through save, reload and
  `restoreHistory`; a file's steps build a command the core accepts.
- AC5: The factory table has 32 unique ops including `importPattern`; goldens
  unchanged; container stays v12.

## Implementation Notes

- **Commits:** `d4183f6` feat(core): portable pattern file format
  [no-manual]; `70e0b02` feat(core): ImportPatternCommand [no-manual].
- **Deviations from the blueprint:**
  - `readPatternFile` enforces the size cap through the existing `readAllUtf8`
    load guard.
  - `parsePatternFile` does not enforce the 512-record budget (it is a parse
    layer); the command enforces it all-or-nothing.
  - `ImportPatternCommand` has a second `(bank, State before, State after)`
    constructor for the factory and the inverse.
- Spec re-derive outcome: CAP-8 intent/success add the pattern save/load;
  capability-scope.md has the Pattern file row (In, shipped post-v1) and a
  post-v1 paragraph; CAP-16's exclusions unchanged.

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; device behaviour is
  exercised through story 39's legs W151 / F167.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff:
  - **REV-1 (MEDIUM) - fixed:** writePatternFile accepted data its own parser refuses (bad name, out-of-range
    step, duplicate (pad, step, note), >512 records); validatePatternFileData now gates the writer and the
    parser shares the same name rule (1..32 letters/digits/-/_), the 512-record budget and the name check.
    Tests added (writer refusals; parser refuses a bad name).
  - **REV-2 (LOW) - fixed:** the pattern-name rule was duplicated in ui/Sequencer; it now delegates to the
    core helper. ProjectController keeps its identical char loop with the same public error wording (shared
    noun-neutral helper is a cosmetic follow-up).
  - **REV-3 (LOW) - fixed:** non-ASCII em dashes in the new DocCommandsPattern comments and PatternFileTests
    header were replaced with ASCII hyphens.
  - **REV-4 (LOW) - fixed (comment):** padRoles is documented as informational metadata (it is not yet shown
    in the overwrite confirmation); ledgered as a UX follow-up rather than removed from the v1 format.
- Device legs are story 39's: F167 PASSED 2026-12-25; W151 OPEN. Status review.
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

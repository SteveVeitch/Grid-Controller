---
title: 'Story 36 - Steps grid display polish'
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

# Story 36 - Steps grid display polish

## Intent (frozen)

As the owner, I want the Steps grid to show a step's non-default probability,
ratchet and length and a melodic slot's recorded notes even when the cells are
narrow, so that the cover's fit zoom no longer hides what a step holds.

Epic 2 workstream W5. No prior ledger entry (the choice is recorded here and in
memlog 146). Blueprint: `epic-2-blueprint.md` section 2 story 36. UI only;
container stays v12.

## Decisions (frozen)

- **D36-a:** when a cell is narrower than 26 px but at least 6 px, a
  non-default probability, ratchet or length paints a 3 px mark on the cell's
  top edge: probability in the left third, ratchet in the middle third, length
  in the right third (amber). The text badges are unchanged at wider cells.
- **D36-b:** on a melodic row, a slot holding one or more note records but no
  drum record paints a 3 px bar on the cell's bottom edge in the `Pad::text`
  colour, with the note record count beside it (`N3`) when the cell is at least
  26 px wide.
- **D36-c:** swing stays in the `SWING` cell / pattern settings; the beat
  header stays a data display; nothing else changes.
- Readouts only - no new control.

## Scope

- `ui/Sequencer.cpp`: grid loop markers and file-local helpers; a paint seam
  `Sequencer::cellMarks (row, col)` (three bools + note count).
- Tests in `tests/SequencerTests.cpp`; manual `# 4. Steps` and `# 15`;
  ui-framework section 3 Sequencer; memlog 146.
- Non-goals: changing badge thresholds, swing placement, the beat header, or
  zoom behaviour.

## Acceptance criteria

- AC1: At the 355 px fit zoom a narrow cell reports top-edge marks for a
  non-default probability, ratchet and length; a default step paints no mark at
  any width.
- AC2: A melodic slot with only note records reports its note count and no
  drum record.
- AC3: Manual and ui-framework updated; parity and manual checks green.

## Implementation Notes

- **Commit:** `1021117` feat(ui): Steps grid narrow-cell marks and note bar
  (with manual).
- **Deviation from the blueprint:** the helpers work over `PatternSummary`
  rather than `project::Pattern` (the UI's summary feed is the one the grid
  paints from).
- Manual: `# 4` grid/zoom paragraph and `# 15` Steps glossary; ui-framework
  section 3 Sequencer.

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; no device run.
- Owner leg **F165** (Fold7): **P** 2026-12-25 (adb-driven touch on the release build) - a step with PROB 82 /
  RATCH 3 read `90 P82 R3` unfolded; at the cover fit zoom the unselected narrow cell painted the amber top-edge
  mark over the left two-thirds (probability + ratchet), none in the right third (length default). The melodic
  note bar was not driven by touch in this pass (pinned headlessly in SequencerTests).
- Owner leg **W149** (Windows): OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff:
  - **REV-1 (MEDIUM) - fixed:** the note bar used the selected row's melodic truth for EVERY grid row
    (selecting a drum row hid every melodic row's note bar; selecting a melodic row painted bars on rows with
    stale note records). ShellOrchestration now feeds a per-bank 16-bit melodic row mask and Sequencer paints
    the bar per row. Pixel test added (bar on the masked row only).
  - **REV-2 (LOW) - fixed:** after DEL or a cancelled empty tap the selected slot's amber outline vanished
    because the outline required a record; the selected slot is outlined unconditionally again.
  - **REV-3 (LOW) - fixed:** the per-cell paint path rescanned all steps twice for every cell (even empty
    cells) and called stepHasNoteRecords + noteRecordCount for the same slot; paint now scans once per
    needed slot. (cellMarks seam retained for tests.)
  - **REV-4 (LOW) - rejected (frozen):** D36-a sets the narrow-mark floor at 6 px; at 64 steps the cover's
    cells are 4..5 px wide so marks are absent there (the 26 px badge threshold is likewise frozen). Manual
    now states the 6..25 px window explicitly; a 64-step cover mark is an owner call if wanted. Ledgered.
  - **REV-5 (LOW) - ledgered:** a drum row holding only stale note-keyed records paints empty yet blocks
    the empty-slot tap (findStep finds the hidden record); pre-existing edge from kind switches - ledgered.
  - **REV-6 (LOW) - fixed (manual):** chapters 4 and 15 now describe the real badge strings (P50/R3/L200),
    the 26 px badge threshold, the 6 px mark floor, the bottom bar and the count inside the cell (N-count)
    on note-only melodic slots.
  - **REV-7 (LOW) - fixed (tests):** pixel tests added for the narrow marks and the per-row note bar (the
    earlier tests only read cellMarks).
- Owner device legs: F165 PASSED 2026-12-25 (note bar headless-only, now pixel-pinned); W149 OPEN. Status
  review.
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

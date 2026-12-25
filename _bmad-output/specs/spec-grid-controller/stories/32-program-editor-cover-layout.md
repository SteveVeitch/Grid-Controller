---
title: 'Story 32 - Program editor cover layout and vertical viewport'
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

# Story 32 - Program editor cover layout and vertical viewport

## Intent (frozen)

As the owner, I want the Program editor to scroll vertically when it is taller
than the pane and to lay out without overlapping cells on the cover, so that
every layer and zone control is reachable at 44 px on every device.

Epic 2 workstream W3. Ledger: `deferred-work.md:449-451` (5+ zone residual:
needs a vertical viewport - the Mixer's story-17 precedent). Blueprint:
`epic-2-blueprint.md` section 2 story 32. UI only; expanded rows at 748 px are
unchanged.

## Decisions (frozen)

- **D32-a:** the Program editor is hosted in a vertical-only `juce::Viewport`
  with the Mixer's exact configuration, on the Program tab and wide Perform's
  inspector. Content height is `ProgramEditor::contentHeight()`. No
  drag-to-scroll.
- **D32-b (gated on F1):** below 646 px wide (`compactMaxWidth`) the editor
  uses compact three-line rows: name + choke/mute/remove on line one, the
  value cells split over lines two and three; every cell at least 44 x 44 px.
  Expanded rows unchanged.
- **D32-c:** expanded value cells stay 24 px tall; recorded as owner call
  **Q-e**, not changed here.
- **D32-d:** the 44 px scrollbar takes width only when the content is taller
  than the viewport (the Mixer's behaviour).
- Non-goals: changing the key-zone strip, band strip or source card; the
  Perform inspector's width.

## Scope

- `ui/ProgramEditor.{h,cpp}`: `contentHeight()`, compact layout and paint.
- `ui/MainView.{h,cpp}`: `programViewport`, `fitProgramToViewport()`,
  visibility and bounds through the viewport.
- Tests (`tests/PadGridTests.cpp`); manual `# 5`, `# 12`, `# 15`;
  ui-framework section 3 ProgramEditor and new section 5 item 16; memlog
  141-142.

## Acceptance criteria

- AC1: `contentHeight()` is 362 / 526 / 608 / 690 for 1 / 3 / 4 / 5 melodic
  zones; with five zones the source loop strip is reachable by scrolling at
  748 x 604; the drum card at four layers does not scroll at 748 x 604.
- AC2: At 355 and 401 px every Program cell is at least 44 x 44 px and no two
  cells of one row intersect (drum four layers; melodic five zones).
- AC3: At 748 px the expanded layout is identical to before (spike rects).
- AC4: The compact drum card scrolls at 401 x 595 and its mute chips are
  reachable.
- AC5: Manual and ui-framework updated; parity and manual checks green.

## Implementation Notes

- **Commits:** `4cd898f` test(ui): pin the Program editor's cell rects at
  cover widths [no-manual] (the 32.0 spike); `6fadf8a` feat(ui): vertical
  viewport for the Program editor (with manual); `90d40cc` feat(ui): compact
  Program editor rows below 646 px (with manual).
- **F1 outcome:** CONFIRMED REAL. The spike found 96 overlapping cell pairs at
  401 px and 106 at 355 px (the six 36 px value cells overflowed the row).
  The `doctest::may_fail` marker was kept through 32.1 (the first commit that
  did not yet have compact rows) and removed in 32.2.
- **Deviations from the blueprint:**
  - One existing MainView tab-switch test switched from checking the editor's
    visibility to `view.programViewportVisible()` (the editor now lives inside
    the viewport).
  - Drum `contentHeight()` is 496 at four layers (the drum card's bottom,
    derived from the geometry).
- Manual: `# 5` (layers, zones), `# 12` (cover three-line rows), `# 15`;
  ui-framework section 3 ProgramEditor + section 5 item 16.
- Owner call recorded: **Q-e** (expanded value cells are 24 px tall).

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; no device run.
- Owner leg **F162** (Fold7, cover and unfolded): **P** 2026-12-25 (adb-driven touch on the release build) -
  5-zone melodic program, compact three-line rows, no overlapping cells, scroll bar. **Defect found on device and
  FIXED (`0ba3422`)**: `contentHeight()` used the expanded `sharedRowH` (52) for the compact shared card (92), so
  the bottom 40 dp (the source LOOP strip) was unreachable at max scroll - now compact-aware and re-verified on
  device (regression: PadGridTests "story 32: at cover width the compact contentHeight reaches the source loop
  strip").
- Owner leg **W147** (Windows): OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- Three-lens review gate: NOT run yet.
- Hands-check findings (Fold7 adb pass 2026-12-25): one HIGH (compact content height cut off the source loop
  strip) - fixed in `0ba3422`, re-verified on device; gate after the fix: ctest 4/4, core 404/567,163, UI
  253/14,386, goldens unchanged.
- Owner device legs: F162 PASSED 2026-12-25; W147 OPEN.
- Status: `review`.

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

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff:
  - **REV-1 (HIGH) - fixed before the gate (0ba3422):** contentHeight used the expanded sharedRowH for the
    compact shared card (40 px short): the source loop strip was unreachable at max scroll on the cover.
    Fixed to the compact card height; the test pins contentHeight == sourceCard().getBottom() at 355/401.
  - **REV-2 (MEDIUM) - fixed:** at the 646..657 px expanded widths the paramCell reduced(1,1) made value cells
    42..43 px wide (below the 44 px floor the threshold claims). The horizontal inset is now kept only when
    the cell is wider than 45 px (646 px gives exactly 44 px). Test added at 646 px.
  - **REV-3 (MEDIUM) - fixed:** the shared AssignPane picker was sized to the full editor content, so after
    scrolling a tall card its caption and CANCEL sat outside the viewport clip. MainView now passes the
    viewport's visible area (ProgramViewport visibleAreaChanged hook) and ProgramEditor lays the picker out
    in the visible intersection. Test gap ledgered (no MainView picker pixel test).
  - **REV-4 (MEDIUM) - fixed:** drum rows reserved four row slots even for 1..3 layers, leaving hundreds of px
    of blank space on the compact cover before + Add layer. addRow now lays out by the actual layer count
    (like zones); test added for the one-layer compact card.
  - **REV-5 (LOW) - fixed:** the narrow Perform branch called setBounds on the viewport-owned editor; removed
    (fitProgramToViewport owns its size).
  - **REV-6 (LOW) - fixed:** contentHeight now derives melodic height from one geometry authority
    (sourceCard().getBottom()).
  - **REV-7 (LOW) - accepted:** below 646 px the wide Perform inspector (~512 px editor) intentionally uses
    compact three-line rows because the threshold is width-derived; manual chapter 12 updated to say "the
    cover and any pane narrower than 646 px such as the Perform inspector".
  - **REV-8 (LOW) - ledgered (verification gaps):** compact sharedCard cells' 44 px / non-overlap, the
    compact threshold boundary (645/646), the wide Perform inspector sizing and the picker's visible bounds
    have no headless case; the x2/expanded 748 rects and compact drum/zone rows are pinned.
  - **REV-9 (LOW) - accepted (standing):** drawFittedText shrink-to-70% text fit is not measured headlessly
    (the standing text-fit estimate gap).
- Owner device legs: F162 PASSED 2026-12-25; W147 OPEN (re-check the picker at the cover after REV-3 and the
  compact drum card after REV-4). Status review.
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

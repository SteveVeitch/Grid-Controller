---
title: 'Story 31 - Arrange cover reach: scroll bar and resize grip'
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

# Story 31 - Arrange cover reach: scroll bar and resize grip

## Intent (frozen)

As the owner, I want the Arrange pane's lane scrolling and region resize
gesture visible and reachable on the cover, so that a handle the eye cannot
find is no longer a handle the hand cannot use.

Epic 2 workstream W3. Ledger: `deferred-work.md:432-434` (opened) and
`:591-593` (story 24's lane viewport closure; F153 open). Blueprint:
`epic-2-blueprint.md` section 2 story 31. UI only; container stays v12.

## Decisions (frozen)

- **D31-a:** the selected region's resize grip is painted where it is hit - an
  8 px amber cell at the right edge of the widened hit rect, joined to the
  block by a 1 px amber line when the grip lies outside the raw block.
- **D31-b:** region hit testing runs in three passes: (1) the selected region's
  remove zone and grip, (2) raw rects (later regions first), (3) widened
  rects. A neighbour under the grip stays reachable on its own body outside the
  22 px strip.
- **D31-c:** the remove zone (`X`) is live whenever it is painted (the width
  condition is removed).
- **D31-d:** a 4 px scroll bar on the track-name column's right edge, thumb at
  least 44 px tall, appears whenever the lane stack is taller than the lane
  viewport (card open or a short window); amber while dragged.
- **D31-e:** where the full header hint does not fit, the header paints
  `drag names to scroll` when the lanes scroll, otherwise nothing; the full
  hint stays at 748 px and wider.
- Non-goals: changing card heights; span (clip) gestures; a timeline zoom.

## Scope

- `ui/ArrangeTimeline.{h,cpp}`: `regionGrip`, three-pass hit order, grip paint
  and connector line, `lanesScrollable` / `laneScrollTrack` /
  `laneScrollThumb`, scroll bar paint, short hint.
- Manual: `# 8. Arrange`, `# 12` cover screen, `# 15` glossary; ui-framework
  section 3 ArrangeTimeline and section 5 item 13; memlog 140.
- Tests in `tests/SessionTests.cpp`.

## Acceptance criteria

- AC1: The grip is painted where it is hit; the grip centre's hit rect starts a
  resize at 748 x 604 and 355 x 595 for a 4-bar region.
- AC2: The selected region's `X` is live for a 2 px region.
- AC3: The grip wins over a neighbouring region's widened rect; a neighbour's
  raw body still selects the neighbour.
- AC4: The scroll bar appears only when the lanes scroll, its thumb is at
  least 44 px tall and follows the lane scroll; the cover header shows the
  short hint and the wide header the long one.
- AC5: Manual and ui-framework updated; parity and manual checks green.

## Implementation Notes

- **Commits:** `2c2245a` fix(ui): paint and prioritise the region resize grip
  [with manual]; `6cc0ece` feat(ui): Arrange lane scroll bar and cover hint
  [with manual].
- **Measured geometry (deviates from the blueprint's computed numbers):** at
  748 x 604 with the region card open the card's top is at 212 px, so the
  track is 144 px and the thumb 58 px (the blueprint's 140 / 56 came from a
  different card rect); at 355 x 595 track 135 / thumb 51. The tests pin the
  measured values.
- **Deviations / additions:**
  - Header hint threshold is `width - 416 < 120` (the short hint shows at 355
    and 401).
  - Added `headerHintText()` and `regionResizeInProgress()` readouts for the
    tests.
  - The connector line is drawn when the grip lies outside the raw block.
  - One pre-existing story-17 1 px region `X` assertion was updated (the
    remove zone is now live per D31-c).
- Manual: `# 8`, `# 12`, `# 15`; ui-framework section 3 + item 13.

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; no device run.
- Owner leg **F161** (Fold7, cover and unfolded): **P** 2026-12-25 (adb-driven touch on the release build) -
  grip painted where it is hit, drag resized 42 -> 48 bars, `X` live, lane scroll bar + name-column scroll, tap
  on a name cell places nothing; cover short hint verified clean. **Defect found on device and FIXED (`0ba3422`)**:
  the cover short hint overprinted the `CAP idle` readout - the hint now replaces the readout while the lanes
  scroll (regression: SessionTests "story 31: the cover short hint replaces the capture readout...").
- Owner leg **F153** (story 24): **P** 2026-12-25 (same pass).
- Owner leg **W146** (Windows): OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff:
  - **REV-1 (MEDIUM) - fixed:** on the narrow cover header the short hint discarded a shell hint/refusal
    (feed.hint) and hid the capture readout even while capture was armed or capturing. Now feed.hint wins
    the hint slot; ARMED/CAPTURING keeps the readout and drops the short hint; the short hint only replaces
    the idle readout. Manual chapters 8 and 12 updated; SessionTests case added.
  - **REV-2 (MEDIUM) - fixed:** the full header hint was chosen for widths 536..723 although its rect
    (width-416) could not hold it even at the fitted scale (it clipped). The threshold is now width-416 <
    308 (short hint below 724 px) and the fitted minimum scale 0.5 for the hint; the 748/401/355 expectations
    are pinned. A mid-width pixel check is ledgered as a test gap.
  - **REV-3 (LOW) - fixed:** the connector line between a selected region and its grip could draw a stray
    1 px mark inside the block when the grip partially overlapped it; now drawn only for strictly outside
    grips with clamped endpoints.
  - **REV-4 (LOW) - rejected (design):** the selected region's remove zone is a 1..8 px cell on the raw
    block and fires on press; D31-c freezes "the X is live whenever painted, no width condition" (the
    story-17 reachability fix). Tiny-target residual ledgered from story 17 remains.
  - **REV-5 (LOW) - accepted:** the 8 px amber grip is smaller than 44 dp and can take priority over a
    neighbour's widened rect; D31-a/D31-b freeze the painted-where-hit 8 px cell and the three-pass order.
  - **REV-6 (LOW) - accepted:** the 4 px lane scroll bar is an indicator; the track-name column is the scroll
    handle (story 24/31 D31-d) and the thumb moves proportionally to content scroll by design. Residual ledgered.
  - **REV-7 (LOW) - ledgered (verification gaps):** raw-rect-before-widened hit ordering, the connector pixel,
    the thumb's amber-while-dragged colour and the short-hint paint guard are pinned by geometry/predicate
    tests rather than pixel tests; no paint check for those four.
  - Follow-up fix from the device pass (0ba3422 - cover hint overprinting the capture readout) recorded: already
    fixed before this review; REV-1 refines it (capture state keeps priority).
- Owner device legs: F161 PASSED 2026-12-25; F153 PASSED; W146 OPEN. Status review.
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

---
title: 'Story 30 - Length drag reach: pattern LEN steppers and the step LEN axis'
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

# Story 30 - Length drag reach: pattern LEN steppers and the step LEN axis

## Intent (frozen)

As the owner, I want the pattern length reachable in a few taps at every width
and the step length axis end to end within one thumb swipe, so that long
patterns and long steps no longer need a 712 px drag from the top of the pane.

Epic 2 workstream W1. Ledger: `deferred-work.md:399-401` (pattern LEN drag is
1 step per 4 px) and `:569-571` (step LEN same-notch residuals). Blueprint:
`epic-2-blueprint.md` section 2 story 30. UI only; no container, command or
engine change.

## Decisions (frozen)

- **D30-a:** the pattern LEN cell gains two 44 px stepper cells `-` and `+` to
  its right (row layout at 355 px: LEN 6..126, SWING 130..250, `-` 254..298,
  `+` 302..346 inside the 349 px content edge).
- **D30-b:** the ladder is `{ 4, 8, 16, 32, 64 }` (`kPatternLengthLadder` in
  `core/Constants.h`). `+` moves to the smallest ladder value above the
  current length, `-` to the greatest below; from 64 `+` is inert; from 4 or
  below `-` is inert (dimmed); an odd length (17) steps to 32 and 16; one
  `SetPatternLengthCommand` per tap; a no-op issues nothing.
- **D30-c:** the step LEN drag axis is 1..100 % at 2 px per percent (200 px),
  100..1600 % in whole sixteenths at 8 px per notch (15 notches unchanged),
  1600..6400 % in whole beats (400 %) at 8 px per notch (12 notches, 96 px),
  natural one notch above - 424 px end to end instead of 712 px. A recorded
  value between notches survives a drag staying in its notch (`lengthAfterDrag`,
  the A7 rule); the tap toggle is unchanged.
- **D30-d:** the pattern LEN drag rate is unchanged (1 step per 4 px).

## Scope

- `ui/Sequencer.{h,cpp}`: stepper cells, ladder helpers, paint (dimmed when
  inert), LEN axis constants and mapping.
- `core/Constants.h`: `kPatternLengthLadder` with a static_assert.
- Manual: `# 4. Steps` (pattern settings, step editor), `# 15` glossary.
  ui-framework section 3 Sequencer; memlog 139.
- Non-goals: changing the LEN tap toggle (device-verified F151); changing the
  first 200 px of the axis (W134's pinned distances); auto-repeat.

## Acceptance criteria

- AC1: The two steppers sit in the settings row inside the pane at 355 / 401 /
  748 px and are 44 x 44 px.
- AC2: `+` / `-` walk the ladder (16 -> 32 -> 64, 17 -> 32 / 16); `+` at 64
  and `-` at 4 or below are inert and issue nothing.
- AC3: The step LEN axis reaches 6400 % and natural within 424 px; whole-beat
  notches above one bar; whole-sixteenth notches up to 1600 %; a recorded 1796
  survives a same-notch drag; existing story-21 drag-distance cases pass
  unchanged (in the re-derived form recorded below).
- AC4: Manual and ui-framework updated; parity and manual checks green.

## Implementation Notes

- **Commits:** `bcc994e` feat(ui): pattern length steppers [with manual];
  `3b9a7f1` feat(ui): beat-quantised LEN axis above one bar [with manual].
- **Deviations from the blueprint:**
  - The story-21 axis assertions were updated for the new above-1600 axis
    (the axis above one bar changed from whole sixteenths to whole beats);
    below 1600 % the pinned distances are unchanged.
  - `-` below 4 is inert (the blueprint said "4 or below").
- Manual: `# 4` and `# 15`; ui-framework section 3 Sequencer.

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; no device run.
- Owner leg **F160** (Fold7, cover): **P** 2026-12-24 - owner report on the release build ("works as described").
- Owner leg **W145** (Windows): OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- Three-lens review gate: NOT run yet.
- Owner device legs: F160 PASSED 2026-12-24; W145 OPEN.
- Status: `review`.

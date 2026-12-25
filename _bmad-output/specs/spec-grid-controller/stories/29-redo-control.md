---
title: 'Story 29 - Redo control on the transport strip'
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

# Story 29 - Redo control on the transport strip

## Intent (frozen)

As the owner, I want to redo the last undone step from the transport strip with
one gesture that works at every width, so that an accidental undo is not the end
of the road and the strip keeps its six-cell fit.

Epic 2 workstream W1. Ledger: `deferred-work.md:396-398` (redo has no UI
surface; the stack persists redo entries; six buttons; the cover has no room for
a seventh). Blueprint: `epic-2-blueprint.md` section 2 story 29. No engine
feature work beyond publishing availability; container stays v12.

## Decisions (frozen)

- **D29-a:** the redo gesture is a press-and-hold on Undo for 350 ms at every
  width (D29 default). A seventh 48 px cell would not fit at 355 px and would
  shrink the 748 px message slot story 28 restored; splitting the cell gives
  31 px targets. The hold value matches the Session clip hold
  (`kHoldGestureMs` = 350).
- **D29-b:** Undo fires on RELEASE. A press released before 350 ms is one undo;
  a press held to 350 ms is one redo and the release does nothing; a release
  outside the cell cancels the gesture.
- **D29-c:** availability comes from engine telemetry (`undoDepth` /
  `redoDepth` on `EngineTelemetryFrame`), never a message-thread read of the
  undo stack.
- The hint is the mixed-case readout `hold: Redo` under the Undo label (dimmed
  at 50 % when there is nothing to redo); the label reads `Redo` while a hold
  fires (the manual's `**Redo**` literal). One hold is one redo; a hold with an
  empty redo side is refused by the engine ("nothing to redo") and the strip
  shows no refusal - the dimmed hint already said so.

## Scope

- `core/engine/Telemetry.h`, `core/engine/Engine.cpp`: publish `undoDepth` and
  `redoDepth` beside `docRevision`.
- `core/Constants.h`: `kHoldGestureMs = 350` (asserted equal in
  `ui/SessionGrid.h`).
- `ui/MainView.{h,cpp}`: hold timer, release-fired Undo, redo listener
  (`mainViewRedoPressed`), hint paint, `TransportState` depth fields in the
  equality test, test readouts.
- `ui/ShellOrchestration.{h,cpp}`: `fillHistoryCells`, `redoLastDocCommand`.
- Both shells' tick/forward; `scripts/shell_twin_parity.py`; manual chapters
  1, 2, 10, 15; ui-framework section 3 Transport; memlog 138.
- Non-goals: a seventh button, a redo history list, redo for project-level
  operations (story 34's operations stay non-undoable).

## Acceptance criteria

- AC1: A tap on Undo fires undo on release only; a 350 ms hold fires redo once
  and the release does nothing; a release outside the cell cancels.
- AC2: The telemetry frame carries `undoDepth` / `redoDepth` (published with
  `docRevision`); a new command clears the redo side.
- AC3: The Undo cell paints `hold: Redo` dimmed with no redo and normal with
  redo; the label reads `Redo` while a hold fires; Undo is dimmed with no undo.
- AC4: The six transport cells and their rects are unchanged at 748 / 401 /
  355 px.
- AC5: Manual master updated in the same commits (`manual_source_check` green);
  ui-framework section 3 updated; parity check green.

## Implementation Notes

- **Commits:** `86c262d` feat(engine): publish undo and redo depth in the
  telemetry frame [no-manual]; `1e8a581` feat(ui): redo by holding Undo (with
  manual and ui-framework).
- **Deviations from the blueprint:**
  - `MainView` gained a `triggerUndoHold()` test seam and `undoLabelDimmed()`
    readout (plus the timer callback calling the seam).
  - Extracted the shell's play handler to `shell::playTransport` and the redo
    handler to `shell::redoLastDocCommand`; added `fillHistoryCells` to
    `ui/ShellOrchestration` and `EXTRACTED_TO_UI`. Parity ratchet
    1,854 -> 1,850.
  - The blueprint's expected `mainViewRedoPressed` twin was avoided by the
    shared `redoLastDocCommand` helper, as the blueprint's own stop-rule
    required.
- Manual: `# 1` gestures, `# 2` Undo section, `# 10` "Undo and Redo",
  `# 15` transport strip.

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences;
  ratchet 1,794).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`.
- Android compile gate `build-fold7.bat` (assembleDebug) green at each
  Android-touching commit. No on-device run.
- Owner leg **F159** (Fold7): **P** 2026-12-24 - owner report on the release build ("works as described").
- Owner leg **W144** (Windows): OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff
  (story clusters 5111574..7b45dbd plus the 0ba3422 / c280f9a follow-ups), head 7b45dbd..94abe2f + this pass's
  fix commit:
  - **REV-1 (MEDIUM) - fixed:** the Undo hold timer was never cancelled when the pointer slid off the cell
    during the 350 ms (mouseDrag ignored it): a finger roll could fire a redo the release would have
    cancelled. MainView::mouseDrag now cancels an armed hold outside the cell or the press slop; visibility
    change and a new mouseDown cancel it too. Test added.
  - **REV-2 (LOW) - fixed:** the undoLabelDimmed() seam returned undoDepth == 0 while paint also required
    ! undoHoldFired; the seam now matches paint and paint reads the seam. Test asserts the seam during a hold.
  - **REV-3 (LOW) - fixed:** the timer wiring had no test seam; undoHoldTimerRunning() added and pinned
    (down starts it, drag-off/mouseUp stop it). The JUCE timer callback itself is still driven through the
    triggerUndoHold seam (no message-loop harness - accepted).
  - **REV-4 (LOW) - fixed:** mainViewRedoPressed was a defaulted no-op virtual; made pure virtual (both shells
    and the test recorder already override it).
  - **REV-5 (LOW) - fixed:** manual omitted the Redo label and the dimmed Undo/hint rules; chapters 2, 10, 15
    updated.
  - **REV-6 (LOW) - rejected (design):** a hold with an empty redo side is refused by the engine and logs a
    warning; D29-c freezes that behaviour ("the dimmed hint already said so").
  - **REV-7 (LOW) - accepted:** a release inside the cell that drifts more than 10 px is dropped as a tap; the
    press slop is pinned by the story's own test and matches Sequencer::tapSlopPx.
  - **REV-8 (LOW) - ledgered (verification gap):** the shells' fillHistoryCells / mainViewRedoPressed wiring is
    compile-gated only; no shell harness exists (standing shell-glue gap).
- Owner device legs: F159 PASSED 2026-12-24; W144 OPEN (also re-check the slide-off cancel on the new build);
  status review (no done stamp).
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

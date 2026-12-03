---
title: 'Story 17 — Fold lifecycle'
type: 'feature'
created: '2026-12-03'
status: 'backlog'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** CAP-14 unimplemented: full workflow must work on the 6.5" cover screen with denser layout unfolded, and playback/UI state must survive the fold transition. JUCE's window does not follow the fold to the cover display (shell display-move work required); locked-screen playback needs the AD-25 foreground service. Share-sheet receive was re-targeted here from story 6 by owner decision. Cover-screen geometry items deferred from earlier stories (DG1) must be settled.

**Approach:** Shell display-move work so the window follows the fold; AD-25 foreground service for locked-screen playback; share-sheet receive (SAF/file) into the library; settle DG1 geometry (Steps grid cell sizing, mixer geometry, region overview) on the cover screen.

## Decisions

- **D1 Display-move.** Shell handles display changes when folding; no Activity recreation.
- **D2 Foreground service.** AD-25 keeps playback alive on lock.
- **D3 Share-sheet receive.** Re-targeted from story 6; lands imported content into the library.
- **D4 DG1 geometry.** Steps grid, mixer, region overview sized for the 6.5" cover.

## Boundaries & Constraints

**Always:** AD-2, AD-24, AD-25; ui-framework §5 (≥ 44 dp, no horizontal scroll on cover).
**Never:** No changes to the golden scenario or voice budget.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Fold transition | Unfolded → cover | UI state preserved; playback uninterrupted | Refuse naming reason |
| Locked playback | Screen lock | Playback continues via foreground service | Service failure stops visibly |
| Share-sheet | External file share | Imported into library | Refusal named |
| Cover geometry | 6.5" cover | All controls ≥ 44 dp, no horizontal scroll | - |

## Code Map

- `shells/android/MainActivity.java` + display-move glue
- `shells/android/` foreground service (AD-25)
- `shells/android/SafReadAdapter` — share-sheet path
- `ui/Steps`, `ui/Mixer`, `ui/ArrangeTimeline` — DG1 geometry

## Tasks & Acceptance

**Execution:**
- [ ] Display-move handling
- [ ] AD-25 foreground service
- [ ] Share-sheet receive
- [ ] DG1 geometry settle

**Acceptance Criteria:**
- Given a fold transition, playback and UI state are uninterrupted.
- Given screen lock, playback continues via the foreground service.
- Given a shared file, it lands in the library.
- Given the 6.5" cover, all controls ≥ 44 dp with no horizontal scroll (DG1 items settled).

## Implementation Notes

- DG1 items: Steps grid cell sizing, mixer geometry, region overview.

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 17.

## Review Triage Log

(none yet)

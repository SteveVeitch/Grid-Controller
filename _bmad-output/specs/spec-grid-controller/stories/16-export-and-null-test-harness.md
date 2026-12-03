---
title: 'Story 16 — Export and null-test harness'
type: 'feature'
created: '2026-12-03'
status: 'ready-for-dev'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** CAP-13 is unimplemented: there is no way to export an arrangement or stems as 16/24-bit WAV at 44.1/48 kHz, and no cross-platform null test or export-vs-live null test exists to prove bit-identical render across platforms.

**Approach:** Implement export as a card inside Arrange (ui-framework.md §1) that renders through the live render path minus the sink (AD-16), plus the cross-platform null test (Windows x64 vs Fold7 ARM64) and the export-vs-live null test to within 1 LSB. Container format stays at v11 (no new project state required; export is derived output).

## Decisions

- **D1 One render path.** Export uses the live engine render path with the sink removed (AD-16); never a second renderer.
- **D2 Export card in Arrange.** Not a tab; placed inside the Arrange pane per ui-framework.md §1 (Export is not a tab).
- **D3 Formats.** 16/24-bit WAV at 44.1 or 48 kHz.
- **D4 Null tests.** Cross-platform (Windows vs Android) bit-identical; export-vs-live to within 1 LSB.
- **D5 No container change.** Export produces derived files; no format_version bump (v11 holds).

## Boundaries & Constraints

**Always:**
- AD-16: one render path; export is live minus the sink.
- ui-framework §1–§5: seven tabs unchanged; export card inside Arrange; ≥ 44 dp; no horizontal scroll on the 6.5" cover.

**Never:**
- No second renderer, no resampling-for-storage beyond the declared rates, no changes to the golden scenario or voice budget.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Export full arrangement | Playing project | 24-bit WAV at 48 kHz written to chosen path | Refuse naming reason on I/O failure |
| Export stems | Per-track | One WAV per track | Missing track refuses |
| Null test cross-platform | Same project on both | Bit-identical output | Report divergence |
| Export-vs-live | Export then live | Within 1 LSB | Fail test if exceeded |

## Code Map

- `core/engine/...` — render path reuse; export sink removal.
- `ui/ArrangeTimeline.{h,cpp}` / `ui/ArrangePane` — Export card.
- `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp` — file save glue.
- `tests/ExportTests.cpp` — null tests.

## Tasks & Acceptance

**Execution:**
- [ ] Render path export entry point (AD-16)
- [ ] Export card UI in Arrange
- [ ] File save glue both shells
- [ ] Cross-platform + export-vs-live null tests

**Acceptance Criteria:**
- Given a project, when exported, then a 16/24-bit WAV at 44.1/48 kHz is produced through the live render path.
- Given Windows and Android renders of the same project, they are bit-identical.
- Given an export and a live render, they match to within 1 LSB.
- Given the §5 checklist on the 6.5" cover, ≥ 44 dp, no horizontal scroll.

## Implementation Notes

- Export is derived output; no project mutation; no undo entry.

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 16.

## Review Triage Log

(none yet)

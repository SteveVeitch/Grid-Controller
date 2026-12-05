---
title: 'Story 18a — Tempo control'
type: 'feature'
created: '2026-12-05'
status: 'implemented'
route: 'dispatch'
baseline_commit: 'f0a109f'
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The owner cannot change the project tempo — every project runs at the 120.000 BPM default. CAP-1 makes tempo project state, the loader and `SetTempoCommand` support any positive integer value, but no surface authors it.

**Approach:** Make the transport strip's tempo readout an editable control: a visible 44 dp cell (mono value + TEMPO caption) opens a tempo drawer with −10 / −1 / +1 / +10 BPM cells. Each tap is ONE undoable `SetTempoCommand`; the drawer reflows the pane exactly like the existing Q drawer and the two are mutually exclusive. The engine needs no change (a doc revision already re-derives the grid and bar math).

## Decisions

- **D1 One command per tap.** Every drawer cell issues exactly one `SetTempoCommand` through the shell's doc mirror; nothing coalesces or auto-repeats.
- **D2 A UI reach, not a schema change.** The control reaches 20.0–300.0 BPM; the persisted/loader range is unchanged (any positive integer). A doc loaded outside the reach moves toward it by the step, never jumps to a bound.
- **D3 The view displays the fed value.** The readout is the engine frame's tempo; the shell's mirror is the command base and re-seeds on a doc revision, so an undo moves the readout.
- **D4 The delta, not an absolute target.** The component hands a delta; the shell derives the absolute target through the core's ONE nudge rule — an in-view absolute target would double-count inside the 100 ms tick or stick after a refusal.

## Boundaries & Constraints

**Always:** one undoable command per gesture (AD-10), the command applied on the engine thread (AD-22); the tempo drawer reuses the Q drawer's row, geometry and pane reflow; tokens only; 44 dp; no horizontal scroll at 355/401/748 px.
**Never:** no drag band, no press-and-hold repeat, no 0.1 BPM granularity in v1; no new command type; no engine change; no per-shell UI fork.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|---|---|---|---|
| Nudge | Tap +1 / +10 / −1 / −10 | One undoable command; readout follows; the engine re-scopes | A refused command logs its reason and leaves the mirror |
| Bounds | Tempo at 20.0 or 300.0 | The bound-direction cells paint dimmed and issue nothing | Inert, never a clamped duplicate |
| Out-of-range doc | A loaded doc at e.g. 480 BPM | A coarse step moves toward the reach, never to a bound | - |
| Undo | Undo a tempo change | The readout returns; later taps command from the restored value | - |
| Drawer exclusivity | Q drawer open, tap the tempo cell | The tempo drawer replaces it; the pane reflows once | - |

## Code Map

- `core/Constants.h` — the control reach, the two nudge steps and `nudgedTempoMilliBpm` (the ONE rule)
- `core/undo/DocCommands.h` — the existing `SetTempoCommand` (unchanged)
- `ui/MainView.h/.cpp` — the tempo cell, the tempo drawer, the `Drawer` enum, the listener method
- `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp` — the twin listener + doc mirror

## Tasks & Acceptance

**Execution:**
- [x] Core constants + nudge rule (+ `ProjectDoc` default uses the constant)
- [x] `ui/MainView`: tempo cell, tempo drawer, exclusivity, feed as `tempoMilliBpm`
- [x] Both shells: `mainViewTempoNudged`, mirror seed + doc-revision re-seed
- [x] Tests: UI gesture/geometry/feed cases, the nudge-rule case, a mid-play tempo re-scope case
- [x] Docs: ui-framework §3, hands-checks W113–W117 / F130–F133, memlog

**Acceptance Criteria:**
- Given the transport strip, the tempo cell is visible and at least 44 dp at 355/401/411/748 px with no horizontal scroll.
- Given a tempo-drawer tap, exactly one undoable `SetTempoCommand` is issued and the readout follows the fed value.
- Given the tempo at a control bound, the bound-direction cells are inert and dimmed.
- Given undo of a tempo change, the readout returns and a subsequent tap commands from the restored value.
- Given a tempo change during playback, the transport keeps running and the grid/bar math re-derives without a locate.

## Implementation Notes

- The wide strip (≥ 596 px) keeps its two data lines, with the 96 × 64 tempo cell at the left and the data text after it. The cover-width strip (355/401/411) shows the tempo cell in the strip's lower-left and a `mm:ss` position above it; voices/latency/phase/refusal are not painted there (they already clipped — ledgered as the over-subscribed cover strip in `deferred-work.md`).
- The tempo drawer cell text is the signed step (`+10`, `-1`, ...) in mono; the value itself is in the cell above.
- `TransportState::tempoBpm` (double) retired in favour of `tempoMilliBpm` (int) — the frame's native unit.

## Spec Change Log

- 2026-12-05: created (owner request: "I need a way to adjust BPM — it's stuck at 120"). Sharded into `stories.yaml` id `18a`.

---
title: 'Story 19 — Success-signal acceptance run'
type: 'feature'
created: '2026-12-03'
status: 'ready-for-dev'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The spec's success signal has never been run end to end on the Fold7: empty project to an 8-track two-minute arrangement (drums, bass, chords, recorded vocal chop), exported as 24-bit WAV that nulls against the test bed, no dropout across the session. The open buffer-grant decision (Windows 3840-frame vs Fold7 1536-frame grants) remains unresolved.

**Approach:** Execute the acceptance run on the Fold7, measure against SPEC thresholds and spine conventions, record results in the run log. Resolve the buffer-grant decision with measured numbers. Includes all owner residuals from stories 1–15.

## Decisions

- **D1 Run on device.** Fold7 is the acceptance device; Windows rehearse.
- **D2 Measure.** Latency, dropout, buffer grant, export null.
- **D3 Record.** Results in the run log; buffer-grant decision stated.
- **D4 done_checkpoint.** Story 19 carries done_checkpoint per stories.yaml.

## Boundaries & Constraints

**Always:** Measure against SPEC.md thresholds and spine conventions.
**Never:** No code changes beyond fixes surfaced by the run; no new features.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Full arrangement | Empty → 8-track 2-min | No dropout; plays correctly | Record any dropout |
| Export | 24-bit WAV | Nulls against test bed to within 1 LSB | Record divergence |
| Buffer grant | Windows 3840 vs Fold7 1536 | Decision recorded with numbers | - |
| Owner residuals | Stories 1–15 | All hands-checks pass | Record failures |

## Code Map

- Run log: `_bmad-output/routines/logs/`
- `deferred-work.md` — ledger updates
- `HANDOFF.md` — checkpoint updates

## Tasks & Acceptance

**Execution:**
- [ ] Run acceptance scenario on Fold7
- [ ] Measure latency/dropout/grant
- [ ] Export null test
- [ ] Record results + buffer-grant decision
- [ ] Update HANDOFF checkpoints

**Acceptance Criteria:**
- Given the full scenario runs on the Fold7, no dropout across the session.
- Given the export, it nulls against the test bed to within 1 LSB.
- Given measurements, the buffer-grant decision is recorded with numbers.
- Given all owner residuals, they pass or are ledgered.

## Implementation Notes

- This is a verification story; no new code expected beyond surfaced fixes.

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 19.

## Review Triage Log

(none yet)

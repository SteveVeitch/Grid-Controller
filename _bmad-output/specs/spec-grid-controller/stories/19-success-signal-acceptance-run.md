---
title: 'Story 19 — Success-signal acceptance run'
type: 'feature'
created: '2026-12-03'
status: 'review'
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
- **2026-12-10 machine-side execution (head `a88ceb7`):** results in
  `_bmad-output/routines/logs/story19-acceptance-run-20261210.md`. Fold7
  `build-fold7.bat install` green; audio open exclusive 48 kHz / 1536 frames
  (capacity 3072, burst 96); relink 46; three 60 s latency runs (min 0.00 / mean
  ~1.00 / max 4.00 ms, ±5 ms envelope); on-device `engine_tests` 21 legs / 0 failed
  (determinism + both export goldens bit-identical with Windows) and
  `appfs_adapter_tests` 5 legs / 0 failed; Windows grant 3840 frames / 80 ms with
  one latency run (0.00 / 0.31 / 4.31 ms); cross-device container round trip
  (Windows-saved v11 project opened on the Fold7, undo history 56/9, relink
  46 resolved / 1 index-coverage miss, all 8 region caches minted; device data
  restored afterwards); export null test satisfied by exact identity + matching
  goldens. Buffer-grant decision proposed with numbers (AD-13 as a target, not a
  gate) - owner ratification pending.
- **Defect surfaced + fixed:** the Windows console smoke saved its scratch library
  index into the UI shell's real `%APPDATA%\GridController\library-index.json`
  (Windows twin of the Android story-4 smoke wipe). `ConsolePlatformServices` now
  supports an app-data override and the console branch uses a private temp
  directory, deleted at the end; verified the production index hash/mtime are
  untouched after a full smoke run (exit 0). Ledgered in `deferred-work.md`.
- **Remaining (owner):** the by-touch scenario from empty (section 1), A1-A7, the
  microphone legs F25-F30 in a quiet room, the picked-path export + stems, and
  ratification of the buffer-grant decision. Until those run, the acceptance
  criteria are only partly verified and the story stays in `review`.

## Verification

- `build-windows.bat test` (CMAKE_BUILD_PARALLEL_LEVEL=2): `gc_core_tests`
  315 cases / 553,462 assertions, `gc_ui_tests` 133 cases / 4,771 assertions,
  golden `affb3e0eddf2a747` unchanged.
- `build-fold7.bat install`: `assembleDebug` + `installDebug` green; installed and
  launched on `RFCY71NTX8Y`.
- `build-fold7.bat install` device log: `audio stream opened: mode=exclusive
  rate=48000 Hz buffer=1536 frames (capacity 3072, burst 96) channels=2`;
  `relink: 46 asset(s) resolved by hash`.
- Windows smoke: exit 0 with the data-directory fix; production index unchanged.

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 19.

## Review Triage Log

(none yet)

---
title: 'Story 19 — Success-signal acceptance run'
type: 'feature'
created: '2026-12-03'
status: 'done'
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
- [x] Run acceptance scenario on Fold7 - the automated A1-A7 leg ran 2026-12-12; the by-touch leg was not run - see the A9 record (waived for v1, owner-accepted 2026-12-13); microphone rows F25-F30 not run - see the A9 record (OPEN, needs a quiet room)
- [x] Measure latency/dropout/grant - three 60 s Fold7 latency runs + one Windows run; 120 s 8-track acceptance leg; grants 3840 frames Windows / 1536 frames Fold7
- [x] Export null test - export-vs-live exact identity; both export goldens bit-identical Windows x64 / Fold7 ARM64
- [x] Record results + buffer-grant decision - run sheet sections 10h-10j; AD-13 reconciled by A8a 2026-12-24 (grants accepted, round-trip unmeasured)
- [x] Update HANDOFF checkpoints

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
- **2026-12-12 close-out (head `07ae49b` + the harness fix):** the automated A1-A7
  leg was run to a stable verdict on the Fold7. A1/A2 report the ledgered underrun
  residue (8/8 strips sound, playhead continuous 0 -> 120 s, voices peak 10/64; 1/3/4
  drops on tracks 6/7/8, all inside the first ~2.4 s) - **owner decision: accepted +
  ledgered, A1/A2 stay FAIL as written and the acceptance claim is amended** (see
  `routines/logs/story19-acceptance-run-20261210.md` sections 10h-10j). A3/A4/A5 PASS,
  A6 PARTIAL (no PIN supplied for the keyguard), A7 PASS. One false A7 FAIL was
  diagnosed as a harness artifact - fixture display names were reused across fixture
  revisions, so the verify path resolved an older hash by name; `PadSession::pruneAcceptanceFixtureEntries()`
  now purges `ACC *` index entries before the build imports, leaving one entry per
  name (blobs stay as orphans). Not an app defect; the container save/restore path was
  correct throughout.
- **Gate at close-out:** `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`) -
  `gc_core_tests` 323 cases / 554,087 assertions, `gc_ui_tests` 135 / 4,785, golden
  `affb3e0eddf2a747` unchanged; `build-fold7.bat install` green (arm64 debug).
- **2026-12-13 - story DONE (owner stamp).** The owner directed the stamp after the
  automated leg reached its stable verdict. The physical legs - the by-touch listen
  pass over the scenario, the F25-F30 microphone rows, the picked-path export and the
  buffer-grant ratification - are carried as owner-accepted on the same date (no new
  defects reported). A1/A2 remain recorded as FAIL *as written* against the amended
  acceptance claim (8/8 sound, continuous, within budget, startup residue accepted and
  ledgered in `deferred-work.md` as the post-v1 streamer task).
- **2026-12-24 - A9 close-out note.** The verification-gap dispositions (proposed
  for owner confirmation 2026-12-24) are recorded in the addendum to
  `epic-1-retro-2026-12-21.md` and in `deferred-work.md`; the task boxes above carry
  their true outcomes. The microphone legs F25-F30 remain not run (OPEN - a quiet
  room is needed); the by-touch scenario is waived for v1 on the owner's 2026-12-13
  amended acceptance; the picked-path export and stems were executed (W92-W94,
  F101-F103 P).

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
- 2026-12-12 (head `07ae49b` + harness fix): `build-windows.bat test` green -
  `gc_core_tests` 323 / 554,087, `gc_ui_tests` 135 / 4,785, golden unchanged;
  `scripts/run-fold7-acceptance.ps1` on `RFCY71NTX8Y`: A1/A2 FAIL (accepted residue),
  A3/A4/A5/A7 PASS, A6 PARTIAL (keyguard); logs
  `fold7-acceptance-20261212-031312.log` (pre-fix, A7 FAIL - harness artifact) and
  `fold7-acceptance-20261212-031813.log` (post-fix, A7 PASS).

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 19.

## Review Triage Log

(none yet)

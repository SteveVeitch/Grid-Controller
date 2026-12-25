# Epic 2 three-lens review gate - 2026-12-25

Session: autonomous review-gate pass at HEAD `94abe2f` (branch `main`, clean tree at start, Fold7
`RFCY71NTX8Y` attached with the pre-review release APK `1.0.1` / versionCode 3).

## Scope

- Reviewed the Epic 2 code diff (stories 29-39: commit range `5111574..7b45dbd`) plus the two follow-up
  fixes (`0ba3422` Fold7 hands-check fixes; `c280f9a` Android pinch bridge + keep-screen-on).
- Staged seven diff clusters and ran 21 reviewer subagents (adversarial/blind, edge-case, verification-gap;
  one retry) in parallel, as the project's three-lens review gate (`_bmad-output/README.md` Rules).

## Triaged result

- Per-story Review Triage Logs written into `_bmad-output/specs/spec-grid-controller/stories/29..39`.
- Real defects fixed this pass (headless-tested):
  - Story 29: Undo hold cancels on drag-off/slop/hide; label dim seam matches paint; timer seam;
    `mainViewRedoPressed` pure virtual.
  - Story 30: LEN steppers commit on release (pinch/drag cancels).
  - Story 31: short-hint threshold 724 px, shell hint priority, ARMED/CAPTURING keeps the capture readout,
    strict-outside connector.
  - Story 32: 44 px expanded value cells at 646 px; picker sized to the viewport visible area; `addRow`
    lays out by actual layer count; `contentHeight` one authority; narrow-Perform setBounds removed.
  - Story 33: locate anchor clears only on the RT `appliedLocateSeq` echo (new `RtTelemetryFrame` field);
    telemetry-read fallback to the locate target; version-only re-anchor at origin; block-aligned fill
    horizon (no unwritten partial-block tail); region-less/retired underrun telemetry gating/reset and
    monotonic last via CAS; slow-apply log measures push+rebuild with microsecond >= threshold and ok-only.
  - Stories 34/35: registry validation, file-based migration idempotence, shared `projectLaunchOpen`
    (legacy path on refused migration, stored-project fallback), rename no longer moves a stale autosave
    (post-autosave edits survive) and cleanup failures warn, delete order lock/autosave/file, quiescence
    checks on switch/rename/duplicate, create without pre-verdict registry active, rollback of a refused
    created project, 192-byte refusal detail, DEL disabled for the open project, case-insensitive pane
    compares, pending guard on rename/duplicate/delete.
  - Story 36: per-row melodic mask drives the note bar; unconditional selection outline; paint scan
    reduction; pixel tests for marks and bar; manual wording corrected.
  - Story 37: handle preview restored on pinch; steppers commit on release; chooser modal; fitted meta
    text + helper/test; resized zoom re-clamp; shorter guard resets; `bucketPeaks` tests.
  - Story 38: `validatePatternFileData` gates the writer; parser enforces the shared name rule and the
    512-record cap; em dashes removed; `padRoles` documented informational.
  - Story 39: synchronous result survives emit; shared list hit/paint limit; case-insensitive names;
    import refuses existing; step-count -1 sentinel; exported outcome + no-selection refusal; atomic
    Windows export destination; focus handling; pending-apply guard; card prefix strip;
    `storedPatternNames` helper + tests.
  - Follow-ups: Android pinch bridge gated to Steps / open sample editor; keep-screen timeout cached
    (no Settings IPC on the touch path) and app-work state persisted across Activity recreation; Android
    pattern picker MIME (octet-stream create; text/plain/any open) and Windows import filter/suffix append.
- Manual master updated in the same change (chapters 2, 4, 5, 8, 9, 10, 12, 13, 15); ui-framework Sequencer
  entry updated. Ledgered residuals appended to `deferred-work.md`.

## Gate

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`: ctest 4/4 -
  `gc_core_tests` 407 cases / 567,199 assertions, `gc_ui_tests` 265 cases / 14,543 assertions,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared pairs, 132 identical =
  1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa`.
- Android compile gate: `build-fold7.bat assembleDebug` green (no device install in this pass; the
  installed release APK on `RFCY71NTX8Y` predates the review fixes).

## Owner legs still open (stories remain `review`)

- Windows twin legs W144-W151 (all OPEN).
- Story 33 ARM64 `engine_tests` re-run (new echo/telemetry assertions included).
- Device re-checks on a rebuilt release APK for the review fixes (pinch/steps, steppers release,
  keep-screen, pattern picker MIME/import filter, project fallbacks).
- Pre-existing: F156 physical hinge half, F157 (no BT), F158, F25-F30; owner calls Q-d/Q-e/Q-f/Q-g;
  story 28/24 legs; A9 confirmation.

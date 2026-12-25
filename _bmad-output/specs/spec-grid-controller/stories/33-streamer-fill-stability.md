---
title: 'Story 33 - Streamer fill stability (locate prefill, idle rewrite, underrun record)'
type: 'feature'
created: '2026-12-24'
status: 'review'
route: 'dispatch'
baseline_commit: 5111574
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-2-blueprint.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/implementation-artifacts/deferred-work.md'
---

# Story 33 - Streamer fill stability (locate prefill, idle rewrite, underrun record)

## Intent (frozen)

As the owner, I want the audio-track streamer to keep a stable ahead-fill when a
track is idle and to prefill the locate target synchronously, with underrun
positions recorded so the device re-measure can classify what remains, so that
the startup/transition drop residue is either gone or honestly measured.

Epic 2 workstream W4 (core only). Ledger: `deferred-work.md:473-475`,
`:477-479`, `:481-483`, `:485-487`, `:489-491`, `:493-495`, `:497-499`,
`:505-507`; correction 0.1 item 1 applies to `:405-410` (the W4(a)
"silence-walk to region-start defect" was already retracted). Blueprint:
`epic-2-blueprint.md` section 2 story 33. No sound-path change; container
stays v12.

## Decisions (frozen)

- **D33-a:** a transport op re-anchors the streamers exactly once
  (`reanchorPending_`, cleared by the next service); the reset condition no
  longer depends on `activeRowValid_`, so an idle track's ahead-fill survives
  between service passes.
- **D33-b:** the locate's synchronous prefill is anchored at the TARGET:
  `serviceStreamersAt(command.positionSamples)` is used only by the locate
  handler; the steady 1 ms pass keeps `max(rtCursor, playhead)`. This is the
  one deliberate exception to AD-20's never-behind-the-RT-cursor rule: at most
  one pre-jump sub-block can read a block mid-write, trading one possible gap
  just before a jump for a certain gap after it.
- **D33-c:** telemetry gains per-track first and last underrun playhead samples
  (0 when none).
- **D33-d:** the engine logs one line when a doc command apply exceeds 50 ms
  (`kSlowApplyLogMs`), naming the op label and duration.
- **D33-e:** the partial-block commits at a region boundary are measured, not
  changed; a debug-only counter was planned in the blueprint.
- Correction record: W4(a) has no defect to fix - the ledger had retracted it
  and the 4-bar Steps pattern was the sound. The story records the closure and
  adds the locate-then-play subcase (the owner's actual gesture).

## Scope

- `core/Constants.h`: `kSlowApplyLogMs = 50`.
- `core/engine/Telemetry.h`, `core/engine/TrackStreamer.{h,cpp}`: underrun
  sample atomics, `reanchorPending_`, the reset condition, `service()` taking
  an explicit `originSample`.
- `core/engine/Engine.{h,cpp}`, `core/engine/EngineApply.cpp`:
  `serviceStreamersAt`, locate handler, slow-apply timing.
- Tests in `tests/EngineTests.cpp`: underrun position, idle-block stability,
  backward-locate prefill, the story-15 bar-17 locate-then-play subcase, the
  scripted-stall stress cases.
- No manual change (`[no-manual]`); architecture memlog note appended.

## Acceptance criteria

- AC1: An underrun publishes its first and last playhead sample.
- AC2: An idle track's blocks are not rewritten between service calls (epochs
  stay even and unchanged).
- AC3: A backward locate during playback finds the target's first block
  already filled (first frames match the source; underrun count does not
  move); a locate then play repeats the story-15 bar-17 result.
- AC4: A region track survives a scripted engine stall up to the lookahead
  without an underrun; one buffer past the lookahead counts exactly one
  underrun per track; after a stall the fill catches up without a second.
- AC5: Goldens unchanged; container stays v12.

## Implementation Notes

- **Commits:** `8ffd5fa` feat(engine): underrun positions and slow-apply
  diagnostics [no-manual]; `cb39858` fix(engine): an idle streamer keeps its
  ahead-fill [no-manual]; `7be28d9` fix(engine): a locate prefills at its
  target [no-manual]; `0e59df6` test(engine): streamer stress under an engine
  stall [no-manual].
- **Deviations from the blueprint:**
  - The reset condition also re-anchors on a bounds-version change
    (`lastTrackVersion_`), so an edited row still refills.
  - `updateCapturePhase` keeps `locateAnchorPending_` until the stream position
    advances, and the steady service pass anchors at the effective target
    while a locate is pending.
  - **D33-e's debug partial-commit counter was not added** (it was not in the
    33.1 file plan). The partial-block commit sites are unchanged and
    unmeasured; if a device run shows a torn or partial read at a boundary,
    the fix is its own commit (write the straddling block in one
    begin/commit pass).
- **Correction:** `deferred-work.md:405-410` was already retracted (the
  reproduction passed tempo arguments in the wrong order and derived the
  region start from `bar * floor(barLength)` instead of
  `Transport::barStartSamples`); `tests/EngineTests.cpp` "story 15: a
  real-length source in a 4-bar region at bar 17 plays once, then silence" is
  the regression guard, with a 12-bar silent tail.
- Architecture `.memlog.md` note appended (AD-20 refined: one-shot re-anchor
  and locate-origin prefill exception).

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa` (no render-path change).
- Android `assembleDebug` green; ARM64 `engine_tests` re-run on the Fold7 is an
  OPEN owner leg, and no device release run has happened yet.
- **Owner leg F163: PASSED 2026-12-25** (release APK on the Fold7 `RFCY71NTX8Y`) - three RELEASE runs of the
  plain acceptance leg (`--es acceptance_leg run`): every run `A1 PASS` (continuous 0 -> 120 s, **0 underruns**,
  8/8 strips sounded), `A2 PASS` (voices 10/64, 0 underruns, tempo 100.000 BPM, rate 48000 Hz), `A3 PASS` (8/8
  gestures), `A4 PASS` (undo/redo); no `acceptance: underruns track` lines on any run (the harness logs peak +
  firstAtPlayhead only when non-zero, so no drop positions were published - there were no drops). Strict-zero
  target met. A follow-up `verify` reported restore FAIL only because the pass had edited the acceptance project
  by touch in between (not a defect).
- ARM64 `engine_tests` re-run on the Fold7: OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- Three-lens review gate: NOT run yet.
- Owner legs: F163 PASSED 2026-12-25; ARM64 `engine_tests` re-run OPEN.
- Status: `review`.

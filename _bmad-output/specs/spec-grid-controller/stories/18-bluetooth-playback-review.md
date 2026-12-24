---
title: 'Story 18 — Bluetooth playback review'
type: 'feature'
created: '2026-12-03'
status: 'done'
route: 'dispatch'
baseline_commit: edbc9fc
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** CAP-15 unimplemented: Bluetooth must work as sole output for playback review with a persistent timing warning; performance and microphone input must be disabled by the engine gate; restore without restarting playback. Drives story 11's micCaptureAllowed gate. One output device; transport position survives reopen (AD-12).

**Approach:** Detect Bluetooth output route; set engine gate (micCaptureAllowed + performance capture disabled) engine-owned per buffer (AD-21); show persistent timing warning; restore on route change without restarting playback; transport position survives reopen (AD-12).

## Decisions

- **D1 Sole output.** Bluetooth is the only output when active (no split).
- **D2 Engine gate.** AD-21 engine-owned, evaluated per buffer; shells never duplicate.
- **D3 micCaptureAllowed.** Driven by Bluetooth state (story 11's gate).
- **D4 Transport survives.** Reopen keeps transport position (AD-12).

## Boundaries & Constraints

**Always:** AD-12, AD-21; one output device.
**Never:** No split output; no Bluetooth for performance/recording monitoring.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Bluetooth connect | Route change | Sole output; persistent timing warning | Refuse performance/mic |
| Performance attempt | While BT active | Refused naming reason | - |
| Mic record attempt | While BT active | Refused (micCaptureAllowed false) | - |
| Route restore | BT disconnect | Gate clears; playback continues; transport position survives | - |

## Code Map

- `core/engine/...` — micCaptureAllowed gate (AD-21)
- `shells/...` — route detection + warning UI
- `core/io/IAudioOutputPort` — device reopen (AD-12)

## Tasks & Acceptance

**Execution:**
- [x] Route detection both shells
- [x] Engine gate wiring (AD-21)
- [x] Persistent timing warning UI
- [x] micCaptureAllowed drive (story 11)
- [x] Restore without restart + transport survival (AD-12)

**Acceptance Criteria:**
- Given Bluetooth as sole output, performance and mic recording are disabled with a stated reason.
- Given Bluetooth active, a persistent timing warning is visible.
- Given route restore, playback continues without restart and transport position survives.
- Given micCaptureAllowed gate, it flips false on BT connect and true on disconnect.

## Implementation Notes

- Output-route-change reopen deferred from story 2 settles here (ledger alternate path).
- **D1/D2 (gate composition):** `Engine::setPlaybackOnly(bool)` is ONE engine-owned target-state command (the `padMuteSet` pattern; idempotent, `playbackOnlyGeneration` bumps on CHANGE only). The story-11 mic gate is composed in one place, `refreshMicGate()`: published `micCaptureAllowed = micCaptureRequested && ! playbackOnly`, so a Bluetooth disconnect never re-opens a gate something else closed; the mic generation counts changes of the published value only. The story-11 smoke/telemetry contract is unchanged.
- **Activation (engine thread, `applyCommand`):** a capturing take commits truncated (`commitTake`), a count-in rolls back (`cancelCaptureSchedule`), an armed arrangement capture commits and disarms (`commitArrangementTake`), and `recordArmed` is cleared. The `transportPlay` arm branch is also guarded, so no play press can open a capture under the gate.
- **Performance refusal (AD-21/AD-23):** `drainIngress` drops a live, pad-carrying, non-audition event before recording/triggering and publishes `RefusalCode::performanceRefused` with the cumulative count (`numberA`) and the pad id (`numberB`). Note-off releases always pass (a refused release would sustain a looped note). `IngressSource::audition` tags the shared-UI previews (band + key-zone) and hash-level hits (padId −1) so playback previews still sound. Sequenced events and note-repeat suppression: `renderBlock` skips the repeat window while the flag is set; the sequencer window keeps playing.
- **Record/capture refusal:** `recordArmSet(true)` and `captureArmSet(true)` refuse with `commandRefused` naming "playback-only (Bluetooth)"; disarms always work. Mic capture is refused through the existing story-11 gate (the shells' cards and finalise paths now name Bluetooth as the reason); an open mic take is finalised truncated by the existing 10 Hz gate observation.
- **Route detection (AD-12):** new core port `io::IOutputRouteSource` classifies only — it never reopens and never enforces. `shells/windows/WasapiOutputRouteSource` reads the default console render endpoint's friendly/interface/instance names (positive Bluetooth marker match; `unknown` on a failed query, treated as not-Bluetooth). `shells/android/AaudioOutputRouteSource` calls `MainActivity.classifyOutputRoute`/`describeOutputRoute` (static JNI, the established pattern) with the live AAudio stream's device id (`AaudioAudioPort::currentDeviceId`) matched against `AudioManager.getDevices(GET_DEVICES_OUTPUTS)` and the attributes/default list as fallbacks; any `TYPE_BLUETOOTH_*`/`TYPE_BLE_*` classifies as Bluetooth. Both shells poll every tenth 10 Hz tick (1 Hz) and immediately after a reopen, and send `setPlaybackOnly` only on a classified change. An `unknown` classification (a failed query or a classifier exception) is NOT evidence of a wired route: the shells keep the last KNOWN gate state (sticky), so a transient failure never re-enables performance/mic while Bluetooth may still be the output; only a positive bluetooth/wired result moves the gate. Reopening stays in `pollDeviceChange` (AD-12), so transport position is untouched.
- **UI (shared `ui/`, AD-1):** `MainView::TransportState` gains `playbackOnly`; a full-width §2 danger band ("BLUETOOTH: PLAYBACK ONLY - TIMING UNRELIABLE", `warningH` 26 px) shows on every device, the latency chip is replaced by a danger "BT route" cell, and the Rec button is dimmed. A record tap under the mode forwards the ARM target without flipping the commanded overlay (the engine's refusal is the visible reason). `PadGrid::setPerformanceDisabled` paints a 2 px danger outline and changes no geometry. The pane area is trimmed by the band height on activation (a reflow only — nothing restarts).
- The Windows heuristic is a test-bed convenience (CAP-15 binds the Fold7) and is ledgered; the Java/JNI classifier is compile-checked only (standing shell-harness ledger class).

## Verification

- `build-windows.bat test` green (2026-12-03): `gc_core_tests` **288 cases / 222,463 assertions** (+10 story-18 cases in `tests/EngineTests.cpp`), `gc_ui_tests` **91 cases / 1,788 assertions** (+4 story-18 cases in `tests/PadGridTests.cpp`), deterministic golden `affb3e0eddf2a747` unchanged.
- Windows smoke exe (no args) exit 0, including the new playback-only leg (gate + generation, mic-gate close, record-arm refusal, a pad hit refused with the count, clean restore).
- `gradlew assembleDebug` and `assembleRelease` green (VS dev shell + Studio JBR) — the Java classifier + JNI source compile for arm64-v8a.

**Owner device legs (recorded P 2026-12-10 as rows F115-F124, including a 10 min 37 s Bluetooth run with no dropout):** `build-fold7.bat install`; connect Bluetooth during playback (warning band appears, pad hits and Rec refuse with the stated reason, audio/transport continue with no restart), disconnect (gate clears, transport position preserved), a call/focus loss while gated, a 10-minute Bluetooth mix with no dropout, the cover-screen warning band, and the ARM64 `engine_tests` golden re-run (`affb3e0eddf2a747`).

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 18.
- 2026-12-03: implemented (CAP-15; AD-12/AD-21/AD-22/AD-24); gate composition recorded in the memlog (one published mic gate = request AND NOT playback-only; audition tagged through the ingress source).

## Review Triage Log

(none yet — implementation verified by the test/QA phase; a formal review loop is the next step if requested)

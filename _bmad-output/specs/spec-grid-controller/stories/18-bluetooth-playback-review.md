---
title: 'Story 18 — Bluetooth playback review'
type: 'feature'
created: '2026-12-03'
status: 'backlog'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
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
- [ ] Route detection both shells
- [ ] Engine gate wiring (AD-21)
- [ ] Persistent timing warning UI
- [ ] micCaptureAllowed drive (story 11)
- [ ] Restore without restart + transport survival (AD-12)

**Acceptance Criteria:**
- Given Bluetooth as sole output, performance and mic recording are disabled with a stated reason.
- Given Bluetooth active, a persistent timing warning is visible.
- Given route restore, playback continues without restart and transport position survives.
- Given micCaptureAllowed gate, it flips false on BT connect and true on disconnect.

## Implementation Notes

- Output-route-change reopen deferred from story 2 settles here (ledger alternate path).

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 18.

## Review Triage Log

(none yet)

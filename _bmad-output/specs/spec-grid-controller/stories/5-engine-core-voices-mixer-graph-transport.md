---
title: 'Story 5 — Engine core: voices, mixer graph, transport'
type: 'feature'
created: '2026-11-26'
status: 'done'
route: 'dispatch'
baseline_commit: 06521cf0f3f23644491c1448e7cb974bf6d06a6c
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The core has ports, the project container, the library, and a transient one-shot audition, but no engine — there are no voices, no mixer graph, no transport, so nothing can play a project. Every playback capability (CAP-4/6/7/8/11/12) is blocked on it.

**Approach:** Build `gc::core::engine` on the AD-3 boundary: one engine thread (`ThreadRole::engineThread`) drains a bounded SPSC command channel (sequence numbers, explicit target states — AD-22), builds immutable copy-on-write snapshots exchanged to the RT callback at buffer boundaries, and publishes lock-free telemetry. The RT side is a fixed-capacity preallocated voice pool (64 stereo), mixer graph (8 strips + master, insert/send structure reserved), and transport/metronome whose only time authority is the audio stream's sample position (AD-4); the metronome voice lives outside the user budget (AD-5). Sample data is immutable, shared, refcounted pool entries hydrated off-RT from the story-4 blob store at project rate (AD-6/AD-19). A minimal note-ingress channel exists from birth so the single RT enforcement point for live and sequenced hits (AD-18/AD-23) is established before any UI lands.

## Boundaries & Constraints

**Always:**
- AD-3: the RT callback allocates nothing, locks nothing, does no file I/O, never blocks; UI→engine commands enter only through one bounded lock-free SPSC queue; engine→UI traffic only through lock-free telemetry; engine state read by RT is immutable snapshots swapped at buffer boundaries. No mutex crosses the RT boundary.
- AD-22: every engine command carries an explicit target end-state (never a bare toggle) and a monotonic sequence number; the engine applies each at most once; telemetry carries the last-applied watermark.
- AD-5: capacity is reserved at the `kMax*` budget maxima and reused — reservation, not eager commit (voices preallocated; pool entries hydrated on demand). Exceeding any budget is refused with a visible reason, identically on both platforms — never a silent drop or steal. The metronome voice is preallocated outside the 64-voice user budget.
- AD-6/AD-19: sample data is immutable and shared; decoded and resampled to the project rate once at first use on the engine thread, never per voice; pool entries are refcounted — RT acquires/releases, the non-RT side reclaims an entry only after the RT-visible refcount reaches zero; the 512 MB pool bound is enforced with a visible refusal carrying the numbers.
- AD-4: the playhead derives from the callback's `samplePosition` argument; the UI reads time only from telemetry and never runs a competing clock.
- AD-24: transport position/state is engine state (snapshot/telemetry-exchanged, not persisted, not undoable); tempo, track level/pan/sends stay project state reached through the existing doc commands; nothing UI-transient enters engine state.
- AD-8: any new constant (metronome click shape/gain, velocity gain mapping) is defined once in `core/Constants.h`.
- Conventions: namespace `gc::core::engine`; positions are `int64` samples at the project rate; every refusal surfaces a visible reason string.

**Never:**
- No sequencer/pattern scheduling (story 9), no pads/programs/choke groups (stories 6–7), no melodic pitch handling (story 13) — a voice is a stereo one-shot with a velocity-derived gain.
- No built-in effect DSP — insert slots and the 4 send buses are capacity-reserved passthrough until story 14 preallocates per-type instances.
- No audio-track streaming from disk (story 16) — the pool is RAM-only.
- No shell timer driving `ProjectController::tick()` (deferred-work ledger: first UI-shell story), and no UI work beyond the smoke legs.
- No device-rate conversion machinery — the stream is opened at the doc's project rate or refused visibly; conversion arrives when a device can force a rate (Bluetooth, story 18).
- No changes to the `AudioClientCallback`/`IAudioIoPort` vtables, the audition contract, undo/gate discipline, JUCE pins, warning flags, or either keystore.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Trigger while entry not hydrated | Hit references a blob hash unknown to RT | Engine thread hydrates from the blob store, publishes in the next snapshot; voice starts at that boundary | Hydration failure → visible telemetry reason naming the hash; no voice |
| Budget-exceeded voice | 64 voices active, one more hit | Trigger refused; telemetry reason "voice budget exhausted"; all 64 voices unaffected | Visible, deterministic |
| Pool over budget | Hydration would push decoded PCM past `kSamplePoolBytes` | Visible refusal with the numbers before any RT publish | Existing entries intact |
| Reclaim after release | Last voice releases an entry | Engine thread reclaims after RT refcount reaches zero; freed bytes restore budget headroom | Re-hydration works |
| Stop / locate / device reopen | Stop mid-project; Windows poll loop reopens stream | Position preserved and resumable; playhead = sample-position derivation throughout | Adapter errors surface via existing `rtErrors_` counters |
| Mixer/tempo command mid-play | `SetTrackMixerCommand` / `SetTempoCommand` while playing | Change audible exactly at a buffer boundary; transport math re-derives without drift | N/A |
| SPSC queue full | Pending commands exceed capacity | Push refuses visibly with a bounded back-off contract on the UI side | No overwrite, no allocation, no blocking of RT |
| Metronome under full load | Metronome on, 64 voices busy | Click still renders every beat | N/A |

</frozen-after-approval>

## Code Map

- `core/io/IAudioIoPort.h` -- `AudioClientCallback` (L48-57) is the RT entry the Engine implements directly — no reshaping; `AudioStreamConfig/Info` (L16-40) carry rate/exclusive/modeReason.
- `core/io/ThreadRoles.h` -- `engineThread` is reserved for this story (L10-16); the engine thread instantiates that role.
- `core/io/AuditionSource.{h,cpp}` -- the RT atomic-flag precedent (h L39-63); stays separate and transient — not pool-integrated.
- `core/Constants.h` -- budgets already present (L12-30): `kMaxVoices 64`, `kMaxTracks 8`, `kMaxInsertsPerTrack 4`, `kMaxMasterInserts 2`, `kMaxSendBuses 4`, `kSamplePoolBytes 512 MiB`; add metronome/gain-mapping constants beside them (AD-8).
- `core/project/ProjectController.{h,cpp}` -- `doc()` const + `undo()`; revision-based change detection is how the engine thread notices doc edits; shells push commands (main.cpp L186-189).
- `core/project/ProjectDoc.h` -- `tempoMilliBpm`, `Track{level 0..1000, pan -100..100, sends, inserts}` (L36-98); codec L307-417; patterns/clips/arrangement stay placeholders (L30-34).
- `core/undo/DocCommands.h` -- `SetTempoCommand` (L33) and `SetTrackMixerCommand` (L75) are the doc-side mutations the engine reflects; no engine ops are added here (engine commands are not project commands).
- `core/undo/QuiescenceGate.h` -- L12-15 pre-commits "engine stories move command traffic onto the SPSC channel; gate discipline carries over unchanged".
- `core/project/Importer.cpp` -- `decodeBounded` internals (channel cap, truncation guard, pinned MP3 success — review rows 3/4/1) are the machinery pool hydration reuses; extract without weakening the guards.
- `shells/windows/main.cpp` -- engine insertion point L350-352 (the client passed to `open`), telemetry printing in the poll loop L365-385; smoke-leg structure L108-325.
- `shells/android/SpikeUi.cpp` + `AudioPort.h` -- wiring L537-556, `SpikePollLoop` L442-510; engine legs report via `adb logcat -s GridController`.
- `tests/TestSupport.h` -- `InjectingFs`/`LogRecorder` reuse; new `tests/EngineTests.cpp` joins `tests/CMakeLists.txt` (L12-24).
- `shells/android/CMakeLists.txt` L77-82 -- the `appfs_adapter_tests` minimal-NDK-exe pattern to copy for an on-device `engine_tests` determinism/budget subset run via adb (AD-7 cross-platform proof).
- Do not touch: JUCE 9.0.6 / doctest pins, both `-isystem`/`-w` suppression blocks, tone legs, `AuditionSource` contract, keystore.

## Tasks & Acceptance

**Execution:**
- [x] `core/engine/SpscQueue.h` -- bounded lock-free SPSC ring (power-of-two capacity, acquire/release head-tail, no allocation after construction) -- AD-3 channel
- [x] `core/engine/EngineCommands.h` -- command variants with target states + monotonic sequence numbers: transport play/stop/locate, metronome enable, non-undoable mixer previews -- AD-22
- [x] `core/engine/EngineSnapshot.h` -- immutable snapshot structs (transport state, tempo, strips, pool entry refs) + lock-free triple-buffer exchange (atomic index, RCU-style; no `atomic<shared_ptr>` lock risk) -- AD-3
- [x] `core/engine/Telemetry.h` -- lock-free telemetry: playhead, playing state, active/max voices, last-applied watermark, fixed-capacity refusal-reason slot (seqlock) -- AD-3/AD-22
- [x] `core/engine/SamplePool.{h,cpp}` -- refcounted immutable entries, hydration on first use from the story-4 store reusing the importer's guarded decode + one deterministic resample to project rate (juce_audio_basics interpolator, fixed constants), 512 MB gate, RT acquire/release, non-RT reclaim at refcount zero -- AD-6/AD-19
- [x] `core/engine/VoicePool.{h,cpp}` -- 64 preallocated stereo voices, RT-only trigger/stop with refusal at budget (reason published), velocity→gain per one documented mapping -- AD-5/AD-18
- [x] `core/engine/MixerGraph.{h,cpp}` -- strips (gain/pan from doc values, formulas documented once) → insert passthrough (capacity reserved) → master; 4 send buses with returns summed to master -- AD-5
- [x] `core/engine/Transport.{h,cpp}` -- position anchored to the callback's `samplePosition`; play/stop/locate at buffer boundaries; tempo→samples-per-beat math; preallocated metronome voice outside the user budget rendering deterministic clicks -- AD-4/AD-5
- [x] `core/engine/Engine.{h,cpp}` -- engine thread (drains SPSC, notices doc revisions, hydrates pool, rebuilds/publishes snapshots, builds telemetry), minimal note-ingress lock-free channel consumed by RT at buffer start, `AudioClientCallback` implementation -- AD-2/AD-3/AD-23
- [x] `core/Constants.h` -- metronome click shape/gain, voice velocity-gain mapping constants -- AD-8
- [x] `core/CMakeLists.txt` -- engine sources into `gc_core` (juce_audio_basics already linked; no new modules) -- build
- [x] `tests/EngineTests.cpp`, `tests/CMakeLists.txt` -- deterministic pull-driver (calls `processAudio` directly with prepared buffers): matrix rows, transport math, pool refcount lifecycle, SPSC order/full/empty, snapshot boundary application, allocation-sentinel render test, determinism golden -- AD-7 + matrix
- [x] `shells/windows/main.cpp` -- engine smoke leg: open stream with the engine as client, trigger imported sample via ingress (audible), transport play with metronome, over-budget trigger refusal printed, stop/locate/telemetry printed -- verification
- [x] `shells/android/SpikeUi.cpp` + Android `CMakeLists.txt` -- engine consume leg (logcat: trigger/metronome/refusal) + on-device `engine_tests` exe (determinism golden + budget refusal subset) run via adb -- AD-7 on ARM64

**Acceptance Criteria:**
- Given identical pool PCM and identical trigger/transport sequences, when the same render is driven on Windows and on the Fold7 (adb `engine_tests`), then the output buffers are bit-identical.
- Given 64 active voices, when one more trigger arrives, then it is refused with a visible telemetry reason and all 64 voices continue unaffected.
- Given all 64 voices busy with the metronome enabled, when a beat boundary passes, then the click still renders.
- Given the allocation sentinel armed, when the engine renders N buffers with active voices, mixer traffic, and transport motion, then zero allocations occur in the render path.
- Given play/stop/locate commands with sequence numbers, when applied, then the telemetry watermark advances, the playhead always equals the sample-position derivation, stop preserves position, and a duplicate stale command applies at most once.
- Given a mixer or tempo command while playing, when the next buffer renders, then the change lands exactly at a buffer boundary with no dropout and no drift in the beat grid.
- Given a pool entry released by every voice, when the engine thread reclaims it, then the freed bytes restore budget headroom and a later trigger re-hydrates cleanly.
- Given `ctest`, all cases are green with the build warning-free under `/W4 /WX`; the adb `engine_tests` legs pass on the Fold7; both shell smokes exit 0.

## Implementation Notes

- The engine is owned by the shell's process-lifetime object (AD-2) and constructed with the ports it needs; it reads the doc through `ProjectController::doc()` on the engine thread only.
- Snapshot exchange is a fixed 3-slot triple buffer with an atomic index; RT loads the index once per buffer and reads only that slot — no locks, no allocation.
- Velocity→gain and level/pan mappings are linear formulas documented once in the engine (`level 1000` = unity); character choices (equal-power pan, click shape) are refinable when their owning stories land.
- The allocation-sentinel test uses a counting global `operator new` guarded by an atomic flag scoped to the render; if JUCE-internal allocation proves unavoidable inside the callback contract, the sentinel narrows to engine-owned code and the result is recorded here.
  - *Result (implementation, 2026-11-26):* no narrowing was needed — the sentinel measured zero allocations across armed renders with active voices, mixer traffic and transport motion (the pull-driver's own buffers are prepared outside the armed region).
- *Pan law (implementation, 2026-11-26):* the equal-power pan is implemented as a constant-power **linear-power taper** — `gainL = sqrt((100-pan)/200)`, `gainR = sqrt((100+pan)/200)` — because IEEE `sqrt` is exactly rounded and therefore bit-identical across targets, while `cos`/`sin` are not (AD-7). The cosine-taper character refinement lands with the pan-owning story.

## Design Notes

```text
UI thread ──SPSC commands──▶ engine thread ──triple-buffer publish──▶ RT reads slot (no lock)
                                   │  hydrates pool entries (decode+resample once)
     ▲──lock-free telemetry────────┘
RT: ingress ring first → transport/metronome → voices → strips→sends→master → out
```

- Beat grid: `samplesPerBeat = rate * 60'000'000 / tempoMilliBpm`; boundaries derived from the anchored sample position each buffer — tempo changes never drift.
  - *Correction (implementation, 2026-11-26):* that literal formula carries a stray factor of 1000 (at 48 kHz / 120 BPM it computes 24,000,000 samples per beat — 500 s). The implemented integer-exact form is `samplesPerBeat = rateHz * 60'000 / tempoMilliBpm` (seconds/beat = 60'000 / tempoMilliBpm), verified by the story-5 tests and the audible metronome on both targets.
- Refusals on RT are enum + fixed char slot in telemetry; strings are materialised only on the UI side.

## Verification

**Commands:**
- `& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release` -- expected: configure succeeds
- `cmake --build build` -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all cases green incl. `EngineTests`
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: smoke gains the engine leg, exit 0, no visible-reason lines; sample + metronome audible by ear
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug` from `shells/android/`, then `adb logcat -s GridController` and `adb shell /data/local/tmp/engine_tests` -- expected: engine consume leg resolves on the Fold7; determinism/budget legs pass

**Manual checks (if no CLI):**
- Owner hands-check: audible sample trigger through the engine and metronome clicks on both devices; latency numbers noted for the owner's buffer-grant decision (ledger: Windows 3840 / Fold7 1536 vs the 128–256 window).

## Review Triage Log (step-04, 2026-11-27)

| # | Layer | Location | Finding | Verdict | Evidence / disposition |
|---|-------|----------|---------|---------|------------------------|
| 1 | blind-hunter | `core/engine/Transport.cpp:41-58` | Metronome clicks are truncated at sub-block boundaries — the beat loop starts at the first beat ≥ p0, so a click whose 240-sample tail crosses the sub-block end is never continued | medium | Verified by read: no look-back beat exists, and a click starting past offset 16 of a 256-frame sub-block loses its tail — most clicks vary audibly with their position. → patch |
| 2 | blind-hunter | `core/engine/Engine.cpp` (processAudio) | The metronome renders while the transport is stopped — a stopped position on/near a beat boundary re-triggers the click every buffer, indefinitely | medium | Verified by read: `renderMetronome` is called unconditionally; stopped, the transport window is identical every buffer. → patch (gate on `isPlaying()`) |
| 3 | edge-case | `core/engine/Engine.cpp` (processAudio ops) | One-shot transport ops apply in fixed play→stop→locate order, not command-sequence order — a stop→locate→play burst drained in one iteration ends stopped though play was the later command | medium | Verified by read: sequence numbers gate at-most-once but the application order is by kind; AD-22 resolves conflicts "by command sequence". A restart gesture breaks. → patch (apply in sequence order) |
| 4 | edge-case + blind-hunter + verification-gap | `core/engine/Engine.cpp:328-343, 505-540` | Pending hits resolve only against the single newest telemetry refusal and never re-request hydration — a second concurrent hydration failure, or a doc revision un-mapping a requested entry, leaves the hit stuck forever: no voice, no refusal, a leaked retry slot | medium | Verified by read: `resolvePendingHits` drops only the hash in `snapshot.refusal.detail`; `retainOnly` keep-keys are doc assets only; no re-request path exists. → patch (re-request still-missing pending hits, bounded, so every stuck hit keeps surfacing visibly) |
| 5 | verification-gap | `tests/EngineTests.cpp` (mixer boundary test) | The AD-10 gesture-preview overlay and its revision-clear are never observed — deleting the overlay loop (or making the clear a no-op) keeps every test green | medium | Pre-verified by the layer's filed evidence (port call sites traced; demonstration mutation passes the suite). → patch (extend the boundary test: preview gain audible, then the committed command restores the doc gain) |
| 6 | verification-gap | `core/engine/Engine.cpp:118-127` | The note-ingress refusal contract (64-digit lowercase hex, velocity 1..127) is untested — deleting either check passes the suite | medium | Pre-verified by the layer's filed evidence; AD-23's single entry point regresses silently. → patch (refusal test beside the SPSC-full test) |
| 7 | verification-gap | `core/engine/Engine.cpp:214-221` | The negative-locate refusal is untested — deleting the guard drives the playhead negative with no failing assertion | low | Pre-verified by the layer's filed evidence. → patch (one harness leg) |
| 8 | blind-hunter + edge-case | `core/engine/Engine.cpp:237-253` | Mixer previews are silently dropped when all preview slots are full — AD-5's visible-reason rule violated | low | Verified by read: no refusal when no slot is free; reachable with a doc carrying more distinct track ids than the 8-slot table. → patch (refuse visibly) |
| 9 | blind-hunter + edge-case | `core/engine/Engine.cpp:269-274, 304-312` | `setMixerPreview` never validates level/pan — level 5000 renders a 5× gain; pan beyond ±100 makes `sqrt` of a negative (NaN into every output) | low | Verified by read: the doc path is codec-validated but the preview port is not, while `triggerSample` validates velocity — inconsistent ingress discipline. → patch (validate at the port) |
| 10 | blind-hunter + edge-case | `core/engine/Engine.cpp:328-343` | Doc assets beyond the 256-entry pool map are silently dropped from the keep set — extras never hydrate and older entries un-map/reclaim while still referenced | low | Verified by read: the keep-keys loop breaks at capacity with no refusal. → patch (visible refusal with the numbers) |
| 11 | blind-hunter | `core/engine/Telemetry.h:18` | `RefusalCode::samplePoolExhausted` is never emitted — pool-budget refusals surface as `hydrationFailed`, so the documented numberA/numberB contract is dead | low | Verified by grep: one occurrence (the definition). → patch (delete the dead code and its doc line) |
| 12 | blind-hunter + edge-case | `core/engine/Engine.h:185` | `publishRtTelemetry` is declared but never defined or called | low | Verified by grep. → patch (delete) |
| 13 | blind-hunter | `core/engine/Engine.h` (RT state) | `pendingHits_[16]` hardcodes the constant declared eleven lines above | low | Verified by read. → patch (use `kMaxPendingHits`) |
| 14 | blind-hunter + verification-gap | `shells/windows/main.cpp:472` | The smoke logs "(132 -> 96 BPM grid)" but the command is 120000→96000 on a fresh project — printed evidence wrong | low | Verified: `SetTempoCommand (120000, 96000)`; 132000 exists only in the test scenario. → patch (fix the label) |
| 15 | blind-hunter | `shells/windows/main.cpp` (engine smoke) | Two failure paths return without `audioPort.close()`/`engine.stop()`, unlike every other path | low | Verified by read. → patch (mirror the cleanup) |
| 16 | blind-hunter | `shells/android/SpikeUi.cpp` (engine leg) | The Android smoke ignores `PortStatus` from stop/locate/play and the trigger loop — the leg can "pass" with every command refused | low | Verified by read: `juce::ignoreUnused` throughout; the Windows leg checks the same calls. → patch (check and log) |
| 17 | blind-hunter | `tests/EngineTests.cpp:35-45` | The allocation sentinel hooks only the unsized `operator new`/`delete` — over-aligned allocations bypass the count | low | Verified by read: the C++17 `align_val_t` forms are unhooked. → patch (add the aligned forms) |
| 18 | blind-hunter | `_bmad-output/implementation-artifacts/deferred-work.md` (new entry) | "well inside the ±5 ms CAP-4 envelope at the observed buffer grants" is false arithmetic — one buffer at the observed grants is 32–80 ms | low | Verified: grants 3840/1536 frames; the claim is this diff's own text. → patch (correct the entry — an uncommitted part of this diff) |
| 19 | blind-hunter | `_bmad-output/implementation-artifacts/deferred-work.md` (new entry) | "pan motion included via the mixer-command leg" is false — `SetTrackMixerCommand (1, 100, 0, 500, 0)` moves level only | low | Verified: signature `(id, levelBefore, panBefore, levelAfter, panAfter)`; pan 0→0. → patch (correct the entry text) |
| 20 | edge-case | `core/engine/Engine.cpp:26-28` | `start()` check-then-act on `running_` — two concurrent starts spawn two engine threads against a single-consumer queue | low | Verified by read: load-then-store, no CAS; single-threaded callers today. → patch (compare-and-swap) |
| 21 | edge-case | `core/engine/Engine.cpp:214-221` | The locate target is unbounded above — a near-INT64_MAX target overflows the anchor arithmetic (UB) | low | Verified: only `< 0` is refused. → patch (upper-bound refusal mirroring the negative one) |
| 22 | edge-case | `core/engine/Engine.cpp` (RT refusal relay) | Engine refusals relay into RT telemetry only when their stamp beats the RT's own independent counter — RT refusals suppress newer engine refusals | low | Verified by read: two independent stamp counters compared; engine refusals stay visible via the engine telemetry frame and the log. → patch (track the last-relayed engine stamp separately) |
| 23 | edge-case | `core/engine/VoicePool.cpp` + `MixerGraph.cpp` | A voice's trigger-time strip index can exceed a later snapshot's strip count (AddTrack undone mid-ring) — the voice renders into an unsummed accumulator and vanishes | low | Verified by read: `process` sums strips `0..stripCount-1`; the index is stored for the voice's life. → patch (revalidate the index against the rendering snapshot) |
| 24 | blind-hunter | `core/engine/Engine.cpp:118-127` vs `core/engine/SamplePool.cpp` | Hash discipline inconsistent — the ingress port refuses uppercase, hydration lowercases its input | low | Corrected on patch verification: `triggerSample` already canonicalized (lowercased) before validating, so the filed claim was false as stated — the real gap was the untested behavior, now locked by a test asserting uppercase is accepted and canonicalized. → patch (test only) |
| 25 | verification-gap | `shells/android` (engine_tests) | The ARM64 determinism golden runs only via a manual adb step — nothing automated re-runs it after this story | low | Pre-verified by the layer's filed evidence; a physical Fold7 cannot join ctest and story-4's `appfs_adapter_tests` set the same pattern; the ledger records the observed run. → defer |
| 26 | edge-case | `core/engine/Transport.cpp:60-77` | `p0 × tempoMilliBpm` can overflow int64 | false | Needs p0 > 2^63/120000 ≈ 7.7e13 samples ≈ 44,500 session-hours at 48 kHz; `Transport.h` documents the bound. Unreachable. |
| 27 | blind-hunter | `core/engine/Engine.cpp:276-279` | Out-of-range send buses are silently skipped in `rebuildStripsFromDoc` | false | The doc codec refuses a bus outside 1..4 at the boundary (`ProjectDoc.h:246-248`); the skip is unreachable defence in depth. |
| 28 | blind-hunter | `core/engine/Engine.h` (`runEngineLoopOnce`) | The test seam races if called while the engine thread runs | low | Documented test-only seam with single-threaded callers; the fix adds a guard for undemonstrated misuse. Rejected per the low rule. |
| 29 | blind-hunter | `tests/` (various) | Untested: the device-reopen row, `ingressQueueFull`, `clearMixerPreview`, the >8-track strip refusal | low | Position preservation is tested and the adapters' reopen continuity is verified by trace; the adapter reopen test gap is the pre-existing story-2 ledger item; the remaining branches mirror tested shapes and the #5 patch covers the preview-clear path. Rejected per the low rule. |

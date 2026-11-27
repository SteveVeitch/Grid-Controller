---
title: 'Story 6 — Pad grid and performance ingress'
type: 'feature'
created: '2026-11-27'
status: 'in-review'
route: 'dispatch'
review_loop_iteration: 0
baseline_commit: 1e8d0a562c1251d1ff2d059ce0cf5bca37e346a1
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The engine can only be triggered by smoke legs calling `triggerSample` with a hand-supplied hash — there is no pad surface. CAP-4, the owner's primary performance interaction, is blocked: no 4×4 grid, no 8 banks, no multitouch, no assigned/playing/muted/selected states, and no touch-to-RT path with a measured latency model.

**Approach:** Create the shared `ui/` JUCE component tree (AD-1) whose PadGrid component both shells host; add pad assignment as project state (typed doc fields, an undoable `SetPadAssignmentCommand`, container format v2 with a v1→v2 migration); extend the AD-23 note-ingress with pad identity and a capture stream position converted by one documented input-latency model (AD-4); add pad mute as engine state (AD-22 target-state command → snapshot mask → RT enforcement) and pad playing as an RT telemetry mask; both shells host the grid (Windows via a `--ui` mode of the existing exe, Android replacing the spike content), and the shells' UI finally runs the timer that drives `ProjectController::tick()` (settles the ledger item).

## Boundaries & Constraints

**Always:**
- AD-23: every pad hit enters through the one note-ingress port — never the edit-command queue, never direct engine calls. The ring's bounded, lock-free contract is unchanged.
- AD-4: ONE documented input-latency model, defined once in the core, identical per platform: the shell stamps each touch from the OS event timestamp via its audio adapter's (stream position, monotonic clock) anchor pair; the UI never synthesises musical time. Touch-to-RT latency is measured on both targets and recorded — never assumed.
- AD-24: each rendered pad flag has exactly one home — assigned = project doc (via commands), playing = RT telemetry mask, muted = engine state (command → snapshot mask; RT blocks new triggers on muted pads and cuts their active voices at the next buffer), selected and bank = UI-transient. No flag has a second home. Pad selection: the last-touched pad becomes selected (owner decision, 2026-11-27).
- AD-10: assignment changes are undoable commands — inverse diffs, pre-state verification, hash canonicalised lowercase at the boundary, ranges mirrored with the loader, a persisted-history factory branch. `RemoveAssetCommand` cascades: removing an asset also clears pad entries referencing its hash, in one command whose inverse restores both.
- AD-22: mute commands carry explicit target end-states and sequence numbers.
- AD-9: container `format_version` becomes 2; load accepts `1 ≤ version ≤ current` and migrates (absent pad entries read as unassigned) — the LibraryIndex pattern; a newer version refuses visibly.
- AD-7: the deterministic golden scenario's triggers keep capture = consuming boundary, so the pinned hash `affb3e0eddf2a747` holds without a re-pin.
- AD-8: every new constant (bank/pad counts, default velocity, no-track sentinel) is defined once in `core/Constants.h`.
- AD-5: the render path stays allocation-free; pad masks and counters are fixed-capacity (128 pads, static-asserted against the mask width).
- Conventions: `gc::core::*` / `ui` namespaces, `int64` sample positions, every refusal surfaces a visible reason.

**Never:**
- No drum-program work (story 7): no layers, per-layer parameters, choke or mute GROUPS, and no pad→track routing — pad hits render to the master strip via a documented no-track sentinel until the program story owns routing.
- No Android share-sheet receive — deferred to story 17 by the owner at story-6 planning (2026-11-27), keeping this story single-goal; the deferred-work ledger entry points there.
- No velocity-tier UI (story 8): hits carry the fixed default velocity (90, Medium) only.
- No sequencer, melodic, fold-choreography (layout reflow beyond responsive `resized()`), cover-display-move, Bluetooth-gate, or export work (stories 9/12/17/18/16).
- No removal of the Windows console smoke harness — `--ui` is additive; default (no args) keeps the smoke legs and exit-0 contract.
- No changes to: the `AudioClientCallback`/`IAudioIoPort` vtables, the audition contract, undo/gate discipline, JUCE 9.0.6 / doctest pins, the `-isystem`/`-w` suppression treatment, the app id, or the keystore.
- No assumed latency numbers: measured on both targets, recorded with the numbers.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Tap assigned pad, engine running | Touch-down in play mode | One ingress event (pad id + capture position); voice triggers at the next buffer boundary; pad shows playing (RT mask) | — |
| Tap unassigned pad | Play mode, empty assignment | No ingress event, no sound; pad visibly unassigned | Silent by design |
| Tap muted pad | Mute mask set | RT drops the hit by design; pad renders muted from engine telemetry | The mute flag is the visible reason; no refusal stamp |
| 16 simultaneous touches | Distinct fingers (duplicates per pad allowed) | 16 distinct ordered ingress events, none dropped or doubled | Ring full → visible back-off refusal naming capacity (256) |
| Mute an actively sounding pad | Mute command while voice active | New triggers blocked; active voices cut at the next buffer boundary | — |
| Assignment replace | Assign over an occupied pad | One command replaces the hash; undo restores the prior hash exactly | Pre-state verified; malformed/short/non-hex hash refused visibly |
| Bad bank/pad in command | bank ≥ 8 or pad ≥ 16 | Refused visibly, stack untouched | Same constants as the loader |
| Asset removed while a pad references it | `RemoveAssetCommand` | The pad entry is cleared in the same command; undo restores asset + assignment together | No orphaned doc refs ever render |
| Remove track referenced by nothing else | Track removed | Pad hits are unaffected (no routing) | N/A |
| Capture position anomalies | Stamp ahead of the consuming boundary, or stale | Clamped to the consuming boundary (start immediately); staleness bounded by ring depth and visible in the measured deltas | Documented clamp; no refusal |
| Bank switch | Tap a bank button | Grid re-renders that bank's 16 pads with all four flags; bank is UI-transient (never persisted, never engine state) | — |
| Save/reload with assignments | Round trip | Assignments persist; persisted undo history rebuilds via the factory branch | Malformed persisted record refused visibly |
| Load a v1 project | Pre-story-6 file | Loads with all pads unassigned; next save stamps version 2 | Version > 2 refuses visibly |

</frozen-after-approval>

## Code Map

- `core/engine/Engine.h:100,124,131-136,204` + `core/engine/Engine.cpp:136-159` -- `triggerSample(hashHex, trackId, velocity)` and `SpscQueue<NoteEvent, 256>` ingress: the port story 6 extends with padId + captureStreamPosition; validation/canonicalisation precedent to keep.
- `core/engine/Engine.cpp:571-598,517-569,653-654` -- pending-hit hydration + RT drain at buffer start (resolvePendingHits → drainIngress): reuse unchanged; pad-mute check slots in at drain time.
- `core/engine/EngineCommands.h:24-50` + `Engine.cpp:214-218` -- command variants + sequence discipline (AD-22): add `padMuteSet` here, apply on the engine thread like `mixerPreviewSet`.
- `core/engine/EngineSnapshot.h:47-76` -- snapshot struct + `SnapshotExchange` triple buffer: add the pad-mute mask (2×uint64).
- `core/engine/Telemetry.h:14-65` -- `RefusalCode`, seqlock frames: add `padMuteMask` (engine frame) and `padActiveMask` (RT frame); keep frames trivially copyable.
- `core/engine/VoicePool.h:35` + `VoicePool.cpp:9-37,39-82` -- trigger contract and render order: add padId, a release-voices-for-pad op (mute cut), and per-voice pad id for the RT active-mask walk (64 voices, per buffer).
- `core/engine/Engine.cpp:344-389` -- `noticeDocRevision`: pads need no engine-side doc read (ingress carries the hash); confirm no new revision coupling.
- `core/project/ProjectDoc.h:28,30-34,52-98,113-154,156-164,285-305,307-336,338-417` -- doc struct, codec pairs, requireInt/isHexString validators, `kCurrentFormatVersion`: add the typed pad entries + `padToVar/FromVar`, bump to 2.
- `core/project/Container.cpp:12-31,33-92` (gate at L74-79) -- atomic save; relax the equality-strict version gate to `1 ≤ v ≤ current` (LibraryIndex::load is the template).
- `core/undo/DocCommands.h:205-271,278-361` -- `AddAsset/RemoveAsset` (the command template) + `makeCommandPairFromRecord` factory: add `setPadAssignment` branch; extend RemoveAsset with the pad cascade.
- `core/undo/UndoStack.h:35-53,98-105,124-193` -- push/undo/redo discipline + persisted history: unchanged; `revision()` is how the engine notices doc edits.
- `core/io/` -- new `InputLatency.h` (header-only): the model formula + clock contract, referenced by both shells.
- `core/Constants.h` -- all budget constants live here: add kPadBanks 8, kPadsPerBank 16, kPadCount 128, kDefaultVelocity 90, kNoTrackId sentinel.
- `ui/` (new) -- `PadGrid.{h,cpp}`: one component painting the 4×4 grid internally (rect hit-testing), bank row, mode row, per-pad flag rendering; `AssignPane` minimal library list (reuses the story-4 index read path).
- `shells/windows/main.cpp:334-524,527-530` -- console smoke structure + engine insertion point: default path keeps smokes (add a pad-ingress leg); `--ui` path creates the message loop + DocumentWindow hosting PadGrid + a Timer driving `tick()` and telemetry polling.
- `shells/windows/CMakeLists.txt:11-15` -- link `juce::juce_gui_basics` (module target already fetched; `grid-controller-windows` is already in the root -w list, root `CMakeLists.txt:91-99`).
- `shells/android/SpikeUi.cpp:462-590,597-665,669-778` -- SpikeComponent/SpikePollLoop/SpikeApplication: window content becomes PadGrid; keep the launch smoke legs (logcat contract) and the poll loop; engine + audio port stay JUCEApplication-owned (AD-2); add the tick Timer.
- `shells/android/AndroidManifest.xml` + `app/build.gradle.kts` -- untouched this story (share-sheet receive deferred to story 17 by owner decision)
- `shells/android/CMakeLists.txt:87-99` -- `engine_tests` minimal-NDK-exe pattern: extend `EngineOnDeviceTests.cpp` with the pad-ingress/mute-mask subset.
- `tests/EngineTests.cpp:124-174,234-245,252` + `tests/EngineScenario.h:257-375` -- EngineHarness pull-driver, hashFloats, pinned golden: update scenario trigger calls (capture = consuming boundary → offset 0 → hash holds); new pad tests.
- `tests/ProjectTests.cpp:217-250,328-356,444-486` -- round-trip/undo/persistence conventions; `tests/LibraryTests.cpp:515-569` -- the migration-test template to copy for v1→v2.
- `tests/CMakeLists.txt:12-18` -- new cases join `gc_core_tests` (doctest auto-registers).
- Do not touch: `core/io/IAudioIoPort.h` vtable, `AuditionSource`, the `-isystem`/`-w` blocks (root `CMakeLists.txt:26-28,51-74`; android `CMakeLists.txt:19`), JUCE/doctest pins, keystore, the story-2 vendored Java glue.

## Tasks & Acceptance

**Execution:**
- [x] `core/Constants.h` -- add kPadBanks/kPadsPerBank/kPadCount/kDefaultVelocity/kNoTrackId with a mask-width static assert -- AD-8
- [x] `core/io/InputLatency.h` (new) -- the one documented model: `capture = anchorPos + (touchMs − anchorMs) × rate / 1000`, clock contract (JUCE monotonic ms counter), both shells call this one helper -- AD-4
- [x] `core/project/ProjectDoc.h` -- typed pad entries (8×16, sparse JSON via per-entry `padToVar/FromVar`), doc field + equality, `kCurrentFormatVersion` → 2 with absent-reads-unassigned -- AD-9
- [x] `core/project/Container.cpp` -- version gate `1 ≤ v ≤ current`, refuse newer visibly -- AD-9
- [x] `core/undo/DocCommands.h` -- `SetPadAssignmentCommand` (pre-state verify, lowercase canonicalisation, bank/pad/hash ranges) + factory branch; extend `RemoveAssetCommand` with the pad cascade (one inverse restores both) -- AD-10
- [x] `core/engine/EngineCommands.h` + `Engine.cpp` -- `padMuteSet {padId, enable}` target-state command, applied on the engine thread, published into the snapshot mask -- AD-22/24
- [x] `core/engine/EngineSnapshot.h` + `Telemetry.h` -- pad-mute mask in snapshot + engine telemetry frame; pad-active mask in the RT frame -- AD-3/24
- [x] `core/engine/VoicePool.{h,cpp}` + `Engine.cpp` (RT) -- padId through trigger/voice; mute-cut at the next boundary; per-buffer active-mask walk; ingress drain gains the muted-pad drop and the capture clamp -- AD-18/24
- [x] `core/engine/Engine.h` -- `triggerSample` gains padId + captureStreamPosition; ingress NoteEvent gains both fields -- AD-23
- [x] `ui/PadGrid.{h,cpp}`, `ui/AssignPane.{h,cpp}` (new tree) -- 4×4 grid component (internal rect hit-testing, per-source finger handling via `event.source.getIndex()`), bank row, play/assign/mute modes, four-flag rendering from their one homes; minimal assignment list over the library index -- CAP-4 UI
- [x] `shells/windows/main.cpp` + `shells/windows/CMakeLists.txt` -- default smoke path gains the pad leg; `--ui` mode: message loop, window hosting PadGrid, adapter anchor read, tick Timer, engine wiring mirroring the smoke, plus an automated latency leg (auto-hits through the component's real touch entry point: 16th notes at 180 BPM, per-hit deltas printed); link `juce::juce_gui_basics` -- Windows shell
- [x] `shells/android/SpikeUi.cpp` -- window content becomes PadGrid (spike bar retires from the launch path; the pad hit is the audible check), launch smoke legs kept with an auto-hit latency leg printing deltas to logcat, adapter anchor read, tick Timer -- Android shell
- [x] `tests/ProjectTests.cpp` -- pad codec round-trip, command undo/redo + factory branch, RemoveAsset cascade, v1→v2 migration (LibraryTests template), newer-refused -- AD-9/10 proof
- [x] `tests/EngineTests.cpp` + `EngineScenario.h` -- scenario triggers carry capture = consuming boundary (pinned hash holds); new cases: 16 distinct concurrent hits drain in order, mute blocks+cuts (telemetry masks), capture clamp, ring-full refusal, factory rebuild -- core proof
- [x] `shells/android/EngineOnDeviceTests.cpp` + `shells/android/CMakeLists.txt` -- pad-ingress/mute-mask subset leg run via adb -- AD-7 on ARM64

**Acceptance Criteria:**
- Given 16 simultaneous touches on the Fold7 pad grid, when each touch-down lands, then each enters the ingress ring as a distinct ordered event with none dropped or doubled (device hands-check; core proof via ctest's 16-concurrent-hit case).
- Given the engine running with an assigned pad, when the automated leg taps 16th notes at 180 BPM for 60 s, then every per-hit delta (RT boundary − capture stamp) is within ±5 ms on the Fold7; the Windows numbers are printed and recorded against the open buffer-grant decision.
- Given a muted pad with an active voice, when a hit arrives, then the hit is dropped, the voice cuts at the next buffer, and the pad renders muted from engine telemetry.
- Given the four pad flags, when the UI renders, then each comes from its one named home (doc / RT mask / engine mask / UI-transient) with no duplicated owner.
- Given assignment commands with undo/redo and a persisted-history reload, when applied, then states restore exactly through inverse diffs and the factory branch.
- Given a v1 project file, when loaded, then pads read unassigned and a save stamps version 2; a version-3 file refuses visibly.
- Given `ctest`, all cases are green with `/W4 /WX` clean; the adb `engine_tests` pad legs pass on the Fold7; the Windows smoke exits 0 with no visible-reason lines; the Android launch legs resolve in logcat.

## Implementation Notes

- 2026-11-27 (step-03 matrix-audit fix): the audit's headless component tests (new `tests/PadGridTests.cpp`, target `gc_ui_tests`) exposed two real defects. (1) `PadGrid::resized()` took a fresh top strip per cell, so the mode/bank "rows" cascaded diagonally (the 8-bank row would have eaten ~256 px vertically on device) — fixed: one strip per row, cells advance within it. (2) Matrix row 2 (an unassigned pad is silent) was enforced only in each shell, untestable at any tested layer — the filter moved into `PadGrid::touchDown`'s play branch (the component owns the assignment copy); the shells' hash guards remain as defence in depth. `gc_ui_tests` pins the previously untestable rows: unassigned silence, bank remap, mute mode's explicit-target derivation (AD-22), and mode gating. Verified: build clean under `/W4 /WX`, ctest 94 cases / 1,954 assertions green, golden unchanged, Windows smoke exit 0. `AssignPane` landed header-only (`ui/AssignPane.h`, one component + ListBoxModel inline) rather than the planned `.h/.cpp` pair — the Code Map's intent is met with one file.
- 2026-11-27 (implementation): **Measured touch-to-RT deltas (AD-4 — recorded, never assumed).** The RT frame now carries the measured number: `lastTriggerDeltaSamples` (consuming boundary − capture stamp, clamped so an ahead-of-boundary stamp reads 0) plus the hit's `lastTriggerPadId`; both shells' automated legs print it per hit. Fold7 (physical, `RFCY71NTX8Y`, release-path debug APK 2026-11-27): 16th notes at 180 BPM for 60 s through PadGrid's real touch entry point → **722 hits issued, 722 deltas observed, min 0.00 ms / mean 0.12 ms / max 2.00 ms** at the 1536-frame grant (burst 96, 2 ms callback cadence) — within the ±5 ms CAP-4 envelope. Windows test bed (G560, exclusive 3840-frame grant, timeout-pumped): `--ui` leg deltas **0.00–1.00 ms** per hit over the same 60 s cadence, plus the smoke leg's 0.00 ms at the same grant — the ingress-to-boundary delta is small because the WASAPI pump's timeout cadence bounds it; the 3840-frame grant's cost lives in the output chain and stays open on the owner's buffer-grant decision (the AD-13 warnings print it with the numbers, as before). On-device `engine_tests` pad legs green on ARM64; the pinned golden `affb3e0eddf2a747` holds unchanged on both targets (capture = consuming boundary, offsets 0).
- 2026-11-27 (implementation): **Assignment-state rendering.** The UI never reads `doc()` while the engine runs (the engine thread is the single doc mutator, AD-3). Each shell seeds the grid's assignments from the doc BEFORE starting the engine, then updates its rendered copy from the commands it itself issues (the only doc-mutation surface in this story — the minimal UI exposes no undo and no asset removal, so no drift path exists). `PadGrid::setAssignments` is the one doc-home feed; the cascade's `RemoveAssetCommand` keeps it so by clearing references in the same command. If a later story adds another doc-mutation surface (undo buttons, library removals), it must push the new state through the same feed or re-sync — logged on the deferred-work ledger.
- 2026-11-27 (implementation): **Cascade inverse ordering.** `AddAssetCommand::apply` inserts restored pad entries in (bank, pad) order, so a removal's undo restores not just the entries but the doc's sparse order — the doc compares equal to its pre-removal state (ProjectTests asserts it).
- 2026-11-27 (implementation): **`PadGrid` paints everything internally** (one component, rect hit-testing, `AssignPane` as its child) — no child pad components, no allocation in paint, repaints only when a mask/flag actually changes (the software renderer's ~80 Hz ceiling from the story-2 spike). Multitouch rides JUCE's per-source mouse events (`event.source.getIndex()` on the Fold7's touch sources); touch-down is the hit, touch-up is nothing (one-shots).

## Spec Change Log

## Review Triage Log

## Design Notes

```text
Touch (UI thread, OS event time T) ──model──▶ captureStreamPosition ──▶ ingress ring
   RT at buffer start B:  drop-if-muted → hydrate-check → trigger voice at B
   per-hit delta (B − capture) printed by the latency leg   ← the measured number
```

- The model must stamp from the OS event timestamp, not the message-thread handler time: the story-2 spike measured message-thread dispatch jitter up to 17.5 ms (software renderer) — stamping there would bake ±17 ms into the capture. The anchor pair (stream position, `Time::getMillisecondCounterHiRes()`) is recorded by each audio adapter; the formula lives once in `core/io/InputLatency.h`.
- Mask layout: `padId = bank*16 + pad` (0..127), two uint64 words per mask; static-assert kPadCount ≤ 128.
- Pad mute semantics (documented once): mute blocks new triggers AND cuts that pad's active voices at the next buffer boundary (an RT-side decision reading the snapshot mask — AD-18 permits RT voice-lifetime decisions); unmute does not resurrect cut voices. Mute groups and per-program authored rules remain story 7.
- Pad hits pass the no-track sentinel (kNoTrackId) → `findStripIndex` misses → the voice renders to the master strip. This is transitional: the drum program story (7) owns pad→track routing.
- Windows shape: one console-subsystem exe; `--ui` runs a JUCE message loop + window from `main()` (ScopedJuceInitialiser_GUI + runDispatchLoop pattern) — no new target, and the target is already in the `-w` list.

## Verification

**Commands:**
- `& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release` -- expected: configure succeeds
- `cmake --build build` -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all cases green incl. new pad cases; golden hash `affb3e0eddf2a747` unchanged
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: smoke incl. the pad leg, exit 0, no visible-reason lines
- `.\build\shells\windows\grid-controller-windows.exe --ui` -- expected: pad grid window; assign via Assign mode; taps audible through the engine; latency deltas printed
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug` from `shells/android/`, install on the Fold7, `adb logcat -s GridController` -- expected: launch legs + pad leg resolve; taps audible
- `adb shell /data/local/tmp/engine_tests` -- expected: pad-ingress/mute-mask legs pass on ARM64

**Manual checks (if no CLI):**
- Owner hands-checks: 16-finger simultaneous touch (as many as the panel reports — the app imposes no cap below 16), mute by ear, assignment round-trip; latency deltas recorded for the owner's buffer-grant decision (Windows 3840-frame grant expected outside ±5 ms — reported, not hidden).

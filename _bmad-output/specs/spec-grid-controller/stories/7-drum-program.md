---
title: 'Story 7 — Drum program'
type: 'feature'
created: '2026-11-28'
status: 'ready-for-dev'
route: 'dispatch'
review_loop_iteration: 0
baseline_commit: 9686bf89d1712331c93ccf9a55a303bd4111800b
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/velocity-model.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** A pad holds exactly one sample and a hit renders it straight to master with no level, pan, tuning, filter or envelope. CAP-6 is blocked: no layered kits, no velocity switching, no choke or mute groups, no routing field and no program editor — the owner cannot build a drum kit, only fire single samples.

**Approach:** Replace the single-hash pad record with a versioned pad program (up to 4 layers, per-layer level/pan/tuning/filter/envelope, velocity bands, choke and mute group membership, a master-only output field), persisted as container format v3 with a v2→v3 migration. Extend the immutable snapshot with precomputed per-layer playback data and the voice pool with pan/tune/filter/envelope; enforce velocity-band selection, choke cuts and mute-group activity on the RT side within one buffer. Add the shared `ProgramEditor` to the `ui/` tree and the seven-tab navigation shell with its transport strip (Perform and Program functional; Steps, Mix, Session, Arrange and Library are honest placeholders naming their owning story).

## Boundaries & Constraints

**Always:**
- AD-18: trigger, choke-cut and mute-cut decisions are RT-only against the RT voice pool, reading only immutable snapshot rules; live and sequenced hits share one enforcement point; an authored choke cut lands within one audio buffer.
- AD-24: layer parameters, band ranges, choke/mute group membership and the output field are PROJECT state (commands, undoable, persisted); mute-group ACTIVITY is ENGINE state (never persisted, never undoable); selected pad, layer and tab are UI-transient.
- AD-10: every program edit is an undoable command carrying its exact pre-state; a continuous gesture is one command per gesture; intermediate drag values travel as non-undoable previews, so no heard state exists outside the command record.
- AD-9: container `format_version` becomes 3; load accepts `1 ≤ version ≤ current`; a v2 pad hash reads as a one-layer program with documented defaults; a newer version refuses visibly. Every layer hash is a project asset — the assignment⇔asset invariant extends to layers.
- AD-22: mute-group set commands carry explicit target end-states and sequence numbers.
- AD-8: every new constant (layers per pad, group counts, parameter ranges, defaults, tuning table) lives once in `core/Constants.h`.
- AD-5: 64-voice fixed capacity, 32 per program; a pad hit starts one voice per sounding layer; refusal is visible and names the budget — never a partial layer set, never a steal.
- AD-7: all playback-affecting coefficients (tuning ratio, filter, envelope) are computed with deterministic core math or fixed literal tables — no libm transcendentals in the audio path; fixed accumulation order; the golden hash `affb3e0eddf2a747` holds (its hash-level hits carry no program).
- AD-4: the UI renders time only from telemetry and never acts on a telemetry deadline; no second musical clock.
- UI framework: the seven tabs appear in the fixed order Perform, Steps, Mix, Program, Session, Arrange, Library, with a transport strip always visible; tokens and the component inventory are binding; `ProgramEditor` extends the shared `ui/` tree (no shell fork); the §5 checklist applies. Placeholder panes name the story that owns them and issue no commands.
- Routing: the output field is persisted but fixed to master in v3; any non-master request is refused visibly, naming the mixer story that will own routing.
- Conventions: `gc::core::*` / `gc::ui` namespaces, `int64` sample positions, integer persisted parameters, every refusal surfaces a visible reason.

**Never:**
- No melodic instrument, note mode or key zones (story 12); no multisample mapping.
- No velocity-tier capture UI or velocity lane (story 8); live hits keep the default 90. Editor-local band audition is the only way to hear a band before story 8.
- No sequencer, clips, arrangement, export, Bluetooth gate or fold choreography (stories 8–18); layout reflow is responsive `resized()` only, and the cover-screen transport placement is story 17's refinement.
- No mixer inserts, track creation or per-track effects (story 13); the layer filter and envelope are the only DSP added.
- No pad→track routing (story 13) and no fake controls in placeholder panes.
- No change to the `triggerSample` ingress surface, pad-mute semantics, audition contract, adapter vtables, app id/keystore, JUCE/doctest pins, `-isystem`/`-w` treatment, version stamping, or the loader's duplicate/asset-less refusals; the assignment⇔asset invariant may only be strengthened (it extends to layers), never weakened.
- No UI-thread doc mutation while the engine runs; no second owner for any pad flag; no silent degradation.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Four-layer pad hit | Velocity inside several layer bands | Each matching layer starts one voice with its own level/pan/tune/filter/envelope; layers whose band excludes the velocity stay silent | — |
| Hit outside every band | All layer bands exclude the velocity | No voice; the editor's band strip shows the marker outside every band | Silent by design; the visible band gap is the reason |
| Choke group cut | Pad A sounds in G1; pad B in G1 triggers | A's voices enter a fast cut ramp at the trigger boundary and are inactive within one buffer; B starts after the cut | — |
| Mute group active | M1 enabled; pad in M1 tapped | Trigger dropped and that pad's active voices cut at the next boundary; unmute never resurrects | Mute state is the visible reason |
| Voice budget exhausted | A 4-layer hit needs 4 voices; fewer are free | The whole hit is refused with a visible reason naming 64/32; no partial layers, no steal | Refusal code + numbers |
| Remove an asset one layer references | `RemoveAssetCommand` | That layer is removed in the same command; other layers survive; undo restores layer index and parameters; last layer removed → pad unassigned | No orphaned layer hash ever persists |
| Save/reload a program | Four layers, groups, output field | Every parameter round-trips exactly; sparse pad order preserved | Malformed record refused visibly |
| Load a v2 project | Single-hash pad entries | Each becomes one layer, band 1–127, documented defaults; next save stamps 3 | Version 4 refuses visibly |
| Invalid edit | Band low > high, layer count >4, unknown group, out-of-range parameter | Command refused visibly; stack and doc untouched | Same constants as the loader |
| Remove the last layer | Explicit layer removal on a one-layer pad | The pad becomes unassigned in the same command; undo restores the layer exactly | No empty program ever persists |
| Non-master output | Command or file requests a track output | Refused visibly, naming story 13; the program keeps master | Field stays master in v3 |
| Program edit while running | Any editor command or drag preview | Applied on the engine thread; snapshot swaps at the next boundary; render stays allocation-free | Apply refusal surfaces in telemetry |
| Band audition | Tap a band in the editor | One ingress hit at the band midpoint; matching layers sound; no doc mutation | Ring-full refusal, visible |
| Tab switch | Switch panes mid-edit or mid-playback | Selection, in-progress edit and playback survive; no restart | — |
| Placeholder pane | Open Steps/Mix/Session/Arrange/Library | Honest pane naming its owning story; no controls, no commands | — |
| No pad selected | Program tab opened before any touch | Empty state, no commands issued | — |

</frozen-after-approval>

## Code Map

- `core/project/ProjectDoc.h:37,85-92,101,358-398,400-436,438-570` -- version constant, `PadAssignment`, sparse `pads`, `padToVar/FromVar`, writer/reader: replace the single hash with a layered `PadProgram` record; keep the sparse (bank,pad) key, one hash validator (`detail::isContentHash64` at :201-209), absence-tolerant migration, version-as-provenance equality.
- `core/project/Container.cpp:12-31,33-94` -- atomic save and the `1..current` version gate: bump to 3; no new save path.
- `core/undo/DocCommands.h:389-586,599-778` -- `SetPadAssignmentCommand` (pre-state verify, auto-add asset, `addedAsset` inverse fact) and the factory: replace with a full-program command (`SetPadProgramCommand`) carrying before/after programs; extend `RemoveAssetCommand`'s pad cascade (:290-369) to remove individual layers and restore them in order.
- `core/engine/EngineSnapshot.h:20-82,93-152` -- snapshot struct + triple buffer: add `PadProgramSnapshot[128]` (layer count, hash hex + key + entry pointer, band, precomputed gains/tuning/filter/envelope) and the mute-group mask; keep the snapshot trivially copyable.
- `core/engine/EngineCommands.h:24-50` + `Engine.cpp:126-149,275-341,387-440` -- command variants and doc-revision walk: add `padProgramPreview` (non-undoable) and `setMuteGroup`; rebuild program snapshots from the doc on revision.
- `core/engine/Telemetry.h:61-69,93-133` -- refusal codes and seqlock frames: add the mute-group mask; keep frames trivially copyable.
- `core/engine/VoicePool.{h,cpp}:36-106` -- voice struct, trigger, render, cut: add per-voice pad/layer/choke/mute-group, playback ratio, filter and envelope state; pan gains; fast cut ramp; keep fixed voice-index order and no-steal refusal.
- `core/engine/Engine.cpp:535-595,653-681,738` -- `findStripIndex`, `triggerHit`, ingress drain, mute cut: resolve layers from the program snapshot, apply velocity-band selection and choke cuts before starting voices, extend the mute cut to groups; a pad layer whose entry is unhydrated pends and requests hydration through the existing channel.
- `core/engine/SamplePool.{h,cpp}:37-135,145-293` -- immutable entries, hydration, refcount: layer hashes hydrate through the existing doc-asset walk; no new pool model.
- `core/Constants.h:15-21,44-63` -- add `kMaxLayersPerPad` 4, `kChokeGroups`/`kMuteGroups` 8, parameter ranges/defaults, band defaults, the literal tuning-ratio table; keep `kMaxVoicesPerProgram` 32 in use.
- `ui/MainView.{h,cpp}` (new) -- pane host, fixed bottom `TabBar` (seven tabs, order locked), `TransportStrip` (play/stop, metronome, position, tempo, sample rate, active/max voices, last touch latency, output "Master"); Perform hosts `PadGrid` (+ inspector when wide, peek when narrow), Program hosts `ProgramEditor`, five placeholders; selection/tab are UI-transient.
- `ui/ProgramEditor.{h,cpp}` (new) -- header, up to four layer rows (level/pan/tune/filter/env + sketch), add/remove layer via the shared picker, band strip with marker and tap-audition, choke/mute group selectors, mute-group toggle with commanded overlay, master output chip; extends `gc_ui`.
- `ui/PadGrid.{h,cpp}:19-28,93-130,136-235` -- four one-home flags, feeds, `touchDown`: change the assignment feed to a program feed (layer count + groups) and keep the single touch entry and last-touched selection.
- `ui/AssignPane.h:32-48` -- reuse the library row model as a standalone picker for layer sample choice; no second picker.
- `shells/windows/main.cpp:663-1157` + `shells/android/SpikeUi.cpp:470-960` -- host `MainView`, seed program copies from the doc before `engine.start()`, update from commands, wire mute-group commands, band audition and the transport strip; keep the latency legs and the default smoke path.
- `tests/ProjectTests.cpp:257-741` -- v3 codec, v2→v3 migration, program command undo/redo + factory, layer cascade, band/parameter/group/out refusals.
- `tests/EngineTests.cpp:507-1154` -- layered trigger, band selection, choke cut within one buffer, mute-group drop/cut, 64/32 refusals, deterministic render; keep `kGoldenScenarioHash` (`EngineScenario.h:252`) untouched.
- `tests/PadGridTests.cpp` + `tests/CMakeLists.txt:34-42` -- program feed semantics, tab bar selection, editor headless tests in `gc_ui_tests`.
- Do not touch: `core/io/IAudioIoPort.h`, `AuditionSource`, the suppression blocks, JUCE/doctest pins, keystore, story-2 Java glue, the story-6 latency-leg discipline.

## Tasks & Acceptance

**Execution:**
- [ ] `core/Constants.h` -- add layer/group/parameter constants and the literal tuning table -- AD-8/7
- [ ] `core/project/ProjectDoc.h` -- layered `PadProgram` record, codec, v3, v2 single-hash migration, loader refusals (empty/over-count layers, inverted band, asset-less layer, non-master out, duplicate pad) -- AD-9
- [ ] `core/project/Container.cpp` -- version gate to 3 -- AD-9
- [ ] `core/undo/DocCommands.h` -- `SetPadProgramCommand` (pre-state verify, auto-add assets, exact inverse), preview command, factory branch, `RemoveAssetCommand` layer cascade -- AD-10
- [ ] `core/engine/EngineSnapshot.h` -- program snapshot + mute-group mask -- AD-3/24
- [ ] `core/engine/EngineCommands.h` + `Engine.cpp` -- `setMuteGroup`, `padProgramPreview`, revision rebuild -- AD-22/24
- [ ] `core/engine/VoicePool.{h,cpp}` + `Engine.cpp` -- layered trigger, band selection, choke cut, mute-group cut, pan/tune/filter/envelope, budget refusals -- AD-5/18
- [ ] `core/engine/Telemetry.h` -- mute-group mask and refusal reasons -- AD-24
- [ ] `ui/MainView.{h,cpp}` -- seven-tab shell, transport strip, pane host, placeholders -- UI framework
- [ ] `ui/ProgramEditor.{h,cpp}` -- the editor, preview/commit flow and band audition -- CAP-6 UI
- [ ] `ui/PadGrid.{h,cpp}` + `ui/AssignPane.h` -- program feed, selection wiring, shared picker -- AD-24
- [ ] `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp` -- host `MainView`, seed/update program copies, wire audition, mute groups and transport -- AD-1/3
- [ ] `tests/ProjectTests.cpp`, `tests/EngineTests.cpp`, `tests/PadGridTests.cpp` -- the proof for every matrix row and the AD-7 pins -- verification
- [ ] `shells/android/EngineOnDeviceTests.cpp` -- layered/choke/mute legs on ARM64 -- AD-7

**Acceptance Criteria:**
- Given a pad with layers in three velocity bands, when hits at 50/90/120 arrive, then exactly the matching layers sound, each with its own parameters.
- Given a pad in choke group G1 sounding, when another G1 pad triggers, then the previous voices are inactive within one audio buffer and the new layers start after the cut.
- Given an enabled mute group, when a member pad is tapped, then the hit is dropped and its active voices cut at the next boundary; disabling never resurrects them.
- Given a four-layer hit with fewer than four voices free, when it arrives, then the whole hit is refused with the visible 64/32 reason and no partial layer sounds.
- Given every layer parameter and group field, when saved and reloaded, then all values round-trip exactly; a v2 project loads as one-layer programs and saves as v3.
- Given the seven-tab shell, when the owner switches panes mid-playback, then playback and selection continue and each placeholder names its owning story.
- Given `ctest`, all cases are green with `/W4 /WX` clean; the golden hash is unchanged; both shells' smokes exit 0; the on-device legs pass.

## Implementation Notes

## Spec Change Log

## Review Triage Log

## Design Notes

```text
Doc (project, undoable) ──revision──▶ engine thread: build PadProgramSnapshot
  layer {hash, pool entry, band, gains, tune, filter, env} + choke/mute group
        │
        ▼
Ingress hit (padId, velocity, capture) ──▶ RT: band-select → choke cut → mute check
                                           → voice per layer → master strip
```

- The snapshot carries precomputed values, never raw doc records: velocity-independent level/pan gains, the literal-table tuning ratio, filter coefficients from fixed cutoff steps, and envelope increments in samples. The RT path performs only multiplies/adds and fixed-order accumulation (AD-7).
- Persisted program parameters (integers; the ranges are the loader's and the command's one rule): layer count 1–4; band 1–127 inclusive with low ≤ high; level 0–1000 (1000 = unity, displayed as dB); pan −100..100; tune −24..+24 semitones (literal ratio table, no cents); filter off/LP/HP with cutoff 20–20000 Hz quantised to 64 log-spaced steps and resonance 0–100; envelope attack 0–2000 ms, decay 0–2000 ms, sustain 0–100%, release 0–4000 ms; choke/mute group 0–8 (0 = none); output `kNoTrackId` only. A v2 pad hash migrates to one layer at band 1–127, level 1000, pan 0, tune 0, filter off, attack 0 / decay 0 / sustain 100 / release 10 ms.
- Choke and mute cuts use one fixed ramp of 64 samples (inside the 256-frame sub-block), so the cut is audible and complete within one buffer at every granted rate; the authored envelope release shapes normal playback only.
- "32 per program" means 32 active voices for one pad's program; the global pool remains 64. A hit that cannot get one voice per sounding layer is refused whole.
- Choke cut is a fixed short ramp (within one 256-frame sub-block), not the authored release: the authored envelope shapes normal playback; the choke/mute cut must be audible and complete within one buffer (AD-18). Mute groups reuse the same cut path as pad mute.
- A pad hit resolves layers from the program snapshot at trigger time; the ingress-carried hash remains the hydration identity for hash-level hits and the pending-hit path. A pad layer whose pool entry is not yet hydrated is requested through the existing hydrate channel and the hit waits in the bounded retry list.
- Velocity bands are inclusive integer ranges; overlapping bands layer (a body layer can span 1–127 while a top layer covers 96–127). New layers default to 1–127, so layers stack until the owner narrows a band; a gap is silent and visible in the editor. Tapping a band auditions at its midpoint through the one ingress port.
- The seven-tab shell is the framework's navigation model, not new navigation: Perform keeps pads and the program inspector visible when width allows; the cover screen reaches the editor through the Program tab. Tabs and transport read telemetry only (AD-4); placeholder panes are honest labels, never mock controls. Steps, Mix, Session and Arrange name stories 9, 13, 14 and 15–16; the full Library pane is not yet scheduled (story 4 built the core index and `AssignPane`'s list is its only current surface), so its placeholder says so.
- The assignment⇔asset invariant generalises: every layer hash is a doc asset, the command auto-adds missing assets, and asset removal clears the referencing layer(s) in the same command with an exact inverse. A program edit never removes assets (removal is the explicit `RemoveAssetCommand`).
- The output field is persisted as `kNoTrackId` (master) only in v3; the loader and the command both refuse any other value with the story-13 reason, so the field's shape is forward-compatible without adding routing now.

## Verification

**Commands:**
- `& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release` -- expected: configure succeeds
- `cmake --build build` -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all cases green incl. the new program cases; golden `affb3e0eddf2a747` unchanged
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: smoke exit 0, no visible-reason lines
- `.\build\shells\windows\grid-controller-windows.exe --ui` -- expected: seven tabs + transport; build a layered pad, narrow bands, audition, choke a hat pair, toggle a mute group, save/reload
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug` from `shells/android/`, install on the Fold7, `adb logcat -s GridController` -- expected: launch legs resolve; tabs, transport and editor work on the cover screen without horizontal scroll
- `adb shell /data/local/tmp/engine_tests` -- expected: layered/choke/mute legs pass on ARM64

**Manual checks (if no CLI):**
- Owner hands-check: build a three-layer pad, split its bands, hear each band via audition, choke a hat pair, toggle a mute group, switch tabs mid-playback, save/reload, and confirm the program survives.

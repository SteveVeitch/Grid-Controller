---
title: 'Story 13 - Mixer and built-in effects (CAP-12)'
type: 'feature'
created: '2026-11-29'
status: 'done'
baseline_commit: f64dbb78012543ac5a83d81f5551e9b021cee5b4
route: 'dispatch'
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent - do not modify unless human renegotiates">

## Intent

**Problem:** CAP-12 is unstarted. The mixer graph applies level, pan and sends only; every per-track insert slot and both master slots are passthrough placeholders; the doc has no master state and `InsertSlot.typeName` is a free string with no type or parameter model; the Mix pane is an honest placeholder; a pad program's `outputTrackId` is refused unless it is master (`kNoTrackId`); and there is no track mute or solo anywhere. The 4+2 insert budget, the four send buses and the 8-track ceiling exist only as reserved capacity.

**Approach:** Story 13 completes CAP-12 end to end: the reserved per-track (4) and master (2) slots become a typed, persisted insert chain of the six built-in types (filter, EQ, compressor, delay, reverb, saturation) inside the fixed-capacity mixer graph; the master bus gains its own persisted mix state and insert slots; the four send buses get working returns so a send-to-return tail outlives its source; the Mix pane replaces its placeholder with the shared Mixer component; and a pad program's output field flips from master-only to a validated track id, with the container at v8. Effect instances are preallocated per slot and type, type switches reselect the variant at a buffer boundary, and parameter-only undo never resets a DSP tail (AD-5).

## Decisions

- **D1 Track lifecycle:** a fresh project starts with ZERO tracks (no seeding, no migration that invents tracks). The Mix pane offers Add track (up to `kMaxTracks` = 8) and Remove track; a pad's Out offers Master plus the doc's existing tracks, so routing requires the track to exist first. Removal and naming follow D7/D8.
- **D2 Send buses:** four FIXED-FUNCTION returns - A reverb, B delay, C filter, D saturation - post-fader at unity gain. No return parameter UI, no bus type assignment, no pre/post toggle; a track's send amount (0..127) is the only send control.
- **D3 Effect parameter surface:** a fixed small integer parameter row per type (filter cutoff+resonance; EQ low/mid/high gain + mid frequency; compressor threshold/ratio/attack/release; delay time in free ms + feedback + mix; reverb size/damping/mix; saturation drive+mix), persisted per insert, one command per gesture. No tempo sync, no wet/dry beyond the delay/reverb/saturation mix parameter.
- **D4 Mute and solo:** both exist on every strip, both ENGINE state - non-persisted, non-undoable, the pad-mute target-state pattern. Solo derives a mask so any soloed track silences the others; the soloed track's own send returns keep ringing.
- **D5 Routing surface:** BOTH - the ProgramEditor's program card gains an "Out" selector and each Mixer strip gains a routing row that assigns pads to that track. Both commit the same `SetPadProgramCommand`; the two surfaces read the same telemetry routing data.
- **D6 Master strip:** master level + the two insert slots. No master pan field and no master pan control.
- **D7 Track removal:** removal always confirms first, and the confirmation names every pad routed to that track (or says none is). On confirm, the track and its strip are removed and every pad routed to it falls back to Master, all in ONE undoable command; undo restores the track and its routes exactly. Cancelling commits nothing. Removal is never refused for routing reasons.
- **D8 Track naming:** Add track names the new track automatically "Track N", where N is the lowest free index 1..8 (so names stay unique and deterministic after removals); there is no name prompt and no rename anywhere.

## Boundaries & Constraints

**Always:**
- AD-1/AD-3/AD-5: mixer and effects are CORE behaviour behind the existing ports; both shells host the SAME shared `ui/` Mixer. Capacity is reserved at budget maxima (8 strips, 4 track inserts + 2 master inserts, 4 sends) and reused; every insert slot preallocates one instance per built-in type, a type switch (or its undo) reselects the variant and resets that instance's state at a buffer boundary, and a parameter-only edit/undo never recreates or resets an instance. Delay/reverb state is fixed-size per slot with a pinned worst-case memory budget. The RT path never allocates, locks or blocks.
- AD-7/AD-8: strict IEEE 32-bit float everywhere, no fast-math, no libm near the audio path. Filter coefficients reuse the existing `fixedSin` + `kFilterCutoffHz` derivation; every new range, type id and pinned literal lives once in `core/Constants.h` under a story-13 section with `static_assert`s. Effects add ZERO latency (no lookahead, no oversampling, no PDC).
- AD-9: container **format_version 8**, one serializer. Inserts persist as integer `type` + a fixed integer parameter row; the master block persists level + its two insert slots. The loader accepts 1..8 and migrates: a v7 insert's placeholder `type` string reads as an EMPTY slot (the placeholder never named a real effect), a v7 doc gains a default master block, and the next save stamps 8. A v8 file requires every new field as an integer (a dropped key is malformed, never defaulted). ONE validator owns insert/master/routing ranges, shared by loader and commands.
- AD-10: a level/pan drag, a send drag, an insert type switch, an insert parameter drag, a master edit and a routing change are each ONE undoable command per gesture, previewed non-undoable while dragging (the story-7 discipline). Undo restores the exact prior state; an unchanged gesture commits nothing.
- AD-22/AD-24: one home per state item. Track level/pan/sends/inserts, master level/inserts and a program's output track are PROJECT state (commands). Selection, scroll and in-flight drags are UI-transient. Track mute and solo are ENGINE state (D4): never persisted, never undoable, the pad-mute target-state pattern.
- Routing (D5): a program's `outputTrackId` names a doc track id or `kNoTrackId` (master). Both surfaces - the program card's Out selector and the Mixer strip's routing row - commit the same command. Live, sequenced and repeated hits route through the same strip; an unknown/over-budget id falls back to master (audible, deterministic) and the refusal text names the id. The story-12 `programKey` digest rule folds `outputTrackId` into the digest so an undone routing change re-seeds the shells' mirrors.
- UI framework §1-§5 is binding: the Mix tab (fixed order) hosts the Mixer; strips on Windows/unfolded and 44 dp rows folded; level, pan, 4 sends A-D, inserts, M/S and the strip routing row per the inventory; a Sends summary card; tokens only; mono numbers; ≥ 44 dp controls; no horizontal scroll on the 6.5" cover. Cover-screen geometry refinement stays story 17's (DG1).
- Verification: the existing golden scenario `affb3e0eddf2a747` stays bit-identical (its doc carries no inserts and no routing); new deterministic legs pin documented values; the allocation sentinel covers the insert render.

**Never:**
- No effect type beyond the six CAP-12 names (no chorus, no limiter, no third-party DSP, no plugin hosting - the mock's extra labels are illustrative).
- No per-effect latency, lookahead, oversampling or PDC; no parameter automation, modulation, LFOs or MIDI learn.
- No insert reordering (slot order is the chain order), no track renaming or reordering (names are automatic "Track N", D8), no master pan, no send-return parameter UI and no per-strip metering beyond the transport's existing output meter.
- No clips, arrangement, export legs, audio-track regions or fold/cover layout work (stories 14-17).
- No second serializer, no schema drift, no absolute paths, no loader leniency on v8 records, no fake controls, no silent degradation; refusals name reasons with the numbers.
- No change to the golden, the drum/melodic voice read paths, `kMaxVoicesPerProgram`, the transport grid correction, the enforcement ordering, suppression/pin blocks, JUCE/doctest pins, the keystore/app id, or the latency-leg discipline.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Insert type switch | An empty track slot; pick filter | The slot becomes filter with its default parameter row; ONE undoable command; the instance switches at the next buffer; undo restores the empty slot | A type outside the six refuses naming the set; a 5th track insert refuses naming the 4-slot budget with the numbers |
| Insert parameter edit | Drag a filter cutoff | Live non-undoable preview while dragging; ONE command on release; undo restores the exact prior value; the DSP tail is not reset by a parameter-only undo | A value outside the parameter's range refuses naming the range and the accepted bounds |
| Master inserts | Master slot 1 = EQ, slot 2 = compressor | Both run after the send returns; ONE command per switch/edit; a 3rd master insert refuses naming the 2-slot budget | Same type/range refusals as tracks |
| Send-to-return tail | A track sends to return A (reverb, fixed function, post-fader at unity); the source track is muted | The reverb tail continues after the source is silent (CAP-12 success clause); unmuting restores the dry path; B/C/D behave the same way through their fixed delay/filter/saturation returns | A send amount outside 0..127 refuses naming the range |
| Pad -> track routing | A program's Out set to track 2 from either surface (program card or strip routing row) | Both surfaces show the same route; live, sequenced and repeated hits render through track 2's level/pan/sends/inserts; save/reload keeps the route; the routing change is ONE command whichever surface made it | An unknown track id refuses naming the id; `kNoTrackId` (master) stays legal; an over-budget doc still routes the hit to master |
| Track add / remove | A fresh project (zero tracks), a project below 8 tracks, or a track that pads route to | Add appends "Track N" (lowest free index) up to 8; the Out selectors and strip routing rows list it immediately; remove confirms naming the routed pads, then removes the strip and sends those pads to Master in ONE undoable command; undo restores the track and its routes | A 9th track refuses naming the 8-track budget; a cancelled removal commits nothing |
| Mixer state round-trip | Any track/master/insert/send/routing state saved | Every value round-trips exactly (CAP-12's reload clause); the next save stamps 8 | A v8 record missing a new field, or carrying an out-of-range value, refuses naming the field |
| v7 migration | A v7 project with placeholder insert strings | Placeholder strings read as empty slots; tracks/levels/pans/sends survive; a default master block lands; playback is bit-identical (golden unchanged) | A newer version refuses naming found vs supported |
| Mix pane §5 checklist | The Mix pane on the 6.5" cover | Strips/rows, inserts, M/S, the routing row, add/remove and the sends card clear 44 dp, no horizontal scroll, tokens only, mono numbers, seven tabs unchanged | - |

</frozen-after-approval>

## Code Map

- `core/Constants.h` -- the story-12 section ends ~:430; the story-13 section lands after: effect type ids (`kEffectNone` 0, filter 1, EQ 2, compressor 3, delay 4, reverb 5, saturation 6), per-type parameter ids/counts and ranges (delay-ms step table, feedback/mix, reverb size/damping/mix, comp threshold/ratio/attack/release, EQ gains/mid step, saturation drive/mix), master level default and send-return pins, with `static_assert`s. Read-only: `kMaxTracks` :17, `kMaxInsertsPerTrack` :18, `kMaxMasterInserts` :19, `kMaxSendBuses` :20, `kMin/MaxLevel` :110-115, `kFilterCutoffHz` :144, `kFilterResonanceMaxGain` :198, `kFilterF1Clamp` :199, `kSendReturnGain` :50 (extend/replace only through this section).
- `core/project/ProjectDoc.h` -- `kCurrentFormatVersion` :106 -> 8 (the version comment gains the story-13 paragraph). `InsertSlot` :125 becomes typed: integer `type` (0..6) + a fixed `params[kInsertParamCount]` integer row; the free `typeName` retires. `Track` :133: `level` default :137 fixes 100 -> `kDefaultLevel` (1000; the engine's /1000 formula is the authority). A `MasterBus` struct (level + `InsertSlot[2]`) and `ProjectDoc::master` land beside `tracks` :328. `PadProgram.outputTrackId` :231's comment flips; `isValidPadProgram` :731's master-only refusal is replaced by a track-id check against the doc's tracks (the validator gains the doc or a track-id set; ONE authority). `trackToVar`/`trackFromVar` :447/:478 carry typed inserts; `docToVar`/`docFromVar` :1518+ carry `master`; the v7 migration maps placeholder strings to empty slots and mints the default master.
- `core/undo/DocCommands.h` -- `SetTrackMixerCommand` :895 stays; add `SetInsertCommand` (track id or master, slot, before/after type+params), `SetMasterMixerCommand` (level), `SetSendCommand` (bus amount), and the routing change (reuse `SetPadProgramCommand` :1351 with the flipped output rule). `AddTrackCommand` :956 / `RemoveTrackCommand` :973 stay; `RemoveTrackCommand` grows the D7 re-route (every pad on the removed track falls back to Master inside the same command, so one undo restores both). The track-id allocator is the doc's once-only max-id+1 (never recycled) and the name is "Track N" (lowest free index, D8) - the shell derives both. Every factory branch and persisted-history record round-trips the new fields.
- `core/engine/EngineCommands.h` -- new `CommandKind` cases (trackMuteSet / trackSoloSet) carrying an explicit target state + sequence (the padMuteSet pattern, :24-72), and `EngineCommand` :74-107 gains the track id/flags.
- `core/engine/Engine.h/.cpp` -- `setTrackMute`/`setTrackSolo` beside `setPadMute` :97; `rebuildStripsFromDoc` :859 builds each strip's insert chain and the master, precomputing coefficients with `fixedSin` and the cutoff table (the `computeLayerDerived` :973-992 precedent) - the RT only multiplies; `triggerPadProgram` :395 and the plain path :2725 route through the PROGRAM's strip (`findStripIndex` :2141 on the program's output) instead of `kNoTrackId` :2326/:2463; publishSnapshot :1936 copies strips/master/masks; the doc-revision path :1140 clears previews.
- `core/engine/EngineSnapshot.h` -- `SnapshotStrip` :31 gains a fixed insert row array (`SnapshotInsert`: type + precomputed params/coefficients, trivially copyable) and mute/solo flags; a `SnapshotMaster` (level gain + 2 insert rows); `PadProgramSnapshot` :94 gains `outputStripIndex` (derived once, -1 = master); `EngineSnapshot` gains `master` and any track masks. Static_asserts hold.
- `core/engine/MixerGraph.h/.cpp` -- the strip loop :43-62 applies the insert chain after the fader and before the send split; the master :64-74 applies its two inserts after the send returns; mute/solo gains; RT-owned per-slot effect state (preallocated instances for all six types, the slot's type selects one; a type change resets that instance at the buffer boundary) with fixed accumulation order (AD-7); comments :10-15/:40-42/:73-74 updated (the "story 14" wording is wrong - story 13 owns inserts).
- `core/dsp/Effects.h/.cpp` (new) -- the six fixed-state effects: `prepare(rate)`, `setParams` (precomputed by the engine thread), `process` (pure +-*/ and the existing `fixedSin`-derived coefficients; delay/reverb use fixed preallocated buffers, zero added latency). One instance per type per slot; state is reset only by a type switch, never by a parameter edit. The four fixed send returns (D2) are four more preallocated instances (reverb, delay, filter, saturation) with pinned internal defaults and no parameter surface.
- `core/engine/Telemetry.h` -- `EngineTelemetryFrame` :262 gains the track mute/solo masks and a bounded mixer feed (track id/name/level/pan/sends/insert types+params, master level/inserts, each pad's routed track id) for the Mixer pane, the strip routing rows and the program card's Out selector; `ProgramDigestRow` :205 folds `outputTrackId` (the story-12 digest rule).
- `ui/Mixer.h/.cpp` (new) -- strips (Windows/unfolded) and 44 dp rows (folded): level fader, pan, sends A-D, 4 insert slots with type/param editors, M/S, the strip routing row, the add/remove control, the master strip and the Sends summary card; one `Listener` gesture = one command (previews while dragging); feeds from telemetry; tokens only, mono numbers, >= 44 dp, no horizontal scroll.
- `ui/ProgramEditor.h` -- the program card gains the "Out" selector (Master + the doc's tracks), one `SetPadProgramCommand` per change; the feed gains the track list. The drum/melodic surfaces are otherwise unchanged.
- `ui/MainView.h/.cpp` -- the Mix placeholder :45-48 is replaced by the Mixer child; the listener wiring follows the existing pane pattern; the seven tabs and order :45-51 are untouched.
- `shells/windows/main.cpp` + `shells/android/SpikeUi.cpp` -- construct/feed the Mixer, wire its listener to `executeDocCommand` / the engine target-state calls, re-seed the mixer mirror from the telemetry feed on a `docRevision` change (the story-10 mirror pattern), add a smoke leg (insert switch/param, send tail under mute, routing round-trip) and update the story-13 refusal expectations.
- `tests/ProjectTests.cpp` -- v8 codec/migration cases (typed inserts, param ranges, master block, routing validation, placeholder migration, strict v8); update the two "story 13" refusal expectations :872-873 and :1032-1035.
- `tests/EngineTests.cpp` -- documented-value legs for each effect (a filter's attenuation, a delay's echo position, a reverb's tail, a compressor's gain reduction, an EQ's band, saturation's harmonic), the send tail surviving mute, routing through a strip, master inserts, type-switch/parameter-undo tail behaviour, the golden unchanged, the zero-alloc sentinel.
- `tests/MixerTests.cpp` (new, added to `gc_ui_tests`) -- the Mixer pane's gestures/feeds/geometry: one command per gesture, unchanged-commits-nothing, the routing selector, >= 44 dp, no horizontal scroll.
- `core/CMakeLists.txt` / `ui/CMakeLists.txt` / `tests/CMakeLists.txt` -- add `dsp/Effects.{h,cpp}` to `gc_core`, `Mixer.{h,cpp}` to `gc_ui`, and `MixerTests.cpp` to `gc_ui_tests` (the source lists are explicit, not globbed).
- Do not touch: the golden scenario, `VoicePool`'s drum/melodic read paths, `kMaxVoicesPerProgram` :16 (read-only), `Transport.cpp`'s grid correction, the enforcement ordering, suppression/pin blocks (root `CMakeLists.txt` :25-101), keystore/app id, `core/io/InputLatency.h`.

## Tasks & Acceptance

**Execution:**
- [x] `core/Constants.h` -- story-13 section: effect type ids, per-type parameter ids/ranges, delay/reverb/comp/EQ pins, master defaults; `static_assert`s -- AD-5/AD-7/AD-8
- [x] `core/project/ProjectDoc.h` -- format_version 8: typed `InsertSlot`, `MasterBus` + `ProjectDoc::master`, the `Track.level` default fix, the routing validator flip, the codecs and the v7 migration -- AD-9
- [x] `core/undo/DocCommands.h` -- `SetInsertCommand`, `SetMasterMixerCommand`, `SetSendCommand`, the routing change through `SetPadProgramCommand`; every factory/history record round-trips -- AD-9/AD-10
- [x] `core/dsp/Effects.{h,cpp}` -- the six deterministic zero-latency effects with fixed preallocated state -- AD-5/AD-7
- [x] `core/engine/{Engine.h,Engine.cpp,EngineCommands.h,EngineSnapshot.h,MixerGraph.h,MixerGraph.cpp,Telemetry.h}` -- insert/master derivation, the program-output routing, the insert chains in the graph, the fixed send returns, the mute/solo target states, the mixer telemetry feed, the digest fold -- AD-3/AD-5/AD-15/AD-22/AD-24
- [x] `ui/Mixer.{h,cpp}` + `ui/ProgramEditor.{h,cpp}` + `ui/MainView.{h,cpp}` -- the Mixer pane (strips/rows, inserts, sends, M/S, master, sends card, add/remove, the strip routing row), the Program card's Out selector, the placeholder replacement -- UI framework §1-§5
- [x] `shells/windows/main.cpp` + `shells/android/SpikeUi.cpp` -- mixer feeds/listeners, mirror re-seed, the smoke leg, updated refusal expectations -- AD-1/AD-4
- [x] `tests/ProjectTests.cpp` + `tests/EngineTests.cpp` + `tests/MixerTests.cpp` -- the v8/migration cases, the effect/routing/tail/golden/zero-alloc legs, the Mixer pane's gesture/geometry cases -- verification

**Acceptance Criteria:**
- Given 8 tracks each with 4 inserts and a master with 2, when a project plays, then every insert runs inside the voice and latency budget with no dropout, and the existing golden `affb3e0eddf2a747` renders bit-identically when its doc carries no inserts or routing (CAP-12 success, AD-7).
- Given a track sending to the reverb return, when the source track is muted, then the reverb tail continues and unmuting restores the dry path (CAP-12's send-to-return clause).
- Given any level/pan/send/insert type/insert parameter/master/routing edit, when it is made, dragged and released, then exactly ONE undoable command lands per gesture, an unchanged gesture commits nothing, and undo restores the exact prior state; a parameter-only undo never resets a DSP tail, while a type switch (or its undo) reselects the variant at the buffer boundary.
- Given a program routed to track 2, when it is played live and from the sequencer, then both render through track 2's strip and the route survives save/reload; an unknown track id refuses naming it.
- Given a v7 project, when loaded, then placeholder insert strings read as empty slots, the master defaults, the next save stamps 8, and playback is bit-identical; a v8 record missing a new field is refused naming it.
- Given the Mix pane on the 6.5" cover, then the §5 checklist passes: >= 44 dp controls, no horizontal scroll, tokens only, mono numbers, shared `ui/` tree, seven tabs unchanged.
- Given a fresh project (zero tracks), when the owner adds a track and routes a pad to it, then the pad renders through that strip; a 9th track refuses naming the 8-track budget; removing a routed track confirms naming the pads, then re-routes them to Master in ONE undoable command that undo reverses exactly (D1/D7/D8).
- Given two tracks with audio, when one is soloed, then the other is silent while the soloed track's send returns keep ringing; mute/solo are never persisted and never undoable (ENGINE state, D4).
- Given `ctest`, then all cases are green under `/W4 /WX`, the new legs pin documented values, and both shells' smokes exit 0 including the mixer leg.

## Implementation Notes

## Spec Change Log

## Review Triage Log

- `false` — master-level preview goes stale after commit (blind-hunter): disproved — `noticeDocRevision` clears every `previews_` entry (including the `kNoTrackId` master slot) when the committing revision lands (Engine.cpp:1493-1494).
- `false` — shell remove-track callback building `Track{}` is a silent no-op (edge-case-hunter): the built `RemoveTrackCommand` with id 0 refuses visibly at apply ("no track with id 0") and the refusal surfaces through the command record; nothing changes silently.
- `false` — commits dropped when the gate is non-quiescent lack a surfaced refusal (edge-case-hunter): this IS the house commit discipline every story uses (the story-10 mirror pattern); the drop is the documented gate behaviour, not a story-13 regression.
- `false` — no RT `row.type` bounds re-check in `prepareSlot` (blind-hunter/edge-case-hunter): unreachable — the ONE validator (`isValidInsertSlot`) owns every path that builds a doc row, `deriveInsertRow` copies only validated rows, and a check per slot per buffer adds RT cost to guard against a state the pipeline cannot produce.
- `low` — delay ring reads one stale cell when a parameter edit shortens the span (blind-hunter): real but a single-frame transient inside the pinned ring, never out of bounds; a pos clamp risks touching the AD-5 tail rule for an inaudible effect.
- `low` — the golden scenario pins `kick.level = 100`, excluding the new default from golden coverage (verification-gap): deliberate and documented in the test comment; default-level (1000) rendering is what every other strip-gain leg already pins.
- `low` — shell `mixerInsertTypeCommit` lacks a type range guard (edge-case-hunter): unreachable — the only caller (the Mixer's cycle) produces 0..6 by construction, and a guard there would duplicate the ONE validator at the wrong layer.
- `low` — `setMixerPreview`'s sentinel validation is dead/lenient (`level >= 0 && level < 0` unreachable; pan < −100 accepted) (blind-hunter + edge-case-hunter): out-of-range values silently mean "unchanged" instead of refusing visibly — PATCH: reject anything that is not exactly the −1/−101 sentinel.
- `low` — insert preview publish reads `track.inserts[preview.slot]` on a possibly un-grown vector (blind-hunter + edge-case-hunter): OOB read on the engine thread for a directly-constructed doc — PATCH: bounds-check/grow before the read.
- `low` — `applyCommand`'s `insertPreviewSet` comment claims an engine-side re-check that does not exist (edge-case-hunter): PATCH: add the slot/param re-check (mirroring the port) or correct the comment.
- `low` — send returns derive at `kDefaultSampleRateHz` while strips derive at `streamRateHz` (blind-hunter + edge-case-hunter): a non-48 kHz doc loads (only `<= 0` refused) and mis-tunes the return times — PATCH: derive from `snapshot.streamRateHz`.
- `low` — `insertFromVar` hardcodes `masterSlot=false`, so `masterFromVar` validates against the 4-slot track budget and no `isValidMasterBus` exists (blind-hunter + edge-case-hunter): unobservable today (slot forced to 0..1) but the validator parameter is wrong on this path and the spec names the master rule — PATCH: thread the master budget through and require `slot == i`.
- `low` — the SVF damping window comment depends on `kFilterResonanceMaxGain * 0.475 == 0.95`, asserted nowhere (blind-hunter): PATCH: add the `static_assert`.
- `low` — the routing row's dead `routingOpenIndex` state and "opens the chooser" comments describe a chooser that does not exist (blind-hunter): PATCH: remove the dead state, fix the comments to the actual first-non-matching-pad behaviour.
- `low` — `Mixer::mouseUp` `Tap::insertType` reads `feed.mixer.tracks[trackIndex]` without the bounds guard mute/solo/remove have (edge-case-hunter): a feed shrink between down and up is an OOB read — PATCH: add the same guard.
- `low` — the Constants comment says return B's step 12 is "~492 ms"; the table value is 393.2 ms (edge-case-hunter): PATCH: fix the comment.
- `medium` — track mute/solo ENGINE flags are never pruned when tracks are removed (edge-case-hunter): the keyed slots fill with dead ids; after kMaxTracks distinct ids over a session, every new mute/solo refuses — PATCH: prune flag entries whose id is absent from the doc on rebuild.
- `medium` — a v8 track record with two insert entries naming the same slot silently overwrites, last-wins (edge-case-hunter): loader leniency on a v8 record is on the Never list — PATCH: refuse a duplicate slot.
- `medium` — the engine-level mute/solo path (`setTrackMute`/`setTrackSolo` → command → `applyTrackFlagsToDesired` → snapshot flags) has no test; the graph and UI tests inject the flag by hand (verification-gap, pre-verified) — PATCH: an engine test asserting the published strip flags and the unknown-id refusal.
- `medium` — the mixer preview sentinels (−1 level / −101 pan) and the master-level preview are unverified at the engine port; every existing test passes both fields with real values (verification-gap, pre-verified) — PATCH: one sentinel-field case + one `kNoTrackId` master case.
- `medium` — the send-drag and insert-drag preview overlays in `publishSnapshot` have no test (verification-gap, pre-verified) — PATCH: engine tests asserting the staged `sendGain` and the re-derived insert row (with the type-switch stamp bump).
- `medium` — `refreshMixerFeed`'s fill is never observed by any test; the UI tests construct the feed rows by hand (verification-gap, pre-verified) — PATCH: an engine test asserting feed rows, name truncation, and the `docRevision`.
- `medium` — two of the six effects lack their documented-value legs (reverb's pinned tail shape, EQ's band factor) that the Code Map lists (blind-hunter; the reverb tail is only partially covered via the send-return test) — PATCH: add the two legs.

## Verification

**Commands:**
- `cmake --build build` (VS 18 dev shell) -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all cases green incl. the v8/mixer/effect legs; golden `affb3e0eddf2a747` unchanged
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: smoke exit 0 incl. the mixer leg, no `[ERROR` lines
- `.\build\shells\windows\grid-controller-windows.exe --ui` -- expected: the Mix pane live - strips/rows, insert type switches and parameter drags (one command per gesture, undo exact), sends and the reverb tail under mute, the master strip, the Program card's Out selector routing a pad
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug` from `shells/android/`, install on the Fold7 -- expected: the same surfaces live; the §5 geometry on the cover; the send tail under mute on device

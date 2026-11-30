---
title: 'Story 14 - Clips and arrangement capture (CAP-10)'
type: 'feature'
created: '2026-11-30'
status: 'ready-for-dev'
route: 'dispatch'
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent - do not modify unless human renegotiates">

## Intent

**Problem:** CAP-10 is unstarted. `ProjectDoc` carries exactly one project pattern (the Steps pane's grid) and clips/arrangement exist only as empty `juce::var` placeholders (ProjectDoc.h:377-378); the Session and Arrange panes are honest placeholders naming story 14; there is no clip launch, no follow action, no arrangement capture, and no way to reproduce a performed launch/stop timeline.

**Approach:** Story 14 completes CAP-10 end to end: a typed clip model in the container (format_version 9) where a clip is a per-track variant of the routed pads' pattern rows; per-track clip launch/stop as AD-22 target-state engine commands scheduled at bar boundaries from sample position (the story-10 next-bar-launch precedent); follow actions; an armed capture that records every applied launch/stop with its bar position and commits the arrangement as ONE undoable command (the CommitTakeCommand precedent); arrangement playback that replays the recorded spans at their bars; and the shared `ui/` SessionGrid and ArrangeTimeline components replacing both placeholders.

## Decisions

- **D1 Clip content:** a clip = `{ id, trackId, name, lengthBars (1..256), follow, pads[], steps[] }` — a snapshot captured from the CURRENT pattern rows of the pads routed to that track (the pad list frozen at capture; steps are the existing `PatternStep` records for those pads). All clips inherit the ONE pattern's length/swing/seed grid — the engine composes a composite pattern per re-scope (active clip's steps for its captured pads, global rows otherwise) and the RT consumes exactly ONE resolved window as today (zero RT changes; the golden stays bit-identical when no clip is active). A clip's events fire through its pads' CURRENT program routing wherever that now points. The composite is the only place clips exist in playback: no per-clip resolved windows, no per-clip pattern length/swing/seed.
- **D2 Launch and stop:** tap an empty slot = nothing (a hint names why); tap a filled, inactive slot = queue its launch (applied at the NEXT BAR boundary, engine-scheduled from sample position, `applyPlayAt`/`scheduleNextBarLaunch` precedent); tap the playing slot = queue its stop (also at the next bar boundary); tap the queued slot = cancel the pending change. A launch of an already-active clip is an identity. While the transport is stopped, a queued change stays queued and applies at the first bar boundary after play starts. Launch/stop are ENGINE state (`clipStateSet` target-state commands with sequence numbers, the padMuteSet pattern): never persisted, never undoable; the queued/playing outlines derive from the commanded overlay, never stale telemetry.
- **D3 Follow actions:** two kinds only — `none` and `nextInTrack` (the next non-empty slot in the track's row, cyclic; a row whose only clip is itself follows to none). The follow fires at the bar boundary after the clip's `lengthBars` elapse from its launch, launching the target through the same engine-internal path (minted sequence, recorded by an armed capture). A follow whose target was deleted resolves to a refusal naming it and the playing clip continues. Follow actions fire only for clips launched LIVE; during arrangement playback the recorded spans are the truth (follows suppressed; playback-sourced events are never re-captured).
- **D4 Capture:** an armed capture (`captureArmSet`, engine state, the record-arm pattern; the Session pane's capture chip: amber armed, teal capturing) records every APPLIED live/follow launch and stop with its bar index while the transport plays. Disarm or transport stop commits the take as ONE undoable `CommitArrangementCommand` building bar-aligned spans `[launchBar, stopBar)` (an open launch closes at the current bar; an empty take commits nothing). The take table is bounded by `kMaxArrangementSpans` (256): full = further events dropped with a counted refusal naming the numbers (the story-10 recorded-hit-ring pattern); a pending commit holds the AD-17 gate (the capture-take pattern).
- **D5 Arrangement playback:** `arrangementPlaySet` (engine state, default off). While ON, playback evaluates the span set per bar and applies set-differences at bar boundaries (spans containing the current bar are the active clips; a re-launch of an active clip is an identity; on play/resume the set at the current bar applies first, then the walk continues). While ON, live session launches still work; a same-boundary conflict resolves by command sequence (AD-22).
- **D6 Arrange pane:** bar ruler (numbered bars), 8 track lanes (track colour, names from the shells' tracks mirror), clip spans coloured by track colour with the clip name, playhead from telemetry, the arrangement-play toggle, the capture state. Place = tap an empty lane position with a selected clip (last-touched session slot, the UI-transient selection; no selection = a refusal naming it) for the clip's `lengthBars`; move = drag a span; resize = drag the right edge (end bar); remove = the selected span's remove zone. Each gesture = ONE undoable command, unchanged commits nothing. No loop brace and no arrangement loop until the transport loops.
- **D7 Clip editing and naming:** capture auto-names "Clip N" (N = the lowest free index across ALL tracks, 1..kMaxClipsTotal, the D8 track-naming precedent) and rename is an owner-typed edit via the hosted touch-typable TextEditor (the story-11 LibraryPane search precedent), one command per commit. The clip editor card (hold a filled slot) holds: name, lengthBars, follow, LOAD-TO-LIVE (copies the clip's steps into the global pattern's rows for its captured pads — ONE undoable command), and remove (cascading its arrangement spans in the SAME command, undo restoring all — the D7 track-removal pattern). Capture on a track with no routed pads refuses naming the track.
- **D8 Budgets and container:** `kMaxClipsPerTrack` 6 (the mock's row), `kMaxClipsTotal` 48, `kMaxArrangementBars` 256, `kMaxArrangementSpans` 256, clip names ≤ 32 chars — all in `core/Constants.h`'s story-14 section under `static_assert`s. Container **format_version 9**: typed `doc.clips` + `doc.arrangement` vectors replace the placeholder vars (the `patterns`-var retirement pattern); the ONE validator per shape (clip ids unique nonzero, never recycled, max+1 allocator; spans reference existing clips, `endBar > startBar`, bars < kMaxArrangementBars); strict v9 (a dropped key or out-of-range value refuses naming the field; duplicate clip ids refuse; a span naming an unknown clip refuses); the v8 migration reads the placeholder objects as empty vectors and the next save stamps 9. Removing a track cascades its clips and their spans in the same `RemoveTrackCommand` (undo restores all).
- **D9 Track base state (owner, 2026-11-30):** a track with no active clip plays the global pattern's rows for its routed pads. Launch = swap a part in at the boundary; stop = back to the base rows. The Steps pane's pattern stays the always-audible authoring surface; arrangement spans mark clip activity, the base plays between.
- **D10 Clip editing model (owner, 2026-11-30):** clips are frozen snapshots — the re-capture round-trip is the v1 editing model (hold-slot → LOAD-TO-LIVE → edit the Steps pane → re-capture over the slot). No in-place clip editing in the Steps pane in v1 (a later polish story); `SetStep` gains no clip target.
- **D11 Launch/stop boundary (owner, 2026-11-30):** BOTH launch and stop apply at the next bar boundary (D2's rule, owner-confirmed) — spans stay bar-aligned, the queued outline shows the wait honestly; no launch-quantise setting.
- **D12 Follow set (owner, 2026-11-30):** `none` + `nextInTrack` only (D3's rule, owner-confirmed) — no per-clip named target, no target-picker UI.

## Boundaries & Constraints

**Always:**
- AD-1/AD-3/AD-5: clips, follow actions, capture and arrangement playback are CORE behaviour behind the existing ports; both shells host the SAME shared `ui/` SessionGrid and ArrangeTimeline. All new per-track/clip engine state is bounded and preallocated (the desired state's clip table, the take table, the composite steps buffer); the RT path never allocates, locks or blocks, and consumes one resolved window exactly as today.
- AD-4: launch/stop/follow/arrangement boundaries are scheduled by the ENGINE from sample position using Transport's integer bar/beat grid (bar b starts at `floor(4b*rateHz*60000/tempoMilliBpm)`); the UI never runs a competing clock or acts on telemetry deadlines; pending boundaries recompute on tempo/doc revision (the capture-schedule discipline). A clip switch lands at the next engine-loop tick past its boundary with sample-grid-aligned events — the established story-9/10 edit-latency class, documented.
- AD-22: every clip/capture/arrangement-play command carries an explicit target end-state and a monotonic sequence number; the engine applies each at most once and resolves command-vs-follow/playlist conflicts at the same boundary by sequence; telemetry publishes the applied watermark (the existing `appliedSequence`) and per-slot pending state so the UI never commands from stale state.
- AD-9/AD-10: container v9, one serializer; clip/span edits are undoable doc commands with persisted history records and factory branches (the established pattern); a capture gesture is ONE command; preview discipline where applicable.
- AD-15: the composite resolves through the ONE scheduler (`seq::resolveWindow`) with the project seed and pass-start scoping; clip step records ride the same seeded draws (stream ids derived per clip id so clip draws are stable and export-reproducible).
- AD-17: the armed capture's pending commit holds the serialization gate (the capture-take pattern); autosave never lands mid-take.
- AD-24: one home per state item — clips/spans are PROJECT state (commands); active-clip state, armed capture and arrangement-play flag are ENGINE state (never persisted, never undoable); the selected session slot/clip and span selection are UI-transient; every grid outline derives from its named owner.
- UI framework §1-§5 is binding: the Session tab hosts the SessionGrid (8 track rows × 6 slots, playing/queued outlines, follow chips, the capture chip); the Arrange tab hosts the ArrangeTimeline (ruler, lanes, spans, playhead, the play toggle); tokens only (teal stays reserved for RT playing telemetry; the capture chip's teal is the capture-telemetry precedent); mono numbers; ≥ 44 dp controls; no horizontal scroll on the 6.5" cover (vertical lane scroll allowed); the seven tabs and the transport are untouched. Cover-screen geometry refinement stays story 17's (DG1).
- Verification: the golden scenario `affb3e0eddf2a747` stays bit-identical (no clips in its doc, session layer dormant); new deterministic legs pin documented values; the allocation sentinel covers the engine's new paths.

**Never:**
- No per-clip pattern length/swing/seed and no per-clip resolved windows (the ONE composite, D1); no scene-level or multi-slot launch gestures; no launch quantise setting (the boundary is the next bar, D2).
- No follow kinds beyond `none`/`nextInTrack`; no probability/random follows; no follow editing during arrangement playback.
- No in-place clip editing in the Steps pane (D10): `SetStep` keeps its global-pattern target only; clip variants change only by re-capture or LOAD-TO-LIVE.
- No transport loop, no loop brace, no arrangement loop playback; no audio regions on the timeline (story 15), no export card (story 16), no fold/cover layout refinement (story 17).
- No clip audio rendering paths (clips are pattern data; they ride the existing voice/mixer paths), no new effect/DSP work, no change to the story-13 mixer/effect machinery, `kMaxVoicesPerProgram`, the enforcement ordering, the transport grid math (extend only), suppression/pin blocks, JUCE/doctest pins, the keystore/app id, or `core/io/InputLatency.h`.
- No second serializer, no schema drift, no absolute paths, no loader leniency on v9 records, no fake controls, no silent degradation; refusals name reasons with the numbers.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Launch | Tap a filled slot on track 2 while playing | The slot shows the queued outline; at the next bar boundary the composite switches that track's pads to the clip's rows (sample-grid-aligned); the slot reads playing; ONE `clipStateSet` command | An unknown clip id refuses naming it; a 7th clip on a track refuses naming the 6-slot budget |
| Launch sync (CAP-10 clause) | 8 `clipStateSet` commands issued in the same instant across 8 tracks | All 8 apply at the SAME bar-boundary sample position (one composite switch, one buffer) | - |
| Stop / swap | Tap the playing slot; or tap another slot while one plays | Stop queues the revert to the base rows (D9) at the next bar; a swap queues the new clip: the old reads playing, the new queued, until the boundary | Tapping the queued slot cancels the pending change |
| Follow fire | Playing clip with follow=nextInTrack and lengthBars=4 | At the 4th bar boundary the next non-empty clip in the row launches (queued→playing), engine-internal, recorded by an armed capture | A deleted follow target refuses naming it; the playing clip continues |
| Capture commit | Arm, play, launch/stop clips across tracks, disarm | ONE `CommitArrangementCommand` appends bar-aligned spans; undo removes them exactly; an empty take commits nothing | A span-table overflow drops further events with the counted refusal (the numbers); a pending commit holds the AD-17 gate |
| Arrangement playback | Toggle play-on; transport play | The span set at the playhead's bar applies first, then per-bar diffs launch/stop clips at their bars; live launches still work; same-boundary conflicts resolve by sequence | A span naming a removed clip refuses at load; playback skips it naming it |
| Place / move / resize / remove | Tap, drag, edge-drag, remove-zone on a span | ONE undoable command per gesture; unchanged commits nothing; undo exact | Place with no selected clip refuses naming it; bars beyond kMaxArrangementBars refuse with the bounds |
| Track removal | Remove a track that clips reference | The clips and their spans are removed in the SAME command; undo restores track, clips and spans | A 9th-track refusal unchanged (story 13) |
| v8 migration / strict v9 | A v8 file; a v9 file | Placeholder clip/arrangement objects read as empty vectors; playback bit-identical (golden); the next save stamps 9 | A v9 record missing a field, an out-of-range value, a duplicate clip id or an orphan span refuses naming the field |
| Session/Arrange §5 checklist | Both panes on the 6.5" cover | ≥ 44 dp slots/cells, no horizontal scroll, tokens only, mono numbers, seven tabs unchanged | - |

</frozen-after-approval>

## Code Map

- `core/Constants.h` -- the story-13 section ends ~:430; the story-14 section lands after: `kMaxClipsPerTrack` 6, `kMaxClipsTotal` 48, `kMaxArrangementBars` 256, `kMaxArrangementSpans` 256, `kMaxClipNameChars` 32, the follow kind ids, defaults; `static_assert`s. Read-only: the story-9/10/13 pins.
- `core/project/ProjectDoc.h` -- `kCurrentFormatVersion` :123 → 9 (the version history :55-122 gains the story-14 paragraph); `kClipsKey`/`kArrangementKey` :131-132 stay; the "clips (story 14)... stay placeholders" comment :125-129 and :375-376 retires. `PatternStep` :328-342 reused verbatim as clip steps. New `Clip` (id/trackId/name/lengthBars/follow/pads/steps) and `ArrangementSpan` (clipId/startBar/endBar) structs; `ProjectDoc` :374 keeps `pattern`; :377-378's placeholder vars retire for `std::vector<Clip> clips; std::vector<ArrangementSpan> arrangement;` (structural equality replaces the JSON::toString compare :401-402). Validators (`isValidClip`, `isValidArrangementSpan`, the ONE home for id/range rules) beside `isValidPatternStep` :1526; codecs beside `patternToVar` :1730; `docToVar`/`docFromVar` :1838/:2136 carry the typed arrays; the v8 migration reads the placeholders as empty.
- `core/undo/DocCommands.h` -- new classes beside the story-13 block: `AddClipCommand` (capture), `SetClipCommand` (name/lengthBars/follow before/after), `RemoveClipCommand` (cascade spans), `LoadClipCommand` (clip rows → the global pattern's rows for its pads), `CommitArrangementCommand` (append spans; the CommitTakeCommand :545 pattern), `SetSpanCommand` (place/move/resize/remove via before/after span records). `RemoveTrackCommand` :1255 grows the clip/span cascade. Every class: `record()` + `makeCommandPairFromRecord` branches (dispatch ends :2977).
- `core/engine/EngineCommands.h` -- `CommandKind` :24-90 gains `clipStateSet`, `captureArmSet`, `arrangementPlaySet` (target-state + sequence, the padMuteSet fields :92-131 pattern).
- `core/engine/Engine.h` -- `DesiredState` :381-419 gains the per-track clip table (active clip id + pending {clipId, applyAtStream} + the applied watermark), the armed-capture flag, the arrangement-play flag, the span-walk bookmark; engine-thread capture state :589-604 gains the span take table (bounded); `rebuildSequencerWindow` decl :435 gains the composite step; new private: the composite builder, the boundary scheduler (reusing the `scheduleNextBarLaunch` :1883 math), the follow scheduler, the span walker, `refreshSessionFeed`.
- `core/engine/Engine.cpp` -- `drainCommands` :576-601 applies the new kinds (staleness :597-601); `noticeDocRevision` re-reads clips (the programs-rebuild precedent); `rebuildSequencerWindow` :1627-1698 resolves the COMPOSITE (a refilled steps buffer, global rows for non-captured pads, clip rows for captured pads of tracks with an active clip; no active clips anywhere = the global pattern verbatim → the golden unchanged); the pending-boundary check joins `sequencerWindowStale()` :1611-1625; the take drain + commit mirror `drainRecordedHits`/`commitTake`; `publishSnapshot` :2416+ carries the feeds; the transport ops :3351-3390 pattern shows the watermark discipline.
- `core/engine/EngineSnapshot.h` -- `opPlaySeq`/`opStopSeq`/`opLocateSeq` :161-164 precedent; new bounded trivially-copyable `SessionSlotState` rows + the arrange feed; `appliedSequence` :248 already published.
- `core/engine/Telemetry.h` -- beside `PatternFeed` :200-226 and `MixerFeed` :252-297: `SessionFeed` (per track: slot clip ids/names/lengthBars/follow targets/states empty-queued-playing, the capture state, the armed flag) and `ArrangeFeed` (spans ≤ 256, the playhead bar, the arrangement-play flag); `EngineTelemetryFrame` :338-383 gains both; `static_assert`s per the :228/:299 precedent.
- `ui/SessionGrid.{h,cpp}` (new) -- 8 track rows × 6 slots (track colour, name, playing/queued outlines, follow chips), the capture chip (amber armed / teal capturing), tap/hold gestures (tap = launch/stop/cancel; hold empty = capture; hold filled = the clip editor card: name TextEditor, lengthBars band, follow chip, LOAD-TO-LIVE, remove), one command per gesture, feeds from `SessionFeed`, ≥ 44 dp, tokens only.
- `ui/ArrangeTimeline.{h,cpp}` (new) -- the bar ruler, 8 lanes (the shells' tracks mirror), spans (select/move/resize/remove, one command per gesture), the playhead (telemetry), the arrangement-play toggle, the capture state; vertical lane scroll on the cover; no loop brace (D6).
- `ui/MainView.{h,.cpp}` -- the placeholders :26-28/:49-56 replaced by the SessionGrid + ArrangeTimeline children following the Mixer recipe (ctor listeners :119-121, members :127/:137-138, accessors :176, `layoutPanes` :383/:395-399); the shells pass the same session object for the new listeners (7 args); clean the Mix-label-under-child residue (:45-48) while there.
- `ui/CMakeLists.txt` :7-22 -- add `SessionGrid.{h,cpp}` + `ArrangeTimeline.{h,cpp}` (explicit list).
- `shells/windows/main.cpp` + `shells/android/SpikeUi.cpp` -- construct/feed the two panes, wire their listeners to `executeDocCommand`/the engine target-state calls, push `SessionFeed`/`ArrangeFeed` in the 10 Hz tick (:3324-3453 windows / :2943-2980 android), a story-14 smoke leg (launch/stop at the boundary, follow fire, capture commit, arrangement playback reproducing bars) in `runEngineSmoke` (:563-1399) and the Android consume smoke (:127-986); `--ui` legs (:3880-3897).
- `tests/ProjectTests.cpp` -- v9 codec/migration/strict legs; clip/span validators; command round-trips + persisted records + factory branches; the track-removal cascade; LoadClip/CommitArrangement round-trips; refusal texts.
- `tests/EngineTests.cpp` -- the composite legs (clip replaces captured pads' rows; stop reverts; launch lands at the bar-boundary sample position); the 8-track same-instant sync leg (one boundary); follow firing at lengthBars; the capture commit spans; arrangement playback reproducing launch/stop at recorded bars; the golden unchanged; the zero-alloc sentinel over the new paths.
- `tests/SessionTests.cpp` (new, added to `gc_ui_tests`) -- the two panes' gestures/feeds/geometry: one command per gesture, unchanged-commits-nothing, the outlines, ≥ 44 dp, no horizontal scroll.
- `tests/CMakeLists.txt` :39-48 -- add `SessionTests.cpp` to `gc_ui_tests`.
- Do not touch: the golden scenario, `VoicePool`'s read paths, the story-13 effect/insert machinery, `kMaxVoicesPerProgram`, Transport's grid math (extend only), the enforcement ordering, suppression/pin blocks (root `CMakeLists.txt` :25-101), keystore/app id, `core/io/InputLatency.h`.

## Tasks & Acceptance

**Execution:**
- [ ] `core/Constants.h` -- story-14 section: clip/span budgets, follow ids, defaults; `static_assert`s -- AD-8
- [ ] `core/project/ProjectDoc.h` -- format_version 9: `Clip`/`ArrangementSpan`, the typed vectors replacing the placeholders, the ONE validator pair, codecs, the v8 migration -- AD-9
- [ ] `core/undo/DocCommands.h` -- the six clip/span commands + records + factory branches; the `RemoveTrackCommand` cascade -- AD-10
- [ ] `core/engine/{EngineCommands.h,Engine.h,Engine.cpp,EngineSnapshot.h,Telemetry.h}` -- the target-state commands, the desired clip table + boundary scheduling, the composite pattern in `rebuildSequencerWindow`, the follow scheduler, the capture take + commit, the arrangement span walker, the two feeds -- AD-3/AD-4/AD-15/AD-22/AD-24
- [ ] `ui/{SessionGrid,ArrangeTimeline}.{h,cpp}` + `ui/MainView.{h,cpp}` -- both panes live, the placeholder retirement, the listener recipe -- UI framework §1-§5
- [ ] `shells/windows/main.cpp` + `shells/android/SpikeUi.cpp` -- feeds/listeners/wiring, the smoke legs, `--ui` legs -- AD-1/AD-4
- [ ] `tests/{ProjectTests,EngineTests,SessionTests}.cpp` + the three CMake source lists -- the v9/composite/sync/follow/capture/playback legs and the pane cases -- verification

**Acceptance Criteria:**
- Given clips on all 8 tracks, when all 8 are launched in the same instant, then all 8 apply at the same bar-boundary sample position (one composite switch, one buffer) — CAP-10's sync clause.
- Given an armed capture over a multi-bar session of launches and stops, when disarmed, then ONE undoable command appends bar-aligned spans, and arrangement playback reproduces every launch and stop at its recorded bar position — CAP-10's capture clause.
- Given any capture/edit/place/move/resize/remove gesture, then exactly ONE undoable command lands per gesture, an unchanged gesture commits nothing, and undo restores the exact prior state.
- Given a playing clip with follow=nextInTrack, when its lengthBars elapse, then the next non-empty clip in the row launches at that bar boundary; a deleted target refuses naming it and the playing clip continues.
- Given a v8 project, when loaded, then the placeholders read as empty clips/arrangement, playback is bit-identical (golden `affb3e0eddf2a747` unchanged), and the next save stamps 9; a v9 record missing a field or out of range refuses naming the field.
- Given a track with clips removed via the Mix pane, then the clips and their spans are removed in the same command and undo restores all.
- Given both panes on the 6.5" cover, then the §5 checklist passes: ≥ 44 dp, no horizontal scroll, tokens only, mono numbers, shared `ui/` tree, seven tabs unchanged.
- Given `ctest`, then all cases are green under `/W4 /WX`, the new legs pin documented values, and both shells' smokes exit 0 including the story-14 leg.

## Implementation Notes

## Spec Change Log

## Review Triage Log

## Verification

**Commands:**
- `cmake --build build` (VS 18 dev shell) -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all cases green incl. the v9/composite/sync/capture/playback legs; golden `affb3e0eddf2a747` unchanged
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: smoke exit 0 incl. the story-14 leg, no `[ERROR` lines
- `.\build\shells\windows\grid-controller-windows.exe --ui` -- expected: the Session pane live (launch/stop at the bar boundary, follow chip firing, capture → the Arrange pane's spans, playback reproducing them); the Arrange pane live (place/move/resize/remove, the play toggle)
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug` from `shells/android/`, install on the Fold7 -- expected: the same surfaces live; the §5 geometry on the cover

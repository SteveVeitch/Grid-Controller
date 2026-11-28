---
title: 'Story 10 — Real-time record and quantise (CAP-9)'
type: 'feature'
created: '2026-11-28'
status: 'ready-for-dev'
route: 'dispatch'
review_loop_iteration: 0
baseline_commit: 2a6bb9e4bab692aeb82ff440a50d84bc0922b990
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/velocity-model.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** CAP-9 is unstarted — the engine can sequence authored steps but cannot record a pad performance in real time: there is no count-in, no note repeat, no quantise; the transport strip has no record/Q/undo controls, and the Sequencer card's `count-in / quantise arrive with story 10` placeholder is still showing.

**Approach:** The engine schedules count-in and capture from sample position (a pre-roll count-in before play; a next-bar launch when record is armed mid-play); a take accumulates pad hits (real captured timing, tier velocity) in bounded engine state and commits as ONE undoable command that writes pattern step records carrying a per-step timing offset (container v6). Quantise is a separate owner gesture — one undoable command moving every record's offset proportionally toward its slot's grid line, undo restoring the original timing exactly (AD-10). Note repeat re-fires a held pad on the 16th grid through the ONE enforcement point and records exactly on-grid when armed. The transport strip gains record/Q/undo.

**Owner decisions (2026-11-28, planning):**
- Both inventory surfaces edit the same values (option C): the Sequencer card hosts real drag cells replacing the placeholder text — count-in bars, quantise strength, note-repeat toggle, quantise-now — and the transport Q button toggles a compact settings drawer with the same four controls. The doc value is the ONE home; both surfaces are command-driven feeds with store-back on accepted commands, and the story-6 mirror re-sync posture (telemetry feed + the snapshot pattern feed) applies to both. The Sequencer-card inventory line is understood to include note repeat from story 10 (the Transport Q line already names it).
- The ~6.1k-token spec was kept whole by owner decision (no split; stories 7–9 set the same precedent).

## Boundaries & Constraints

**Always:**
- AD-4: the engine schedules capture start, count-in completion, note-repeat firings and the mid-play launch boundary from sample position; the UI renders record/count-in phase from telemetry only and never runs a competing clock or acts on timing.
- AD-10: every doc mutation is exactly one undoable command — explicit target end-state, pre-state verify, exact inverse; the take commit is one command; quantise undo restores the pre-quantise offsets exactly.
- AD-15: a record's offset shifts resolution inside the ONE scheduler (offset added to the slot's swung step time before the gate math); the RT consumes resolved events and never re-derives recorded timing.
- AD-18/AD-23: recorded hits and note-repeat firings trigger through the ONE enforcement point (`triggerPadProgram`); live hits enter only through the note-ingress ring; a recorded hit's timing comes from that event's latency-model stamp (story-6 `core/io/InputLatency.h` — never a second model).
- AD-22: record arm and note repeat are AD-22 target-state engine commands (the `padMuteSet` pattern — commanded-overlay derivation, never stale telemetry); count-in bars and quantise strength are project state via undoable commands.
- AD-24: one home — take buffer, capture phase, count-in schedule = engine state (never persisted, never undoable); count-in bars, quantise strength, step offsets = project state; record/Q/undo button state = UI-transient overlays; playhead and count-in phase = RT telemetry.
- AD-17: save/autosave/export wait while a capture session is pending commit — autosave skips and retries on a later tick; a manual save refuses naming the reason.
- AD-8/AD-7: story-10 constants live once in `core/Constants.h` under a story-10 section header, `static_assert`-pinned; persisted parameters are integers; musical time is `int64` samples at project rate computed with Transport's integer grid (no libm).
- AD-9: container `format_version` 6; load accepts 1..6; a v5 project loads with offset 0 and the v6 defaults; v6 step records carry the offset field strictly; a newer version refuses naming found vs supported; the offset range is validated by the ONE validator (extended, still one home).
- UI framework §1–§5 is binding: the strip grows record/Q/undo inside the fixed transport strip (no horizontal scroll on the 6.5" cover, ≥ 44 dp targets, tokens only, monospace numbers); the record button's capturing state is playing-teal (RT telemetry); the §5 checklist passes; everything extends the shared `ui/` tree (AD-1).

**Never:**
- No note lane (story 12), no microphone recording (story 11), no pad→track routing (story 13), no clips (story 14), no export legs (story 16), no fold/cover layout work (story 17 beyond standing DG1).
- Recording never changes the pattern length — hits wrap into the loop's slots; a later hit on a recorded slot wins.
- No quantise-on-commit: the take commits with raw captured timing; quantise is always a separate owner gesture, applied to the whole pattern's step records from their current offsets (no take-selection model).
- No count-in rendering outside the metronome voice; the count-in forces the click on during the count, and the metronome toggle rules the click during capture.
- No engine/RT identity change: the golden scenario `affb3e0eddf2a747` is unchanged — record disarmed, count-in inactive and offsets default 0 leave the render byte-identical; `VoicePool` identity parameters untouched.
- No fake controls, no silent degradation; refusals name reasons; no change to the loader's refusals for programs/assignments, suppression/pin blocks, JUCE/doctest pins, keystore/app id, or the latency-leg discipline; the story-8 tier-mirror verification defer stays ledgered.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Count-in take | Record armed while stopped, play pressed, count-in 1 bar | Count-in clicks sound from the engine (metronome voice) while the playhead holds; at the scheduled boundary the transport starts at the locate point and capture opens (telemetry phase countIn → capturing) | Count-in 0 bars → capture starts at the play boundary; disarm/stop during the count cancels it (nothing accumulates) |
| Launch while playing | Record armed mid-play | Capture opens at the next bar boundary (engine-scheduled); hits before the boundary sound but do not record | — |
| Take commit | Hits played while capturing, then stop or disarm | ONE commit: each hit's slot = round-to-nearest 16th of its capture time, offset = residual to that slot's swung line, velocity = the tier value at hit time; re-hits on a slot replace velocity+offset and keep authored probability/ratchet/gate; a record left `on`=0 re-arms | Commit that would exceed the 512-record budget refuses all-or-nothing with the numbers |
| Quantise 50 % (CAP-9) | A 90 BPM take committed, quantise strength 50 % | Every record's offset moves halfway to its slot's grid line in one command; authored records at offset 0 are untouched | Strength 0 or no nonzero offsets → identity refusal; undo restores the pre-quantise offsets exactly |
| Note repeat | Note-repeat on, pad held, transport playing | The pad re-fires at each 16th through the enforcement point (sample-exact offsets); armed → the repeats record exactly on-grid (offset 0); stopped → no repeat | — |
| Save during a take | Autosave due / manual save while capturing | Autosave skips and retries after the commit; a manual save refuses naming the pending capture | — |
| Container v6 | Save/reload with recorded offsets | Steps round-trip exactly including offsets; file stamps 6; a v5 project loads with offset 0 + the v6 defaults and the next save stamps 6 | Corrupt field (offset beyond the bound, count-in 3, strength 101) refused naming the field; v7 refused naming versions; the updated version fixtures must assert this |
| Undo (new surface) | Undo button pressed (transport playing or stopped) | The last doc command's exact inverse applies on the engine thread; the pattern mirror re-syncs from the snapshot's pattern feed; nothing else moves | Undo on an empty history refuses visibly |
| Mid-play quantise/undo | Quantise or undo while playing | Applied on the engine thread; the sequencer re-scopes from the pass start; already-delivered events are not retroactively changed (story-9 semantics) | — |
| Golden identity | No take, defaults everywhere | The render is byte-identical to today | Golden `affb3e0eddf2a747` unchanged without justification |

</frozen-after-approval>

## Code Map

- `core/Constants.h:207-265` -- story-9 section (512-record budget, window capacity, seed, pins) as the section template; story-10 section lands after: count-in bars range/default, quantise strength range/default, `kMaxStepOffsetAbsSamples` (derived from the 16th span at the slowest legal tempo, documented), `kMaxNoteRepeatWindowEvents`; metronome precedents :46-49.
- `core/project/ProjectDoc.h` -- `PatternStep` :191-203 (fields + defaulted `==` — the offset joins it), `Pattern` :205-213, `kCurrentFormatVersion` :76 (5 → 6), ONE validator `isValidPatternStep`/`isValidPattern` :810-901 (extend with the offset range), step codecs :903-978 (strict `requireInt` — thread the v5-lenient/v6-strict split through `patternFromVar` or migrate post-parse), doc-level field template (capture tier) :220/:1014/:1068-1084, v4→v5 pattern migration :1244-1258 (the v5→v6 clone shape), stamp sites `docToVar` :1008.
- `core/project/Container.cpp:66-83` -- version gate accepts 1..current, refusal text names found vs supported (update the enumeration comment).
- `core/undo/DocCommands.h` -- `SetStepCommand` :139-280 (apply order: range → ONE validator → identity refusal → duplicate detection → pre-state verify → budget refusal with numbers → canonical erase/insert → exact inverse) and its factory branch :1421-1496 — the per-entry machinery a batch take command reuses; value-command clones `SetTempoCommand`/`SetCaptureTierCommand`/`SetPatternLengthCommand`/`SetSwingCommand` :36-127/:289-377 for the count-in/strength commands; persisted history `UndoStack.h:118-193` + `DocCommands.h:118-193` — new ops route through `makeCommandPairFromRecord` :226.
- `core/seq/Sequencer.{h,cpp}` -- grid math :59-68, `resolveWindow` :102-259: candidates :136-153 (carry the offset), **the seam: `stepTime` gains the offset before the gate math** :206-209 (gate end and ratchet sub-hits shift together), final sort :249-258 (an off-grid offset can push an event past its pass end like swing already does); `ResolveInput` built at `Engine.cpp:762-769`.
- `core/engine/Engine.{h,cpp}` -- `DesiredState` :231-246; transport ops :68-88 + `applyCommand` :314-335 (every op sets `seqDirty_`); `runEngineLoopOnce` :268-295 (the drain/notice/re-scope/publish order new engine-thread work joins); `noticeDocRevision` :647-722; `rebuildSequencerWindow` :747-818 (the grid-scheduling template for count-in/launch/repeat schedules); `publishSnapshot` :867-958; RT boundary :1409-1459 (op insertion sort, `resolvePendingHits`+`drainIngress`); sub-block loop :1463-1479 (clear → metronome :1468 → `consumeSequencedEvents` :1474 → voices → mixer — count-in clicks and repeat firings consume beside these); `consumeSequencedEvents` :1377-1394 (sample-exact offset mapping); `triggerPadProgram` :1051-1198 + order-of-record :1042-1050 (ONE enforcement point — do not touch); `triggerSample` :208-241 + `NoteEvent` :171-178 (the ingress path recorded hits ride); `executeDocCommand` :198-206 + doc-command apply :476-487 (the engine-thread push pattern the take commit and the undo op clone); `noteEngineRefusal` :856-865; telemetry publishes :958-975, :1483-1505.
- `core/engine/EngineSnapshot.h:91-145,156-215` -- DesiredState mirror + triple-buffer exchange; the snapshot gains: the pattern feed (mirror re-sync source), record/capture/count-in phase, the count-in click schedule, the note-repeat resolved events.
- `core/engine/Telemetry.h:144-193` -- `RtTelemetryFrame`/`EngineTelemetryFrame` — record-arm/capture-phase/count-in feed fields ride beside `padMuteMask` :188; `PadMask` :17-54 for the held-pad mask.
- `core/engine/Transport.{h,cpp}:49-95` -- `renderMetronome` (stopped-guard :63 — count-in clicks need a scheduled-click path beside it; the click renderer and integer grid :75-85 are reusable).
- `ui/MainView.{h,cpp}` -- `TransportButton` :175 (3 buttons today), strip cell geometry :233-241 (reserves `3*72+8` — re-layout for six buttons ≥ 44 dp, no h-scroll), button paint :95-107, Listener :52-61 + press flow :132-172 (transport ops + `setMetronome`, the wiring record/Q/undo clones), `TransportState` feed :65-77/:98-108, data cells :109-143, strip contract :17-19.
- `ui/Sequencer.{h,cpp}` -- settings cells LEN :169-172/:42-48 and SWING :174-177/:50-56 (drag-cell template), story-10 placeholder :58-65 (to replace per the Open Question answer), `Listener` :66-85, `Drag` :54-64, arm :219-228, commit-once-on-release + unchanged-commits-nothing :317-369.
- `ui/PadGrid.h:234-256,391-394` -- commanded-overlay mute derivation (loopback-1) — the record-arm overlay's template.
- `shells/windows/main.cpp` -- `seedProgramsFromDoc` :1321-1338 (mirror seeding), `commitStep` :1263-1288 / length/swing setters :1230-1258 (command + store-back), transport wiring :1293-1315, TickTimer feeds :1526-1546, smoke :345-754 with the sequencer leg :664-747 (new record leg goes beside it, before close/stop :749-750), mirror declarations :1783-1792.
- `shells/android/SpikeUi.cpp` -- twins: seed :1119-1136, commitStep :1061-1086, transport :1091-1113, feeds :1315-1334, sequencer leg :464-540 (placement note :469-471), logcat contract :6-15.
- `tests/ProjectTests.cpp` -- migration/round-trip/strict-refusal styles :1980-2022; **hardcoded version fixtures that break with the v6 bump**: :306 (newer-version fixture 6 → 7), :2009 (save-stamps-5 → `kCurrentFormatVersion`), :2107-2113 (`supported 1..5` text).
- `tests/EngineTests.cpp` + `tests/EngineScenario.h` -- `EngineHarness`/`pull` :139-189, golden pin :252 (untouched), heap-Engine discipline (story-9 #3), zero-alloc sentinel :56-121.
- `tests/SequencerTests.cpp` + `tests/PadGridTests.cpp:29-52` + `tests/CMakeLists.txt:29-45` -- headless component pattern (RecordingListener :19-45, synthetic `MouseEvent` :63-70, fixture feeds :72-110); new record/Q cases.
- Do not touch: `EngineScenario.h:252` golden, `VoicePool` identity params, `Transport.cpp:71-74` grid correction, `Engine.cpp:1042-1050` enforcement ordering, suppression/pin blocks (root `CMakeLists.txt:25-101`), keystore/app id, `core/io/InputLatency.h`.

## Tasks & Acceptance

**Execution:**
- [ ] `core/Constants.h` -- story-10 section: count-in bars (0–2, default 1), quantise strength (0–100, default 100), `kMaxStepOffsetAbsSamples` (documented derivation), note-repeat window capacity; `static_assert` pins -- AD-8
- [ ] `core/project/ProjectDoc.h` + `core/project/Container.cpp` -- `PatternStep.offset` (signed samples; ONE validator range; defaulted `==` joins), top-level count-in bars + quantise strength fields (the capture-tier per-field template), `kCurrentFormatVersion` 6, v5→v6 migration (absent → defaults; v6 steps strict), gate text updated -- AD-9
- [ ] `core/undo/DocCommands.h` -- `CommitTakeCommand` (per-slot create/replace entries, all-or-nothing budget refusal with numbers, exact inverse), `QuantiseCommand` (offset → offset×(1−strength/100); identity refusal when nothing would move), `SetCountInBarsCommand`/`SetQuantiseStrengthCommand` (SetSwing clones) + factory branches + persisted-history routing -- AD-10/AD-22
- [ ] `core/engine/Engine.{h,cpp}` -- `setRecordArm`/`setNoteRepeat`/held-pad mask (AD-22 target-state, padMute pattern); engine-thread scheduling: count-in click schedule + capture window (pre-roll; next-bar launch) computed from sample position and published in the snapshot; RT→engine recorded-hit ring (bounded, visible refusal when full); the take slot table (bounded, last-wins) + commit on stop/disarm pushing ONE command on the engine thread; note-repeat resolution into the resolved-event consumption path; undo/redo engine ops -- AD-4/AD-17/AD-22/AD-23
- [ ] `core/engine/EngineSnapshot.h` + `Telemetry.h` -- the snapshot gains the pattern feed + record/count-in state + count-in clicks + repeat events; telemetry gains recordArm/capture-phase/count-in beats -- AD-24
- [ ] `core/seq/Sequencer.cpp` -- the offset seam (candidates carry it; `stepTime` += offset before the gate math) -- AD-15
- [ ] `ui/MainView.{h,cpp}` -- strip re-layout for record/Q/undo (≥ 44 dp, no h-scroll, tokens), record button (commanded overlay + capturing-teal), the Q drawer (a compact settings row: count-in bars, quantise strength, note-repeat toggle, quantise-now — same commands as the card), undo button → engine op, `TransportState` feed extension -- UI framework §3/§5
- [ ] `ui/Sequencer.{h,cpp}` -- real cells replacing the placeholder: count-in bars + quantise strength drag cells (the LEN/SWING template), note-repeat toggle, quantise-now -- UI framework §3
- [ ] `shells/windows/main.cpp` + `shells/android/SpikeUi.cpp` -- record/Q/undo wiring; the mirror re-syncs from the snapshot pattern feed on doc-generation change (settles the story-6 posture for this surface); count-in/phase readout; a record+count-in+commit+quantise+undo smoke leg beside the sequencer leg in both -- AD-17/AD-24
- [ ] `tests/ProjectTests.cpp` -- v6 migration/round-trip/strict refusals (update :306/:2009/:2107-2113), the four new commands: apply/undo/redo + factory + persisted history, offset survival, all-or-nothing budget -- verification
- [ ] `tests/EngineTests.cpp` -- the 90 BPM/50 % halfway criterion (synthetic take at known offsets → quantise → halfway; undo exact); count-in pre-roll (phase, transport starts at the boundary); next-bar launch; note-repeat grid firings through the enforcement point + on-grid recording; take last-wins; budget refusal; snapshot pattern feed; zero-alloc render; golden unchanged -- verification
- [ ] `tests/SequencerTests.cpp` (gc_ui_tests) -- card + drawer semantics: one-command-per-gesture, unchanged-drag-commits-nothing, placeholder replaced, ≥ 44 dp geometry, feed guard on both surfaces -- verification

**Acceptance Criteria:**
- Given the transport stopped and count-in 1 bar, when the owner arms record and presses play, then the count-in clicks sound from the engine while the playhead holds, and the transport and capture start together at the scheduled boundary.
- Given a take recorded at 90 BPM, when quantised at 50 %, then every recorded note's offset moves halfway to its slot's grid line, and undo restores the original timing exactly (CAP-9's success signal).
- Given the transport playing, when record is armed mid-play, then capture opens at the next bar boundary and hits before it are not recorded.
- Given note-repeat on and a held pad while playing, then the pad re-fires on the 16th grid through the ONE enforcement point; when armed, the repeats record exactly on-grid.
- Given a take whose commit would exceed the 512-record budget, then the commit refuses all-or-nothing with the numbers; a re-hit on an existing slot replaces velocity+offset and keeps authored probability/ratchet/gate.
- Given a save while a capture session is pending commit, then autosave defers and a manual save refuses naming the reason; after the commit both proceed.
- Given a v5 project, then it loads (offset 0, v6 defaults) and the next save stamps 6; corrupt and newer files refuse naming the field/version.
- Given the undo button after any quantise/take/settings edit, then the exact pre-state restores (the mirror re-syncs) and no other field moves.
- Given the 6.5" cover, then the transport strip (six buttons + the Q surface) passes the §5 checklist: no horizontal scroll, ≥ 44 dp, tokens only, mono numbers, shared `ui/` tree, seven tabs unchanged.
- Given `ctest`, then all cases are green under `/W4 /WX`, the golden is unchanged, and both shells' smokes exit 0 including the new record legs.

## Implementation Notes

## Spec Change Log

## Review Triage Log

## Design Notes

- **Timing model:** `PatternStep.offset` is signed samples relative to the slot's pass-resolved swung line — the same line an authored step plays at. Commit assigns the slot by round-to-nearest 16th index of the capture transport time (`m = round(...)`, half rounds up, documented once), then `offset = captureTime − swungLine(m)` using the story-9 grid property (odd ABSOLUTE indices delayed). A recorded note therefore behaves exactly like an authored step at its slot with a residual — including the odd-length swing alternation story 9 pinned. Quantise: `offset → offset × (1 − strength/100)`; at 50 % the note sits halfway to its slot's line (the success test runs at default swing 50, where the swung line is the plain line).
- **Take model:** the take buffer is an engine-side bounded slot table (≤ `kMaxPatternSteps` entries, last-wins per (bank,pad,slot)), holding velocity-per-hit (the tier value at hit time) and capture transport time. The commit on stop/disarm pushes ONE `CommitTakeCommand` (all-or-nothing against the 512 budget) on the engine thread — the single doc mutator while running. Recorded hits are audible as played throughout (they trigger live through the enforcement point); the take's pattern effect starts at the commit, so mid-take passes don't double-trigger.
- **Count-in model:** armed+play = pre-roll — the engine schedules the count-in clicks (metronome voice, forced on during the count) from stream time, the transport stays stopped, and at the scheduled completion the transport starts AT the capture boundary (the locate point) and capture opens. Armed mid-play = launch quantise — capture opens at the next bar boundary. The count-in is cancelled by disarm/stop during the count. The metronome toggle rules the click during capture.
- **Mirror re-sync:** the snapshot carries the pattern; the shells feed `setPattern` from it on doc-generation change. That is the story-6 ledger's prescribed settle path ("re-sync from telemetry watermark") and is what makes the new undo surface safe: an undo moves the doc outside the shells' own commands, and the feed re-syncs the mirror without a UI-thread doc read.
- **Dual edit surfaces (owner option C):** the card and the Q drawer both edit count-in/strength/note-repeat and both can trigger quantise-now — every gesture goes through the same commands (store-back on accepted commands, story-8 tier-mirror discipline), so the doc value stays the one home; the telemetry/snapshot feeds keep both surfaces honest.
- **Golden:** every new path is dormant by default (record disarmed, count-in inactive, offsets 0), so the deterministic render is byte-identical and `affb3e0eddf2a747` holds without justification.

## Verification

**Commands:**
- `cmake --build build` (VS 18 dev shell) -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all cases green incl. the new record/quantise cases; golden `affb3e0eddf2a747` unchanged
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: smoke exit 0 incl. the new record leg, no `[ERROR` lines
- `.\build\shells\windows\grid-controller-windows.exe --ui` -- expected: record/Q/undo visible and ≥ 44 dp; arm → count-in → record a hit → quantise → undo by hand
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug` from `shells/android/`, install on the Fold7 -- expected: the six-button strip fits the cover without horizontal scroll; count-in audible; owner hands-check

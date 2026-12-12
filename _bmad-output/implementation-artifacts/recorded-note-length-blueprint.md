# Story 21 - Recorded note length: implementation blueprint

Status: PLAN (not implemented). Target repo `Grid-Controller`, head `91cde31`.
Scope: the deferred-work entry "story 10/9 (CAP-9 record + CAP-5 gate) - recorded takes
capture the note START only" (2026-12-11), items 1-6, adapted to the code as it is.

## 0. Corrections to the brief (read first)

1. **`core/engine/EngineTypes.h` does not exist.** `PatternStep` / `Pattern` live in
   `core/project/ProjectDoc.h` (:380 / :396); `PatternFeed` lives in
   `core/engine/Telemetry.h` (:205); `ResolvedEvent` / `ResolvedWindow` live in
   `core/seq/Sequencer.h`. The change list below uses the real homes.
2. **`PatternStep` has three serialisation paths, not one.** The pattern, CLIP steps
   (`clipToVar` / `clipFromVar`, ProjectDoc.h :2387 / :2411) and the persisted undo
   records (DocCommands.h, read at `kHistoryRecordLenientVersion = 6`). A naive
   "require `length` in the step codec" would refuse every v9-v11 container that has a
   clip and fail every clip history restore. See change 4.
3. **The recorded-hit ring is start-only today** (`Engine::RecordedHit`, Engine.h :415)
   and `releasePadNote` carries no capture stamp (Engine.cpp :575) and is melodic-only.
   Drum pads send no release event at all today.
4. **Written location.** This session is in plan mode, which only permits writes under
   `C:\Users\steve\.opencode\plan`. The requested destination was
   `_bmad-output/implementation-artifacts/recorded-note-length-blueprint.md`; copy it
   there from a session that may write to the repo.

---

## 1. Decisions

### D1. ONE field: `length` replaces `gate` (the GATE control is redefined, not augmented)

- `PatternStep::gate` (int, 1..100, "100 = natural") is removed.
- `PatternStep::length` (int, JSON key `"length"`) is added: **the note's sounding time in
  percent of ONE 16th at the resolution tempo. `0` = NATURAL (no scheduled cut).**
  Range `kStepLengthNatural` (0) .. `kMaxStepLengthPercent` (6400).
- Why replace rather than add: two fields would need a composition rule ("gate of what
  window?"), two validators, two controls, and a UI answer for "natural + gate". Under
  the new meaning `100` is a real value (exactly one 16th), which today's gate cannot
  express, so natural needs its own value. The ledger explicitly allows redefinition
  ("or GATE is redefined and the old semantics migrate").
- Why percent-of-a-16th and not samples: bit-identity for existing projects REQUIRES a
  16th-relative unit. A v11 gate of 50 cuts at half a 16th at whatever tempo the project
  has when it plays; an absolute sample length would drift as soon as the tempo changed.
  It is also the musically right unit: a hold recorded at one tempo keeps its note value
  when the tempo changes.

### D2. Exact v11 -> v12 mapping (bit-identical)

| v11 `gate` | v12 `length` | Cut point |
|---|---|---|
| 100 | 0 (natural) | none, as today |
| 1..99 | the same integer | `stepTime + divFloor(length * span, 100)` = today's `divFloor(gate * span, 100)` |

The scheduler formula is unchanged apart from the field name and the natural test
(`length > 0` instead of `gate < 100`). `span` stays `sixteenthTime(gridIndex+1) -
sixteenthTime(gridIndex)`, so the per-index floor behaviour is preserved exactly.
Presets keep their numbers (a preset gate of 45 becomes length 45).

### D3. v12 strictness and the retired `gate` key

- The writer never writes `gate`; it always writes `length`.
- Container v12: `length` is STRICT-REQUIRED per step record (pattern steps and clip
  steps). A legacy `gate` key in a v12 file is ignored except that, if present, it must
  be an integer.
- Containers v5..v11: `gate` stays required (unchanged rule), `length` is absent, and
  the loader migrates through D2.
- Persisted undo history (always read at lenient version 6): `length` present -> parsed
  strictly; `length` absent -> `gate` required and migrated through D2. A legacy gate
  outside 1..100 still refuses with today's text.
- Consequence: an old project's history restores exactly against the migrated doc,
  because its before/after records migrate by the same rule as the doc.

### D4. Pass-boundary rule (pinned)

- **PB-1 - a length is not clipped at the pass end.** It is measured from the voice's
  own start and sounds across the pattern-pass boundary into the next pass.
- **PB-2 - the cut belongs to the voice that started it.** It rides the voice
  (`gateRemaining`), never the record or the slot, so it can never cut a later voice.
- **PB-3 - a re-fire while the earlier voice still sounds follows today's trigger
  rule** (AD-18, no new steal): drums stack unless a choke group cuts; a melodic note
  stacks a second voice. Each long voice holds one of the 64/32 budget for its whole
  length; exhaustion is the existing visible refusal.
- **PB-4 - cap: 6400 % (one maximum-length pass).** Authored values above it are refused
  by the validator; recorded holds are clamped at commit.
- **PB-5 - transport rules are unchanged.** Stop, locate, export and the composite
  pattern resolve through the same scheduler (AD-15/AD-16).

Why not "clip at the pass end" (the ledger's suggested option): a hold across the bar
line is the common case for bass and chord notes. Clipping would silently truncate
every such note and bring back the owner's complaint for exactly those records.

### D5. How the release is captured

- Release events already ride the one ingress channel (`NoteEvent.release`). They gain
  the capture stamp.
- The RT keeps a small fixed **open-press table** `(padId, note) -> pressSequence`. A
  recorded press takes the next sequence number; its release copies that number onto a
  release record in the recorded-hit ring. This is pairing only; it holds no voice state
  (AD-18 is untouched).
- Why pair on the RT rather than by "newest open slot for this pad": two presses of the
  same pad can be open at once (a flam, or a note at step 12 still held when step 15 is
  pressed). Pairing by key alone would attach the first release to the wrong press.
- The engine thread's drain pairs by sequence number and stores the held time. The take
  table stays engine state (AD-24).

### D6. A press with no release commits NATURAL (length 0)

This covers: release after Stop, release after disarm, the Bluetooth gate closing the
take, a release delivered before the capture opened the press (pressed during the
count-in), and a release the touch model never delivered. The ledger specifies "release
after Stop = natural". Natural is the safe default: it is the pre-story-21 sound, so
nothing gets shorter by accident.

### D7. Note-repeat firings and sequenced playback never carry a release

A repeat firing records with natural length and does not enter the open-press table.
A repeat roll is a rhythm, not a set of holds. This is also the current behaviour for
those records.

### D8. The cut is the existing 64-sample fast ramp, for drums and melodic voices

Bit-identity for migrated gate values requires the same cut mechanism as today. The
consequence is that a recorded melodic note ends with a hard cut rather than the
authored release it had when played live. This is a real quality limitation and is
ledgered as a follow-up (section 4, risk R6), not solved here, because any fix changes
how existing gate-below-100 records sound.

### D9. Drum pads now send a release event (record-only)

`releasePadNote` accepts the drum sentinel `kNoteUnset`. Such a release cuts no voice
(the drain already guards `event.note >= 0`); it only closes the recorded press.

### D10. UI: the GATE cell becomes LEN, in place

The step editor keeps six cells at the same widths; cell 3 changes from `GATE` to `LEN`.
No new row, no height change, no horizontal scroll. Display, drag and tap rules are in
change 8.

### D11. One command per gesture is unchanged; story 10's "keeps authored gate" clause is amended

The take is still ONE `CommitTakeCommand`. A re-hit still keeps the authored
probability and ratchet. Its length is now recorded: the press's own length, or natural
if unreleased. Story 10's frozen matrix row ("keeps authored probability/ratchet/gate")
is superseded for the length field only, by the owner decision of 2026-12-11.

### D12. Recorded length quantisation

Held samples are converted at the release's drain, at the tempo of that drain (the
same "computed at drain time" rule as the residual): round to nearest percent of one
16th, minimum 1, maximum 6400. Resolution is 1 % of a 16th (0.86 ms at 174 BPM,
7.5 ms at 20 BPM).

### D13. Naming warning

`PatternStep::length` (percent) sits beside `Pattern::length` (16th slots). All member
access is qualified, but `Engine::drainRecordedHits` has a local `length` (pattern
length) near the new code. Do not rename the local with a bulk replace.

---

## 2. Ordered file-by-file change list

Apply in this order; each step compiles and keeps the suite green except where noted.

### 1. `core/Constants.h` (story-9 section, :218-280)

Add:

```cpp
inline constexpr int kStepLengthNatural        = 0;                        // no scheduled cut
inline constexpr int kMinStepLengthPercent     = 1;
inline constexpr int kMaxStepLengthPercent     = 100 * kMaxPatternLength;  // 6400: one maximum-length pass
inline constexpr int kDefaultStepLengthPercent = kStepLengthNatural;
```

- Retire `kDefaultStepGatePercent` (delete it and its static_assert).
- KEEP `kMinStepGatePercent` / `kMaxStepGatePercent`, re-commented as "the retired v5..v11
  `gate` bounds; read only by the step codec's migration branch".
- Add static_asserts: natural < min <= 100 <= max; `kMaxStepLengthPercent == 100 * kMaxPatternLength`.

Invariant: constants live once (AD-8).

### 2. `core/seq/Sequencer.h` / `Sequencer.cpp`

- `Candidate::gate` -> `Candidate::length`; copy `step.length` (:170).
- Gate math (:230-233) becomes:

  ```cpp
  const int lengthPercent = std::clamp (candidate.length, kStepLengthNatural, kMaxStepLengthPercent);
  const bool cutActive    = lengthPercent > kStepLengthNatural;
  const std::int64_t cutEnd = cutActive ? stepTime + divFloor ((std::int64_t) lengthPercent * span, 100) : 0;
  ```

  Replace the two `gateActive` uses (:244, :246) with `cutActive` / `cutEnd`. Nothing
  else in `resolveWindow` changes; `ResolvedEvent::gateFrames` keeps its name and meaning.
- Add the ONE recorded-hold conversion, declared in the header and defined in the .cpp:

  ```cpp
  [[nodiscard]] int lengthPercentForHold (std::int64_t heldSamples, int rateHz, int tempoMilliBpm) noexcept;
  // span = sixteenthTime (rateHz, tempoMilliBpm, 1); percent = (held * 100 + span / 2) / span;
  // held <= 0 or span <= 0 -> kStepLengthNatural; result clamped to 1..kMaxStepLengthPercent.
  ```

- Update the header's "Step gate" comment block (:55-61) to the length rule and add the
  PB-1..PB-4 wording beside it.

Invariants: pure integer arithmetic (AD-7); `divFloor` unchanged; `ResolvedWindow` size
unchanged (it travels in the snapshot).

### 3. `core/project/ProjectDoc.h`

- `PatternStep`: replace `int gate = kDefaultStepGatePercent;` with
  `int length = kDefaultStepLengthPercent;` and a story-21 comment. Defaulted `operator==`
  already covers it. Struct size is unchanged.
- `kCurrentFormatVersion` 11 -> 12; add the story-21 paragraph to the version comment.
- `isValidPatternStep` (:1722-1728): replace the gate range check with

  `pattern step length <N> is outside 0..<kMaxStepLengthPercent>% (0 = natural decay)`
- `patternStepToVar` (:1809): write `"length"`, never `"gate"`.
- `patternStepFromVar` (:1824-1883), restructure the tail:
  1. The required-int group keeps bank..ratchet. **Remove `gate` from it.**
  2. `const bool hasLength = ! object->getProperty ("length").isVoid();`
  3. `gate`: if `! hasLength`, `requireInt ("gate", legacyGate)` into a LOCAL int (the
     member no longer exists), with the existing
     wrapped refusal text; then range-check 1..100 with the existing text
     `pattern step gate <N> is outside 1..100%`. If `hasLength` and a `gate` key is
     present, it must be an integer (existing text) and is otherwise ignored.
  4. `length`: if `hasLength`, `varToInt` (refusal: `pattern step record's 'length' is not an integer`).
     Else, if `formatVersion >= 12`, refuse (text in section 5). Else migrate with
     `migratedStepLength (gateValue)`.
- Add beside the codec:

  ```cpp
  [[nodiscard]] constexpr int migratedStepLength (int legacyGatePercent) noexcept
  { return legacyGatePercent >= kMaxStepGatePercent ? kStepLengthNatural : legacyGatePercent; }
  ```
- **`clipFromVar` (:2411): add a trailing parameter** `int formatVersion = kCurrentFormatVersion`
  and pass it to `patternStepFromVar` (:2467). `docFromVar` (:3029) passes `outDoc.formatVersion`.
- Update the doc comment near `:1817` to describe the three version splits.

Invariants: the ONE validator is still the only range rule; a dropped required key is
malformed, never defaulted.

### 4. `core/undo/DocCommands.h`

- Four `clipFromVar` factory call sites (:4420, :5572, :5622, :5650) pass
  `kHistoryRecordLenientVersion` as the new last argument. Without this, every clip
  history record fails to restore after step 3.
- `CommitTakeCommand` (:551): no structural change; update the comments. Its record and
  factory already go through `patternStepToVar` / `patternStepFromVar`, so `length` rides
  along and the inverse diff carries it.
- `SetStepCommand`, `QuantiseCommand`, `ApplyStepPresetCommand`, `LoadClipCommand`: no code
  change (they move whole `PatternStep`s). Re-read only to confirm no `.gate` reference
  remains (`grep -n "\.gate\b" core/` must return nothing).
- `kHistoryRecordLenientVersion` stays 6.

### 5. `core/seq/StepPresets.h` / `StepPresets.cpp`

- `PresetStep::gate` -> `PresetStep::length`, default `0`. `ps (...)` fourth parameter
  renamed, default `0`. Every existing numeric argument (45, 60, 70, ...) is unchanged.
- The static_assert range check (:341) becomes `kStepLengthNatural .. kMaxStepLengthPercent`.
- `.cpp :104`: `step.length = (int) s.length;`.

### 6. `core/engine/Telemetry.h`

- Append `recordPairTableFull` to `RefusalCode` (after `performanceRefused`; append-only,
  the values are in-memory telemetry, never persisted). numberA is the cumulative count
  of recorded presses that could not be paired.
- `PatternFeed` needs no change.

### 7. `core/engine/Engine.h` / `Engine.cpp`

Engine.h:

- `releasePadNote (int padId, int note, std::int64_t captureStreamPosition = -1)`.
  `-1` = unstamped (voice note-off only, records nothing); existing callers are unchanged.
- `RecordedHit` gains `bool release = false;` and `std::uint32_t pressSequence = 0;`.
- `TakeSlot` gains `std::uint32_t pressSequence = 0; bool open = false;`
  `std::int64_t heldSamples = 0; int lengthPercent = kStepLengthNatural;`.
- New RT-only state:

  ```cpp
  struct RecordedOpenPress { int padId = -1; std::int16_t note = kNoteUnset; std::uint32_t sequence = 0; };
  static constexpr int kMaxOpenRecordedPresses = 32;       // 2 x kPadsPerBank
  RecordedOpenPress rtOpenPresses_[kMaxOpenRecordedPresses] {};
  int rtOpenPressCount_ = 0;
  std::uint32_t recordedPressSequence_ = 0;                 // never reset
  std::int32_t droppedRecordedPairs_ = 0;
  ```

- Signatures: `bool pushRecordedHit (int padId, int velocity, std::int64_t captureTransport,
  int note, bool release = false, std::uint32_t pressSequence = 0);`
  and new `void recordPress (int padId, int velocity, std::int64_t captureTransport, int note);`
  `void recordRelease (const NoteEvent& event, std::int64_t boundary);`

Engine.cpp:

- `releasePadNote` (:575): set `event.captureStreamPosition`; accept `note == kNoteUnset`
  in addition to 0..127 (refusal text unchanged for real out-of-range notes); refuse a
  stamp below -1 with a visible reason.
- `pushRecordedHit` (:4685): fill the two new fields; return `true` on push, `false` after
  publishing the existing `recordRingFull` refusal.
- `recordPress`: call `pushRecordedHit`; on success find a free table slot (linear scan,
  no allocation) and store `(padId, note, ++recordedPressSequence_)`. A full table
  publishes `recordPairTableFull` with `++droppedRecordedPairs_`; the press stays
  recorded and commits natural.
- `recordRelease`: find the OLDEST open entry with the same `(padId, note)`; none ->
  return silently. Else remove it (swap with the last) and `pushRecordedHit (padId, 0,
  transport_.transportPositionAt (std::min (event.captureStreamPosition, boundary)), note,
  /* release */ true, entry.sequence)`.
- `drainIngress` (:4541): the release branch becomes, in order:
  1. `if (event.padId >= 0 && event.captureStreamPosition >= 0 && snapshot.capturePending
     && transport_.isPlaying()) recordRelease (event, boundary);`
  2. the existing `if (event.note >= 0 && event.padId >= 0) voices_.releaseNotesOf (...)`;
  3. `continue`. It stays ahead of the playback-only drop (a release must always end a note).
- `drainIngress` (:4580): replace the `pushRecordedHit` call with `recordPress`. Keep the
  three-part condition exactly as it is.
- `consumeResolvedEvents` (:4672-4674): the repeat path keeps calling `pushRecordedHit`
  directly (D7). Its result is intentionally unused.
- `renderBlock` (:4789): when `rtCaptureOpen_` goes true -> false, set `rtOpenPressCount_ = 0`
  first. Do not reset the sequence counter.
- `drainRecordedHits` (:2274):
  - press record, new slot and last-wins rewrite: set `pressSequence`, `open = true`,
    `heldSamples = 0`, `lengthPercent = kStepLengthNatural`;
  - release record: find the slot with `used && open && pressSequence == hit.pressSequence`.
    If found: `heldSamples = std::max (1, captureTransport - slot.captureTransport)`,
    `lengthPercent = seq::lengthPercentForHold (heldSamples, rateHz, tempo)`, `open = false`.
    Not found: ignore (not a refusal).
- `commitTake` (:2448 and the merge at :2412): `entry.after.step.length = slotHit.lengthPercent`
  in both places. Add the released count to the existing info log line.
- Update the comments that say "a release records nothing".

Invariants: no allocation on the RT path (the table and ring are fixed arrays); the
ring stays SPSC and 256 deep; the engine thread stays the only doc mutator; the take is
one command.

### 8. `ui/Sequencer.h` / `Sequencer.cpp`

- `StepField::gate` -> `StepField::length` (keeps value 3).
- `Drag::editorGate` -> `Drag::editorLength` (keeps its position: the range test
  `kind >= editorVelocity && kind <= editorLength` at .cpp :703 depends on the order).
- `StepCell::gate` -> `StepCell::length = kStepLengthNatural`. The `setPattern` change
  detection (:539) compares `length`.
- `Geometry::editorCells` stays 6. `editorNames[3]` becomes `"LEN"`.
- Cell text (.cpp :292): `LEN FULL` when 0, otherwise `LEN <n>%`.
- Grid badge (.cpp :196): `L<n>` when `length != kStepLengthNatural`.
- Drag (.cpp :626): two pure static helpers on `Sequencer`, so the tests can pin them:

  ```cpp
  [[nodiscard]] static int lengthDragAxis (int lengthValue) noexcept;     // px, shortest at 0
  [[nodiscard]] static int lengthFromDragAxis (int axisPx) noexcept;
  ```

  Ordering bottom to top: 1 % ... 100 % (2 px per percent), then one 16th per 8 px up to
  6400 %, then NATURAL one notch above the cap. Up is always longer. The drag commits
  through the existing release path with `StepField::length`; an unchanged drag commits nothing.
- Tap: a release within `Geometry::tapSlopPx` of the press toggles `kStepLengthNatural`
  and a UI-transient `lengthAnchor_` (default 100; updated to the last non-natural value
  shown). This is the one-touch way back to natural.
- All display strings are ASCII.

Geometry: cell width is `(width - 12 - 5 * gap) / 6`, which is 53 px at 355, 61 px at
401 and 119 px at 748. `LEN 6400%` is 9 characters, the same as today's `GATE 100%`.
No row is added, so the 624 dp Fold7 pane layout is unchanged.

### 9. `ui/PadGrid.h`

- Listener signatures gain the event time so the release can be stamped:

  ```cpp
  virtual void padGridPadHeld (int padId, bool held, juce::int64 eventWallMs) = 0;
  virtual void padGridNoteHeld (int instrumentPadId, int note, bool held, juce::int64 eventWallMs) = 0;
  ```

- `releasePadHeld (int padId, juce::int64 eventWallMs)`; `mouseUp` (:490, :500, :503)
  passes `event.eventTime.toMilliseconds()`; `touchDown` (:327, :344, :374) passes its
  `eventWallMs`.

### 10. `shells/windows/main.cpp` and `shells/android/SpikeUi.cpp` (twin changes)

- `padGridPadHeld`: on `held == false`, build the capture stamp exactly as
  `padGridPlayHit` does (eventMsToMonotonic, anchor, `captureStreamPosition`) and call
  `engine->releasePadNote (padId, gc::core::kNoteUnset, capture)`. Factor the four
  stamp lines into one shell helper and use it in both hit paths too.
- `padGridNoteHeld`: on release call `releasePadNote (instrumentPadId, note, capture)`.
- `StepField` switch (main.cpp :3348, SpikeUi.cpp :2454): `case StepField::length: after.length = value;`.
  Reject a value outside `kStepLengthNatural..kMaxStepLengthPercent` before issuing.
- `StepCell` feed (main.cpp :5312, SpikeUi.cpp :4606): `step.length` in the same position.
- Refusal text switch (main.cpp :7082, SpikeUi.cpp :6839): add a `recordPairTableFull`
  case, worded like `recordRingFull` (confirm both switches; their structure was not read).
- Optional: extend the Windows console smoke's record leg (main.cpp :2174/:2223) with a
  stamped press + release and assert the committed length.

### 11. `shells/android/AcceptanceScenario.cpp`

:184 `step.gate = ...` -> `step.length = kDefaultStepLengthPercent`. The verify path
compares whole docs, so nothing else changes.

### 12. `core/project/Container.cpp`

No code change (the gate reads `kCurrentFormatVersion`). Update the migration
enumeration comment (:66-73) with "v1..v11 read the step gate as the length".

### 13. Tests and build files

- New `tests/StepLengthTests.cpp`, added to the `gc_core_tests` source list in
  `tests/CMakeLists.txt`. The root `CMakeLists.txt` needs no change (it only does
  `add_subdirectory (tests)`).
- Edits in `tests/EngineTests.cpp`, `tests/ProjectTests.cpp`,
  `tests/StepPresetTests.cpp`, `tests/SequencerTests.cpp`, `tests/PadGridTests.cpp`.
- `tests/ExportTests.cpp` :106 builds a `PatternStep` by name; confirm it sets no `.gate`.

---

## 3. Test cases

Baseline before the story: `gc_core_tests` 323 cases / 554,087 assertions,
`gc_ui_tests` 135 / 4,785.

### New - `tests/StepLengthTests.cpp`

| Name | Asserts |
|---|---|
| `story 21: the v11 to v12 migration maps gate 100 to natural and gate g to the same cut point` | A literal v11 container with steps at gate 100, 1, 50, 99 loads with length 0, 1, 50, 99; `formatVersion == 11`; the next save stamps 12, writes `"length"` and no `"gate"`; the reloaded doc equals the first. |
| `story 21: a v12 container round-trips step lengths exactly - zero is natural, 6400 is the cap` | Lengths 0, 1, 100, 250, 6400 survive save/load; a fresh doc defaults to 0; clip steps round-trip too. |
| `story 21: the strict v12 step record requires an integer length; the retired gate key is optional and legacy values migrate` | Every refusal in section 5.1 fires with its text; a v12 step with `length` and a legacy integer `gate` loads from `length`; a non-integer `gate` refuses. |
| `story 21: a legacy gate outside 1..100 still refuses naming the field` | A v11 file with gate 0, 101 and 500 refuses with `pattern step gate ...`. |
| `story 21: clip steps thread the container version - a v11 clip with gate keys loads, a v12 clip step requires length` | The v9-v11 clip fixture family (ProjectTests :4288 onward) still loads; a v12 clip step without `length` refuses with `bad clip entry: bad clip step entry: ...`. |
| `story 21: the persisted history reads pre-v12 step records through the gate migration and new records through length` | A hand-built `setStep` / `commitTake` record carrying `gate` rebuilds to the migrated length and applies against a migrated doc; a new record round-trips; undo and redo are exact. |
| `story 21: resolveWindow cuts a length-g step at the pre-story-21 gate point for gate 1..99 at 20, 120, 174 and 300 BPM` | For each g and tempo, the event's `gateFrames` equals `max (1, divFloor (g * span, 100))` computed from the test's own `sixteenthTime` calls, and the event time equals the swung line plus the offset. Length 0 gives `gateFrames == 0`. |
| `story 21: a length past one 16th resolves to a cut end across the pass boundary and the cut belongs to its own event` | Pattern length 16, step at slot 12 with length 400: one event per pass at the slot times, `gateFrames == 4 * span`, and no event or cut lands at the next pass's slot 0. |
| `story 21: lengthPercentForHold rounds to the nearest percent of a 16th, floors at 1 and clamps at the cap` | At 120 BPM (span 6000): 15000 -> 250, 3000 -> 50, 1 -> 1, 0 -> natural, a huge hold -> 6400. |

### New - `tests/EngineTests.cpp` (use the existing `RecordHarness`)

| Name | Asserts |
|---|---|
| `story 21: a short and a long press commit different lengths - ONE CommitTakeCommand, undo and redo exact` | At 120 BPM, a 3000-sample hold commits length 50 and a 15000-sample hold commits 250, on the same slot as separate presses or on two slots; one undo entry; undo restores the pre-take doc exactly; redo restores both lengths. |
| `story 21: a chord with per-note releases records each note's own length` | Three note-qualified presses on one instrument pad released at different times commit three note-keyed records with three different lengths. |
| `story 21: a release after Stop records natural length` | Press, Stop, then the release: the record commits with length 0; the late release is not recorded and raises no refusal. |
| `story 21: note-repeat firings record with natural length and never pair a release` | The armed-repeat case (:4050) extended: every recorded repeat has length 0 although the pad is released inside the take. |
| `story 21: a recorded length longer than one 16th cuts the replayed voice at its end across the pass boundary` | At 120 BPM (16th = 6000 samples, pass end at 96,000): a step at slot 12 (transport 72,000) with length 800 sounds until 120,000, which is 24,000 samples into the next pass. The voice is active at 100,000 and inactive after 120,064 (the cut plus the 64-frame ramp). A second record at slot 0 of the next pass on the same pad starts its own voice, and neither cut lands on the other. |
| `story 21: the open-press table is bounded - the 33rd concurrent recorded press is visible and records natural` | 33 presses without releases: one `recordPairTableFull` refusal with numberA 1; the 33rd commits natural, the first 32 take their released lengths. |
| `story 21: a full recorded-hit ring counts dropped releases with the same visible refusal` | Fill the ring, then a release: `recordRingFull` and the count increases by one. |
| `story 21: a two-finger flam on one pad pairs each release with its own press` | Press A, press B on the same pad, release A, release B: two slots or a last-wins slot, and no release attaches to the wrong press. |

Pin the golden explicitly in one of the new cases:

```cpp
CHECK (hash == juce::String ("affb3e0eddf2a747"));   // story 21: unchanged - no length is active in the golden scenario
```

The existing cases already assert it ("the deterministic scenario matches the
cross-platform golden hash", ExportTests "story 16: the cross-platform export golden is
pinned (AD-7)" with `0x87a86aeb5a008909` and `0x1e4528859f1d50fa`). They must not change.

### New - `tests/SequencerTests.cpp`

| Name | Asserts |
|---|---|
| `story 21: the step editor's LEN cell shows FULL for natural and percent otherwise; the badge marks a non-natural length` | Painted text via the exposed readout, or the geometry plus a fed `StepCell`: `LEN FULL`, `LEN 50%`, `LEN 6400%`; badge `L50` only when non-natural. |
| `story 21: the LEN drag commits once per gesture - 2 px per percent inside one 16th, 8 px per 16th beyond; unchanged commits nothing` | `lengthDragAxis` / `lengthFromDragAxis` endpoints and monotonicity; one `sequencerStepEdited` with field 3 on release; a drag returning to the start value issues none. |
| `story 21: a tap on LEN toggles natural and the last non-natural length` | Two taps: natural -> anchor, anchor -> natural; one command each. |
| `story 21: the editor row keeps six cells at 44 dp or wider at 355, 401 and 748 px` | Every `editorCell (i)` is at least 44 x 44 and inside the width; the row top is unchanged by the story. |

### New - `tests/PadGridTests.cpp`

| Name | Asserts |
|---|---|
| `story 21: the pad release carries the touch-up timestamp to the shell (drum and note pairs)` | The `holds` recorder receives `held == false` with the mouseUp event time, for both the drum pair and the NOTE pair. |

### Existing tests that must change

Compile-level rename (`.gate` -> `.length`; a value of 100 becomes 0):

- `tests/EngineTests.cpp` :3043, :3066, :3357 (`control.gate = 100` -> `control.length = 0`),
  :3364, :3427, :3941, :3976. **Keep every expected frame number** (for example the gate
  end at 12,664 in the gated-hit case): they are the bit-identity pins.
- `tests/ProjectTests.cpp` :2053, :2059, :2071, :2215, :2290, :2484, :2815, :2840, :2858, :3010.
- `tests/StepPresetTests.cpp` :142 (`deep.steps[i].gate == 70` -> `.length == 70`).
- `tests/PadGridTests.cpp` :55 and :60 (listener signatures).

Container-version expectations to bump:

| File:line | Today | Becomes |
|---|---|---|
| `tests/ProjectTests.cpp` :308-324 (container version gate) | `newer` fixture is `format_version 12`; `reason.contains ("11")` | fixture 13; `contains ("12")` |
| `tests/ProjectTests.cpp` :2122-2131 | refusing fixture is v12; `supported 1..11` | fixture v13; `supported 1..12` |
| `tests/ProjectTests.cpp` :4241 title and :4270 | `reloaded.formatVersion == 11` | `kCurrentFormatVersion` |
| `tests/ProjectTests.cpp` :4956 title, :4974, :4997 | `== 11` | `kCurrentFormatVersion` |
| `tests/StepPresetTests.cpp` :621 | `loaded.formatVersion == 11` | `kCurrentFormatVersion` |

No change needed: every check already written against `kCurrentFormatVersion`;
`tests/PackImporterTests.cpp` :514 / :550 (loaded-file provenance of v10 / v11 files);
every literal v5..v11 JSON fixture (they are valid older files and must keep loading).
Library-index version tests are a different format.

---

## 4. Load-time refusal strings and risks

### 4.1 Strict v12 loader - step-record refusals

The container prefixes each with `container load from '<path>': `, then
`a v5 container requires the pattern record: ` and `bad pattern step entry: ` for
pattern steps, or `bad clip entry: bad clip step entry: ` for clip steps.

New:

1. `pattern step record lacks the integer 'length' field (a v12 record carries the note length)`
2. `pattern step record's 'length' is not an integer`
3. `pattern step length <N> is outside 0..6400% (0 = natural decay)` (from `isValidPatternStep`, also used by the commands as `refused step: ...`)

Retired for v12 records: the `gate` member of
`pattern step record lacks an integer field (...)`. It still fires for v5..v11 files.

Retained unchanged: `pattern step record's 'gate' is not an integer`;
`pattern step gate <N> is outside 1..100%` (legacy files and legacy history records only);
every other `isValidPatternStep` text.

Unchanged by this story: the container-level
`unsupported format_version (found <N>, supported 1..12)`.

### 4.2 Risks

| # | Risk | Handling |
|---|---|---|
| R1 | **v12 files cannot be opened by an earlier build** (refused as newer). The autosave is v12 too, and `gate` keys are gone after the first save. | Back up the Fold7 app data and the Windows `%APPDATA%\GridController` before installing. There is no downgrade path except restoring the backup. |
| R2 | A missed serialisation path refuses every older project that has clips, or breaks clip history restore. | Change 4 is mandatory; the two clip tests above fail loudly if it is skipped. |
| R3 | The drum release changes touch traffic: one more ingress event per pad tap, and up to two ring records per press. | The ring is drained every engine loop; 256 is ample for ten fingers. Covered by the ring-full case. |
| R4 | **Late or mis-delivered releases give a wrong (long) length.** The touch model releases one pad per mouseUp; a finger lifted without its own release waits. | D6's natural default keeps the pre-story sound when no release arrives. A wrong-but-real release gives a long note the owner can fix with LEN. Ledger as a touch-model follow-up. |
| R5 | Recorded drum taps now chop long one-shot tails at the press length (a 150 ms tap on an 808). | Intended by the owner's request. Natural is one tap away in LEN. |
| R6 | A recorded melodic note ends with a 64-sample hard cut instead of the live authored release (D8). | Ledger as a follow-up: an authored-release gate end for melodic voices. It changes migrated gate-below-100 records, so it needs an owner decision. |
| R7 | Long lengths hold voices longer, so dense patterns can hit the 64/32 budget sooner. | The existing visible refusal. PB-4 caps the damage at one pass. |
| R8 | Shell glue (the stamped release, the refusal-text case) has no headless harness. | Windows smoke leg plus the Fold7 hands-check rows. |
| R9 | -Werror: an ignored `bool` result, a narrowed `std::uint32_t`, or an unhandled new enum value in a switch. | `pushRecordedHit` is not `[[nodiscard]]`; cast sequence values explicitly; add both shell cases. |

### 4.3 Rollback

Revert the story commit, then restore the pre-story project and autosave backups from
R1. Blobs, the library index and stream caches are untouched by this story.

### 4.4 Verification checklist

Build and tests (Windows):

- [ ] Close the Windows client first.
- [ ] `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` is green; record the case/assertion counts.
- [ ] Golden `affb3e0eddf2a747` and both export goldens are unchanged.
- [ ] `grid-controller-windows.exe` smoke exits 0.
- [ ] `grep -n "\.gate\b" core ui shells tests` returns nothing.
- [ ] Every ASCII check on the new display strings passes (`LEN FULL`, `LEN <n>%`, `L<n>`).

Android:

- [ ] `build-fold7.bat assembleDebug` is green.
- [ ] `build-fold7.bat install`, then the ARM64 `engine_tests` from the current cxx path: all legs pass, both export goldens match.

Compatibility:

- [ ] Open the owner's v11 project: the log shows the relink resolving, and the undo history restores.
- [ ] Save, relaunch, confirm the file is v12 and the playback is unchanged.
- [ ] Undo a pre-story step edit from the restored history; it applies cleanly.

By touch on the Fold7 (new hands-check rows; next free numbers are W133 and F149):

- [ ] Arm, tap a drum pad briefly: the take replays a short hit. Hold it: the take replays the hold.
- [ ] Record a bass or chord note held across the bar line: it sounds across the loop.
- [ ] Hold a note and press Stop before releasing: the note replays at natural length.
- [ ] LEN drag and tap at 401 px cover width: cells are at least 44 dp, no horizontal scroll, no row added.
- [ ] One undo removes the whole take.

Docs and tracking:

- [ ] Append the resolution entry to `deferred-work.md` (append at the end).
- [ ] Append the decision to `specs/spec-grid-controller/.memlog.md` and re-derive `SPEC.md` with `bmad-spec` (never hand-edit it).
- [ ] ui-framework section 3: the step editor line reads "velocity/probability/ratchet/length".
- [ ] `stories.yaml` id `21`, `sprint-status.yaml` `1-21-recorded-note-length`, `epic-1.md`, `HANDOFF.md`.

---

## 5. Proposed story artifact: `_bmad-output/specs/spec-grid-controller/stories/21-recorded-note-length.md`

```markdown
---
title: 'Story 21 - Recorded note length'
type: 'feature'
created: '2026-12-13'
status: 'in-progress'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/implementation-artifacts/recorded-note-length-blueprint.md'
---

# Story 21 - Recorded note length

## Intent (frozen)

As the owner, I want a recorded take to capture how long I held each pad, not only
where I pressed it, so that a replayed take sounds like the take I played.

Today the take records the start position, velocity and pitch only. Playback length
comes from the step GATE, a percentage of ONE 16th, so a tap and a hold record
identically. At 174 BPM one 16th is about 86 ms, so a normal press cannot be expressed.

This is a post-v1 story (owner decision 2026-12-11). It does not change the story-19
acceptance result.

## Decisions (frozen)

- **D1 One field.** The step's `gate` is replaced by `length`: the sounding time in
  percent of one 16th at the current tempo. `0` means natural (no cut). Range 0..6400.
- **D2 Existing projects play identically.** A v11 gate of 100 migrates to natural; a
  gate below 100 migrates to the same number and cuts at the same point. The golden
  `affb3e0eddf2a747` and both export goldens are unchanged.
- **D3 Container v12.** Every step record (pattern and clip) requires an integer
  `length`. The `gate` key is no longer written. Older files and older undo records
  migrate through D2.
- **D4 Pass boundary.** A length is not clipped at the pattern-pass end. The cut
  belongs to the voice that started it. A re-fire while the earlier voice still sounds
  follows today's trigger rule. The cap is one maximum-length pass.
- **D5 The release is captured through the one ingress channel.** Each recorded press
  is paired with its own release on the RT side by a fixed table. The engine thread
  computes the held time.
- **D6 No release means natural.** This covers a release after Stop, after disarm,
  after a Bluetooth gate close, or one the touch model never delivered.
- **D7 Note-repeat firings record at natural length.**
- **D8 The cut is the existing fast cut.** An authored-release end for melodic notes is
  a ledgered follow-up.
- **D9 Drum pads send a record-only release.** It cuts no voice.
- **D10 The GATE cell becomes LEN, in place.** Six cells, at least 44 dp, no new row.
- **D11 One command per take.** A re-hit keeps the authored probability and ratchet and
  records the new length. This amends story 10's "keeps authored gate" clause for the
  length field only.

## Boundaries

**Always:**

- The RT path allocates nothing. The recorded-hit ring stays fixed-capacity and SPSC;
  a full ring or pairing table is a counted, visible refusal (AD-5, AD-23).
- The engine thread is the only doc mutator while running (AD-22). The take commits as
  ONE `CommitTakeCommand` whose record and factory branch survive save/reload (AD-10).
- Step semantics are resolved in the one scheduler (AD-15); export uses the same path
  (AD-16).
- Display strings in `ui/` and the shells are ASCII, tokens only (ui-framework section 2/5).

**Never:**

- No new tab, pane, row, command class, engine target state or persisted field other
  than the step `length`.
- No change to the offset, quantise, probability, ratchet, swing or note rules.
- No steal or retrigger rule for a sounding voice (AD-18).
- No change to transport, locate or stop behaviour.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|---|---|---|---|
| Short press | Capture open; press released after 5 % of a 16th | Record length 5; replay cuts at 5 % | - |
| Long press | Press released after 2.5 sixteenths | Record length 250; replay sounds across the step | - |
| Hold across the bar line | Step at slot 12, length 400, pattern length 16 | The note sounds to its end in the next pass; the next pass's voices are unaffected | - |
| Chord | Three notes released at different times | Three note-keyed records, each with its own length | - |
| Release after Stop | Press, Stop, then release | Record length 0 (natural); nothing recorded for the release | - |
| Press during the count-in | Release after the capture opened | Nothing recorded (the press was not recorded) | - |
| Note repeat | Armed repeat, pad released inside the take | Repeat records at length 0 | - |
| Two presses, one pad | Both open; releases in either order | Each release pairs with its own press | - |
| Hold longer than the cap | A hold over 64 sixteenths | Length 6400 | Clamped at commit |
| Pairing table full | 33 concurrent recorded presses | The extra press records at natural length | `recordPairTableFull`, counted |
| Ring full | More records than the ring holds | Existing behaviour | `recordRingFull`, counted |
| Old project | A v11 file, any gate value | Loads; playback identical; next save stamps 12 | - |
| Old undo history | Pre-v12 records | Restores and applies against the migrated doc | A malformed record refuses as today |
| v12 without `length` | Hand-edited file | Refuses naming the field | Visible refusal |
| Length above 6400 | A command or file | Refused | Visible refusal |
| Playback-only route | Bluetooth | Record is refused as today | Existing reason |
| Export | A project with lengths | Rendered through the same scheduler | - |

## Code Map

- `core/Constants.h` - `kStepLengthNatural`, `kMin/kMax/kDefaultStepLengthPercent`.
- `core/seq/Sequencer.{h,cpp}` - the length cut in `resolveWindow`; `lengthPercentForHold`.
- `core/project/ProjectDoc.h` - `PatternStep::length`, the validator, the codec and
  migration, `kCurrentFormatVersion` 12, `clipFromVar`'s version parameter.
- `core/undo/DocCommands.h` - the clip factory call sites pass the lenient version.
- `core/seq/StepPresets.{h,cpp}` - `PresetStep::length`.
- `core/engine/Telemetry.h` - `RefusalCode::recordPairTableFull`.
- `core/engine/Engine.{h,cpp}` - `releasePadNote` stamp, `RecordedHit` release records,
  the open-press table, `recordPress` / `recordRelease`, `drainRecordedHits`,
  `commitTake`.
- `ui/Sequencer.{h,cpp}` - the LEN cell (display, drag, tap).
- `ui/PadGrid.h` - release callbacks carry the event time.
- `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp` - stamped releases, the LEN
  field, the refusal text.
- `shells/android/AcceptanceScenario.cpp` - the default length.
- `tests/StepLengthTests.cpp` (new) and the existing test files listed in the blueprint.

## Tasks & Acceptance

**Core:**

- [ ] Constants, `PatternStep::length`, validator and codec with the v11 -> v12 migration
- [ ] Container v12; clip steps and history records thread the version
- [ ] Scheduler length cut; `lengthPercentForHold`
- [ ] RT release records and pairing; drain and commit
- [ ] Presets use `length`

**UI and shells:**

- [ ] LEN cell (display, drag, tap toggle)
- [ ] PadGrid release timestamps; both shells send stamped releases
- [ ] Both shells handle `StepField::length` and the new refusal text

**Verification:**

- [ ] New tests in section 3 of the blueprint pass
- [ ] `build-windows.bat test` green; golden `affb3e0eddf2a747` and export goldens unchanged
- [ ] `build-fold7.bat assembleDebug` and `install` green; ARM64 `engine_tests` pass
- [ ] Fold7 hands-check rows for the short press, long press, cross-bar hold,
      release-after-Stop and LEN gestures

**Tracking:**

- [ ] `stories.yaml`, `sprint-status.yaml`, `epic-1.md`, `HANDOFF.md`
- [ ] `deferred-work.md` resolution entry; the melodic release-end follow-up
- [ ] `.memlog.md` decision; `SPEC.md` re-derived; ui-framework section 3

**Acceptance Criteria:**

- Given a take with a short press and a long press on the same pad, when it is
  replayed, then the two records sound for their own press lengths and one undo removes
  the whole take.
- Given a v11 project, when it is opened with this build, then it plays bit-identically
  and the next save is a v12 container.
- Given a v12 container missing a step `length`, when it is loaded, then the load
  refuses naming the field.
- Given a note held across the bar line, when the pattern loops, then the note sounds
  to its recorded end.
- Given the Steps step editor at the cover width, then every cell is at least 44 dp and
  there is no horizontal scroll.

## Spec Change Log

- 2026-12-13: proposed from the story-19 ledger entry (owner decision 2026-12-11).

## Review Triage Log

(none yet)
```

### Artifacts this story touches outside the code

| Artifact | Change |
|---|---|
| `_bmad-output/specs/spec-grid-controller/.memlog.md` | One decision entry (CAP-9 / CAP-5 / CAP-8: gate becomes length). |
| `_bmad-output/specs/spec-grid-controller/SPEC.md` | Re-derived only. |
| `_bmad-output/specs/spec-grid-controller/ui-framework.md` | Section 3, Sequencer line: "velocity/probability/ratchet/length". |
| `_bmad-output/specs/spec-grid-controller/stories.yaml` | id `21`. |
| `_bmad-output/implementation-artifacts/sprint-status.yaml` | `1-21-recorded-note-length`. |
| `_bmad-output/implementation-artifacts/deferred-work.md` | Resolution entry, appended at the end. |
| `_bmad-output/planning-artifacts/epics/epic-1.md`, `_bmad-output/HANDOFF.md` | Story row and resume note. |
| `hands-checks/windows.md`, `hands-checks/fold7.md` | New rows W133+, F149+. |

### Items the implementer should confirm (not read for this blueprint)

- The two shell refusal-text switches (main.cpp :7082, SpikeUi.cpp :6839): whether they
  have a `default` branch or need the new case.
- `tests/ExportTests.cpp` :106 and any positional aggregate initialiser of
  `PatternStep` / `StepCell` / `PresetStep` (the field order is unchanged, so positional
  initialisers keep working).
- The `RecordHarness` helpers used by the new engine cases (press via `triggerSample`
  with pad 0, release via the new `releasePadNote` stamp).
- The memlog's next entry number.

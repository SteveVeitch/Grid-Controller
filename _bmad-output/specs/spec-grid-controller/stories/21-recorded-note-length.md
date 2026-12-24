---
title: 'Story 21 - Recorded note length'
type: 'feature'
created: '2026-12-13'
status: 'done'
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

- [x] Constants, `PatternStep::length`, validator and codec with the v11 -> v12 migration
- [x] Container v12; clip steps and history records thread the version
- [x] Scheduler length cut; `lengthPercentForHold`
- [x] RT release records and pairing; drain and commit
- [x] Presets use `length`

**UI and shells:**

- [x] LEN cell (display, drag, tap toggle)
- [x] PadGrid release timestamps; both shells send stamped releases
- [x] Both shells handle `StepField::length` and the new refusal text

**Verification:**

- [x] New tests in section 3 of the blueprint pass
- [x] `build-windows.bat test` green; golden `affb3e0eddf2a747` and export goldens unchanged
- [x] `build-fold7.bat assembleDebug` green
- [x] `build-fold7.bat install` + ARM64 `engine_tests` (owner leg; 21 legs / 0 failed
      on the Fold7, both export goldens bit-identical with Windows)
- [x] Fold7 hands-check rows for the short press, long press, cross-bar hold,
      release-after-Stop and LEN gestures (F149-F151, all P 2026-12-14)

**Tracking:**

- [x] `stories.yaml`, `sprint-status.yaml`, `epic-1.md`, `HANDOFF.md`
- [x] `deferred-work.md` resolution entry; the melodic release-end follow-up
- [x] `.memlog.md` decision; ui-framework section 3
- [x] `SPEC.md` re-derived (2026-12-14; re-derived again 2026-12-24 in story 24)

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

## Implementation Notes

- 2026-12-13: implemented from `recorded-note-length-blueprint.md`. Container v12 with
  the gate -> length migration (`migratedStepLength`), `clipFromVar` threading the
  container version (and the lenient history version at the four factory call sites),
  the scheduler cutting on `length > 0`, the RT open-press pairing table (32 rows,
  oldest-first pairing, sequence numbers), the engine-thread hold measurement
  (`seq::lengthPercentForHold`), `recordPairTableFull` telemetry, the LEN cell with its
  non-linear drag axis and tap toggle, stamped drum + note releases in both shells, and
  the `ACC` fixture purge from the story-19 close-out kept intact.
- 2026-12-14: verification (head `9ab10bf` + fixes). `build-windows.bat test` green:
  `gc_core_tests` **342 cases / 555,308 assertions**, `gc_ui_tests` **140 / 5,046**;
  golden `affb3e0eddf2a747` unchanged and both export goldens unchanged (pinned by the
  existing cases and the new story-21 golden case). `build-fold7.bat assembleDebug`
  green. `grep "\.gate\b" core ui shells tests` returns nothing.
  Fixes made while making the suite green: the LEN tap toggle had clamped its natural
  (0) target to 1 (`ui/Sequencer.cpp` — natural now passes unclamped); the
  `lengthPercentForHold` guard for a non-positive tempo; the story-21 engine cases were
  rewritten to the real pull discipline (a stamp past the buffer boundary clamps, so the
  press and release must drain on buffers bracketing their stamps), the cross-bar case
  uses a 200,000-frame sample and flushes the live take voices first, and the story-10
  "keeps authored gate" assertion now expects natural per D11. Test-only fixes:
  `writeAtomically` include, `StepLengthTests` fixture JSON (regions + bank_names,
  distinct slots, no double comma), a dangling `getDynamicObject()` var in the persisted
  history case, and the SetStep record's absent `before` slot. The LEN text case pins
  the fed `StepCell` values (no paint seam exists).

## Spec Change Log

- 2026-12-13: sharded from the story-19 ledger entry (owner decision 2026-12-11).

## Review Triage Log

- 2026-12-14 QA (head `1832d61`, diff reviewed, no build run at QA time):
  - **QA-1 (MEDIUM) — FIXED.** A v12 step carrying only the retired `gate` key
    migrated silently instead of refusing. `patternStepFromVar` now applies the
    gate migration only below v12; a v12 record without `length` refuses naming
    the field even when `gate` sits beside the gap. Pinned by two assertions in
    `tests/StepLengthTests.cpp` ("the strict v12 step record ..." case 1b).
  - **QA-2 (LOW) — ledgered test gaps, not defects:** press during the count-in,
    export of a project with lengths, and the D11 re-hit length assertion are
    reasoned/covered elsewhere, not directly pinned. Appended to
    `deferred-work.md`.
  - **QA-3 (LOW):** the hold-over-cap clamp is pinned at the helper
    (`lengthPercentForHold`) only; the commit clamp shares that rule.
  - **QA-4 (DOC) — fixed:** `epic-1.md` story 1.21 + status-at-a-glance now say
    review.
  - **QA-5 (INFO):** "memlog 116" refers to the append count reported by
    `memlog.py`, not an id; the story-21 decision is the last entry of
    `.memlog.md`.
  - **QA-6 (OK):** sprint-status, stories.yaml, deferred-work, HANDOFF and the
    hands-check rows are consistent.
- Re-run after the QA-1 fix: `build-windows.bat test` green - `gc_core_tests`
  **342 cases / 555,314 assertions**, `gc_ui_tests` **140 / 5,046**; golden
  `affb3e0eddf2a747` unchanged; `build-fold7.bat assembleDebug` green.

## Owner-leg pass 2026-12-14 (story stamped done)

- Fold7: `build-fold7.bat install` green; ARM64 `engine_tests` **21 legs, 0 failed**
  (determinism golden `affb3e0eddf2a747` + both export goldens). F149-F151 executed
  by injected touch on the device (F150's release-after-Stop with a genuine
  two-pointer UiAutomation injection; injector uninstalled afterwards), results in
  `hands-check-fold7.md`; owner confirmed audible (F149/F150) and physical cover
  fold (F151) "all good".
- Defect found during F151 and fixed: step-editor drags (VEL/PROB/RATCH/LEN) on a
  MELODIC note record committed with the default drum sentinel `kNoteUnset`,
  refused by the core (`record's note (0) does not match the command's note
  (-1)`). `ui/Sequencer.cpp` now carries the selected record's note through the
  drag/LEN-toggle commits (the ON/DEL precedent); regression case added in
  `tests/SequencerTests.cpp`.
- Windows: W133-W135 automated on the desktop client (WM mouse injection + client
  log + autosave JSON); W133/W134 passed fully by machine, W135 cross-bar hold
  (648 %) passed; the release-after-Stop sub-leg cannot be injected on this
  desktop (single mouse, no touch digitizer, touch-injection APIs return error 87)
  - it is covered by the Fold7 two-pointer run. Results in
  `hands-check-windows.md`. Windows `library-index.json` was repaired from the
  Fold7 index at test start (it held only a smoke entry; pad names restored).
- Final gate: `build-windows.bat test` - `gc_core_tests` **342 / 555,314**,
  `gc_ui_tests` **141 / 5,066**; golden `affb3e0eddf2a747` + both export goldens
  unchanged; `build-fold7.bat install` green.

## Epic-1 retro A7 addendum (2026-12-21)

- **LEN drag round-trip (retro F6, `ui/Sequencer.cpp` / `ui/Sequencer.h`):** the editor LEN drag now goes through `Sequencer::lengthAfterDrag`. A drag that stays inside the start value's whole-16th axis notch preserves the exact persisted length (e.g. 233, 570, 1796); a drag into a different notch commits the axis' quantised value, as before. The TAP rule is unchanged: a gesture ending within the 10 px tap slop is the natural toggle, so a real drag from a recorded value >100 crosses a notch first. Pinned by the pure helper and by two UI cases in `tests/SequencerTests.cpp` (crossing drags commit once with note identity). Residual (low): a drag of 10 px or less is a tap (story-21 behaviour). Ledger: `deferred-work.md` (A7/F6 FIXED).
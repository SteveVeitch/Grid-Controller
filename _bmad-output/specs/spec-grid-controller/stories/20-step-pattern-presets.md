---
title: 'Story 20 — Step pattern presets (genre / subgenre starting points)'
type: 'feature'
created: '2026-12-09'
status: 'done'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
---

# Story 20 — Step pattern presets (genre / subgenre starting points)

## Intent (frozen)

As the owner, I want one-tap starting patterns organised by genre and subgenre
(drum & bass, house, hardstyle and their minors) in the Steps pane, so that a
genre feel is immediate and editable rather than programmed from an empty grid.

This story is IMPLEMENTED (2026-12-09) as a post-v1 capability (CAP-16); it does
not gate v1 acceptance (story 19). The owner's design answers of 2026-12-09 are
frozen below.

## Owner decisions (2026-12-09)

1. **Bank target: the SELECTED bank.** Presets write steps into the bank the
   Steps pane is showing, never a hidden bank.
2. **Pad targeting: map from the assigned SAMPLE names.** Presets define ROLES
   (kick, snare, clap, closed hat, open hat, perc, bass); the app maps each role
   to a pad in the selected bank by the assigned library entry's display name
   (case-insensitive alias match, specific before generic: "open hat" before
   "hat"). The bank display name identifies the kit, not the roles. Unmatched
   roles are silent and counted. **A bank with no recognisable role names is
   refused naming the missing roles (no fixed-order fallback — pending an owner
   override).**
3. **Length: yes, a preset may change the global pattern length** (e.g. a
   32-step break), atomically with its steps.
4. **Tempo: yes, apply the genre's native tempo** in the same one-command
   gesture (the tempo control's reach stays 20-300 BPM).
5. **Overwrite confirmation: yes.** A non-empty target pattern names the
   overwrite in the danger token; cancel changes nothing.
6. **Feel values: accent/ghost velocity pairs; D&B ghost snares kept; House
   swing 52-56; Hardstyle offbeat bass is a mapped `Bass` role.** Frozen table
   below (new subgenres' rows are the proposed extension of the same rules).
7. **More genres and subgenres: yes, major-minor naming** (ASCII hyphen:
   "Drum & Bass - Liquid"). Roster below, frozen.
8. **Capability: yes, CAP-16 "Pattern starting points"** — added as a post-v1
   backlog capability (it does not change the v1 success signal).

## Genre taxonomy (frozen roster)

| Family (major) | Subgenres (minors) |
|---|---|
| Drum & Bass | Liquid · Jungle · Neurofunk · Roller · Techstep · Halftime |
| House | Deep · Tech · Chicago |
| Hardstyle | Euphoric · Rawstyle · Hardcore · Gabba |

The UI is two-level: family rows with subgenre chips (>= 44 dp), plus CLOSE.
ASCII labels only ("House - Deep"); no em dash landing in UI strings.

## Preset feel (frozen)

How the parameters act (one bar = 16 sixteenths unless stated):

- **Swing** (50-100): delays every odd 16th. 50 = straight; 52-56 = light
  shuffle. It is pattern-level, not per-step.
- **Gate** (1-100 % of a 16th): how long a sequenced hit is allowed to ring.
  100 = the sample's natural decay; 40-60 = tight/chopped; 20-40 = very tight.
- **Velocity** (1-127): accent/ghost pairs per role.
- **Probability** stays 100 and **ratchet** stays 1 except where stated, so a
  preset is deterministic. `gate` is shown only where it is not 100.

| Family / minor | Length | Swing | Native BPM | Skeleton (step: role velocity [/gate]) | Notes |
|---|---|---|---|---|---|
| D&B - Liquid | 16 | 50 | 174 | Kick 1:122, 11:112; Snare 5:120, 13:120; Ghost snare 8:45/60, 16:42/60; Closed hat every 16th 78/45, accents 92 on 1,5,9,13; Open hat 15:88/60 | rolling 16th hats, two-step kick |
| D&B - Jungle | 16 | 52 | 165 | Kick 1:124, 7:118, 11:110; Snare 5:122, 13:122; Ghosts 3:50, 9:48, 15:46; Closed hat 16ths 70/40; Perc 2:64, 10:60 | chopped, slightly shuffled |
| D&B - Neurofunk | 16 | 50 | 174 | Kick 1:126, 11:118; Snare 5:124, 13:124; Ghost 8:52; Closed hat 16ths 74/35; Open hat 15:90/55 | tighter hats, harder accents |
| D&B - Roller | 16 | 50 | 174 | Kick 1:124, 7:116, 11:118; Snare 5:120, 13:120; Ghost 8:46; Closed hat 16ths 76/40, accents 90 on 1,5,9,13; Open hat 15:86/60; Perc 3:60, 11:60 | rolling, mid-bar kick |
| D&B - Techstep | 16 | 50 | 174 | Kick 1:126, 11:118; Snare 5:122, 13:122; Ghost 8:48; Closed hat 16ths 72/35; Open hat 15:84/55; Perc 7:62 | sparse, dark |
| D&B - Halftime | 16 | 50 | 87 | Kick 1:124, 7:116; Snare 9:122; Closed hat 8ths 80/45 on 1,3,5,7,9,11,13,15; Open hat 15:84/60 | half-time feel: snare on beat 3 |
| House - Deep | 16 | 54 | 122 | Kick 1,5,9,13:120; Clap 5,13:108; Closed hat 3,7,11,15:84/50; Perc 2,6,10,14:64/70; Open hat 3,7,11,15:76/65 | offbeat hats, light shuffle |
| House - Tech | 16 | 52 | 126 | Kick every beat:122; Clap 5,13:112; Closed hat 16ths 72/40; Open hat 3,7,11,15:86/60; Perc 7,15:70/50 | straighter, busier 16ths |
| House - Chicago | 16 | 56 | 120 | Kick every beat:118; Clap 5,13:106; Closed hat offbeats 88/55; Perc 2,6,10,14:60/70 | strongest shuffle |
| Hardstyle - Euphoric | 16 | 50 | 150 | Kick every beat:127; Offbeat bass 3,7,11,15:120; Clap 5,13:118; Closed hat 16ths 66/30; Snare roll 16:112 ratchet 2 gate 50 | offbeat bass signature |
| Hardstyle - Rawstyle | 16 | 50 | 155 | Kick every beat:127; Offbeat bass 3,7,11,15:124; Clap 5,13:122; Closed hat 16ths 70/25 | tighter hats, harder clap |
| Hardstyle - Hardcore | 16 | 50 | 175 | Kick every beat:127; Offbeat bass 3,7,11,15:122; Clap 5,13:122; Closed hat 16ths 68/28; Snare 15:118 ratchet 2 gate 50 | harder, faster than Rawstyle |
| Hardstyle - Gabba | 16 | 50 | 190 | Kick every beat:127; Clap 5,13:124; Closed hat 16ths 60/20; no offbeat bass | distorted-kick minimalism |

## Boundaries

- Only the SELECTED bank's pads are programmed; other banks, melodic/note-keyed
  records, clips, programs, mixer state and regions are untouched.
- One command per apply; undo restores the exact previous length, tempo, swing,
  and the selected bank's records.
- No new tab; the entry lives in the Steps pane (a record-row PRESET cell plus a
  chooser card).
- A bank with no recognisable kit names cannot be targeted: the chooser refuses
  naming the missing roles (never a silent half-pattern). If the owner prefers a
  fallback, that is an open question below.

## I/O matrix

| Input state | Action | Expected |
|---|---|---|
| Empty pattern, named kit | Apply a preset | Selected bank's role steps + length + tempo land in ONE history entry. |
| Non-empty target pattern | Apply | Overwrite confirmation names the target bank; cancel changes nothing. |
| Partially named kit | Apply | Matched roles program; the card names each unmatched (silent) role. |
| Unnamed bank | Apply | Refused naming the missing roles; nothing changes. |
| Undo after apply | Undo | Exact previous length, tempo, swing and selected-bank records. |
| Save / reload | Apply, save, reload | Pattern, tempo and swing persist; no container version change. |
| 32-step preset on 16 | Apply | Length 32 lands atomically with the steps. |
| Melodic records / other banks | Apply | Untouched. |

## Code map (proposed)

- `core/seq/StepPresets.{h,cpp}` — the role tables and the family/subgenre
  registry (`constexpr`; native BPM, length, swing, per-role steps).
- `core/seq/RoleMapping.{h,cpp}` (or inside StepPresets) — the ONE sample-name
  role matcher over the selected bank's 16 assigned SAMPLE names (the shell
  resolves pad -> assigned hash -> library entry name; core stays pure and
  testable). Case-insensitive, specific-before-generic; returns the pad index per
  role plus the unmatched set. `presetStepsWithMapping` drops unmapped roles and
  produces the concrete (bank, pad, step) records.
- `core/undo/DocCommands.{h,cpp}` — `ApplyStepPresetCommand`: replaces the
  pattern length, selected bank records, swing and tempo in one undoable entry
  (persisted record + factory branch). No container version bump.
- `ui/Sequencer.{h,cpp}` — a `PRESET` cell in the record row and the two-level
  chooser card (>= 44 dp; fits 401 px), plus the overwrite confirmation and the
  unmatched-role summary.
- Both shells — one listener method each (the existing Sequencer listener glue).

## Acceptance criteria (proposed)

1. One tap applies a family/subgenre preset to the SELECTED bank using the
   assigned SAMPLE-name role mapping; matched roles play, unmatched roles are
   named.
2. The apply is ONE undoable command that restores length, tempo, swing and the
   selected bank's records exactly.
3. A non-empty target asks for confirmation in the danger token; cancel is inert.
4. An unnamed bank refuses naming the missing roles; nothing is written.
5. Tempo lands at the genre's native BPM, within the existing 20-300 BPM reach.
6. Other banks, melodic records, clips, programs and mixer state are untouched.
7. Save/reload round-trips the applied pattern with no container version change.
8. `build-windows.bat test` green; the golden is unchanged (no engine change).

## Implementation notes (2026-12-09)

- `core/seq/StepPresets.{h,cpp}`: the 13 `constexpr` tables (id, family, ASCII
  label, native mBPM, length 16, swing, steps) plus the ONE role matcher and
  step builder. The table is a compile gate (`stepPresetTableWellFormed()`).
- Role matching is over the SELECTED bank's ASSIGNED SAMPLE names. The shells
  resolve pad -> drum program layer-0 hash -> library entry name; melodic
  programs are not role candidates. Aliases, in order: open hat (open+hat / oh),
  closed hat (hat/hh/ch/closed, not open), clap (clap/cp), snare (snare/sd),
  kick (kick/bass drum/bdrum/bd), bass (bass/sub/reese), perc (perc/tom/rim/
  shaker/conga/bongo/cowbell/clave/block/wood/tamb/cabasa/guiro). Lowest pad
  wins a duplicate role; one pad holds one role.
- `ApplyStepPresetCommand` (`core/undo/DocCommands.h`) is ONE command: it sets
  the pattern length, swing, tempo and the selected bank's drum (sentinel-note)
  records; it preserves note-keyed records and every other bank; pre-state is a
  SET comparison (the shell's mirror is append-ordered) and the budget is
  all-or-nothing. Persisted record + factory branch `applyStepPreset`; no
  container version bump (still 11).
- `ui/Sequencer`: a fifth record-row cell `PRESET` (74 px at 401), a modal
  two-level chooser (family rows -> subgenre chips -> overwrite confirm), the
  kit report and result feeds, and `sequencerPresetChosen(bank, presetId)`. The
  card blocks every grid/lane/editor/settings/header/pinch/wheel gesture while
  open. The shell builds the steps and issues the command.
- Shell glue (both): `sequencerPresetChosen` maps roles, refuses an empty
  mapping naming the missing roles, **pre-checks an already-identical state and
  reports `unchanged` ("Already matches <preset>") without issuing a command or
  creating a history entry**, otherwise issues the command, updates the mirror
  optimistically, and a tick verdict watcher confirms on the doc revision or
  restores on a new `commandRefused` / a 3 s timeout. The preset's tempo uses
  the story-18a two-tick optimistic window.
- Defaults chosen: the refusal path for an unnamed bank (no fixed-order
  fallback); layer 0 names a multi-layer pad; an empty name is unmatched; the
  preset card starts at the family list every open.
- Follow-up (2026-12-10, owner request): the pad-assign path pre-checks an
  identical one-layer program and reports `Already assigned to Bn-p (sample)`
  as a 3 s amber transport notice (`TransportState::noticeText`), with no
  command, no red identity refusal and no history entry. Both shells; the
  notice takes the wide strip's refusal slot while active.

## Verification (2026-12-09)

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` (MSVC ICEs under
  high parallelism on this machine): `gc_core_tests` **311 cases / 265,310
  assertions** (12 story-20 cases in `tests/StepPresetTests.cpp`); `gc_ui_tests`
  **127 cases / 4,728 assertions** (11 story-20 cases in
  `tests/SequencerTests.cpp`); golden `affb3e0eddf2a747` unchanged (no engine
  change); Windows smoke exit 0; `build-fold7.bat` assembleDebug green.
- Owner device legs (recorded P 2026-12-10 as rows W122-W127 and F139-F145): hands-checks W122-W127 /
  F139-F145 - apply on a named kit, overwrite confirm/cancel, a partially named
  kit's silent-role summary, an unnamed bank refused, exact undo, the chooser at
  cover width by touch, and an audible genre check.

## Owner nudges (non-blocking)

1. Unnamed/unmatched bank: refuse naming the missing roles (adopted) or fall back
   to fixed pad order 0-5? Say the word to switch.
2. The alias list above (e.g. no `808` alias - ambiguous between kick and bass).
3. If any new row (Roller, Techstep, Halftime, Hardcore, Gabba) feels wrong once
   heard, that row is a one-line table edit.

## Owner decision 2026-12-14 (story 21 follow-up): a preset resets the WHOLE selected bank

Owner report (both targets): after applying a preset the beat sounded different from
before; per-pad LEN values appeared not to be reset. Root cause found in the saved
projects: ApplyStepPresetCommand replaced only the selected bank's **drum
(sentinel-note) records**, so note-keyed (melodic) records from earlier recorded
takes survived — on the Fold7, three stale note=0 records on bank 0 pad 2 with
LEN 0 / 2200 / 88 and offsets -2897 / +1269 / -1558 kept firing on a pad that had
since become a drum pad. (Windows showed a separate leftover: 8 looping audio
regions on tracks 1-8, which presets do not touch by design.)

New rule (supersedes the 'note-keyed records preserved' lines above): a preset
replaces ALL pattern records of the SELECTED bank — drum AND note-keyed — so the
bank's pattern (including its per-step LEN/offsets) becomes exactly the preset.
Every OTHER bank (drum and note-keyed records alike) is still preserved
untouched; clips, programs, mixer state and regions are still untouched. The
command's before/after slice, its pre-state comparison, duplicate check (now
(pad, step, note) — a drum and a note-keyed record may share a slot) and the
shells' plan/optimistic mirror all follow the same rule. No container change.

## Addendum 2026-12-21 (Epic 1 retro A6 / F5+F7): dormant records and StepPresets length gate

- ApplyStepPresetCommand (core/undo/DocCommands.h): alidBankSteps and stateFromVar no longer reject records with step >= state.length; records are bounded only by isValidPatternStep (persisted slot range 0..kMaxPatternLength-1). Legal dormant records past the pattern length no longer refuse every preset on a bank — and the persisted history rebuild no longer refuses its own record.
- core/seq/StepPresets.h: PresetStep::length is now int (was std::uint8_t), the table gate uses kMaxStepLengthPercent (was the retired kMaxStepGatePercent), and the per-preset body is extracted as stepPresetWellFormed(const StepPreset&) so tests can pin the gate.
- Tests (tests/StepPresetTests.cpp): slot-64 refusal pin; T1 dormant drum/note-keyed records replaced not refused; T1b preset shorter than current length; T2 history rebuild (factory + save/load/restoreHistory); T3 static_asserts and runtime 233/6400 lengths, all presets valid and within length.

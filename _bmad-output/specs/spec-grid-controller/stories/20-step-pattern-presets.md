---
title: 'Story 20 — Step pattern presets (d&b / house / hardstyle)'
type: 'feature'
created: '2026-12-09'
status: 'backlog'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
---

# Story 20 — Step pattern presets (d&b / house / hardstyle)

## Intent (frozen)

As the owner, I want one-tap starting patterns for drum & bass, house and hardstyle
in the Steps pane, so that I can get a genre feel immediately and then edit it
rather than program every step from an empty grid.

This story is BACKLOG. It does not gate v1 acceptance (story 19) and is not
implemented yet. The owner's third request (2026-12-09) is parked here with the
product questions that need an owner answer before development.

## Decisions proposed (not yet owner-approved)

- **D1 — three presets.** Drum & bass, house, hardstyle. Fixed, deterministic
  tables (`constexpr`), no randomness, no external data.
- **D2 — pad-map assumption.** Presets target bank 0 pads 0..15 with a documented
  drum map: 0 kick, 1 snare, 2 clap, 3 closed hat, 4 open hat, 5 perc; 6..15
  unused. An alternative is mapping from the kit's bank names.
- **D3 — ONE undoable command.** `ApplyStepPresetCommand` replaces the pattern
  length and the bank-0 drum-sentinel step records in one command (the
  `CommitTakeCommand` shape: all-or-nothing, one history entry, exact undo).
- **D4 — no container version bump.** Pattern length and step records are existing
  doc state; the loader already validates them.
- **D5 — no sample dependence.** Presets program steps; unassigned pads stay
  silent. The chooser states how many of the preset's steps land on unassigned
  pads (ui-framework §4 honesty — never a silent half-result).
- **D6 — no tempo change.** A preset never moves the project tempo (the tempo
  control is story 18a's, one undoable command per tap).
- **D7 — the preset is a starting point.** Swing, gate, probability and every
  authored field remain editable afterwards; a later edit is its own command.

## Boundaries

- Never touch other banks, melodic/note-keyed records, swing, clips, programs,
  mixer state or regions.
- One command per tap; undo restores the exact pre-apply pattern.
- No new tab; the entry lives in the Steps pane (a record-row cell + chooser card).

## I/O matrix

| Input state | Action | Expected |
|---|---|---|
| Empty pattern | Tap a preset, confirm | Preset length + steps replace the empty pattern in ONE history entry. |
| Existing bank-0 steps | Tap a preset | A confirmation names the overwrite (danger token); cancel changes nothing. |
| Partially assigned kit | Apply | Steps still program; the card names the silent-step count. |
| Undo after apply | Undo | Exact previous length and step records; other banks untouched. |
| Save / reload | Apply, save, reload | Pattern persists; no container version change. |
| 32-step preset on a 16-step pattern | Apply | The command sets length 32 atomically with the steps. |
| Melodic records present | Apply | Note-keyed records are untouched. |

## Code map (proposed)

- `core/seq/StepPresets.{h,cpp}` — the three `constexpr` tables (length, per-step
  bank/pad/step/velocity/probability/ratchet/gate).
- `core/undo/DocCommands.{h,cpp}` — `ApplyStepPresetCommand` with a persisted
  record and a history factory branch (the `SetPatternLengthCommand` pattern).
- `ui/Sequencer.{h,cpp}` — a `PRESET` cell in the record row and the chooser card
  (three preset buttons + CLOSE; >= 44 dp; fits 401 px).
- Both shells — one listener method each (the existing Sequencer listener glue).

## Acceptance criteria (proposed)

1. Given an empty pattern, one tap applies a preset and it plays on assigned pads.
2. Given any pattern state, one undo restores the exact pre-apply pattern.
3. Given unassigned pads, the chooser states how many preset steps are silent.
4. The preset never changes the tempo, another bank, a melodic record or swing.
5. Save/reload round-trips the applied pattern with no container version change.

## Open product questions for the owner (block development)

1. Write to the selected bank or always bank 0?
2. Fixed pad map (D2) or map from the kit's bank names?
3. Should a 32-step preset change the global pattern length?
4. Offer the genre's native tempo as an optional one-tap change (e.g. 174 / 124 /
   150 BPM), or never touch tempo (D6)?
5. Overwrite confirmation wording and whether it is required.
6. Which swing, gate and velocity values per genre?
7. More genres later?
8. Does this need a capability (CAP) entry, or stay a story-level owner request?

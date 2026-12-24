---
title: 'Story 24 - Epic 1 close-out'
type: 'feature'
created: '2026-12-24'
status: 'in-progress'
route: 'dispatch'
baseline_commit: c78ee0845b10c7047284ff399f5c5d3a337714bf
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/implementation-artifacts/epic-1-closeout-blueprint.md'
---

# Story 24 - Epic 1 close-out

## Intent (frozen)

As the owner, I want the Epic 1 retrospective's open spec-reconciliation and
verification-gap items settled and the small ledger quick wins closed, so that
the spec, the epic view, the story records and the deferred-work ledger match
what actually shipped.

Raised from the Epic 1 retrospective of 2026-12-21 (action items A8 spec
reconciliation and A9 verification-gap record, plus a set of bounded ledger
quick wins). Blueprint:
`_bmad-output/implementation-artifacts/epic-1-closeout-blueprint.md` (checked
against `c78ee08`). No new engine feature, no container change.

## Decisions (frozen)

- **D1 Spec changes go through the memlog + re-derive.** `SPEC.md`,
  `capability-scope.md` and `platform-targets.md` are derived from
  `.memlog.md` and are never hand-edited. The reconciliation is memlog entries
  M1 (latency envelope / CAP-16 / preset prompt), M2, M3, M5 (mockup note) and
  M7 (A9 record, proposed), then a `bmad-spec` update-mode re-derive with its
  two self-validate events. `ARCHITECTURE-SPINE.md` AD-13 and its `.memlog.md`
  carry the same meaning by direct edit + one architecture memlog entry.
- **D2 A9 is a proposal, not an execution.** Nothing in A9 was executed in this
  story. Each gap carries a disposition and the evidence already on record; the
  table is headed "proposed for owner confirmation 2026-12-24" and any waiver
  the owner does not confirm becomes an OPEN ledger entry. Sprint-status items
  8 and 9 move to `done` with the comment recording that the A9 waivers are
  proposed. Items 10-14 stay `open`.
- **D3 Quick wins are bounded fixes only.** 2.1 item 3a (a press during the
  count-in is not recorded), 3b (an export with an active step length is
  bit-exact against the live render), 4 (the preset budget fixture uses
  `kMaxPatternLength`), 5 (a refused note move onto an occupied key leaves the
  selection on the source note). Item 2 (the Arrange lane viewport and scroll)
  is the approved layout: while a region, span or Export card is open, the
  lanes end above the card and scroll vertically inside that viewport; the
  track-name column is the scroll handle and placing a clip is a tap on the
  lane body, never on the name cell. Recorded as ui-framework section 3
  ArrangeTimeline + section 5 checklist item 13, memlog M6, and one manual
  paragraph (chapter 8).
- **D4 Bookkeeping.** Story id 24, slug `24-epic-1-closeout`, sprint key
  `1-24-epic-1-closeout`. `status: in-progress` during the work, `review`
  while the owner device legs W137-W139 and F153-F154 are open; the owner
  stamps `done`. `epic-1` in `sprint-status.yaml` reads `done`. Handchecks
  W137-W139 (Windows) and F153-F154 (Fold7) are added as OPEN rows (not marked
  passed).

## Scope

| Area | What |
|---|---|
| A8 spec reconciliation | Memlog M1/M2/M3/M5/M6/M7 + Q-a/Q-b/Q-c (entries 124-132); architecture memlog entry 58; `bmad-spec` re-derive with self-validate events 133-134; SPEC.md, capability-scope.md, platform-targets.md; ARCHITECTURE-SPINE.md AD-13; epic-1.md, epic-1-context.md, ui-framework.md; stories 17, 18, 19, 20, 21; README; mockup note + ledger entry |
| A9 verification-gap record | Disposition table appended to `epic-1-retro-2026-12-21.md` as an addendum headed "proposed for owner confirmation 2026-12-24"; deferred-work.md A9 entry; story 19 task boxes and dated note; sprint-status items 8 and 9 |
| Quick wins (2.1) | item 3a count-in press case (`tests/EngineTests.cpp`); item 3b active-length export case (`tests/ExportTests.cpp`); item 4 budget fixture (`tests/StepPresetTests.cpp`); item 5 note-move selection guard (`ui/Sequencer.cpp`, `ui/Sequencer.h` readout, `tests/SequencerTests.cpp`) |
| Item 2 (2.2, approved layout) | `ui/ArrangeTimeline.{h,cpp}` lane viewport + vertical lane scroll + track-name-column handle + `ensureLaneVisible`; `tests/SessionTests.cpp` cases; ui-framework item 13; manual chapter 8 paragraph |
| Docs/bookkeeping | deferred-work.md append-only closures; hands-check wording F151 and new rows; stories 24 file, stories.yaml, sprint-status.yaml, epic-1.md, README.md, HANDOFF.md |

## Acceptance criteria

1. Memlog M1-M3 and M5 exist. SPEC.md and its companions are re-derived and
   carry the meanings in blueprint section 1. SPEC.md was not hand-edited.
2. AD-13 in the spine, `epic-1.md`, and the story files 17, 18, 20 and 21 no
   longer carry the stale text listed in blueprint section 1.
3. The retro addendum holds the A9 table with an evidence line per row.
   Nothing is recorded as executed that was not. Sprint-status items 8 and 9
   are `done`, and the epic line reads `epic-1: done`.
4. New tests exist and pass for a press during the count-in and an export with
   an active length. The budget fixture is fixed. A refused note move onto an
   occupied key leaves the selection on the source note.
5. If 2.2 lands: the lane viewport tests pass at all four sizes. Nothing
   scrolls horizontally. The manual and ui-framework carry the change.
6. The gate is green with the golden and both export goldens unchanged.
7. The ledger has closure entries for every item this story touched, appended
   at the end.
8. Story 24 exists in the story folder, `stories.yaml`, `sprint-status.yaml`
   and `epic-1.md`. HANDOFF has a RESUME HERE block with the real gate numbers.
9. Open items are stated in the story file: W53, W137-W139, F153-F154,
   F25-F30, Q-a, Q-b and Q-c.

## A9 record

The disposition table lives in the addendum at the end of
`_bmad-output/implementation-artifacts/epic-1-retro-2026-12-21.md`
("Addendum - A8/A9 close-out record (2026-12-24)", headed proposed for owner
confirmation). Provisional dispositions (none executed here):

| Gap | Disposition |
|---|---|
| Microphone take (CAP-3, F25-F30) | OPEN - not waived; the only clause with no device evidence of the whole flow |
| 500-file import | Functional half closed headlessly (optional test); time unmeasured |
| Audition <= 200 ms | Waived for v1 as unmeasured and by-ear accepted |
| Cold start <= 6 s, project load <= 5 s | Waived for v1 as unmeasured |
| 30 min at 50 % voice budget | Waived for v1 as unmeasured (ledger OPEN) |
| Counted 16-touch run | Waived for v1 on the core evidence; depends on Q-b |
| 3-minute live capture | OPEN owner leg |
| By-touch scenario from empty | Waived for v1 (owner-accepted 2026-12-13) |
| Picked-path export and stems | CLOSED (W92-W94 and F101-F103 P) |
| A6 keyguard | Waived for v1 (optional re-run) |
| Buffer-grant ratification | CLOSED by A8a |

## Open items

Owner device legs (not passed):

- **W53 (Windows)** - move a note with the mouse on the new build (from retro A1).
- **W137** - Windows: eight tracks, select a region on track 8; the card opens,
  lane 8 is visible above it and its edge drag resizes it.
- **W138** - Windows: drag the track-name cells to scroll the lanes; the wheel
  scrolls; a tap on a name cell places nothing.
- **W139** - Windows: drag a note onto an occupied key; the selection stays on
  the source note.
- **F153 (Fold7)** - W137 and W138 by touch, unfolded and on the cover.
- **F154 (Fold7)** - open the acceptance project; relink must read 47 resolved
  and 0 missing; otherwise re-import the source for hash `07f65817...`
  (orphan index-entry owner data check).
- **F25-F30** - microphone rows, still OPEN (need a quiet room).

Owner calls (memlog questions 130-132 + layout):

- **Q-a** - is a true touch-to-output round-trip measurement wanted, or is
  "round-trip unmeasured" the permanent record?
- **Q-b** - should the CAP-4 16-touch clause be re-scoped to a counted
  ten-touch run (one owner has ten fingers)?
- **Q-c** - leave the ui-framework section 5 checklist template `[ ]` and close
  the HANDOFF item-12 nit (recommended), or tick boxes per story?
- **A9 table** - owner confirms or declines each proposed disposition.
- **2.2 layout** - the lane viewport/scroll layout was approved for
  implementation; the owner's on-device confirmation is F153.

## Implementation Notes (docs/spec side, 2026-12-24)

- Memlog entries appended to
  `_bmad-output/specs/spec-grid-controller/.memlog.md`: 124 M1 (decision),
  125 M2 (decision), 126 M3 (decision), 127 M5 (note), 128 M6 (decision),
  129 M7 (decision, A9 record proposed for owner confirmation), 130 Q-a,
  131 Q-b, 132 Q-c (question); then the two `bmad-spec` self-validate events
  133 (coherence) and 134 (preservation). Architecture memlog entry 58
  (AD-13 reconciled, cites spec memlog 124).
- SPEC.md derived (never hand-edited): audio I/O constraint restated (request
  window, accepted grants, +-5 ms touch-to-RT envelope enforced, round-trip
  unmeasured, former targets retired); CAP-16 status POST-V1, SHIPPED;
  CAP-16 behaviour/success carry the overwrite-only-when-changing rule and the
  already-matching no-prompt rule. capability-scope.md: audio-engine row;
  CAP-16 row "In (shipped post-v1)"; section "Post-v1 (shipped)". 
  platform-targets.md: audio table rows (buffer request, granted buffer,
  touch-to-RT input, round-trip unmeasured, command latency, fallback), timing
  paragraph rewritten, Bluetooth boundary wording aligned.
- Direct edits: ARCHITECTURE-SPINE.md AD-13 Rule; epic-1.md latency bullet,
  CAP-16 parked line, Story 1.24 section, Status block; epic-1-context.md
  acceptance line; ui-framework.md mixers wording, pattern settings list,
  ArrangeTimeline line, checklist item 8 mockup list, new checklist item 13;
  stories 17 (status + legs recorded), 18 (five boxes ticked, legs recorded
  P, 10 min 37 s no dropout), 19 (task boxes true outcomes + 2026-12-24 A9
  note), 20 (legs recorded P), 21 (installation/ARM64/F149-F151/SPEC boxes
  ticked); `_bmad-output/README.md` section 1 and status at a glance.
- A9 record appended to `epic-1-retro-2026-12-21.md` (addendum, proposed for
  owner confirmation), `deferred-work.md` (append-only closures + A9 entry),
  sprint-status.yaml (story 24 in-progress; epic-1 done; items 8/9 done with
  comments), hands-check rows W137-W139 and F153-F154 added OPEN, F151 wording
  corrected to "fourth cell".
- Code/test work in 2.1 items 3a/3b/4/5 and 2.2 (lane viewport/scroll) is
  implemented in `ui/` and `tests/` by the story-24 implementation agent; the
  manual paragraph for item 5 and item 2.2 is updated by the same agent in
  `docs/manual/GridController-User-Manual.md`.

## Verification

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` (2026-12-24,
  Windows): 3/3 green - `gc_core_tests` **365 cases / 563,154 assertions**
  (baseline 362 / 556,611; +3 cases: count-in press, active-length export,
  500-file import), `gc_ui_tests` **168 cases / 7,027 assertions** (baseline
  162 / 6,901; +6 cases: note-move occupied key + the five Arrange lane
  viewport/scroll cases; +4 assertions from the QA short-pane subcase),
  `manual_source_check` passed. Golden `affb3e0eddf2a747` and both export
  goldens (`0x87a86aeb5a008909`, `0x1e4528859f1d50fa`) unchanged.
- QA (2026-12-24): PASS with one real defect fixed - closing a card now resets
  the lane scroll to 0 on any pane height (`ui/ArrangeTimeline.h` geometry()
  resets `laneScroll_` whenever no card is open; `laneScroll()` returns
  `geometry().laneScroll`), pinned by a 748x400 subcase in `tests/SessionTests.cpp`.
  Low residuals ledgered in `deferred-work.md` (note-move refusal log-only,
  tiny wheel deltas truncated, ExportTests case title, engine-side refusal
  selection residual).
- No `build-fold7.bat` run in this story (Android compile check owed at the
  next Fold7 session; no Android shell file is edited).
- Docs/spec side checked by reading: memlog 124-134 present; derived files
  carry the M1/M2/M3 meanings; direct edits verified against current text;
  sprint-status items 8/9 done and epic-1 done; ledger closures appended at
  the end only.
- Owner device legs and calls: see Open items (W53, W137-W139, F153-F154,
  F25-F30, Q-a, Q-b, Q-c, A9 confirmation).

## Review Triage Log

(placeholder - to be completed by the review pass)

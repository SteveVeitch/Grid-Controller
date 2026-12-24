# Story 24 - Epic 1 close-out: implementation blueprint

Status: PLAN (nothing implemented; no file was edited and no build was run). Checked against the repo at `c78ee08` (clean tree).

Scope: A8 spec reconciliation, the A9 verification-gap record, a small set of ledger quick wins, and bookkeeping.

## 0. Corrections to the brief

These were checked against the current sources and change what the story has to do.

1. **The RegionCard steppers are already painted.** `ui/ArrangeTimeline.h:331-345` draws the four 48 px cells with the idle token and the `-` / `+` glyphs (commit `57c250d`). Only the ledger entry at `deferred-work.md:402-404` still reads OPEN with no closure. This is a doc-only item now.
2. **Story-21 QA gap (c) is already pinned.** `tests/EngineTests.cpp:3943` sets `length = 25` before the re-hit and `:3978-3981` asserts the re-hit commits natural. It needs a ledger closure only.
3. **The picked-path export legs were executed.** The retro says they were "carried as owner-accepted with no execution record", but `hands-check-windows.md:178-180` (W92-W94) and `hands-check-fold7.md:190-192` (F101-F103) record them P.
4. **The lane-8 overlay is worse than the ledger says.** The ledger describes lane 8 at 8 tracks on Windows. By the current geometry, on the Fold7 unfolded (624 px pane) the region card covers lanes 5-8 entirely and the Export card covers exactly lane 8 (numbers in 2.2).
5. **There is no `waived` status.** The sprint-status template allows action items `open | in-progress | done` (`.agents/skills/bmad-sprint-planning/sprint-status-template.yaml:29-32`). A waiver is therefore recorded as `done` plus a decision record, not a new status.
6. **`sprint-status.yaml:15` reads `epic-1: in-progress`.** The template's epic vocabulary is `backlog | in-progress | done`, so this line is stale.
7. **AD-13's ratification is on record, but only as a stamp.** The evidence is the owner's story-19 stamp (`sprint-status.yaml:37`, "buffer-grant ratification ... carried as owner-accepted") over the run-sheet proposal (`story19-acceptance-run-20261210.md:109-115`). There is no memlog entry. Round-trip latency was never measured. The proposal's "documented in the chrome" leg is not met (W08 F), and stays open under A14.
8. **Two more stale lines in `ui-framework.md`.** Line 62 lists pattern settings "(swing, gate, humanise, length, count-in, quantise)". Neither `humanise` nor `gate` exists in `ui/`. Line 66 lists a "loop brace". `ArrangeTimeline.cpp:13` says "no loop brace (D6)".
9. **Latent Arrange behaviour, found while designing 2.2 (read, not run).** A tap on a track's name cell starts the empty-lane place gesture. `laneAt()` accepts any x inside the lane and `xToBar()` clamps a negative bar to 0, so the selected clip is placed at bar 0. The recommended layout makes the name column a scroll handle, which removes this as a side effect. It needs a test pin and a manual sentence.

## 1. A8 spec reconciliation

Rule: SPEC.md and its companions change only through memlog entries and a `bmad-spec` re-derive. Everything else in the table is a direct edit.

| # | File and current text | Change | Route |
|---|---|---|---|
| A8a-1 | `SPEC.md:80` "Audio I/O uses 128-256 frame buffers, with round-trip latency <= 20 ms on Fold7 and <= 10 ms expected on Windows." | Meaning: a 256-frame request is kept and never silently clamped. The 3840-frame (test bed) and 1536-frame (Fold7) grants are accepted. The enforced, measured clause is the touch-to-real-time input envelope of +-5 ms. Round-trip output latency is recorded as not measured. | Memlog M1, then re-derive |
| A8a-2 | `platform-targets.md:25-27, 30` (Buffer 128-256, round-trip targets, worst cases, measurement paragraph) | Same meaning, as table rows and a replaced paragraph. | Memlog M1, then re-derive |
| A8a-3 | `capability-scope.md:9` "128-256 frame buffers" | Same meaning. | Memlog M1, then re-derive |
| A8a-4 | `ARCHITECTURE-SPINE.md:102` AD-13 Rule | Same meaning; keep the report-with-numbers rule. | Direct edit, plus one entry in the architecture `.memlog.md` |
| A8a-5 | `epic-1.md:45-47` latency bullet; `epic-1-context.md:49` | Align to M1. | Direct edit |
| A8b | `capability-scope.md:35` "Deferred (post-v1)"; `:45-47` "Post-v1 backlog" section | Row becomes "In (shipped post-v1)". The section heading states that CAP-16 shipped in story 20 and stays outside the v1 success signal. | Memlog M2, then re-derive |
| A8b | `SPEC.md:68` "POST-V1 BACKLOG" | "Post-v1, shipped (story 20)". It remains outside the v1 success signal. | Memlog M2, then re-derive |
| A8c-1 | `ui-framework.md:63` "strips (Windows/unfolded) and 44 dp rows (folded)" | "compact rows below 1160 px width (the 748 px unfolded Fold7 and the cover); expanded strips above it (Mixer::Geometry::expandedMinWidth, story 17, memlog 106)". | Direct edit. The decision already exists in memlog 106. |
| A8c-2 | `ui-framework.md:62` "(swing, gate, humanise, length, count-in, quantise)" | "(swing, length, count-in, quantise)". | Direct edit |
| A8c-3 | `ui-framework.md:66` "loop brace" | Remove it. Add the region, span and Export cards. | Direct edit |
| A8c-4 | `ui-framework.md:88` (checklist item 8) names only the beat header and zoom as missing from the mockup | List all of them: beat header and zoom, PRESET chooser, LEN, RESET, the `?` cell and manual overlay. | Direct edit |
| A8c-5 | The mockup `_bmad-output/ux/target-ui/index.html` | Not redesigned. It gets the text note above and one OPEN ledger entry, "mockup refresh is a UX follow-up". | Memlog M5, plus a ledger entry |
| A8d | `SPEC.md:71` last sentence and `:72` last clause ("a second application requires the overwrite confirmation") | The confirmation is asked only when the preset would change the bank. A preset that already matches the bank is reported "Already matches" with no prompt, no command and no history entry. | Memlog M3, then re-derive |
| A8e | `epic-1.md:342-343` "Parked as backlog (2026-12-09); eight product questions need an owner answer before development." | "Shipped post-v1 (story 20, done 2026-12-10; owner legs F139-F145 P)." | Direct edit |
| A8f-1 | `stories/17-fold-lifecycle.md:68` "(status `in-review` ...)" and `:94` "Owner device legs (open)" | Status is done. The legs are recorded as F107-F114 and F134, all P. | Direct edit |
| A8f-2 | `stories/18-bluetooth-playback-review.md:51-55` unchecked boxes and `:80` "still open (why this stays in review)" | Tick the five boxes. Replace the heading with the result: F115-F124 all P. | Direct edit |
| A8f-3 | `stories/20-step-pattern-presets.md:195` "(keeps the story in review)" | W122-W127 and F139-F145 all P. | Direct edit |
| A8f-4 | `stories/21-recorded-note-length.md:138-140, 147` unchecked | Tick 138-140 (ARM64 engine_tests 21 legs / 0 failed; F149-F151 P) and 147 (SPEC re-derived 2026-12-14). | Direct edit |
| A8f-5 | `stories/19-success-signal-acceptance-run.md:52-56` unchecked | Each box gets its real outcome: ticked, or marked "not run - see A9 record". | Direct edit, part of B |

The mockup decision is both a text note and a ledger entry. The text note keeps the contract honest where a reader looks. The ledger entry keeps the work findable.

### Memlog entries

Each command has this form, with one entry per line:

```
uv run _bmad/scripts/memlog.py append --workspace "_bmad-output/specs/spec-grid-controller" --type <type> --text "..."
```

- **M1 (decision)**
  "Latency envelope reconciled to the measured devices (owner ratification carried by the story-19 stamp of 2026-12-13; Epic 1 close-out, retro A8a). The 128-256 frame window is a REQUEST, not an acceptance gate: the app keeps requesting kMaxBufferFrames (256) and never silently clamps a device grant, which is reported with its numbers. The shipped grants are ACCEPTED: 3840 frames (80 ms, Windows test bed, WASAPI exclusive) and 1536 frames (32 ms, Fold7, exclusive MMAP, burst 96); giving them up means leaving exclusive mode. The enforced and measured clause is CAP-4's touch-to-real-time input envelope of +-5 ms: 0.00-4.31 ms worst case over 2,883 measured hits on both platforms (Fold7 mean 0.08 / max 2.00 ms; Windows mean 0.21 / max 3.40 ms), because performance input rides the AD-23 note-ingress ring and is consumed at the next 256-frame RT sub-block. A buffer boundary is 32 ms (Fold7) / 80 ms (Windows) of command latency for transport and doc commands, by design. Round-trip touch-to-output latency has NOT been measured; the former 10 ms / 20 ms round-trip targets and 15 ms / 25 ms worst cases are retired as acceptance numbers. The output-chain latency is not yet shown in the chrome (retro A14, open). Supersedes memlog 13."
- **M2 (decision)**
  "CAP-16 step pattern presets SHIPPED post-v1 (story 20, done 2026-12-10; owner legs F139-F145 all P). Its status changes from post-v1 backlog to shipped post-v1. It remains outside the v1 success signal and does not alter CAP-1 through CAP-15."
- **M3 (decision)**
  "Preset prompt rule (story 20 as shipped, verified F140): the danger-token overwrite confirmation is asked only when the preset would change the selected bank's length, swing, tempo or records. A preset that already equals the bank's state is reported as already matching, with no prompt, no command and no history entry. Supersedes the wording that a second application always requires the confirmation."
- **M5 (note)**
  "The target-ui mockup is reference-only and does not show the Steps beat header and zoom, the PRESET chooser, the LEN cell, RESET, or the ? cell and manual overlay. Refreshing it is a UX follow-up tracked in deferred-work.md, not part of any story's definition of done."
- **M6 (decision, written only if 2.2 lands)**: the text in 2.2 under "ui-framework".
- **M7 (decision)**: the A9 outcome, taken from section 3 once the owner confirms it.

For AD-13, also append to the architecture log:

```
uv run _bmad/scripts/memlog.py append --workspace "_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26" --type decision --text "AD-13 reconciled ... "
```

The text repeats M1's substance and cites the spec memlog entry.

After the appends, run the `bmad-spec` skill in update mode and check the derived text against the meanings in the table. The skill writes its own self-validate events.

**AD-13 needs no new decision.** The stamp plus the proposal cover the grants and the input envelope.

### Open questions that need the owner

These are not derivable from the record. Record them as memlog `question` entries. Do not invent answers.

- **Q-a. Round-trip measurement.** Is a true touch-to-output round-trip measurement wanted, or is "round-trip unmeasured" the permanent record? The Fold7 has no line input.
- **Q-b. The 16-touch clause.** CAP-4 says "16 simultaneous touches register as 16 distinct notes". One owner has ten fingers, so a counted run is not physically possible for one person. Should it be re-scoped to a counted ten-touch run?
- **Q-c. Checklist boxes.** `ui-framework.md` §5 is a per-story checklist and every item is `[ ]`. HANDOFF carries a nit saying to tick item 12. My recommendation is to leave the template alone and close the nit. This is the owner's call.

## 2. Ledger quick wins

| # | Item | Verdict | Reason |
|---|---|---|---|
| 1 | RegionCard steppers invisible | Doc only | Already painted (correction 1). |
| 2 | RegionCard covers the lowest lanes | IN, conditional | Real on both devices. It needs an owner nod on the layout (2.2). |
| 3a | Press during the count-in | IN | The harness helpers exist. |
| 3b | Export with an active length | IN | The export fixture and null loop exist. |
| 3c | Re-hit length in the story-10 case | Out | Already pinned (correction 2). Ledger closure only. |
| 4 | Stale budget-test fixture | IN | A two-line test fix. |
| 5 | Note-move selection after a refusal | IN, UI only | Three lines in `ui/`, with no shell edit. |
| 6 | F151 "third cell" wording | IN, docs only | Two hands-check lines. |
| 7 | Orphan asset index entry | Out | It is app data on the devices, not repo content. |
| 8 | Other items | One found | The name-cell place gesture in 2.2. Nothing else added. |

### 2.1 Items 3a, 3b, 4 and 5: tests and a small UI fix

**3a. Press during the count-in** (`tests/EngineTests.cpp`, new case)

- Name: `story 24: a press during the count-in is not recorded, its release pairs nothing, and a later press keeps its own length`.
- The expected behaviour comes from `core/engine/Engine.cpp:4895-4896`. A release with no open press returns.
- Recipe, using the existing `RecordHarness`, `story21PressAndRelease` and `story21StepAt` (all in the same anonymous namespace, `:8263-8314`):
  1. Build `RecordHarness h (120000)` with the default one-bar count-in. Do not call `openStory21Take`, which sets the count-in to 0.
  2. Call `h.pull (0)` and `runEngine()`, then read `rt.streamPosition`.
  3. Derive the count-in end the same way as the case at `:3731-3752` (stream position plus one bar, 96,000 frames at 120 BPM).
  4. Fire `story21PressAndRelease` with a stamp inside the count-in.
  5. Pull past the count-in end.
  6. Fire a second press with a 3,000-sample hold.
  7. Stop and commit.
- Assertions:
  - Exactly one step record exists.
  - Its `length == 50`.
  - Undo depth rose by exactly one.
  - No pair-table refusal was counted (read it the way the case at `:8542` does).
- If the first press is recorded, that is a finding. Stop and report it. Do not change the assertion to match.

**3b. Export with an active length** (`tests/ExportTests.cpp`)

- Change `ExportFixture::build` at `:71` to `build (int trackCount = 1, int stepLength = gc::core::kStepLengthNatural)` and add `step.length = stepLength;` before the `SetStepCommand` push at `:112`. The clip is added afterwards, so its snapshot carries the length.
- New case: `story 21 QA gap: an export with an active step length is bit-exact against the live render and the length is audible in the file`.
- Build one natural fixture and one with a length whose cut lands past one 16th and inside the 24,000-frame source.
- For each file, assert `maxDiff == 0` against `renderLive`, reusing the loop at `:325-342`.
- Assert the two files are identical before the cut frame and differ after it.
- Do not touch the two golden cases.

**4. Budget-test fixture** (`tests/StepPresetTests.cpp:602, 607`)

- Current: `s.step = (i / gc::core::kPadsPerBank) % gc::core::kMinPatternLength;`. With `kMinPatternLength == 1` every record lands on step 0.
- New: `% gc::core::kMaxPatternLength`.
- Replace the comment at `:596` and `:607` with: "distinct (bank, pad, step) records; 32 steps x 16 pads per bank".
- The assertions do not change. The command counts records.

**5. Note-move selection** (`ui/Sequencer.cpp:822-831`)

A refusal produces no feed change, so the selection cannot be re-derived from the feed. The guard below is the only mechanism that needs no shell edit.

```cpp
case Drag::noteMove:
    if (value != dragStartValue)
    {
        // Story 24: follow the move only when the target key is free. An
        // occupied key is refused by the shell (no command), so the
        // selection stays on the source note.
        const bool targetFree = findNoteRecord (bank, dragTargetPad, dragTargetStep, value) == nullptr;
        listener.sequencerNoteMoved (bank, dragTargetPad, dragTargetStep, dragTargetNote, value);
        if (targetFree)
            selectedNote_ = value;
    }
    break;
```

- The listener call is unchanged, so the shell's refusal log is unchanged.
- **Residual.** A refusal by the engine that the fed records did not predict still moves the selection. The complete fix is a `bool`-returning `sequencerNoteMoved`. That touches six sites, including the Android shell, which cannot be compiled here. It is not recommended in this story.
- Test (`tests/SequencerTests.cpp`): `story 24: a note move onto an occupied key calls the listener once and leaves the selection on the source note`. Build on the existing move case at about `:700-738`. Add a second record on the target key and assert one `noteMoves` entry. Add a subcase showing a move to a free key still moves the selection.
- If `ui/Sequencer.h` has no readout for the selected note, add `[[nodiscard]] int selectedNote() const noexcept` beside the other test readouts.

### 2.2 Item 2: the card no longer covers the lanes (recommended layout)

**Recommendation: reflow the lane viewport and scroll the lanes, with the track-name column as the scroll handle.** This follows the Mixer's precedent, where an open drawer reduces the content viewport. The cards stay where they are, at the bottom.

This is the most invasive item and the owner's call is still open. Implement it as its own commit. If the owner prefers another layout, drop that commit. Nothing else in the story depends on it.

**Geometry today.** The lane stack starts at `headerH + rulerH = 68` and is `trackCount * 44` high (352 px at 8 tracks). `cardRect()` anchors each card at `height - cardH - 8`.

| Timeline height | Region card top | Lane viewport with region card open | Lanes fully visible | Max scroll | Export card overlap |
|---|---|---|---|---|---|
| 772 (Windows, 748x900 window) | 380 | 312 px | 7 | 40 | none |
| 667 (existing 401 px cover pin) | 275 | 207 px | 4 | 145 | 1 px |
| 656 (355 px cover) | 264 | 196 px | 4 | 156 | 12 px |
| 624 (Fold7 unfolded) | 232 | 164 px | 3 | 188 | 44 px (lane 8) |

- Heights are derived. Fold7: 800 - 48 - 72 - 48 - 8. Cover: JUCE 355.0 x 832 (recorded at `hands-check-fold7.md:353`) - 48 - 120 - 8. Windows: 900 - 120 - 8.
- The span card (144 px) does not overlap at any of these heights.
- Before the fix at 624, the region card covers lanes 5-8 completely.

**Changes in `ui/ArrangeTimeline.h`**

1. **`Geometry`** (after `:1124`): add the fields and helpers below. `lane()` at `:1146` and `laneBody()` at `:1158` use `laneY (index)` in place of `headerH + rulerH + index * laneH`.
   ```cpp
   int overlayTop = 0;    // the lowest open card's top (0 = none); the lane viewport ends here
   int laneScroll = 0;    // UI-transient vertical lane scroll, clamped to maxLaneScroll()
   static constexpr int laneStackTop() { return headerH + rulerH; }
   int laneStackHeight() const { return trackCount * laneH; }
   juce::Rectangle<int> laneViewport() const
   { return { 0, laneStackTop(), width, juce::jmax (0, (overlayTop > 0 ? overlayTop : height) - laneStackTop()) }; }
   int maxLaneScroll() const { return juce::jmax (0, laneStackHeight() - laneViewport().getHeight()); }
   int clampedLaneScroll (int s) const { return juce::jlimit (0, maxLaneScroll(), s); }
   int laneY (int index) const { return laneStackTop() + index * laneH - laneScroll; }
   ```
2. **`geometry()`** (`:1214`): set `overlayTop` from the visible cards (`regionCard.isVisible()`, `spanCard.isVisible()`, `exportOpen_`) and `laneScroll = clampedLaneScroll (laneScroll_)`.
3. **`laneAt()`** (`:1618`): return -1 when the position is outside `laneViewport()`.
4. **Scroll handle**: in `mouseDown`, after the card early-return at `:1267`, a press with `x < Geometry::nameW` inside the viewport starts `laneScrollDrag_` and returns.
   - `mouseDrag` sets `laneScroll_` from the vertical delta, clamped.
   - `mouseUp` clears the flag.
   - Add a `mouseWheelMove` override that scrolls vertically. Match the wheel sign to the Sequencer's note-axis handler.
   - No new all-caps label is painted.
5. **`ensureLaneVisible (int laneIndex)`**: the minimal scroll that brings the lane fully into the viewport, clamped. Call it in three places:
   - the region-tap path in `mouseUp` (`:1468-1474`);
   - `setFeed`, when `selectedRegionId` changes to a non-zero id;
   - `selectSpan`.
6. **`resized()`** (`:1241`): clamp `laneScroll_`. Closing a card then resets the scroll to 0.
7. **Test readout**: `[[nodiscard]] int laneScroll() const noexcept`.

**Changes in `ui/ArrangeTimeline.cpp`**

- Wrap the lane loop (`:69-216`) in `g.saveState()`, `g.reduceClipRegion (geo.laneViewport())` and `g.restoreState()`.
- End the playhead line (`:218-224`) at the viewport bottom.

**What does not change**

- The `Feed`, `Listener`, card classes and card rectangles.
- Both shells. Neither uses the lane geometry.
- Every gesture, command, refusal and limit.
- Lane heights (44 px) and the bar width, so nothing scrolls horizontally.

**Headless tests** (`tests/SessionTests.cpp`; the recorder and `makeSessionMouseEvent` already exist)

| Case | Assertions |
|---|---|
| `story 24: an open card reflows the lane viewport and the lane scroll clamps` | At 401x667, 355x656, 748x624 and 748x772 with 8 tracks: the viewport equals `[68, cardTop)`; `maxLaneScroll()` matches the table; at max scroll every lane's bottom is at or above the card top; lane height stays 44; `barToX(256) <= width`; with the card closed the max scroll is 0. |
| `story 24: the selected region's lane stays reachable while the region card is open (hands-check W91)` | At 748x624, a region on track 8 is tapped, then the feed selects it. Lane 8 lies fully inside the viewport. A drag on its right edge records one edit. |
| `story 24: the track-name column scrolls the lanes and a tap there places nothing` | A name-column drag changes and clamps `laneScroll()`; `placeIds` stays empty; a wheel event scrolls; with nothing to scroll, the drag is inert and places nothing. |
| `story 24: the Export card keeps lane 8 reachable on the Fold7 pane` | At 748x624 with Export open, the viewport bottom is 376 and the max scroll is 44. |
| `story 24: closing the card returns the lanes to the top` | Select, scroll, close; `laneScroll() == 0`. |

**What the tests cannot cover.** The paint clipping, the touch feel and the scroll's discoverability. This codebase has no paint seam. The owner legs in section 6 cover these.

**ui-framework and manual.** This is a UI-framework decision. Add it as checklist item 13 and extend the `ArrangeTimeline` inventory line:

> "While a region, span or Export card is open, the lanes end above the card and scroll vertically inside that viewport. The track-name column is the scroll handle (a drag, or the wheel on Windows). Opening a region or span card scrolls its track into view. Placing a clip is a tap on the lane body, never on the name cell (UI-framework decision <DATE>, story 24)."

## 3. B. A9 verification-gap decision record

**Nothing below was executed in this story.** Each row records a disposition and the evidence that already exists. The table is a proposal until the owner confirms it. The implementer writes it into the retro addendum marked "owner to confirm". Any waiver the owner does not confirm becomes an OPEN ledger entry.

| Gap | Evidence on record | Disposition |
|---|---|---|
| Microphone take (CAP-3; F25-F30) | F25-F30 are B (blocked, no quiet room). The run sheet lists them PENDING. The core path is covered headlessly and by smoke. | **OPEN.** Not waived. It is the only clause with no device evidence of the whole flow. |
| 500-file import (CAP-2) | Nothing measured. The clause has no time bound. | **Functional half closed headlessly** (optional test below). Time stays unmeasured. |
| Audition <= 200 ms | Nothing measured. By-ear use only. | **Waived for v1**, as unmeasured and by-ear accepted. |
| Cold start <= 6 s, project load <= 5 s | Nothing measured. The clause is in `epic-1.md:48`, not in SPEC. | **Waived for v1**, as unmeasured. |
| 30 min at 50 % voice budget | Story 19 ran 120 s at a peak of 10/64. F98 has a duration caveat. F123 is 10 min 37 s on Bluetooth. | **Waived for v1**, as unmeasured. Ledger OPEN. |
| Counted 16-touch run | `EngineTests.cpp:1509` proves 16 distinct concurrent hits in core. F31 passed but was not counted. | **Waived for v1** on the core evidence. Depends on Q-b. |
| 3-minute live capture (CAP-10) | Tests cover a few bars. | **OPEN** owner leg. |
| By-touch scenario from empty | The individual panes passed in both hands-check lists. | **Waived for v1** (owner-accepted 2026-12-13). |
| Picked-path export and stems | W92-W94 and F101-F103 are P. | **CLOSED.** Record the correction. |
| A6 keyguard | No PIN supplied. | **Waived for v1.** Optional re-run. |
| Buffer-grant ratification | The stamp and the proposal. | **CLOSED by A8a.** |

**The 500-file import test is optional.** It is cheap headlessly as a functional test, using the importer idiom of `LibraryTests.cpp:202`. Five hundred distinct synthetic WAVs should land as 500 blobs and 500 index entries with their metadata, and a second pass should add nothing. There is no wall-clock assertion. Skip it if the loop is not fast under `MemoryFs`.

**Where the record lives**

- **Retro doc.** Append `## Addendum - A8/A9 close-out record (<DATE>)` at the end of `epic-1-retro-2026-12-21.md`. It holds the table above, the corrections from section 0, and the status of each action item. Do not rewrite the existing findings or table.
- **`sprint-status.yaml`.** Items 8 and 9 become `status: done`, each with a one-line comment. Items 10-14 stay `open`.
- **`stories/19-...md`.** Update the task boxes with the true outcome (A8f-5). Add one dated note under the 2026-12-13 stamp pointing to the addendum.
- **`deferred-work.md`.** Append one A9 entry that lists each waived clause as "unmeasured, waived for v1" and each OPEN clause by name.
- **`HANDOFF.md`.** One bullet in the new RESUME HERE block.
- **`SPEC.md`.** Unchanged by waivers. A waiver is an acceptance decision, not a contract change. Re-scoping a clause is Q-b.

## 4. Manual impact summary

| Change | Manual edit |
|---|---|
| 2.1 item 5 (selection stays after a refused note move) | Chapter 4, "The NOTE lane". Append to the paragraph at `:156`: "If the target key already holds a note at that step, the move is refused and the selection stays on the original note." |
| 2.2 lane viewport and scroll handle | Chapter 8, "Lanes, spans and regions". Add a paragraph after `:300`: "While a region, span or export card is open, the lanes end above the card. Drag a track's name cell up or down to scroll the lanes; on Windows the mouse wheel scrolls them too. Opening a region or span card brings its track into view. Tap the lane body, not the name cell, to place the selected clip." |
| 2.2 (alternative) | If 2.2 is dropped, no edit. |
| Everything else | None. No label, gesture, default, range or text changes, and the generator check still runs. |

All additions are ASCII. There are no tables or code blocks inside the manual.

## 5. Files

| File | Change |
|---|---|
| `ui/Sequencer.cpp` | 2.1 item 5 |
| `ui/Sequencer.h` | Optional `selectedNote()` readout |
| `ui/ArrangeTimeline.h`, `ui/ArrangeTimeline.cpp` | 2.2 (conditional) |
| `tests/EngineTests.cpp` | 3a |
| `tests/ExportTests.cpp` | 3b |
| `tests/StepPresetTests.cpp` | Item 4 |
| `tests/SequencerTests.cpp` | Item 5 case |
| `tests/SessionTests.cpp` | 2.2 cases |
| `tests/LibraryTests.cpp` | Optional 500-file case |
| `docs/manual/GridController-User-Manual.md` | Section 4 |
| `specs/.../.memlog.md` | M1-M7, plus the Q-a/Q-b/Q-c questions |
| `SPEC.md`, `capability-scope.md`, `platform-targets.md` | Re-derived only |
| `architecture/.../ARCHITECTURE-SPINE.md` and its `.memlog.md` | A8a-4 |
| `specs/.../ui-framework.md` | A8c, plus item 13 |
| `planning-artifacts/epics/epic-1.md` | A8a-5, A8e, the Status block, and a new "Story 1.24" section after `:378` |
| `implementation-artifacts/epic-1-context.md:49` | A8a-5 |
| `specs/.../stories/17, 18, 19, 20, 21` | A8f and B |
| `specs/.../stories/24-epic-1-closeout.md` | New. Story 24, frontmatter modelled on story 23 (`type: 'feature'`, `route: 'dispatch'`, `baseline_commit` c78ee08). |
| `specs/.../stories.yaml` | Append id "24" |
| `implementation-artifacts/sprint-status.yaml` | See D |
| `implementation-artifacts/deferred-work.md` | Append at the end only |
| `implementation-artifacts/epic-1-retro-2026-12-21.md` | Addendum |
| `hands-checks/hands-check-windows.md:505`, `hands-check-fold7.md:348` | "the third cell" becomes "the fourth cell" |
| `hands-checks/hands-check-windows.md`, `hands-check-fold7.md` | New rows W137-W139 and F153-F154 |
| `_bmad-output/README.md` | `:9`, `:34`, and "Status at a glance" (`:49-62`, which lacks story 23) |
| `_bmad-output/HANDOFF.md` | New RESUME HERE block after `:194` |

**Ledger entries to append**

- Steppers FIXED (`57c250d`).
- QA gap (c) already pinned.
- QA gaps (a) and (b) FIXED by tests.
- Note-move residual FIXED for the occupied-key case. The engine-side residual stays open.
- F151 wording corrected.
- Orphan index entry: owner data check.
- The overlay: FIXED or still OPEN with the recommended layout.
- The mockup refresh: OPEN.
- The A9 entry.
- The two corrections from section 0.

## 6. Gate, owner legs and bookkeeping

**Gate**

1. Close the Windows client.
2. Run `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`. Higher levels cause MSVC ICEs on this machine.
3. Expected suites: `gc_core_tests`, `gc_ui_tests` and `manual_source_check`.
4. Baseline at HEAD per HANDOFF is core 362 / 556,611 and UI 162 / 6,901. Confirm it with a clean run before the first edit.
5. Expected additions: core +2 or +3, UI +1 or +6.
6. The golden `affb3e0eddf2a747` and both export goldens (`0x87a86aeb5a008909`, `0x1e4528859f1d50fa`) must not change.
7. Do not run `build-fold7.bat`. The Android compile check is owed at the next Fold7 session. The Android shell has no edit in this plan unless the optional bool-listener variant is chosen.

**Owner legs**

| Row | Content |
|---|---|
| W53 (still open from A1) | Move a note by mouse on the new build. |
| W137 | Eight tracks. Select a region on track 8. The card opens, lane 8 is visible above it, and its edge drag resizes it. |
| W138 | Drag the track-name cells to scroll. The wheel scrolls. A tap on a name cell places nothing. |
| W139 | Drag a note onto an occupied key. The selection stays on the source. |
| F153 | W137 and W138 by touch, unfolded and on the cover. |
| F154 | Open the acceptance project. The relink must read 47 resolved and 0 missing. Otherwise re-import the source for hash `07f65817...`. |
| F25-F30 | Still OPEN. They need a quiet room. |

**Bookkeeping**

- **Story id.** 24, slug `24-epic-1-closeout`, sprint key `1-24-epic-1-closeout`.
- **Status.** `in-progress` during the work, then `review` while W137-W139 and F153-F154 are open. The owner stamps `done`. This follows the retro's own lesson about done stamps.
- **`sprint-status.yaml`.**
  - Line 4: ids now run to 24.
  - Line 8: `last_updated`.
  - Line 15: `epic-1: done`.
  - Line 41: add story 24.
  - Items 8 and 9: `done`.
- **`epic-1.md` Status block.** "Done: 1-23" becomes "1-24". "In review" is none only after the stamp.
- **`deferred-work.md`.** Append only.

## 7. Order of work

Do each step as its own commit, smallest and safest first. Steps 1-4 have no dependencies on each other. Step 7 depends on step 5 and the memlog appends.

1. Ledger closures and the F151 wording. No code.
2. Test-only: items 4, 3a and 3b, then the optional 500-file case. Run the gate.
3. Item 5 with its manual sentence. Run the gate.
4. Memlog appends M1-M3 and M5, then the `bmad-spec` re-derive. Check the derived text.
5. Direct doc edits: spine, ui-framework, epic-1, the story files, README.
6. The 2.2 commit, if the owner nods, with its tests, manual paragraph and memlog M6. Run the gate.
7. The A9 record: retro addendum, story 19, ledger, sprint-status.
8. The story 24 file, `stories.yaml`, `epic-1.md`, HANDOFF.

## 8. Residuals and risks

- **Owner calls.** The 2.2 layout, Q-a, Q-b and Q-c. Confirming the A9 table is also an owner call.
- **Android.** The shell is not compiled here. That is safe while no shell file changes.
- **Paint.** The lane clipping and the scroll feel are verified by reading and by the owner legs only.
- **Round-trip latency and the output-buffer chrome cell.** Both stay open (A14).
- **Note moves refused by the engine.** The selection still moves in that case.
- **AD-13 log string.** The adapters' "outside the 128-256 frame budget" log line keeps its wording. It is truthful about the request. Reword it only when A14 lands.
- **`engine_tests` on ARM64.** Not re-run. No engine code changes, so the risk is low.

## 9. Acceptance criteria

1. Memlog M1-M3 and M5 exist. SPEC.md and its companions are re-derived and carry the meanings in section 1. SPEC.md was not hand-edited.
2. AD-13 in the spine, `epic-1.md`, and the story files 17, 18, 20 and 21 no longer carry the stale text listed in section 1.
3. The retro addendum holds the A9 table with an evidence line per row. Nothing is recorded as executed that was not. Sprint-status items 8 and 9 are `done`, and item 15 reads `epic-1: done`.
4. New tests exist and pass for a press during the count-in and an export with an active length. The budget fixture is fixed. A refused note move onto an occupied key leaves the selection on the source note.
5. If 2.2 lands: the lane viewport tests pass at all four sizes. Nothing scrolls horizontally. The manual and ui-framework carry the change.
6. The gate is green with the golden and both export goldens unchanged.
7. The ledger has closure entries for every item this story touched, appended at the end.
8. Story 24 exists in the story folder, `stories.yaml`, `sprint-status.yaml` and `epic-1.md`. HANDOFF has a RESUME HERE block with the real gate numbers.
9. Open items are stated in the story file: W53, W137-W139, F153-F154, F25-F30, Q-a, Q-b and Q-c.

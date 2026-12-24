# Story 25 series - Structural hardening: implementation blueprint (A10-A14)

- Date: 2026-12-24. Planning pass over `main` at `bcb1034` (clean tree).
- Scope: the five open Epic 1 retro action items A10, A11, A12, A13, A14
  (`epic-1-retro-2026-12-21.md` action table; `sprint-status.yaml` items
  `epic-1-retro-item-10..14`, all `open`).
- Out of scope (not blocked on, not answered here): Q-a, Q-b, Q-c, the A9
  waiver confirmation, the 2.2 layout confirmation (F153), owner legs W53,
  W137-W139, F153-F154, F25-F30.
- Status of this document: a plan. No code, test, doc, story file,
  `stories.yaml` or `sprint-status.yaml` was edited while it was written.

---

## 0. Verified facts and corrections

Measured on 2026-12-24 at `bcb1034`. "phys" = physical lines, "nb" = non-blank
lines. The retro's sizes (F12, F8) were non-blank counts at `6d7b056`; several
files have grown since (A1-A7 fixes, stories 23-24).

### 0.1 Sizes

| File | phys | nb | Retro said | Note |
|---|---|---|---|---|
| `core/undo/DocCommands.h` | 6,052 | 5,741 | 5,871 phys / 1,587-line factory | 30 command classes (retro: 29; `SetStepNoteCommand` arrived with the A1 fix) |
| factory `makeCommandPairFromRecord` | 4424-6051 (1,628 lines) | | 4283-5869 | 25 top-level `if (op == ...)` branches, 31 op strings |
| `core/engine/Engine.cpp` | 5,141 | 4,853 | 5,133 | `applyCommand` = 731-1479 (749 lines), 29 `CommandKind` cases (matches the retro) |
| `core/engine/Engine.h` | 908 | 865 | 908 | |
| `shells/windows/main.cpp` | 7,646 | 7,202 | 7,102 nb | `class UiSession` starts at 2559; parser found 173 methods |
| `shells/android/SpikeUi.cpp` | 7,408 | 6,967 | 6,850 nb | `class PadSession` starts at 1410; parser found 205 methods |
| `ui/MainView.cpp` | 300 | 280 | | the whole strip is painted at 41-236 |
| `ui/MainView.h` | 823 | 772 | | `TransportState` 126-158; strip geometry 713-795 |

### 0.2 `DocCommands.h` layout (line ranges at HEAD)

| Lines | Contents |
|---|---|
| 15-25 | anonymous namespace: `kMinTempoMilliBpm` (1), `kMinLevelPercent`/`kMaxLevelPercent` (0/1000), `kMinPan`/`kMaxPan` (-100/100) |
| 30 | `kHistoryRecordLenientVersion` = 6 |
| 42-82, 92-133 | `SetTempoCommand`, `SetCaptureTierCommand` |
| 151-326, 337-464, 473-516, 518-561, 928-1170 | `SetStepCommand`, `SetStepNoteCommand`, `SetPatternLengthCommand`, `SetSwingCommand`, `ApplyStepPresetCommand` |
| 570-622, 624-676, 689-905, 1183-1302 | `SetCountInBarsCommand`, `SetQuantiseStrengthCommand`, `CommitTakeCommand`, `QuantiseCommand` |
| 1304-1359, 1373-1474, 1476-1523, 1525-1619 | `SetTrackMixerCommand`, `SetInsertCommand`, `SetMasterMixerCommand`, `SetSendCommand` |
| 1638-1711 | canonical insert helpers (`insertClipCanonical`, `insertSpanCanonical`, `insertRegionCanonical`), `nextRegionAutoName`, `regionSourceFramesAtProjectRate`, `regionLengthBarsForSource` |
| 1713-1764 + apply 1897-2048, 1766-1895 | `AddTrackCommand`, `RemoveTrackCommand` |
| 2070-2078, 2080-2173 + apply 2327-2478, 2175-2325 | `ProgramPatch`, `AddAssetCommand`, `RemoveAssetCommand` |
| 2499-2787 | `SetPadProgramCommand` |
| 2800-2845 + apply 3018-3164, 2847-2919, 2921-3015, 3165-3318, 3326-3454, 3461-3590 | `AddClipCommand`, `SetClipCommand`, `RemoveClipCommand`, `LoadClipCommand`, `CommitArrangementCommand`, `SetSpanCommand` |
| 3605-3952 | `RemoveRegionCommand` forward decl, `AddRegionCommand` (+ apply 3865-3952), `SetRegionCommand`, `RemoveRegionCommand` |
| 3971-4403 | `ImportPadKitCommand` |
| 4418-4422, 4424-6051 | `struct CommandPair`, the factory |

Factory op strings (31): `setTempo setCaptureTier setTrackMixer addTrack
removeTrack setInsert setMasterMixer setSend addAsset removeAsset
setPadProgram setStep setStepNote setPatternLength setSwing setCountInBars
setQuantiseStrength commitTake quantise importPadKit setPadAssignment addClip
removeClip setClip loadClip commitArrangement setSpan addRegion removeRegion
setRegion applyStepPreset`. Each appears in exactly ONE top-level branch (six
branches serve two ops through a nested `if (op == "remove...")` at 4661, 5019,
5791, 5973). `setPadAssignment` is a legacy op that rebuilds a
`SetPadProgramCommand` (5723-5738); there is no `SetPadAssignmentCommand` class
anywhere in `core/` (grep 2026-12-24). The terminal refusal is
`"unknown undo op '" + op + "' in the persisted history"` (6048).

Every external user goes through two symbols only: `undo::CommandPair` and
`undo::makeCommandPairFromRecord` (`core/undo/UndoStack.h:225-226`;
`tests/ProjectTests.cpp`, `LibraryTests.cpp`, `StepLengthTests.cpp`,
`StepPresetTests.cpp`). Include paths in use: `"undo/DocCommands.h"` (both
shells, `EngineOnDeviceTests.cpp`, `AcceptanceScenario.h`, six test TUs) and
`"undo/UndoStack.h"` (which includes `DocCommands.h` at line 12).

### 0.3 Constants (correction to the retro's F13)

- `kMinPan`/`kMaxPan` ALREADY exist in `core/Constants.h:115-116` with the same
  values. `DocCommands.h:23-24` shadow them; this is a deletion, not a move.
- `kMinLevel`/`kMaxLevel` (0/1000) already exist at `Constants.h:112-113` under
  a different name than DocCommands' `kMinLevelPercent`/`kMaxLevelPercent`.
- `kMinTempoMilliBpm` = 1 has no `Constants.h` home; `Constants.h:318` refers to
  it in a comment. Do NOT confuse it with `kTempoControlMinMilliBpm` (20000,
  the UI reach, `Constants.h:366`).
- Nothing outside `DocCommands.h` uses any of the five names (grep).

### 0.4 `divFloor` and the step comparator

- `divFloor` has three bodies: `core/engine/Transport.cpp:13` (free `constexpr`),
  `core/seq/Sequencer.cpp:12` (free `constexpr`, documented for the
  non-negative domain), `DocCommands.h:1291` (private static member of
  `QuantiseCommand`, sign-aware). The three bodies were not diffed in this
  planning pass; see task 26.1.
- The canonical `(step, bank, pad, note)` comparator is copy-pasted at four
  sites in `core/`: `DocCommands.h:1002`, `:1042`, `:3220` and
  `core/seq/StepPresets.cpp:110` (the retro said "four command sites" - it is
  three in DocCommands plus one in StepPresets). The same lambda is also in
  both shells: `main.cpp:3617`, `:3698` and their Android twins.

### 0.5 Raw hex colours in `ui/` (F13), current lines

| Literal | Sites | Equal token |
|---|---|---|
| `0xffff6f61` | `LibraryPane.cpp:659,669,728,850,865,884`; `Mixer.cpp:43,51`; `ProgramEditor.cpp:148,310`; `SampleEditor.cpp:73,132` | `Pad::dangerRefusal` (`ui/AssignPane.h:27`, same value) |
| `0xff101418` | `ArrangeTimeline.cpp:98,143,155,191` | `Pad::background` (`AssignPane.h:13`) |
| `0x80ffb454`, `0x40ffb454` | `ProgramEditor.cpp:220,433` | `juce::Colour (Pad::tierActive).withAlpha ((juce::uint8) 0x80/0x40)` - `withAlpha (uint8)` replaces the alpha byte, so the ARGB is bit-identical |
| `0x1fffb454` | `LibraryPane.cpp:25`; `ui/SessionGrid.h:76` | same, `0x1f` |

(The retro's line numbers for `LibraryPane.cpp` and `ArrangeTimeline.cpp` are
stale by 18-22 lines.) All replacements are value-identical, so they belong in
A11's "no visible change" rule. The token definitions in `AssignPane.h:13-40`
are themselves the token source and stay.

### 0.6 Shell twins (re-measured at HEAD)

Method: brace-matched bodies of the two session classes, comments and string
literals masked, whitespace collapsed, class names normalised
(`UiSession` = `PadSession`), `difflib` ratio per same-signature pair.

- 162 same-signature pairs. **134 have identical normalised bodies** (2,502
  Windows lines / 2,439 Android lines). 28 differ: 12 at ratio >= 0.95, 6 at
  0.80-0.95, 4 at 0.50-0.80, 6 below 0.50.
- The retro's "38 % / 152 pairs at >= 0.80" is consistent (152 = 134 + 18).
- Largest identical pairs: `sequencerPresetChosen` 95/94 (`main.cpp:3539-3633`
  / `SpikeUi.cpp:2637-2730`), `tickCapture` 49/49, `libraryResetConfirmed`
  73/67, `onPackAnalyzed` 73/65, `pushLibraryFeeds` 70/70, `completeArrangeFeed`
  62/60, `prewarmRegionCaches` 55/52, `reseedStaleProgramMirrors` 45/45,
  `resyncMirrorsFromFeed` 47/40, `refusalTextFor` 38/38, `servicePresetVerdict`
  40/40, `planPreset` 42/42, `serviceResetVerdict` 31/29.
- Already fixed since the retro (corrections to F10): both `showResetResult`
  bodies are identical and both go through `pushImportFeedToPane (makeResetFeed
  (...))` (`main.cpp:4454-4457`, `SpikeUi.cpp:3464-3467`);
  `resyncMirrorsFromFeed`, `reseedStaleProgramMirrors` and `refusalTextFor`
  are identical pairs today (A4 done).
- Platform-legit differences (the ones a parity check must allow-list):
  pickers (`beginImport`, `importThreadRun`, the SAF/JNI glue), export start
  (`startExport` vs `startExportTo`/`startMixExport`/`startStemExport`),
  bootstrap (`setup` 226/213 at 0.785), pad hit paths (`padGridPlayHit`,
  `padGridNoteHit` - the Android input-latency anchor differs), clip edit
  commits (Windows has three 20-line bodies, Android routes them through
  `sessionClipEditCommit`), `MainWindow`, the Android acceptance harness
  (`acceptance*`, ~590 lines Android-only).
- The tick bodies were NOT compared by this scan: Windows `TickTimer::
  timerCallback` is `main.cpp:6651-6912` (262 lines); the Android twin is the
  nested `PadSession::TickTimer::timerCallback` at `SpikeUi.cpp:4980-5229`
  (~250 lines). The retro measured them at 95.5 % raw similarity.

### 0.7 Chrome today (`ui/MainView.cpp`, `ui/MainView.h`)

- `transportH` = 72, `tabBarH` = 48, `drawerH` = 48, `warningH` = 26,
  `tempoWideMinWidth` = 596, `kTransportStripButtonWidth` = 48
  (`MainView.h:769-795`, `Constants.h:352`).
- Button cells: the strip minus a 296 px right reserve, 48 px each,
  `reduced (2, 4)` -> **44 x 64 px** at every width (`MainView.h:713-734`).
- Wide (>= 596 px), data block = strip width - 296 - 104 - 16:
  - line 1: position (110 px) | rate (90 px) | the literal `"Master"`
    right-aligned (`MainView.cpp:191`, `:218`).
  - line 2: `N/64 voices` (110) | `touch x.xms` or `BT route` (110) | REC phase
    (120) | notice or refusal text (whatever is left).
- Compact (< 596 px): only `mm:ss` in a 24 px band above a 44 px tempo cell,
  both in the 55 px left of the buttons (`MainView.cpp:203-211`,
  `MainView.h:773-781`). Rate, voices, latency, output, phase, refusal and
  notice are not painted at all.
- `TransportState` (`MainView.h:126-158`) has no route, buffer or save field.
  `setTransportState` compares every field and skips the repaint when equal
  (`MainView.h:210-222`) - any new field MUST join that comparison.

**Finding V1 (computed, not yet pinned - verify first).** At 748 px (the Fold7
unfolded and the Windows test bed) the data block is 748 - 296 - 104 - 16 =
332 px wide. Line 2 hands 110 + 110 + 120 = 340 px to three cells before the
notice/refusal slot, so that slot is **0 px**. By the formula, no refusal
reason and no `noticeText` (including the "Already assigned" notice) can be
visible at 748 px, and none is painted on the cover. No headless test covers
notice or refusal geometry (grep of `tests/*.cpp` for `noticeText`/
`refusalText`: no hits). This contradicts the F145 "P" for the amber notice and
must be settled by a headless measurement (task 28.1) before the layout is
final. It is a pre-existing gap, but it sits in the strip story 28 reworks.

### 0.8 What the shells know for the three A14 cells

- **Route.** `io::OutputRouteChange { route, deviceName, changed, reason }`
  (`core/io/IOutputRouteSource.h:27-33`). Both adapters fill `deviceName`
  (Windows: the endpoint friendly name, `WasapiOutputRouteSource.cpp:89`;
  Android: `MainActivity.describeOutputRoute`, `AaudioOutputRouteSource.cpp`)
  and set `changed = true` on the first poll. The shells' `applyOutputRoute`
  (`main.cpp:5105-5124`, `SpikeUi.cpp:4392-4410`, identical) returns early when
  `! change.changed` and **discards `deviceName`** - a two-line addition in
  each shell stores the last route and name.
- **Buffer.** `io::AudioStreamInfo { exclusiveMode, sampleRate, bufferFrames,
  outputChannels, modeReason }` (`core/io/IAudioIoPort.h:26-33`) via
  `audioPort->currentInfo()`; the shells already call it at every tick
  (`currentRateHz`, `main.cpp:7110-7116`). `bufferFrames` is the granted device
  buffer (3840 on the test bed, 1536 on the Fold7). The port has NO
  device-reported output latency, so the only honest number is one buffer:
  `bufferFrames / sampleRate` (80.0 ms / 32.0 ms). It must not be labelled
  "latency".
- **Save state.** `ProjectController::hasUnsavedChanges()` exists
  (`ProjectController.h:103`) and is unused by both shells. It reads
  `undo_.revision()`, which is a plain non-atomic computation
  (`UndoStack.h:102-105`), while the engine thread mutates the stack - so the
  message thread must not call it directly. The engine frame already carries
  the same number safely: `feed.docRevision = controller_.undo().revision()`
  (`Engine.cpp:2656`, `Telemetry.h:217`). The controller keeps
  `revisionAtLastWrite_` (`ProjectController.cpp:128,202,336,473`) but does not
  record whether the last write was an autosave or whether an autosave file is
  on disk. One small read-only accessor is needed (2.4).

### 0.9 Android compile gate (verified by the orchestrator, 2026-12-24)

`build-fold7.bat` with no argument runs `gradlew assembleDebug` only (the
`install` branch is the only one that calls adb; `build-fold7.bat:22-37`).
Verified on this machine with no device attached: BUILD SUCCESSFUL in 23 s, APK
at `shells/android/app/build/outputs/apk/debug/app-debug.apk`. So:

- **Windows gate** (every commit): `build-windows.bat test` with
  `CMAKE_BUILD_PARALLEL_LEVEL=2` - `gc_core_tests`, `gc_ui_tests`,
  `manual_source_check`; golden `affb3e0eddf2a747` and both export goldens
  `0x87a86aeb5a008909` / `0x1e4528859f1d50fa` unchanged.
- **Android compile gate** (every commit that touches `ui/`, `core/` or
  `shells/`): `build-fold7.bat` (assembleDebug, no device). This compiles
  `SpikeUi.cpp`, the adapters and the JNI glue against the same `gc_core` and
  `gc_ui` (`shells/android/CMakeLists.txt:45-48,135-137`). It does NOT run.
- **Owner legs** (device-only, stay OPEN): install, touch, fold, audio, adb
  runs, the ARM64 `engine_tests` golden re-run.

### 0.10 Conventions confirmed

- Process rules live in `_bmad-output/README.md` "## Rules" (line 38). The
  spec's binding UI contract is `ui-framework.md` (section 3 inventory lines
  54-67, section 4 honesty rules 69-75, section 5 checklist 77-93); it is
  edited directly, with a memlog entry recording each decision (story 24
  precedent). `SPEC.md` is never hand-edited.
- Story file format: frontmatter (`title`, `type`, `created`, `status`,
  `route`, `baseline_commit`, `review_loop_iteration`, `context`), then
  `## Intent (frozen)`, `## Decisions (frozen)`, `## Scope`, `## Acceptance
  criteria`, `## Implementation Notes`, `## Verification`, `## Review Triage
  Log` (`stories/24-epic-1-closeout.md:1-211`). A filled triage log looks like
  `stories/21-recorded-note-length.md:195-219` (dated entry, head, one bullet
  per finding with severity and disposition, then the gate re-run line).
  Story 24's log is still "(placeholder - to be completed by the review pass)"
  (`stories/24-epic-1-closeout.md:208-210`).
- Hands-check rows are bullets: `- **W137** - <steps>. <expected>.` under a
  dated "Run on the next ... build" paragraph. Next free ids: **W140**
  (Windows, max W139) and **F155** (Fold7, max F154).
- Manual master: 15 chapters; chapter and section headings are listed in
  section 3. The generator treats a `ui/` string literal as a control label
  when every character is in `LABEL_CHARS` (upper-case, digits, space and a few
  marks) and it contains two adjacent capitals (`scripts/generate_manual.py:64`,
  106-115); such a literal must appear verbatim in the master. Mixed-case
  literals (`buf 80.0ms`) are not labels.
- The last spec memlog entries are the story-24 self-validate events (134);
  the next append is 135. Architecture memlog: last entry 58.

---

## 1. Story split proposal

**Four stories, not five and not one umbrella.** A12 and A13 merge because
both are process gates of the same kind and owner; the other three stay
separate because they have different change classes (core-only, shell/ui-only,
user-facing) and different push-guard and manual needs.

| Story | Title | Retro items | Commits | Depends on |
|---|---|---|---|---|
| 25 | Process gates: three-lens review and shell-twin parity | A12, A13 | 2 (25.1 parity check, 25.2 review gate + session-log rule) | none |
| 26 | God-file split: `DocCommands` by domain and `Engine::applyCommand` handlers | A11 | 5 (26.1-26.5) | 25 (so it is reviewed under the restored gate) |
| 27 | Shared shell orchestration in `ui/` | A10 | 6 required slices + 1 optional (27-A..27-G) | 25 (ratchets the parity ceiling), 26 (smaller diffs) |
| 28 | Chrome honesty cells | A14 (+ the story-24 note-move refusal, conditional) | 3-4 (28.0 spike, 28.1 save-state accessor, 28.2 chrome + manual, 28.3 note-move refusal) | 27 (the chrome assembly is shared), and an owner layout call |

Order: 25 -> 26 -> 27 -> 28.

Rationale:

1. **25 first.** The review gate has to exist before the stories it gates, and
   the parity check has to record its baseline before A10 deletes the twins.
   A12 and A13 share one finding class (F8/F9/F20: drift and thinning review),
   are docs-plus-one-script, and have one owner. A fifth story file for ten
   lines of process text would be bookkeeping without content.
2. **26 before 27.** The split is mechanical and shrinks the two files that 27
   and 28 edit, which makes those diffs and their reviews cleaner. No
   dependency in the other direction.
3. **27 before 28.** The new chrome cells are assembled from data the shells
   already hold; with 27's shared helpers in place the assembly is written
   once instead of as a new twin.
4. **28 last.** It is the only user-facing story, the only one that changes the
   manual, and the only one that needs an owner layout decision. Request that
   decision at the start of the session; 25-27 do not wait for it.
5. **Why not one umbrella story 25.** One frozen-intent block would have to
   cover a pure refactor, a process change and a user-facing chrome change;
   `[no-manual]` would then apply to some commits of a story whose other
   commits change the manual; and a single review would range over
   `core/undo`, both shells and the strip. Four intent blocks give four small
   reviews, which is what A12 asks for.

Each story: one file in `_bmad-output/specs/spec-grid-controller/stories/`
(`25-process-gates.md`, `26-god-file-split.md`,
`27-shared-shell-orchestration.md`, `28-chrome-honesty-cells.md`), one entry
each in `stories.yaml`, `sprint-status.yaml` (`1-25-...` .. `1-28-...`) and
`epic-1.md`. `sprint-status.yaml` action items 10-14 move to `done` only when
their story is stamped `done`.

Hard constraints carried into every story: container stays v12; no
user-facing change in 25-27; MSVC `/W4 /WX` clean; `deferred-work.md` appended
at the end only; the manual master is the only authored manual source.

---

## 2. Per-story file-by-file plan

### Story 25 - Process gates (A12 + A13)

#### 25.1 Shell-twin parity check (commit `test(shell): add shell-twin parity check [no-manual]`)

**New `scripts/shell_twin_parity.py`** (Python 3 stdlib, the
`generate_manual.py` pattern; the throwaway scanner used for section 0.6 is
the prototype).

- Arguments: `--windows shells/windows/main.cpp --android
  shells/android/SpikeUi.cpp [--verbose]`. Exit 0 = pass, 1 = fail, 2 = the
  parser could not find the shells' session classes (a fail-closed sanity
  check, so a regex regression cannot pass silently).
- What it parses: every method body of `class UiSession` and `class
  PadSession` plus their nested timer classes. It masks comments, string and
  character literals, brace-matches each body, and keys each function by
  `Class::name (normalised parameters)` with the two session class names
  mapped to one token.
- What it compares, per same-key pair:
  1. **Drift (the A4-class defect catcher).** If the normalised bodies are not
     identical, the pair's key MUST be in `INTENTIONAL_DIFFERENCES` with a
     reason. Otherwise: FAIL, printing a unified diff of the two bodies.
  2. **Duplication ratchet (the "new logic goes into `ui/`" rule).** The
     Windows-side line count of all identical pairs MUST be <=
     `RATCHET_MAX_IDENTICAL_LINES`. Otherwise: FAIL, naming the new or grown
     identical pairs. The constant starts at the measured baseline (2,502) and
     is lowered in the same commit that extracts a twin.
  3. **No re-forking.** No key listed in `EXTRACTED_TO_UI` may be defined in
     either shell. The list starts empty and grows one entry per extracted
     helper in story 27.
- Policy lives at the top of the script as module constants (the
  `NON_MANUAL_UI_LITERALS` precedent), each `INTENTIONAL_DIFFERENCES` entry
  with a one-line reason. Initial content: the 28 non-identical pairs from
  section 0.6. Legit ones (pickers, export start, bootstrap, pad-hit anchors,
  `MainWindow`, the Android acceptance harness) get their reason. Suspicious
  ones get a reason that says so and become candidates for 27:
  `currentRateHz` (0.784), `libraryAuditionSet` (0.952), `endImportFlow`
  (0.927), `tickExport` (0.995), `onPackCommitted` (0.997),
  `programEditorParamCommit` (0.975), `programEditorAudition` (0.791),
  `programEditorKeyAudition` (0.842), `sessionSlotTapped` (0.981),
  `libraryAssignToTrackChosen` (0.974), `arrangeRegionRemove` (0.970),
  `captureStampForEvent` (0.954), `arrangeExportCancelled` (0.954),
  `libraryImportCancelled` (0.831).
- Sanity floor: `MIN_SHARED_PAIRS` (start 150). It is lowered with the
  ratchet when extraction removes pairs.
- **Interaction with A10, decided:** the check is written to police what
  REMAINS. Rule 1 is independent of how many twins exist. Rule 2 only ever
  goes down. Rule 3 is the memory of what was extracted. So story 27 never
  has to weaken the check; every 27 slice either lowers the ceiling or adds an
  `EXTRACTED_TO_UI` entry.
- **Known limit (state it in the script's docstring):** the scan is textual.
  A twin renamed on one side only is invisible to rule 1; rule 2 still counts
  it. The tick bodies are compared as `TickTimer::timerCallback` pairs and
  will need an allow-list entry (they differ by platform glue) until 27-G.
- `--verbose` prints the table from section 0.6 (ratio, key, lines, ranges).

**`tests/CMakeLists.txt`**: add

```cmake
add_test (NAME shell_twin_parity_check
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/scripts/shell_twin_parity.py"
            --windows "${PROJECT_SOURCE_DIR}/shells/windows/main.cpp"
            --android "${PROJECT_SOURCE_DIR}/shells/android/SpikeUi.cpp")
```

`manual_source_check` already proves `Python3_EXECUTABLE` is configured in
this directory. The check reads sources only (no build dependency), runs in a
few seconds, and makes ctest 4 tests. It does not touch `ui/`, `core/` or
`shells/`, so the push guard is not involved; keep `[no-manual]` anyway for
uniformity.

**Self-test of the checker:** `scripts/shell_twin_parity.py --self-test`
runs the parser over three small embedded snippets (identical pair, drifting
pair, missing class) and asserts pass / fail / exit 2. Wired as a second
ctest argument set is unnecessary; `shell_twin_parity_check` invokes the real
run, and the self-test is run by hand when the parser is edited (recorded in
the script docstring).

#### 25.2 Three-lens review gate and session-log rule (commit `docs(process): restore the three-lens review gate [no-manual]`)

- **`_bmad-output/README.md`**, "## Rules": two new bullets.
  - **Review gate.** Before any story is stamped `done` - including small,
    UI-only and post-v1 stories - run the three-lens review (blind, edge-case,
    verification-gap; the `bmad-review` lenses) over the story's diff and
    write its triage log into the story file's `## Review Triage Log` in the
    story-21 format (date, head, one bullet per finding with severity and
    disposition, then the gate re-run line). A story whose log reads "(none
    yet)" or "placeholder" is not `done`.
  - **Session log.** End every story's dev session with the `write-run-logs`
    skill so `_bmad-output/routines/logs/` holds one log per story (the retro
    found 5 of 25).
- **`ui-framework.md` section 5**: add item 14 - "The story's Review Triage
  Log records a three-lens review (blind, edge-case, verification-gap) run on
  the story's diff before the done stamp, whatever the story's size
  (process decision 2026-12-24, story 25)". Leave every existing `[ ]` box
  as it is: Q-c is an open owner call and this story does not answer it.
- **Memlog**: one `direction` entry (append 135) recording the gate and the
  session-log rule. No `SPEC.md` text changes, so no re-derive is required;
  if `bmad-spec` validation flags the entry, re-derive.
- **Applied to this session:** stories 25-28 each get a real triage log at
  their done stamp. Story 24's placeholder log is filled by a review of the
  story-24 diff (the ledger closures and the lane-scroll fix), not deleted.
- **Not in scope, recorded as a backlog note in `deferred-work.md`:** a
  retrospective three-lens pass over stories 16-22, whose logs read "(none
  yet)" or do not exist. The retro's narrowed review already covered their
  seams. The owner decides whether to schedule it.

### Story 26 - God-file split (A11; pure mechanical, zero behaviour change)

Every commit carries `[no-manual]`. After EACH commit: the Windows gate, the
Android compile gate, and a `git diff --stat` check that no golden moved.
Stop condition for the whole story: if any step cannot be done as a move of
existing text, stop and record it in `deferred-work.md`; do not fold a
behaviour change in.

#### 26.1 Constants and shared helpers (commit `refactor(core): one home for command ranges, divFloor and the step order`)

- **`core/Constants.h`**: add, in the story-3 command section near line 112,
  `inline constexpr int kMinPersistedTempoMilliBpm = 1;` with a comment that
  it is the loader/command floor, not the UI reach. Fix the comment at line
  318 to name the new constant.
- **`core/undo/DocCommands.h:15-25`**: delete the anonymous namespace.
  `static_assert (kMinLevelPercent == gc::core::kMinLevel ...)` is not needed
  once the names are gone; instead replace the five names throughout the file:
  `kMinLevelPercent` -> `gc::core::kMinLevel`, `kMaxLevelPercent` ->
  `gc::core::kMaxLevel`, `kMinPan`/`kMaxPan` -> the `gc::core` ones,
  `kMinTempoMilliBpm` -> `gc::core::kMinPersistedTempoMilliBpm`. Values are
  unchanged, so every refusal string that embeds them is unchanged.
- **`core/MathOps.h`** (new, header-only, in `namespace gc::core`):
  `[[nodiscard]] constexpr std::int64_t divFloor (std::int64_t numerator,
  std::int64_t denominator) noexcept` - the sign-aware body from
  `DocCommands.h:1291-1297`. `core/CMakeLists.txt` lists it.
  - Before deleting the other two bodies, diff them against this one. If
    `Transport.cpp:13` and `Sequencer.cpp:12` are byte-identical, delete them
    and include `"MathOps.h"`. If either differs, it is correct only on the
    non-negative domain; the sign-aware body returns the same results there
    (truncation equals floor for non-negative operands), so replace it and
    pin that with the test below.
  - `QuantiseCommand`'s private static `divFloor` (1291) is deleted; the call
    at 1241 resolves to the free function.
- **`core/project/PatternStepOrder.h`** (new): `[[nodiscard]] inline bool
  stepOrderLess (const project::PatternStep& a, const project::PatternStep& b)`
  with the `(step, bank, pad, note)` body, and `inline void
  sortStepsCanonical (std::vector<project::PatternStep>&)`. Replace the four
  `core/` copies (`DocCommands.h:1000-1009`, `:1042-1048`, `:3218-3228`,
  `StepPresets.cpp:110-116`). The two shell copies go in 27-C, when the preset
  planner moves.
- **Tests**: `tests/CoreTests.cpp` gains two cases: "divFloor is floor for
  negative and positive operands" (a table over -7..7 over 3, -3, 100, -100,
  compared with an independent `std::floor` computation on doubles within the
  exact range) and "stepOrderLess is a strict weak ordering equal to the
  legacy comparators on every pair of a 30-record fixture".

#### 26.2 `DocCommands.h` by domain (commit `refactor(core): split DocCommands.h by domain`)

New headers in `core/undo/`, each `#pragma once`, self-sufficient includes,
same namespace `gc::core::undo`, all classes stay `inline` where they are
today. Text moves verbatim with its comment blocks.

| New header | Moves from `DocCommands.h` |
|---|---|
| `DocCommandsSupport.h` | `kHistoryRecordLenientVersion` (30); `insertClipCanonical`, `insertSpanCanonical`, `insertRegionCanonical`, `nextRegionAutoName`, `regionSourceFramesAtProjectRate`, `regionLengthBarsForSource` (1638-1711); `struct CommandPair` (4418-4422) |
| `DocCommandsTransport.h` | `SetTempoCommand`, `SetCaptureTierCommand` (42-133) |
| `DocCommandsRecord.h` | `SetCountInBarsCommand`, `SetQuantiseStrengthCommand`, `CommitTakeCommand`, `QuantiseCommand` (570-676, 689-905, 1183-1302) |
| `DocCommandsPattern.h` | `SetStepCommand`, `SetStepNoteCommand`, `SetPatternLengthCommand`, `SetSwingCommand`, `ApplyStepPresetCommand` (151-561, 928-1170) |
| `DocCommandsMixer.h` | `SetTrackMixerCommand`, `SetInsertCommand`, `SetMasterMixerCommand`, `SetSendCommand` (1304-1619) |
| `DocCommandsTrack.h` | `AddTrackCommand` (+ its out-of-line `apply`), `RemoveTrackCommand` (1713-2048) |
| `DocCommandsLibrary.h` | `AddAssetCommand` (+ `apply`), `RemoveAssetCommand`, `ImportPadKitCommand` (2080-2478, 3971-4403) |
| `DocCommandsProgram.h` | `ProgramPatch`, `SetPadProgramCommand` (2070-2078, 2499-2787) |
| `DocCommandsClip.h` | `AddClipCommand` (+ `apply`), `SetClipCommand`, `RemoveClipCommand`, `LoadClipCommand`, `CommitArrangementCommand`, `SetSpanCommand` (2800-3590) |
| `DocCommandsRegion.h` | `AddRegionCommand` (+ `apply`), `SetRegionCommand`, `RemoveRegionCommand` (3605-3952) |

Rules for the implementer:

- **`DocCommands.h` stays as the single entry point.** It becomes: the
  original file-head comment, then `#include` of `DocCommandsSupport.h` and
  the nine domain headers, then the factory declaration (26.3). Every
  existing `#include "undo/DocCommands.h"` keeps working; no shell, test or
  Android include path changes.
- Cross-domain uses are satisfied by including the domain header. Known ones:
  `AddRegionCommand::apply` mints `RemoveRegionCommand` (same header);
  `AddClipCommand::apply` follows `RemoveClipCommand` (same header);
  `RemoveTrackCommand`/`RemoveAssetCommand` cascades use the other domains'
  record types and the `Support` helpers. If a cycle appears, the shared piece
  moves down into `DocCommandsSupport.h`.
- Order inside the umbrella does not matter because each header includes
  what it uses; do not rely on include order.
- `ProgramPatch` goes to `DocCommandsProgram.h` unless a grep at
  implementation time shows a user outside the library/program headers; then
  it goes to `DocCommandsSupport.h`.
- `core/CMakeLists.txt`: add the ten new headers to the `gc_core` source list
  (the list is documentation; the Android build uses the same file).
- The factory (4424-6051) stays in `DocCommands.h` for this one commit so the
  diff is a pure move; 26.3 moves it.

#### 26.3 The factory as a table (commit `refactor(core): table-driven persisted-history factory`)

- **`core/undo/DocCommandFactory.h`** (new):
  - `struct DocCommandRecordHandler { const char* op; RecordRebuilder rebuild; }`
    where `using RecordRebuilder = bool (*) (const juce::String& op, const
    juce::var& record, CommandPair& outPair, juce::String& outReason);`
  - `inline constexpr std::array<DocCommandRecordHandler, 31>
    kDocCommandRecordHandlers` - one row per op string, in the old branch
    order.
  - The declaration of `makeCommandPairFromRecord` moves here, unchanged.
- **`core/undo/DocCommandFactory.cpp`** (new, in `gc_core`): the 25 branch
  bodies become 25 `bool rebuild...Record (op, record, outPair, outReason)`
  functions in an anonymous namespace. The six two-op branches keep ONE
  function that tests `op` exactly where the old nested `if` did. The public
  function is a loop over the table; a miss reproduces the terminal refusal
  `"unknown undo op '" + op + "' in the persisted history"`.
- `DocCommands.h` includes `DocCommandFactory.h` at the end, so
  `undo::makeCommandPairFromRecord` and `undo::CommandPair` still resolve
  through the old include.
- Why this is behaviour-identical: each op string occurs in exactly one
  top-level branch (section 0.2), so first-match order never mattered; every
  `outReason` string and return value is moved verbatim; `inline` to external
  linkage changes no observable behaviour. Record validation stays at the
  factory (it re-validates ranges by design, per the file-head comment).
- **Test** (`tests/ProjectTests.cpp`, new cases): "the factory table has 31
  unique ops and every command class op is handled" (iterate
  `kDocCommandRecordHandlers`, assert uniqueness, and assert that each of the
  31 op strings from section 0.2 is present); "an unknown op is refused with
  the terminal reason" (pin the exact string).

#### 26.4 `Engine::applyCommand` handlers (commit `refactor(engine): per-command-kind apply handlers`)

- **`core/engine/EngineInternal.h`** (new, `namespace
  gc::core::engine::detail`): the three TU-local helpers the case bodies use
  become `inline`: `kMaxLocateSamples` (`Engine.cpp:18`), `copyHashHex`,
  `kClipSourceLive` (`Engine.cpp:705`). They leave `Engine.cpp`'s anonymous
  namespace.
- **`core/engine/Engine.h`**: after line 559 declare 29 private handlers, one
  per `CommandKind`, named `apply<Kind>Command`:
  `applyTransportPlayCommand`, `applyTransportStopCommand`,
  `applyTransportLocateCommand`, `applyMetronomeSetCommand`,
  `applyPadMuteSetCommand`, `applySetMuteGroupCommand`,
  `applyRecordArmSetCommand`, `applyNoteRepeatSetCommand`,
  `applyPadHeldSetCommand`, `applyMicCaptureGateSetCommand`,
  `applyPlaybackOnlySetCommand`, `applyStopHashVoicesCommand`,
  `applyClipStateSetCommand`, `applyCaptureArmSetCommand`,
  `applyArrangementPlaySetCommand`, `applyUndoDocCommand`,
  `applyRedoDocCommand`, `applyPadProgramPreviewSetCommand`,
  `applyPadProgramPreviewClearCommand`, `applyMixerPreviewSetCommand`,
  `applyMixerPreviewClearCommand`, `applyTrackMuteSetCommand`,
  `applyTrackSoloSetCommand`, `applyMixerSendPreviewSetCommand`,
  `applyMixerSendPreviewClearCommand`, `applyInsertPreviewSetCommand`,
  `applyInsertPreviewClearCommand`, `applyProjectResetCommand`,
  `applyDocCommandCommand`. Signature `void applyXxxCommand (EngineCommand&)`
  (`applyDocCommandCommand` needs the non-const reference because it
  `std::move`s `command.doc`).
- **`core/engine/EngineApply.cpp`** (new, in `gc_core`): `Engine::applyCommand`
  becomes the same `switch (command.kind)` with each case reduced to
  `applyXxxCommand (command); break;`, in the existing case order; then the 29
  bodies moved verbatim with `break;` replaced by `return;`. Comments move
  with their code. `Engine.cpp` loses 731-1479.
- Preserved by construction: every refusal code and reason string and their
  order inside a case; `commandSequence` semantics (the at-most-once
  watermark lives in `drainCommands`, `Engine.cpp:685-694`, which is not
  touched); every side effect (`dirty_`, `seqDirty_`, `reanchorStreamers()`,
  `serviceStreamers()` and the rest stay in the same order inside each
  handler).
- **Test**: none new is possible for a pure move (the 365 core cases and the
  golden are the test). Add one comment line in `EngineTests.cpp`'s file head
  is NOT needed; skip.

#### 26.5 Colour tokens (commit `refactor(ui): replace raw hex colours with the section 2 tokens`)

- Replace the literals in section 0.5 with their token forms. Example:
  `juce::Colour (0xffff6f61)` -> `juce::Colour (Pad::dangerRefusal)`;
  `juce::Colour (0x80ffb454)` -> `juce::Colour (Pad::tierActive).withAlpha
  ((juce::uint8) 0x80)`. Where a file has no `Pad` alias yet, add `using Pad
  = PadUiColours;` (the `ui/MainView.cpp:5` idiom).
- **Test** (`tests/PadGridTests.cpp`, one case): "every replaced literal equals
  its token value" - `CHECK (juce::Colour (Pad::dangerRefusal).getARGB() ==
  0xffff6f61)`, the same for `Pad::background`, and for the three amber alpha
  forms against `0x80ffb454`, `0x40ffb454`, `0x1fffb454`.
- ui-framework section 5 item 2 is satisfied by construction afterwards; no
  manual change (no pixel changes).

**Bookkeeping for 26**: `deferred-work.md` gets one appended entry recording
the new include map (which header owns which command) so later stories add
commands in the right domain header and one factory row.

### Story 27 - Shared shell orchestration in `ui/` (A10)

Principles for every slice:

- Move a twin body only when the pair is in the identical set (section 0.6)
  or when the parity check has flagged it. The moved code is the common body;
  whatever genuinely differs stays in the shell as an argument or a callback.
- New code lives in `gc_ui` (the retro says "into `ui/`"; both shells and
  `gc_ui_tests` already link it, so neither shell CMake file changes). The
  files include core headers only (`engine/Telemetry.h`, `project/*`,
  `undo/UndoStack.h`, `io/IPlatformServicesPort.h`); `ui/` never includes a
  shell header.
- Every slice: lower `RATCHET_MAX_IDENTICAL_LINES` to the new measured value,
  add the moved names to `EXTRACTED_TO_UI`, and keep both shells' log strings
  byte-identical to today's.
- Gate per slice: Windows gate + `build-fold7.bat` (the shells change).
- Every commit: `[no-manual]`. No control, label, gesture or log line changes.

**New `ui/ShellOrchestration.h` / `.cpp`** - one pair of files, six sections,
rather than six file pairs; the sections map 1:1 to the slices so each commit
adds one section. Namespace `gc::ui::shell`. `ui/CMakeLists.txt` adds both
files to `gc_ui`.

| Slice | Section (functions) | Moves (Windows lines) | State it needs |
|---|---|---|---|
| 27-A | Support: `findStep`, `findNoteRecord`, `eraseNoteRecord`, `eraseStep` (`main.cpp:7071-7108`), `refusalTextFor (const engine::Refusal&)` (7267-7304) | pure | none |
| 27-B | `struct ShellMirrors` (below); `resyncMirrorsFromFeed (ShellMirrors&, const engine::PatternFeed&, const project::ProjectController*)` (7123-7169); `bool reseedStaleProgramMirrors (ShellMirrors&, const project::ProjectController*, io::IPlatformServicesPort&)` (7176-7220, returns `changed`, logs the same line); `serviceTempoMirror (ShellMirrors&, int feedMilliBpm, io::IPlatformServicesPort&)` (4096-4113) | the F9/A4 class | the mirror struct |
| 27-C | Preset planning: `struct PresetPlan` (3658-3665); `presetRoleMappingForBank (const ShellMirrors&, int bank, const SampleNameLookup&)` (3637-3653); `planPreset (const ShellMirrors&, int bank, int presetId, const SampleNameLookup&)` (3667-3708) | 100 lines byte-identical | mirrors + a name lookup |
| 27-D | Verdicts: `struct ResetVerdictPending` (7426-7434, moved); `enum class ResetVerdict { none, applied, refused, timedOut }`; `ResetVerdict judgeResetVerdict (ResetVerdictPending&, const engine::EngineTelemetryFrame&)`; `struct PresetApplyPending` (7411-7424, moved); `enum class PresetVerdict { none, applied, refused, timedOut }`; `PresetVerdict judgePresetVerdict (PresetApplyPending&, std::int64_t docRevision, const engine::Refusal&)` | the decision halves of `serviceResetVerdict` (3757-3787) and `servicePresetVerdict` (3793-3832) | the pending structs |
| 27-E | Import feed gate: `struct ImportFeedGate { void queue (feed); bool take (feed&); void clear(); }` with the same mutex discipline as `pushPendingImportFeed` (4925-4941) and `pushImportFeedToPane` (4909-4921); `LibraryPane::ImportFeed makeResetFeed (bool ok, const juce::String& reason)` (4441-4452) | 37 lines | a mutex inside the struct |
| 27-F | Pane feeds: `gridProgramVector (const ShellMirrors&, selectedPadId)` (5517-5557), `editorSummary` (5563-5626), `pushPatternToViews (MainView&, const ShellMirrors&)` (5485-5515), `pushLibraryFeeds (...)` (5282-5351), `completeArrangeFeed (...)` (6505-6566) | about 330 lines | `MainView&` + mirrors + index |
| 27-G (optional, stop-gated) | The tick body as `shell::runTick (TickContext&)` | 262 + 250 | about 25 members |

Decisions inside the table:

- **`ShellMirrors`** (27-B) holds exactly the mirror state the two functions
  touch, with the members' current types (`main.cpp:7364-7445`):
  `project::Pattern patternMirror`, `std::array<project::PadProgram,
  kPadCount> programs`, `std::array<juce::String, kPadBanks> bankNamesMirror`,
  `std::vector<project::Track> tracksMirror`, `std::vector<project::Clip>
  clipsMirror`, `std::array<engine::ProgramDigestRow, kPadCount>
  programDigestMirror`, `std::array<bool, kPadCount> programMirrorStale`,
  `int captureTier`, `countInBarsMirror`, `quantiseStrengthMirror`,
  `tempoMirrorMilli`, `tempoCommandsInFlight`. The shells keep their member
  names by making the struct a member named `mirrors` and replacing
  `patternMirror` with `mirrors.patternMirror` and so on (a mechanical
  rename inside each shell).
- `resyncMirrorsFromFeed` keeps the gate-checked doc read
  (`controller->isOpen() && controller->undo().gate().isQuiescent()`,
  `main.cpp:7136`) verbatim: `ui/` calling `controller->doc()` is the
  existing behaviour moved, not new coupling.
- `resyncMirrorsFromFeed` today ends with `pushProgramsToViews()` (7168), a
  view call. The extracted function does NOT call it; the shell calls
  `pushProgramsToViews()` immediately after, as it does today. Same order,
  same repaints.
- `SampleNameLookup` (27-C) is a tiny interface in the same header,
  `struct SampleNameLookup { virtual juce::String sampleNameFor (const
  juce::String& hashHex) const = 0; }`, implemented by each shell over its
  `index` (`main.cpp:7308`). It keeps `gc_ui` free of `LibraryIndex` and makes
  the planner testable with a fixed table.
- `planPreset` uses `stepOrderLess` from 26.1 in place of its local lambda
  (`main.cpp:3698-3705` and the Android twin); the `sequencerPresetChosen`
  lambda at `main.cpp:3617-3624` likewise.
- 27-D leaves the side effects in the shell (`showResetResult`, the two
  log lines, the `commandedRecordArm`/`commandedNoteRepeat` restore). The
  judge functions are pure over the pending struct and the frame, so they
  carry the tests.
- 27-G extracts the tick only if 27-A..27-F land with the gate green and the
  remaining tick bodies differ only by platform glue. It needs a context
  struct (engine, mainView, controller, audioPort, outputRoute, services and
  about 20 session members). If the two tick bodies are not same-order
  after A-F, STOP: record the residual in `deferred-work.md` and let the
  parity check's allow-list entry carry it. The listener wrappers (the
  ~137 one-line forwards) stay in the shells: they are each shell's
  implementation of the seven `Listener` interfaces, which is where AD-1 puts
  them.

**Tests** - new `tests/ShellOrchestrationTests.cpp`, added to `gc_ui_tests`
in `tests/CMakeLists.txt` (the doctest main stays in `PadGridTests.cpp`).
Cases are listed in section 4.

### Story 28 - Chrome honesty cells (A14) - the one user-facing story

Needs an owner layout decision (D1 below) before 28.2. Request it at the
start of the session. Container stays v12. The manual master changes in the
SAME commit as the chrome (28.2); the push guard requires it.

#### 28.0 Spike: measure, then decide (commit `test(ui): expose the transport strip's cell rects [no-manual]`)

- **`ui/MainView.h`**: add a test seam `struct ChromeCells { juce::Rectangle<int> statusLine, line1, line2, noticeSlot; };`
  and `[[nodiscard]] ChromeCells chromeCells() const;` returning the current
  (pre-change) rects. Data members only; no behaviour change.
- **`tests/PadGridTests.cpp`**: one case "transport data cells at 748 / 401 /
  355 px" that sizes a `MainView` at each width and records the rects. It
  settles finding V1: if `noticeSlot.getWidth() == 0` at 748, V1 is confirmed
  and the layout in 28.2 must fix it.
- No manual change: nothing visible changes.

#### 28.1 Save-state accessor (commit `feat(core): read-only save state for the chrome`)

- **`core/project/ProjectController.h` / `.cpp`**:
  - `revisionAtLastWrite_` becomes `std::atomic<std::int64_t>` (same reads
    and writes; the existing `hasUnsavedChanges()` is unchanged in meaning).
  - New private atomics: `std::atomic<bool> lastWriteWasAutosave_ { false }`
    and `std::atomic<bool> autosaveOnDisk_ { false }`.
  - New public read-only API:
    `enum class SaveState : std::uint8_t { closed, readOnly, saved, autosaved, unsaved };`
    and `[[nodiscard]] SaveState saveState (std::int64_t docRevision) const`.
  - Where the flags are set (all under `serializationMutex_`, as today):
    `saveTo` (`ProjectController.cpp:336` region) sets `lastWriteWasAutosave_
    = (what == "autosave")` and `autosaveOnDisk_ = true` for an autosave;
    an explicit save sets `autosaveOnDisk_ = false` after it removes the
    autosave; `openOrRestore` sets `autosaveOnDisk_` from which file it
    loaded; `resetToNewProject` (line 473 region) sets `saved`.
  - Owner rule (AD-24): the write/autosave policy has one home, the
    controller. It publishes; the shell copies into `TransportState`; the
    view paints. Nothing else derives a save state.
- **Tests** (`tests/ProjectTests.cpp`): "saveState is saved after create",
    "unsaved after a command, autosaved after tick, saved after save",
    "autosaved again after a further command and tick", "readOnly while open
    read-only", "closed after close".

#### 28.2 Chrome cells (commit `feat(ui): output route, device buffer and save state in the transport strip` - WITH the manual)

**Layout decision D1 (owner call).** Two candidate layouts; L1 is
recommended.

- **L1 (recommended): a 24 px status line above the two data lines at every
  width.** The strip block becomes 96 px (`transportH` stays 72; a new
  `statusH = 24`). Every pane gives up 24 px of height at every width.
  - Status line (13 px mono, one row, full width): `mm:ss.s` | `48.0kHz` |
    `N/64` | the output cell | the save cell.
  - Line 1 (unchanged cells): `mm:ss.sss` | `48.0kHz` | the output route name,
    right-aligned, replacing the literal `Master`.
  - Line 2: `touch x.xms` or `BT route` | REC phase | the notice/refusal slot,
    which gains the 110 px that `N/64 voices` gives up.
  - Compact (< 596 px): today's `mm:ss` band and tempo cell are replaced by
    the status line (position, rate, voices, output, save). The tempo cell's
    rect is unchanged (`MainView.h:778-780`). The six buttons are unchanged
    (44 x 64). Rate, voice count, output and save state become visible on the
    cover for the first time.
  - Why L1: it is the only candidate that makes all five mandated readouts
    (section 4) visible at 748 px AND on the cover without hiding any other
    readout. The cost is 24 px of pane height everywhere, which touches the
    pane-geometry pins listed under tests.
- **L2 (alternative, no pane-height change at wide widths):** keep 72 px at
  >= 596 px and shrink the six button cells to 44 x 44 at compact widths,
  using the freed 24 px band as the status line. This shows the cells on the
  cover, but at 748 px the two data lines still cannot hold rate, voices,
  buffer and save (section 0.7: about 79 characters of room for about 94
  needed), so L2 leaves 748 px dishonest unless something is dropped. Choose
  L2 only if the 24 px matters more than the 748 px readouts.

If the owner picks neither, STOP after 28.0/28.1 and ledger the layout
decision; do not guess.

**String inventory (all ASCII).** Mixed-case readouts avoid the generator's
label rule; the three save words are ALL-CAPS and are documented in the
manual.

| Cell | Strings | Colour |
|---|---|---|
| Output (wide line 1) | bluetooth: `BT: <name>`; wired: `<name>`; empty name: `wired output`; unknown: `output unknown` | danger for BT, `detailText` for unknown, otherwise `text` |
| Output (status line) | `BT route` when playback-only (unchanged string, the manual already documents it); otherwise the buffer cell | danger under BT |
| Buffer | `buf %.1fms` = `bufferFrames * 1000.0 / sampleRate`; `buf --` when no stream | `text` |
| Save | `SAVED`, `AUTOSAVED`, `UNSAVED`, `READ ONLY` | `UNSAVED` and `READ ONLY` in amber (the accent token - a state, not a refusal); `AUTOSAVED` in `detailText`; `SAVED` in `text` |

Formatting lives in three pure static functions on `MainView` so the tests
pin the exact strings: `formatOutputRoute (int route, const juce::String&
name)`, `formatBufferMs (int bufferFrames, double sampleRateHz)`,
`formatSaveState (int saveState)`.

**`ui/MainView.h`**:

- `TransportState` gains four fields, all defaulted like their neighbours:
  `int outputRoute = 0; juce::String outputRouteName; int bufferFrames = 0; int
  saveState = 0;` (the `io::OutputRoute` and `project::SaveState` values as
  ints, the pattern `capturePhase` already uses).
- `setTransportState`'s equality test (210-222) gains the four comparisons -
  without them a changed cell never repaints.
- New `static constexpr int statusH = 24;` and `[[nodiscard]] static int
  stripBlockHeight() { return statusH + transportH; }`. Every site that STACKS
  the strip switches from `transportH` to `stripBlockHeight()`:
  `layoutPanes` (606-608, 673-678), `warningBounds` (269-274), the drawer
  rects (744, 785), the tempo cell (775), the button cells (719). Sites that
  measure the strip's OWN height keep `transportH`.
- New `[[nodiscard]] juce::Rectangle<int> statusLineBounds() const` and the
  three formatters above (public static).

**`ui/MainView.cpp`**:

- `paint`: `paneArea` (46) and the strip rect (86) use `stripBlockHeight()`.
  Add the status-line block before the two data lines. Remove the ` Master`
  literal (191) and paint `formatOutputRoute` right-aligned in line 1 (218).
  On line 2 delete the voices cell (220); the notice/refusal slot (223-234)
  is `line2` after the latency and phase cells.
- The compact branch (203-211) is deleted: the status line replaces it.
- Drawer rect (243) uses `stripBlockHeight()`.

**Shells** (`shells/windows/main.cpp` tick at 6701-6738; `shells/android/SpikeUi.cpp`
tick at 5033-5070):

- `applyOutputRoute` (both) stores the last route and name before the
  `changed` early-return: two new session members `lastOutputRoute`,
  `lastOutputRouteName`.
- The tick fills the four new fields from data it already holds:
  `state.outputRoute = (int) session.lastOutputRoute; state.outputRouteName =
  session.lastOutputRouteName;` and, through one shared helper added in 27-F's
  file (`shell::fillStreamCells (state, audioPort->currentInfo(), frame.docRevision,
  controller->saveState (frame.docRevision))`), `bufferFrames` and
  `saveState`. Writing it once in `ui/` keeps the parity ratchet flat.

**`ui-framework.md`** (direct edit plus memlog entries 136-137, `decision`
type):

- Section 3, Transport bullet (line 64): append "The strip opens with a
  24 px status line: position, sample rate, voice count, the output cell
  (`BT route` in playback-only mode, otherwise the device buffer in ms) and
  the save state (`SAVED` / `AUTOSAVED` / `UNSAVED` / `READ ONLY`). Line 1's
  right cell names the output route (the classified device); the device
  buffer is one granted buffer, not a round-trip latency
  (UI-framework decision 2026-12-24, story 28)."
- Section 4, line 71: append "The buffer readout is one device buffer
  (`bufferFrames / sampleRate`); round-trip latency is unmeasured (memlog
  124) and is never implied by the chrome."
- Section 4, line 74: replace "in the title chrome" with "in the transport
  strip's status line" (the app has no title chrome).
- Section 5, item 15: "A chrome readout shows a measured or granted number
  and names what it is; an unmeasured quantity is stated as unmeasured, never
  estimated (UI-framework decision 2026-12-24, story 28)."
- Mockup: add the status line to the existing UX follow-up note in item 8.

#### 28.3 Note-move refusal, visible (commit `fix(ui): name the refused note move` - WITH the manual; include only if V1 is confirmed and fixed by 28.2)

- Today: `ui/Sequencer.cpp:822-835` refuses a move onto an occupied key by
  issuing no command; the shell logs it; nothing is painted (the story-24 QA
  ledger entry, `deferred-work.md:577`).
- **`ui/Sequencer.h` / `.cpp`**: when `targetFree` is false, set a private
  `juce::String noteMoveRefusal_` to `note move refused: note <value> already
  holds a note at step <dragTargetStep + 1>`; clear it when a move succeeds,
  when the selection or bank changes, and when a drag targets a free key. New
  accessor `[[nodiscard]] juce::String noteMoveRefusal() const`.
- **`ui/MainView.h`**: `TransportState` gains `juce::String paneRefusalText;`
  (danger, shell-timed like `noticeText`, 3 s) and the equality test gains it.
  In the notice slot the priority is `noticeText` (amber), then
  `paneRefusalText` (danger), then `refusalText` (danger).
- **Both shells' tick** (the block that already reads `stepsPane()` at
  `main.cpp:6690-6698`): `state.paneRefusalText` is fed from
  `stepsPane().noteMoveRefusal()` with the same tick countdown the assign
  notice uses. Because this is new twin code, add it to 27-F's shared helper
  rather than twice.
- If V1 shows the notice slot is invisible at 748 and the owner picks a
  layout that does not fix it, do NOT ship 28.3: a refusal that is written
  but not painted is worse than the ledger entry. Leave it ledgered.

---

## 3. A14 manual impact table, ui-framework entries, hands-check rows

### 3.1 Manual impact (every change is in commit 28.2, except the last row in 28.3)

| Manual location (`docs/manual/GridController-User-Manual.md`) | Change |
|---|---|
| `# 1. Getting started` -> `## The screen: seven tabs, the transport strip, the pane` (line 13-15) | Add the status line to the list of what the strip shows: position, sample rate, voice count, the output cell and the save state. State that the position on the status line is minutes, seconds and tenths. |
| `# 2. Ideas and words` -> `## Save and autosave` (line 85) | Add the four save words and what each means: `SAVED` (the project file holds everything), `AUTOSAVED` (your latest changes are in the autosave; they reach the project file at the next explicit save), `UNSAVED` (changes made since the last autosave - wait a moment or keep working), `READ ONLY` (the project is open for viewing only; nothing is written). |
| `# 10. Transport and timing` -> new `## The status line and the readouts` (after `## TEMPO`, before `## Undo`) | New section: what each readout is; that the buffer readout is one device buffer (not the total delay); that `BT route` replaces it in playback-only mode; that the output name is the device the app is playing to; that the save word is described in chapter 2. |
| `# 11. Bluetooth playback-only mode` -> `## What changes` (line 429) | Keep "The latency chip is replaced by **BT route**"; add that the output cell reads `BT: ` followed by the device name. |
| `# 12. Folding, the cover screen and the system bar` -> `## The cover screen` (line 445) | Add one sentence: on the cover the status line shows the same five readouts in one row. |
| `# 15. Controls glossary` -> `## Transport strip` (line 491) | Replace "Master" with the output name; add the status line's readouts (position, rate, voice count, buffer or BT route, save state). |
| (28.3 only) `# 4. Steps` -> `## The NOTE lane` (line 156) | After "the move is refused and the selection stays on the original note", add: "the transport strip's message slot shows the reason for three seconds". |

Generator checks to satisfy in the same commit: the three ALL-CAPS literals
`SAVED`, `AUTOSAVED`, `UNSAVED` and the two-word `READ ONLY` appear verbatim
in the master; every `**NAME**` label used in new prose is a literal in
`ui/` (use `**BT route**` as today; write the save words in plain text, not
as `**SAVED**`, since they are readouts built at run time and the generator
requires `**NAME**` tokens to be whole literals in `ui/` - if they are
written as whole literals, which they are, the bold form is also valid);
ASCII only (`->`, no curly quotes, no dashes other than `-`).

### 3.2 ui-framework entries

- Section 3 Transport bullet: the status-line sentence (2.4, 28.2).
- Section 4: the buffer clarification (line 71) and the "status line" wording
  (line 74).
- Section 5 item 15: the readout-honesty rule.
- Section 5 item 14 (from story 25): the review-gate rule.
- Section 5 item 8's UX follow-up note gains "the transport status line".

### 3.3 Hands-check rows to add (all OPEN until run)

Windows (`hands-check-windows.md`, next free W140):

- **W140** - Transport strip at the default window (748 px class): the status
  line shows position, `48.0kHz`, `0/64`, `buf 80.0ms` and a save word; line 1
  ends with the output device name instead of `Master`; nothing overlaps and
  nothing scrolls horizontally.
- **W141** - Make one edit (tap a step). The save word reads `UNSAVED`, and
  within about 30 seconds of letting the app idle it reads `AUTOSAVED`.
  Trigger an engine refusal (tap a muted... use a pad hit while in playback-
  only mode is not possible on the test bed - instead drop a region whose
  cache was deleted): the reason is readable in the message slot for its
  duration.
- **W142** - Resize the window to 355 and 401 px: the status line still shows
  all five readouts on one row, the tempo cell and the six buttons are
  unchanged in size and position, and no pane scrolls horizontally.
- **W143** - (28.3 only) Steps NOTE lane: drag a note onto an occupied key.
  The move is refused, the selection stays, and the reason shows in the
  message slot for three seconds.

Fold7 (`hands-check-fold7.md`, next free F155):

- **F155** - Unfolded: same checks as W140 and W141 by touch (`buf 32.0ms` is
  expected on the device).
- **F156** - Cover: same checks as W142 by touch; fold and unfold during
  playback - the strip keeps its readouts and playback does not restart.
- **F157** - Connect and disconnect a Bluetooth device: the output cell reads
  `BT: <device name>`, the status line's output cell reads `BT route`, and
  both return to the device name and the buffer when disconnected.
- **F158** - (28.3 only) W143 by touch on the cover.

---

## 4. Test plan per story

Headless unless marked owner-owed. Expected counts are additive to the story-24
gate (365 core / 168 UI / 3 ctest); the story records the measured numbers.

| Story | Test file | Cases (new) | Kind |
|---|---|---|---|
| 25 | `scripts/shell_twin_parity.py` via ctest `shell_twin_parity_check` | the live check passes at baseline; `--self-test` covers identical / drifting / missing-class | headless (ctest) |
| 26.1 | `tests/CoreTests.cpp` | "divFloor is floor for negative and positive operands"; "stepOrderLess is a strict weak ordering equal to the legacy comparators" | headless |
| 26.3 | `tests/ProjectTests.cpp` | "the factory table has 31 unique ops and every command op is handled"; "an unknown op is refused with the terminal reason" | headless |
| 26.4 | - | none new (the 365 core cases and the three goldens are the test) | headless |
| 26.5 | `tests/PadGridTests.cpp` | "every replaced colour literal equals its token value" | headless |
| 27-A | `tests/ShellOrchestrationTests.cpp` | "refusalTextFor materialises each RefusalCode with its detail" | headless |
| 27-B | same | "resyncMirrorsFromFeed replaces pattern, count-in, strength and tier mirrors"; "the bank-name mirror re-seeds on the feed re-sync" (the F9 regression, now in one place); "a busy gate defers the doc read and the next call re-seeds"; "reseedStaleProgramMirrors writes only on a real change"; "serviceTempoMirror keeps the optimistic value for two ticks then adopts the feed" | headless |
| 27-B | `scripts/shell_twin_parity.py` | `RATCHET_MAX_IDENTICAL_LINES` lowered; `resyncMirrorsFromFeed`, `reseedStaleProgramMirrors`, `serviceTempoMirror` added to `EXTRACTED_TO_UI` | ctest |
| 27-C | `tests/ShellOrchestrationTests.cpp` | "planPreset is identity when the bank already matches"; "planPreset names the missing roles for an unmapped bank"; "the role mapping prefers the specific role and the lowest pad" | headless |
| 27-D | same | "reset verdict: applied on a generation move"; "reset verdict: refused on a newer commandRefused"; "reset verdict: timed out after 30 ticks"; the three preset-verdict twins | headless |
| 27-E | same | "a terminal feed clears the pending snapshot"; "a queued progress feed is taken once" | headless |
| 27-F | same | "gridProgramVector copies the mirrors"; "completeArrangeFeed carries track ids and names" | headless |
| 27-G | - | none unless the slice lands | - |
| 28.0 | `tests/PadGridTests.cpp` | "transport data cells at 748 / 401 / 355 px" (records the current rects; settles V1) | headless |
| 28.1 | `tests/ProjectTests.cpp` | the five save-state cases from 2.4 | headless |
| 28.2 | `tests/PadGridTests.cpp` | the three formatter cases (exact strings, including the empty-name and unknown routes, `buf --`, and the four save words); "the status line and the two data lines do not overlap the buttons or the tab bar at 748 / 401 / 355"; "the notice slot has positive width at 748" (the V1 regression pin); "setTransportState repaints when only bufferFrames or saveState changes"; a character-budget pin per status-line cell (each cell's text length <= its budget constant) | headless |
| 28.2 | updated mirrored formulas | `tests/PadGridTests.cpp:1264-1271`, `1438-1439`, `1611-1613`, `2402-2405`, `2743-2746` and any other literal `72` used for stacking | headless |
| 28.2 | `manual_source_check` | passes with the new literals | ctest |
| 28.3 | `tests/SequencerTests.cpp` | "a refused note move sets noteMoveRefusal and keeps the selection"; "a successful move or a selection change clears it" | headless |
| 28 | hands-check | W140-W143, F155-F158 | owner-owed |

Verification gaps to record honestly in each story's Verification section:

- 27: no headless test drives either shell's tick or listeners (the
  story-8/10 defer class). The extracted functions are tested; their
  call sites are covered by the Windows `--ui` smoke legs and by the parity
  check only. The Android shell is compile-checked (`build-fold7.bat`) and
  not run.
- 26: a pure move has no new behaviour to test; the evidence is the unchanged
  test counts, the three goldens and the Android compile.
- 28: text fit is asserted by character budgets, not by measured glyph
  widths (the existing "text fit is an estimate" gap). If the 28.0 spike can
  measure with `juce::Font::getStringWidthFloat` headlessly, replace the
  budgets with measured widths and say so.
- 25: the parity parser is textual (limit stated in the script).

---

## 5. Risks, stop conditions, verification gaps

| # | Risk | Mitigation / stop condition |
|---|---|---|
| R1 | A move in 26 changes behaviour subtly (a lost `break`, a reordered refusal, a dropped `dirty_`). | One concern per commit; bodies moved verbatim; gate after every commit; `git diff -w` reviewed for anything that is not a move. STOP at the first edit that is not a move and ledger it. |
| R2 | The `divFloor` bodies differ (0.4). | Diff first; the sign-aware body is a superset on the non-negative domain; pin with the CoreTests case; the golden proves the render path. |
| R3 | Header split creates an include cycle or a missed self-include. | Each header includes what it uses; a cycle moves the shared piece into `DocCommandsSupport.h`. Compile failure is the signal - it cannot pass silently. |
| R4 | The parity parser misses a method (false pass). | Fail-closed sanity exit (2) when the session classes are not found or pairs fall below `MIN_SHARED_PAIRS`; `--self-test`; `--verbose` table reviewed at the 25.1 commit. |
| R5 | 27 changes a log string or a feed order. | Strings are moved, never retyped; the parity check confirms the twins left the shells; the Windows smoke's existing legs (which grep log lines) run as part of `build-windows.bat`? They do not - run `grid-controller-windows.exe` once per slice by hand and diff the log against the pre-slice log. |
| R6 | 27-G is too large to be behaviour-preserving. | It is optional and stop-gated (2.4). |
| R7 | 28 layout: the owner rejects L1 and L2. | STOP after 28.0/28.1; ledger the decision; the three cells stay open under A14. |
| R8 | 28 costs 24 px of pane height; a pinned cover layout breaks (Steps editor row, Library rows, Arrange lanes). | The mirrored-formula updates are listed; any pin that changes for a real reason (not just the 24 px) is a finding for the triage log, not a silent edit. |
| R9 | 28 buffer readout is misread as latency. | Labelled `buf`; manual and ui-framework say "one device buffer, not the total delay". |
| R10 | 28.1 atomics change timing of `hasUnsavedChanges()`. | Same values, same writes, only the type widens; the five save-state cases and the existing autosave cases pin it. |
| R11 | Android regressions are invisible until a device session. | `build-fold7.bat` after every Android-touching commit; the F155-F158 legs stay OPEN and the story says so. |
| R12 | V1 is wrong (the notice slot is visible at 748). | 28.0 settles it before any layout work; if V1 is wrong, L1 is still valid but the "notice slot" argument for it weakens - tell the owner. |

Stop conditions that would need a behaviour change (never folded in):
any factory branch whose refusal text would change under the table; any
`applyCommand` case that cannot be lifted without sharing a local; any twin
whose two bodies differ for a reason that is not platform glue (then the
difference is a finding, and the fix is its own commit with its own test);
any A14 layout that needs a new control (it does not - all additions are
readouts).

---

## 6. Bookkeeping checklist per story

Common to all four: story file (frontmatter + Intent + Decisions + Scope +
Acceptance criteria + Implementation Notes + Verification + Review Triage
Log), `stories.yaml` entry, `sprint-status.yaml` (`1-25` .. `1-28`, and the
matching `epic-1-retro-item-N` status), `epic-1.md` story section and status
block, `HANDOFF.md` RESUME HERE block, `deferred-work.md` append at the END.

| Story | `sprint-status.yaml` action item | `epic-1.md` | `deferred-work.md` append | `HANDOFF.md` | Memlog | Manual |
|---|---|---|---|---|---|---|
| 25 | item 12 and item 13 -> `done` | Story 1.25 section (two commits) | the stories 16-22 retrospective-review backlog note; the parity check's stated limits | RESUME block: "parity check is ctest `shell_twin_parity_check`; review gate is mandatory" | spec memlog 135 (direction: review gate + session log) | none |
| 26 | item 11 -> `done` | Story 1.26 section (five commits) | the new include map (which header owns which command; the factory row to add) | gate numbers; the include map pointer | architecture memlog note (refactor, no AD change) | none (`[no-manual]` on all five commits) |
| 27 | item 10 -> `done` | Story 1.27 section (six or seven slices) | the residual twins (tick, listener wrappers) with reasons | gate numbers; ratchet value; `EXTRACTED_TO_UI` list | architecture memlog note: orchestration helpers live in `ui/ShellOrchestration.*` (AD-1 unchanged) | none (`[no-manual]`) |
| 28 | item 14 -> `done` | Story 1.28 section | close the 2026-12-04 chrome entry (`deferred-work.md:267-269`) and the 2026-12-05 over-subscription entry (`:301-303`) as FIXED with the layout decision; close the story-24 note-move entry (`:577`) if 28.3 ships, else restate it | gate numbers; owner legs W140-W143 / F155-F158 OPEN | spec memlog 136 (the layout decision, type `decision`) and 137 (the buffer readout wording) | REQUIRED in 28.2 (and 28.3): section 3.1 |

Additional bookkeeping:

- `epic-1-context.md` (the compiled developer context) is regenerated or its
  story list extended for 25-28, as story 24 did.
- `_bmad-output/README.md` "Status at a glance" is refreshed at the end of the
  session; its Rules section changes only in story 25.
- Commit message convention: story number in the subject (the repo's
  87/159 story-tagged practice), `[no-manual]` on every 25-27 commit and on
  28.0/28.1, and NO `[no-manual]` on 28.2/28.3.
- Version: these stories do not change the app version (stays 1.0.1). If the
  owner wants a release for story 28, that is a separate decision: bump the
  root CMake, the Android CMake `VERSION`, `build.gradle.kts`, re-stage the
  manual with `scripts/stage-manual.ps1`, and tag.
- `write-run-logs` at the end of each story's session (the rule 25.2 adds).

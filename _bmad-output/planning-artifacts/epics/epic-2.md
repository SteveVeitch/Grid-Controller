---
status: approved
stepsCompleted: [1, 2, 3, 4]
inputDocuments:
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/capability-scope.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/platform-targets.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/implementation-artifacts/epic-2-blueprint.md'
---

# Grid Controller — Epic 2: Product Features (Stories 29-39)

## Overview

Epic 1 shipped v1 and its retrospective fixes. **Epic 2** is the post-v1 product
workstream set: eleven stories, ids 29-39, grouped into five workstreams, each
grounded in an open `deferred-work.md` entry, a spec gap or a ledger residual.
The planning blueprint is
[`epic-2-blueprint.md`](../../implementation-artifacts/epic-2-blueprint.md).

| Workstream | Stories | Ledger / gap anchors |
|---|---|---|
| **W1 - Steps and transport quick wins** | 29 Redo control, 30 Length drag reach | ledger 396-398 (no redo UI); 399-401 (pattern LEN reach); 569-571 (step LEN same-notch residual) |
| **W2 - Project store and browser** | 34 Project store (core + engine), 35 Project browser (UI + shells) | CAP-1 gap: one fixed project path, no second project |
| **W3 - Cover reach** | 31 Arrange scroll bar and resize grip, 32 Program editor viewport and compact rows | ledger 432-434 / 591-593 (Arrange cover reach, F153); 449-451 (5+ zone viewport residual); findings F1 and F5 |
| **W4 - Streamer fill stability** | 33 Streamer fill stability | ledger 473-507 (startup/transition drop residue); correction 405-410 (W4(a) already retracted) |
| **W5 - Steps, library and pattern polish** | 36 Steps grid display polish, 37 Sample editor zoom and steppers, 38 Pattern file core, 39 Pattern file UI | finding F4 (sample editor row overflow); pattern file as a portable format |

The machine-readable story registry is
[`stories.yaml`](../../specs/spec-grid-controller/stories.yaml). Live status is
tracked in
[`sprint-status.yaml`](../../implementation-artifacts/sprint-status.yaml).

> **Status 2026-12-24.** All eleven stories are implemented and gate-green at
> `7b45dbd`: ctest 4/4 - `gc_core_tests` 404 cases / 567,163 assertions,
> `gc_ui_tests` 249 cases / 14,349 assertions, `manual_source_check` passed,
> `shell_twin_parity_check` passed (164 shared pairs, 132 identical = 1,794
> Windows lines, 32 documented differences; ratchet 1,794). Android
> `build-fold7.bat` assembleDebug green. Goldens
> `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa` unchanged;
> container stays v12. **Every story is `review`, not `done`**: the three-lens
> review gate has not been run and the owner device legs W144-W151 /
> F159-F167 are open.

> **Story identity.** Story ids are project-wide and stable (`1`…`28` in Epic
> 1, `29`…`39` in Epic 2). They are *not* epic-relative.

## Requirements Inventory

### Functional / capability requirements

| Capability | Stories | What Epic 2 adds |
|---|---|---|
| CAP-1 Project container, undo, autosave, relink | 34, 35 | Several named projects in a projects folder, a registry, switch via one engine command, rename/duplicate/delete, project screen, legacy single-project migration (memlog 144, 147) |
| CAP-8 Step sequencer / CAP-16 step presets | 30, 36, 38, 39 | Pattern LEN steppers and whole-beat LEN axis above one bar; narrow-cell probability/ratchet/length marks and melodic note bar; portable one-bank pattern file save/load with `ImportPatternCommand` (memlog 139, 146, 150) |
| CAP-11 Audio tracks and regions | 33 | Streamer one-shot re-anchor, idle ahead-fill stability, locate-target prefill, underrun-position telemetry, slow-apply log (memlog 143) |
| CAP-14 Fold lifecycle / cover reach | 31, 32 | Arrange region resize grip painted where hit, lane scroll bar, short cover hint; Program editor vertical viewport and compact three-line rows below 646 px (memlog 140-142) |
| CAP-3 Microphone sampling / CAP-2 Sample library | 37 | Sample editor pinch zoom/pan, 10 ms trim steppers, time+frame readout, wrapped cover button row below 560 px (memlog 149) |
| CAP-1 history surface | 29 | Redo by holding Undo (350 ms), release-fired undo, telemetry undo/redo depth (memlog 138) |

### Non-functional requirements

- **Touch and cover:** every new control >= 44 dp, no horizontal scroll on the
  6.5" cover; the shared `ui/` tree is extended, never forked per shell (AD-1).
- **Honesty:** refusals and readouts follow `ui-framework.md` section 4; the
  manual master changes in the same commit as any user-facing feature, checked
  by `manual_source_check`.
- **Shell parity:** new shell-adjacent logic lives in `ui/ShellOrchestration`;
  `shell_twin_parity_check` must stay green with the ratchet lowered or held
  (ends at 1,794).
- **Engine and container:** no render-path change; goldens
  `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa` unchanged;
  container stays v12; `[no-manual]` only on core-only/refactor commits.
- **Process:** three-lens review gate (blind, edge-case, verification-gap)
  before any done stamp; owner device legs recorded OPEN until run.
- **Scope limits:** touch-only, standalone, offline; no third-party names;
  no MIDI/sync.

## Stories

## Story 2.29: Redo control on the transport strip

**Status:** review · **File:** [29-redo-control.md](../../specs/spec-grid-controller/stories/29-redo-control.md)

**Scope.** Redo has no UI surface (ledger 396-398); a seventh button does not
fit. Undo acts on release; a 350 ms hold on Undo is one redo. Engine telemetry
publishes undo/redo depth; the Undo cell paints `hold: Redo` (dimmed with no
redo) and its label reads `Redo` while a hold fires. Workstream W1.

**Owner legs:** W144, F159 (OPEN).

## Story 2.30: Length drag reach: pattern LEN steppers and the step LEN axis

**Status:** review · **File:** [30-length-drag-reach.md](../../specs/spec-grid-controller/stories/30-length-drag-reach.md)

**Scope.** Two 44 px `-` / `+` steppers right of SWING walk the pattern length
ladder {4, 8, 16, 32, 64} (inert at the ends, dimmed); each tap is one
undoable `SetPatternLengthCommand`. The step LEN drag axis goes whole-beat
(400 %) above 1600 %, reaching 6400 % / natural in 424 px instead of 712 px;
same-notch values survive a no-travel drag. Workstream W1.

**Owner legs:** W145, F160 (OPEN).

## Story 2.31: Arrange cover reach: scroll bar and resize grip

**Status:** review · **File:** [31-arrange-cover-reach.md](../../specs/spec-grid-controller/stories/31-arrange-cover-reach.md)

**Scope.** The selected region's 8 px amber resize grip is painted where it is
hit (with a 1 px connector when outside the raw block); hit order is the
selected region's remove zone and grip, raw rects, then widened rects; the `X`
is live whenever painted. A 4 px lane scroll bar with a >= 44 px thumb appears
when lanes overflow; the cover header shows `drag names to scroll` when the
full hint does not fit. Workstream W3.

**Owner legs:** W146, F161; F153 remains open (OPEN).

## Story 2.32: Program editor cover layout and vertical viewport

**Status:** review · **File:** [32-program-editor-cover-layout.md](../../specs/spec-grid-controller/stories/32-program-editor-cover-layout.md)

**Scope.** The Program editor is hosted in a vertical-only `juce::Viewport`
(the Mixer's configuration, content height `ProgramEditor::contentHeight()`).
Finding F1 confirmed real (96 overlapping pairs at 401 px, 106 at 355 px); below
646 px each layer/zone is a compact three-line row with every cell >= 44 x 44
px; expanded rows unchanged. Owner call Q-e recorded (expanded value cells are
24 px tall). Workstream W3.

**Owner legs:** W147, F162 (OPEN).

## Story 2.33: Streamer fill stability (locate prefill, idle rewrite, underrun record)

**Status:** review · **File:** [33-streamer-fill-stability.md](../../specs/spec-grid-controller/stories/33-streamer-fill-stability.md)

**Scope.** Core engine only. A transport op re-anchors streamers once; an idle
track keeps its ahead-fill; a locate prefills at its target
(`serviceStreamersAt`, the one AD-20 exception); telemetry carries first/last
underrun playhead samples; a doc apply over 50 ms logs its op. The W4(a)
ledger entry was already retracted; the story records the closure and adds the
locate-then-play subcase. The D33-e debug partial-commit counter was not
added. Workstream W4.

**Owner legs:** F163 (three release acceptance runs at the story-33 build;
record underruns and first/last underrun playhead per track; do not amend the
acceptance claim) and the ARM64 `engine_tests` re-run (OPEN).

## Story 2.34: Project store: several named projects (core + engine)

**Status:** review · **File:** [34-project-store-core.md](../../specs/spec-grid-controller/stories/34-project-store-core.md)

**Scope.** `projects/<name>.gcp` plus sibling autosave and a registry
(`projects.json`); names are file stems (letters, digits, `-`, `_`, 1..32
chars, case-insensitive unique), no doc field / container stays v12.
Operations list/create/switch/rename/duplicate/delete; switch is one engine
command `projectOpen` after the reset's A2 order; the outgoing project is
autosaved; the open project cannot be deleted; launch opens the last project;
first launch migrates the single legacy project (idempotent, fails soft).
Workstream W2.

**Owner legs:** exercised through story 35's W148 / F164 (OPEN).

## Story 2.35: Project browser (UI and shells)

**Status:** review · **File:** [35-project-browser.md](../../specs/spec-grid-controller/stories/35-project-browser.md)

**Scope.** The Library band's `RESET` cell becomes `PROJECTS` and RESET lives
inside the full-pane project screen (owned by `MainView`, not a tab): list,
action row `OPEN`/`RENAME`/`DUPLICATE`/`DEL`/`RESET`, rename row, `DELETE
PROJECT?` confirmation card. RENAME/DUPLICATE are enabled only for the open
project. Owner call Q-d recorded (RESET placement alternative). Workstream W2.

**Owner legs:** W148, F164 (OPEN).

## Story 2.36: Steps grid display polish

**Status:** review · **File:** [36-steps-grid-display-polish.md](../../specs/spec-grid-controller/stories/36-steps-grid-display-polish.md)

**Scope.** Narrow cells (under 26 px, at least 6 px) paint 3 px top-edge marks
for non-default probability (left), ratchet (middle) and length (right,
amber); a melodic slot with note records paints a 3 px bottom-edge bar with
its count when wide enough. Readouts only; swing, beat header and default step
unchanged. Workstream W5.

**Owner legs:** W149, F165 (OPEN).

## Story 2.37: Sample editor: zoom, readouts and trim steppers

**Status:** review · **File:** [37-sample-editor-zoom-and-steppers.md](../../specs/spec-grid-controller/stories/37-sample-editor-zoom-and-steppers.md)

**Scope.** Pinch zoom and pan on the waveform (story-9a rules, UI-transient),
four 64 x 44 px `IN -`/`IN +`/`OUT -`/`OUT +` steppers at 10 ms, a
time-plus-frame readout, and a two-line button row below 560 px (finding F4
confirmed real: five cells need 424 px in a 339 px row at 355 px). Loop handles
stay in the melodic zone source card. New OPEN ledger entry: audition the
trimmed range. Workstream W5.

**Owner legs:** W150, F166 (OPEN).

## Story 2.38: Pattern file: format and import command (core)

**Status:** review · **File:** [38-pattern-file-core.md](../../specs/spec-grid-controller/stories/38-pattern-file-core.md)

**Scope.** `core/project/PatternFile.{h,cpp}` (`.gcpat`, JSON format
`grid-controller-pattern` v1, 256 KiB cap, ASCII, strict keys, duplicate
refused): one bank's records plus length and swing, not tempo; pads by pad
number; pad role names stored as information only. `ImportPatternCommand`
replaces the bank's records and sets length and swing as one undoable
all-or-nothing command (512-record budget, identity refused), factory record
count 32. Container stays v12. Workstream W5.

**Owner legs:** exercised through story 39's W151 / F167 (OPEN).

## Story 2.39: Pattern file: save and load (UI and shells)

**Status:** review · **File:** [39-pattern-file-ui.md](../../specs/spec-grid-controller/stories/39-pattern-file-ui.md)

**Scope.** `SAVE FILE` and `LOAD FILE` rows in the preset chooser's first
card; app-scoped `patterns/<name>.gcpat` store; name row (`DONE`/`CANCEL`,
default `Pattern-1`); `OVERWRITE` prompt only when the file differs (already
matching is reported, no prompt, no command); `EXPORT` / `IMPORT` cells using
the platform pickers (Windows `FileChooser`; Android `ACTION_CREATE_DOCUMENT`
with mime `application/json` and `ACTION_OPEN_DOCUMENT` via a MainActivity/JNI
bridge). Owner call Q-g recorded (one bank, no tempo). Workstream W5.

**Owner legs:** W151, F167 (OPEN, including the Android picker cells).

## Status at a glance

- **Review (implemented, gate-green, three-lens review NOT run, owner legs
  OPEN):** 29, 30, 31, 32, 33, 34, 35, 36, 37, 38, 39.
- **Gate at 2026-12-24 (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`):** ctest 4/4; `gc_core_tests` 404 /
  567,163; `gc_ui_tests` 249 / 14,349; `manual_source_check` passed;
  `shell_twin_parity_check` passed (164 shared pairs, 132 identical = 1,794
  Windows lines, 32 documented differences); `build-fold7.bat` assembleDebug
  green; goldens unchanged; container v12.
- **Owner legs OPEN:** W144-W151 (Windows), F159-F167 (Fold7). Earlier open
  legs remain: W53, W137-W139, F153-F154, F25-F30, W140-W143, F155-F158.
- **Owner calls open:** Q-d (RESET placement; default PROJECTS replaces RESET in
  the band, RESET inside the project screen), Q-e (expanded Program value cells
  24 px), Q-f (streamer ring doubling if drops remain), Q-g (pattern file one
  bank / no tempo), plus earlier Q-a/Q-b/Q-c and the A9 confirmation.

- **Stories 40-50 are Epic 3** ([`epic-3.md`](epic-3.md)) - the JUCE exit (sharing unlocked 2026-12-25; blueprint `../../implementation-artifacts/epic-3-blueprint.md`).

The authoritative live status is
[`sprint-status.yaml`](../../implementation-artifacts/sprint-status.yaml).

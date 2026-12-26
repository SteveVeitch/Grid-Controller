---
status: approved
stepsCompleted: [1, 2, 3, 4]
inputDocuments:
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/capability-scope.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/platform-targets.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/velocity-model.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

# Grid Controller — Product Breakdown

## Overview

This is the single-epic breakdown for **Grid Controller v1**. Every story in the
project lives in **Epic 1**; the epic closes when the spec's success signal is met
on the Samsung Galaxy Z Fold7.

The epic narrative is here. This is the historical v1 breakdown: Epic 1 stories
name the UI toolkit that Epic 3 later removed; see
[`epic-3.md`](epic-3.md). The machine-readable story registry is
[`stories.yaml`](../../specs/spec-grid-controller/stories.yaml) (sibling of
`SPEC.md`, consumed by the story authoring/`bmad-build` folder+story-id mode).
Live status is tracked in
[`sprint-status.yaml`](../../implementation-artifacts/sprint-status.yaml).

> **Story identity.** Story numbers are project-wide and stable (`1`…`24`, plus
> `16a` inserted between `15` and `16`, `9a` and `18a`). They are *not* epic-relative. This is
> deliberate: the spec, memlog, deferred-work ledger and commit history all refer
> to these ids, so renumbering to `1.N` would break every cross-reference. The
> `Story 1.<id>` headings below encode the canonical id in the minor position.

## Requirements Inventory

### Functional / capability requirements

The spec defines 15 capabilities (CAP-1…CAP-15). They are covered by the stories
in the map below; the acceptance detail lives in each story file, not here.

### Non-functional requirements

- **Budgets:** 64 stereo voices (32 per program), 8 stereo audio tracks, 4 track
  inserts + 2 master inserts, 4 send buses, 512 MB sample pool, 44.1/48 kHz only,
  32-bit float DSP.
- **Latency:** ≤ 200 ms audition; 128–256 frame buffer request (app requests 256;
  the 3840-frame Windows / 1536-frame Fold7 grants are accepted; round-trip output
  latency unmeasured); ±5 ms touch-to-real-time input envelope (measured).
- **Responsiveness:** cold start ≤ 6 s; project load ≤ 5 s; 500-file import;
  30 min at 50 % voice budget with no dropout.
- **Input:** touch only (no pen/pressure). Velocity is authored. Targets ≥ 44 dp;
  up to 16 simultaneous touches; ±5 ms pad timing.
- **Determinism:** export renders through the live engine; export-vs-live is
  sample-identical and cross-platform exports null to ±1 LSB.
- **Robustness:** transport survives focus loss, calls, screen-off and
  fold/unfold; process death restores the last autosave; every refusal names a
  visible reason and a latency miss reports its numbers.

### Additional requirements

- **Touch-only and permanently standalone.** No controllers, MIDI I/O, MIDI
  clock, MPE, sync protocols, network or accounts — permanently.
- **The Fold7 sets the ceiling.** Windows 11 is a rehearsal test bed held to the
  same limits, never a second product.
- **Sampling sources:** built-in microphone and file import only. No USB audio
  input or external interfaces.
- **Bluetooth is playback-review only.** Persistent timing warning; performance
  and microphone recording are disabled while it is the output.
- **No third-party product names or trade dress.**
- **One UI contract:** [`ui-framework.md`](../../specs/spec-grid-controller/ui-framework.md)
  is binding for every story that renders a screen. Extend the shared `ui/` tree,
  never fork it per shell.

## FR Coverage Map

| Capability | Covered by |
|---|---|
| CAP-1 Project container, undo, autosave, relink | Story 3 |
| CAP-2 Sample library and import | Stories 4, 16a |
| CAP-3 Microphone sampling | Story 11 |
| CAP-4 Pad grid and performance ingress | Story 6 |
| CAP-5 Velocity authoring (tiers + lanes) | Stories 8, 9 (step lane), 10, 12 (note lane) |
| CAP-6 Drum program | Story 7 |
| CAP-7 Melodic instrument | Story 12 |
| CAP-8 Step sequencer | Story 9 |
| CAP-9 Real-time record and quantise | Story 10 |
| CAP-10 Clips and arrangement capture | Story 14 |
| CAP-11 Audio tracks and regions | Story 15 |
| CAP-12 Mixer and built-in effects | Story 13 |
| CAP-13 Export and null-test harness | Story 16 |
| CAP-14 Fold lifecycle | Story 17 |
| CAP-15 Bluetooth playback review | Story 18 |
| Tempo authoring (CAP-1's tempo state) | Story 18a |
| Success-signal acceptance | Story 19 |
| Build topology, ports, first sound | Story 1 |
| Android shell and on-device spike | Story 2 |
| Engine core (voices, mixer graph, transport) | Story 5 |

## Epics

- **Epic 1 — Grid Controller v1: touch-only beatmaking workstation**

---

## Epic 1: Grid Controller v1 — Touch-Only Beatmaking Workstation

**Goal.** Build Grid Controller v1: a standalone, touch-only beatmaking
workstation for the owner's Samsung Galaxy Z Fold7 — one platform-neutral core
behind thin Windows (test-bed) and Android (APK) shells. This single epic spans
the full v1 capability set, from container and library through instruments,
sequencer, recording, arrangement, mixer and export to fold lifecycle and
Bluetooth playback. It closes at the spec's success signal: on the phone alone,
an empty project becomes an 8-track, two-minute arrangement (drums, bass, chords,
a recorded vocal chop) exported as 24-bit WAV that nulls against the test bed,
with no dropout across the session. A personal instrument, not a product:
offline, undistributed, no third-party trade dress or bundled content.

### Story 1.1: Core/shell skeleton and first sound

**Status:** done · **File:** [1-core-shell-skeleton-and-first-sound.md](../../specs/spec-grid-controller/stories/1-core-shell-skeleton-and-first-sound.md)

As the owner, I want the build topology, port interfaces and fixed thread
inventory in place with a test tone playing through WASAPI exclusive mode, so
that every later capability has a proven core/shell seam and audio path.

**Acceptance criteria:** in the story file.

### Story 1.2: Android bring-up and on-device spike

**Status:** done · **File:** [2-android-bring-up-and-on-device-spike.md](../../specs/spec-grid-controller/stories/2-android-bring-up-and-on-device-spike.md)

As the owner, I want the Gradle+CMake Android shell and the same tone through
AAudio, plus an on-device JUCE UI spike, so that the APK path and fold-state
layout constraints are proven before feature work.

**Acceptance criteria:** in the story file.

### Story 1.3: Project container, undo and autosave

**Status:** done · **File:** [3-project-container-undo-and-autosave.md](../../specs/spec-grid-controller/stories/3-project-container-undo-and-autosave.md)

As the owner, I want a versioned project file, a bounded undo stack of inverse
diffs, atomic autosaves at quiescent points, and cross-platform reopen with
asset relink, so that my work is durable and reversible.

**Acceptance criteria:** in the story file.

### Story 1.4: Sample library and import

**Status:** done · **File:** [4-sample-library-and-import.md](../../specs/spec-grid-controller/stories/4-sample-library-and-import.md)

As the owner, I want WAV/AIFF/MP3 import through one defensive importer, a
content-addressed store and a core-owned library index with tags and audition,
so that my samples are safe, deduplicated and findable.

**Acceptance criteria:** in the story file.

### Story 1.5: Engine core — voices, mixer graph, transport

**Status:** done · **File:** [5-engine-core-voices-mixer-graph-transport.md](../../specs/spec-grid-controller/stories/5-engine-core-voices-mixer-graph-transport.md)

As the owner, I want the fixed-capacity mixer graph, voice pool and transport on
the RT/non-RT boundary, so that playback is deterministic and allocation-free.

**Acceptance criteria:** in the story file.

### Story 1.6: Pad grid and performance ingress

**Status:** done · **File:** [6-pad-grid-and-performance-ingress.md](../../specs/spec-grid-controller/stories/6-pad-grid-and-performance-ingress.md)

As the performer, I want the 4×4 pad grid across 8 banks with 16-point
multitouch entering through one note-ingress port, so that playing feels
immediate and pad state has one owner.

**Acceptance criteria:** in the story file.

### Story 1.7: Drum program

**Status:** done · **File:** [7-drum-program.md](../../specs/spec-grid-controller/stories/7-drum-program.md)

As the sound designer, I want up to four layers per pad with per-layer
level/pan/tune/filter/envelope, velocity switching and choke/mute groups, so that
I can build expressive kits.

**Acceptance criteria:** in the story file.

### Story 1.8: Velocity authoring

**Status:** done · **File:** [8-velocity-authoring.md](../../specs/spec-grid-controller/stories/8-velocity-authoring.md)

As the touch-only performer, I want three capture tiers (Soft 50 / Medium 90 /
Hard 120) and velocity-lane foundations, so that dynamics are authored reliably
without pressure sensing.

**Acceptance criteria:** in the story file.

### Story 1.9: Step sequencer

**Status:** done · **File:** [9-step-sequencer.md](../../specs/spec-grid-controller/stories/9-step-sequencer.md)

As the producer, I want a 16-step grid with per-step velocity, probability,
ratchet, length, swing and variable pattern length resolved by one scheduler, so
that patterns are expressive and deterministic.

**Acceptance criteria:** in the story file.

### Story 1.9a: Steps beat header and grid zoom

**Status:** done · **File:** [9a-steps-beat-header-and-grid-zoom.md](../../specs/spec-grid-controller/stories/9a-steps-beat-header-and-grid-zoom.md)

As the owner, I want beat numbers across the top of the Steps tab and a
pinch-to-zoom step grid, so that I can tell which beat I am programming and place
steps precisely as the pattern length grows.

**Acceptance criteria:** in the story file.

### Story 1.10: Real-time record and quantise

**Status:** done · **File:** [10-real-time-record-and-quantise.md](../../specs/spec-grid-controller/stories/10-real-time-record-and-quantise.md)

As the performer, I want count-in, metronome, note repeat and adjustable
post-take quantise with exact undo, so that I can capture ideas and fix timing.

**Acceptance criteria:** in the story file.

### Story 1.11: Microphone sampling

**Status:** done · **File:** [11-microphone-sampling.md](../../specs/spec-grid-controller/stories/11-microphone-sampling.md)

As the producer, I want to record from the built-in microphone, trim, normalise
and assign the result in one flow, so that capturing my own sounds is fast.

**Acceptance criteria:** in the story file.

### Story 1.12: Melodic instrument

**Status:** done · **File:** [12-melodic-instrument.md](../../specs/spec-grid-controller/stories/12-melodic-instrument.md)

As the player, I want multisampled key/velocity zones with per-zone tuning and
loop points and a shared filter/amp envelope, played polyphonically from note
mode, so that I can play melodic parts.

**Acceptance criteria:** in the story file.

### Story 1.13: Mixer and built-in effects

**Status:** done · **File:** [13-mixer-and-built-in-effects.md](../../specs/spec-grid-controller/stories/13-mixer-and-built-in-effects.md)

As the mix engineer, I want per-track level/pan/sends, a master bus and six
built-in inserts within the 4+2 capacity, so that I can mix and shape the sound
in the app.

**Acceptance criteria:** in the story file.

### Story 1.14: Clips and arrangement capture

**Status:** done · **File:** [14-clips-and-arrangement-capture.md](../../specs/spec-grid-controller/stories/14-clips-and-arrangement-capture.md)

As the producer, I want per-track clip launch/stop with follows and live capture
into the linear arrangement, so that I can jam and capture a performance.

**Acceptance criteria:** in the story file.

### Story 1.15: Audio tracks

**Status:** done · **File:** [15-audio-tracks.md](../../specs/spec-grid-controller/stories/15-audio-tracks.md)

As the producer, I want 8 stereo tracks with streaming regions trimmed, faded,
moved and looped against the grid, so that long audio sits sample-accurately in
the arrangement.

**Acceptance criteria:** in the story file.

### Story 1.16a: Sample library end-user UI and kit-pack import

**Status:** done · **File:** [16a-sample-library-ui-and-pack-import.md](../../specs/spec-grid-controller/stories/16a-sample-library-ui-and-pack-import.md)

As the owner, I want platform file-picker import, tag editing/filtering, honest
empty/busy/error states, removal, and kit-pack import landing named pad banks,
so that the library is usable end to end.

**Acceptance criteria:** in the story file.

### Story 1.16: Export and null-test harness

**Status:** done · **File:** [16-export-and-null-test-harness.md](../../specs/spec-grid-controller/stories/16-export-and-null-test-harness.md)

As the producer, I want the arrangement or stems exported as 16/24-bit WAV at
44.1/48 kHz through the live render path, plus the null tests, so that the result
is usable outside the app and provably correct.

**Acceptance criteria:** in the story file.

### Story 1.17: Fold lifecycle

**Status:** done · **File:** [17-fold-lifecycle.md](../../specs/spec-grid-controller/stories/17-fold-lifecycle.md)

As the owner, I want the full workflow on the cover screen, a denser unfolded
layout, and uninterrupted playback/UI state across fold/unfold and backgrounding,
so that the Fold7's form factor is an advantage, not a break.

**Acceptance criteria:** in the story file.

### Story 1.18: Bluetooth playback review

**Status:** done · **File:** [18-bluetooth-playback-review.md](../../specs/spec-grid-controller/stories/18-bluetooth-playback-review.md)

As the owner, I want Bluetooth as sole output for playback review with a
persistent timing warning and performance/mic input disabled, restoring without
restarting playback, so that reviewing on headphones is safe and honest.

**Acceptance criteria:** in the story file.

### Story 1.18a: Tempo control

**Status:** done · **File:** [18a-tempo-control.md](../../specs/spec-grid-controller/stories/18a-tempo-control.md)

As the owner, I want to change the project tempo from the transport strip
(−10 / −1 / +1 / +10 BPM, one undoable command per tap), so that the project is
not locked at the 120 BPM default.

**Acceptance criteria:** in the story file.

### Story 1.19: Success-signal acceptance run

**Status:** done · **File:** [19-success-signal-acceptance-run.md](../../specs/spec-grid-controller/stories/19-success-signal-acceptance-run.md)

As the owner, I want the spec's success signal run end to end on the Fold7 —
empty project to an 8-track two-minute arrangement exported as 24-bit WAV that
nulls against the test bed with no dropout — so that the epic is demonstrably
complete.

**Acceptance criteria:** in the story file and SPEC.md.

### Story 1.20: Step pattern presets (d&b / house / hardstyle)

**Status:** done · **File:** [20-step-pattern-presets.md](../../specs/spec-grid-controller/stories/20-step-pattern-presets.md)

As the owner, I want one-tap drum & bass, house and hardstyle starting patterns
in the Steps pane, so that a genre feel is immediate and editable rather than
programmed from an empty grid.

**Acceptance criteria:** in the story file. Shipped post-v1 (story 20, done
2026-12-10; owner legs F139-F145 P).

---

### Story 1.21: Recorded note length (post-v1)

**Status:** done · **File:** [21-recorded-note-length.md](../../specs/spec-grid-controller/stories/21-recorded-note-length.md)

As the owner, I want a recorded take to capture how long I held each pad, not
only where I pressed it, so that a replayed take sounds like the take I played.
Owner decision 2026-12-11; post-v1, does not gate the story-19 acceptance.

**Acceptance criteria:** in the story file and the implementation blueprint
(`_bmad-output/implementation-artifacts/recorded-note-length-blueprint.md`).

---

### Story 1.22: Reset project (post-v1)

**Status:** done · **File:** [22-reset-project.md](../../specs/spec-grid-controller/stories/22-reset-project.md)

As the owner, I want a RESET PROJECT control so that I can start from scratch
with a brand-new empty project without losing my sample library. Owner request
2026-12-15; post-v1, no container change.

---

### Story 1.23: User manual (post-v1)

**Status:** done - **File:** [23-user-manual.md](../../specs/spec-grid-controller/stories/23-user-manual.md)

As the owner, I want a user manual covering every deployed v1 feature, available
as part of the release and inside each client (Windows and Fold7). Owner request
2026-12-21; post-v1, no container change.

---

### Story 1.24: Epic 1 close-out

**Status:** in-progress · **File:** [24-epic-1-closeout.md](../../specs/spec-grid-controller/stories/24-epic-1-closeout.md)

As the owner, I want the Epic 1 retrospective's spec reconciliation (A8), its
verification-gap decision record (A9) and the ledger quick wins closed so that
the spec, the epic view and the records match what shipped. Raised from the
retrospective of 2026-12-21; no container change and no new engine feature.
Blueprint: `_bmad-output/implementation-artifacts/epic-1-closeout-blueprint.md`.

**Acceptance criteria:** in the story file.

---

### Story 1.25: Process gates - three-lens review and shell-twin parity (post-v1)

**Status:** in-progress - **File:** [25-process-gates.md](../../specs/spec-grid-controller/stories/25-process-gates.md)

Restores the Epic 1 retrospective's two process gates (A12, A13): the
three-lens review gate (blind, edge-case, verification-gap) before any story is
stamped done, the per-story session log, and
`scripts/shell_twin_parity.py` (ctest `shell_twin_parity_check`) - a repeatable
pin that fails on a drifted shell twin like the A4-class defect, ratchets the
duplicated shell lines down and records what moves into `ui/`. No code under
`core/`, `ui/` or `shells/` changes; no container change; no user-facing
change. Blueprint:
`_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md`.

**Acceptance criteria:** in the story file.

---

### Story 1.26: God-file split - DocCommands by domain and Engine::applyCommand handlers (post-v1)

**Status:** done - **File:** [26-god-file-split.md](../../specs/spec-grid-controller/stories/26-god-file-split.md)

Pure mechanical split of the two god-files the retro measured (A11):
`DocCommands.h` into ten per-domain headers plus a table-driven persisted-history
factory (`DocCommandFactory.h/.cpp`, 31 ops); `Engine::applyCommand`'s 29 cases
into private handlers (`EngineApply.cpp`); one home each for the unit-range
constants, `divFloor` (`MathOps.h`), the step comparator
(`PatternStepOrder.h`) and the UI colour tokens. Zero behaviour change, goldens
unchanged, every commit `[no-manual]`.

**Acceptance criteria:** in the story file.

---

### Story 1.27: Shared shell orchestration in ui/ (post-v1)

**Status:** done - **File:** [27-shared-shell-orchestration.md](../../specs/spec-grid-controller/stories/27-shared-shell-orchestration.md)

Behaviour-identical extraction of the identical session-code twins from both
shells into `ui/ShellOrchestration.{h,cpp}` (Epic 1 retro A10): ShellMirrors and
the mirror services, preset planning, the reset/preset verdict judges, the
import feed gate and the pane feeds - six slices, each lowering the
`shell_twin_parity` ratchet (2,365 -> 1,873 identical twin lines). 21 new
headless cases. The tick body (27-G) stays a documented residual twin.

**Acceptance criteria:** in the story file.

---

### Story 1.28: Chrome honesty cells - output route, device buffer and save state (post-v1)

**Status:** review - **File:** [28-chrome-honesty-cells.md](../../specs/spec-grid-controller/stories/28-chrome-honesty-cells.md)

The one user-facing story of the structural-hardening series (Epic 1 retro
A14): layout L1 adds a 24 px status line to the transport strip at every width
(position, sample rate, voice count, the output cell `BT route` or `buf X.Xms`,
and the save state `SAVED` / `AUTOSAVED` / `UNSAVED` / `READ ONLY`); the
hardcoded `Master` becomes the classified output route name; the message slot
regains its width and a refused Steps note move names its reason for three
seconds. `ProjectController::saveState` publishes the save state (AD-24). The
manual master, ui-framework sections 3/4/5 and memlog 136-137 ship in the same
commits. Owner legs W140-W143 and F155-F158 open (incl. the L1 layout
confirmation on the cover).

**Acceptance criteria:** in the story file.

---

## Sequencing & dependencies

- Stories 1 and 2 establish build topology, ports, the Android shell and the
  on-device UI spike before feature work.
- Story 3 underlies all state mutation; story 4 feeds pad assignment, sampling
  and instruments; story 5 is the substrate for playback, sequencer, recording,
  programs, mixer, clips, audio tracks and export.
- Story 16a (library UI + kit-pack import) executes between stories 15 and 16.
- Story 17 waits on story 2's spike outcome (the deferred fold-layout gate).
- Story 16 exercises the single render path and is a prerequisite for story 19.
- Story 19 closes the v1 acceptance; story 20 (CAP-16, post-v1) is implemented
  and does not gate it.
- Story 9a extends the Steps pane after story 9 (owner request 2026-12-09); it
  adds no command, container field or engine state.

## Status at a glance

- **Done:** 1-23 (all stories: 1-18, 16a, 9a, 18a, 19, 20, 21, 22, 23)
- **In progress:** 24 (Epic 1 close-out - docs/spec reconciliation, A9 record,
  ledger quick wins; owner legs W53, W137-W139, F153-F154 open)
- **Hardening (post-v1 structural):** 25 (process gates - A12/A13, done), 26
  (god-file split - A11, done), 27 (shared shell orchestration - A10, done), 28
  in review (chrome honesty cells - A14; owner legs W140-W143, F155-F158 open)
- **Epic 2:** stories 29-39 are Epic 2 (`epic-2.md`) - all implemented and gate-green,
  status `review` (three-lens review gate and owner legs W144-W151 / F159-F167 open)
- **Retro action items:** A1-A8, A10-A13 done; A9 recorded (owner confirmation
  open); A14 done (story 28 in review)
- **In review:** none
- **Remaining:** none for v1 - v1 is complete as of 2026-12-13 (story 19
  owner-stamped; A1/A2 accepted as a ledgered startup underrun residue)
- **Post-v1 backlog:** the streamer full-zero task

The authoritative live status is
[`sprint-status.yaml`](../../implementation-artifacts/sprint-status.yaml). Update
it (or let `bmad-build` sync it) when a story changes state.

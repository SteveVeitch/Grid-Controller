# Epic 1 Context: Grid Controller — Touch-Only Beatmaking Workstation

<!-- Compiled from planning artifacts. Edit freely. Regenerate with compile-epic-context if planning docs change. -->

## Goal

Build Grid Controller v1: a standalone, touch-only beatmaking workstation for the
owner's Samsung Galaxy Z Fold7 — one platform-neutral core behind thin Windows
(test-bed) and Android (APK) shells. This single epic spans the full v1
capability set (the stories below map to it one-to-one), from container and
library through instruments, sequencer, recording, arrangement, mixer and export
to fold lifecycle and Bluetooth playback. It closes at the spec's success signal:
on the phone alone, an empty project becomes an 8-track, two-minute arrangement
(drums, bass, chords, a recorded vocal chop) exported as 24-bit WAV that nulls to
±1 LSB against the test bed's export, with no dropout across the session. A
personal instrument, not a product: offline, undistributed, no third-party trade
dress or bundled content.

Story ids are project-wide and stable (1…19 plus 16a inserted between 15 and 16),
not epic-relative. See `planning-artifacts/epics/epic-1.md` for the epic
narrative and `implementation-artifacts/sprint-status.yaml` for live status.

## Stories

- Story 1: Core/shell skeleton and first sound
- Story 2: Android bring-up and on-device spike
- Story 3: Project container, undo and autosave
- Story 4: Sample library and import
- Story 5: Engine core — voices, mixer graph, transport
- Story 6: Pad grid and performance ingress
- Story 7: Drum program
- Story 8: Velocity authoring
- Story 9: Step sequencer
- Story 10: Real-time record and quantise
- Story 11: Microphone sampling
- Story 12: Melodic instrument
- Story 13: Mixer and built-in effects
- Story 14: Clips and arrangement capture
- Story 15: Audio tracks
- Story 16a: Sample library end-user UI and kit-pack import
- Story 16: Export and null-test harness
- Story 17: Fold lifecycle
- Story 18: Bluetooth playback review
- Story 19: Success-signal acceptance run

## Requirements & Constraints

- The Fold7 sets the ceiling; Windows is held to the same limits. Budgets: 64 voices (32/program), 8 stereo tracks, 4+2 inserts, 4 sends, 512 MB pool, 44.1/48 kHz only, 32-bit float DSP.
- Acceptance: audition ≤200 ms; 500-file import; load ≤5 s; cold start ≤6 s; 30 min at 50% voice budget, no dropout; ±5 ms touch-to-real-time input envelope (measured) at a 128–256 frame buffer request (app requests 256; the 3840-frame Windows / 1536-frame Fold7 grants are accepted); round-trip output latency unmeasured (former 10/20 ms targets retired).
- Touch-only (no pen or pressure sensing): velocity is authored; targets ≥44 dp; 16 simultaneous touches register distinctly; ±5 ms pad timing.
- Internal clock only; no controllers, MIDI, sync, network, or accounts — permanent. Out: plugin hosting, stem separation, 96 kHz/surround — anything absent from the capability list is deferred.
- Transport survives focus loss, calls, screen-off, and fold/unfold; process death restores the last autosave. Every refusal names a visible reason; a latency miss is reported with the numbers.

## Technical Decisions

- **Core & build:** one platform-neutral C++20 core (`gc::core::{project, engine, dsp, seq, undo, io}`) owns all behaviour; shells implement only audio I/O, file access, and lifecycle; one shared JUCE 9.0.6 UI tree. CMake builds core + Windows (MSVC, WASAPI exclusive); Gradle + CMake builds Android (NDK r30, minSdk 36 / target 37, 16 KB-aligned).
- **RT boundary:** fixed thread inventory (UI, engine, RT callback, bounded analysis workers); lock-free SPSC command queues in, telemetry snapshots out; RT reads only immutable snapshots swapped at buffer boundaries; no shared mutex crosses.
- **Time & ingress:** musical time derives from the audio stream's sample position (persisted `int64`); the UI never runs a competing clock or acts on telemetry deadlines — capture, count-in, launch quantise and follow actions are engine-scheduled; input timestamps convert via one per-platform latency model; hits enter one note-ingress port, never the edit-command queue.
- **Capacity & samples:** voices and effect instances are capacity-reserved and reused; effect instances are preallocated per slot, never created or destroyed by undo. Sample data is immutable, shared, decoded once; track regions stream via fixed ring buffers; entries are refcounted, reclaimed only after RT release; trim/normalise mint new hash-keyed entries.
- **Determinism & export:** strict IEEE build on both targets (no fast-math, controlled FMA); export renders through the same engine as live playback, only the sink differing; the null test includes export-vs-live to ±1 LSB.
- **Container & commands:** one versioned UTF-8 JSON file from one serializer (`format_version`, no absolute paths); assets by core-computed content hash via the single importer; save/autosave atomic, gated to command-quiescent points. Every mutation is a core command on a multi-level undo stack of inverse diffs — a gesture is one command; commands carry target end-states + sequence numbers, applied at most once. Storage via a file port; projects open under an exclusive lock.
- **Scheduler & voice lifetime:** probability, ratchet, swing, choke grouping and pattern length resolve in one core scheduler against seeded RNG streams; RT consumes resolved events and never re-evaluates; export uses the same streams. Voice lifetime is decided only on the RT side; streaming reads version to their requesting snapshot.
- **Output & gate:** one output device — changes reopen with transport position preserved, never silent fallback; an engine-owned per-buffer gate disables performance input and mic capture while Bluetooth is active, finalising takes visibly; focus loss pauses and never auto-resumes. Velocity is 1–127, tiers locked Soft 50 / Medium 90 / Hard 120 (Medium default).

## UX & Interaction Patterns

- Seven fixed tabs on every device (fixed order): Perform, Steps, Mix, Program, Session, Arrange, Library. Pane switching only — no scroll-to-reveal, no left rail, no horizontal scroll; every capability is reachable on the 6.5" cover screen; export is a card inside Arrange, not a tab. Transport is always visible, never moves, and survives pane and fold changes.
- Folded = single-column workflow; unfolded = pad grid + sequencer + one editor pane, mixer full-width; the transition preserves audio, transport, selection, scroll and in-progress edits.
- Pad states come from four owners: assigned (project), playing (RT telemetry — teal reserved exclusively for it), muted (engine), selected (UI-transient). Tier changes never alter recorded notes; a lane drag is one undoable command per gesture.
- Honesty: latency, sample rate, voice count and output route visible in the chrome in monospace; refusals name their reason; Bluetooth shows a persistent timing warning with capture visibly disabled; autosave state is visible. Dark-only theme; UI work extends the shared component tree, never a shell fork.

## Cross-Story Dependencies

- Stories run top to bottom: 1 and 2 (build topology, ports, Android shell + on-device UI spike) precede feature work; 3 underlies all state mutation; 4 feeds pad assignment, sampling and instruments; 5 is the substrate for playback, sequencer, recording, programs, mixer, clips, audio tracks and export.
- Story 16a (library UI + kit-pack import) sits between stories 15 and 16 in execution order.
- Story 17 (fold lifecycle) waits on Story 2's spike outcome — the deferred fold-layout gate.
- Story 16 (export + null harness) exercises the single render path and is a prerequisite for Story 19.
- Story 19 is the whole-system acceptance run against SPEC thresholds and spine conventions; it closes the epic.

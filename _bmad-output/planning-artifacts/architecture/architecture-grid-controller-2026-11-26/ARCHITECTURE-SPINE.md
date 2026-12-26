---
name: Grid Controller
type: architecture-spine
purpose: build-substrate
altitude: initiative
paradigm: hexagonal (ports & adapters) with an internal real-time/non-real-time boundary
scope: The whole Grid Controller v1 system — the shared audio core, the Windows test-bed shell, the Android (Fold7) shell, and the project container — as specified in `_bmad-output/specs/spec-grid-controller/`
status: final
created: 2026-11-26
updated: 2026-11-26
binds: [CAP-1, CAP-2, CAP-3, CAP-4, CAP-5, CAP-6, CAP-7, CAP-8, CAP-9, CAP-10, CAP-11, CAP-12, CAP-13, CAP-14, CAP-15]
sources:
  - _bmad-output/specs/spec-grid-controller/SPEC.md
companions:
  - .memlog.md
---

# Architecture Spine — Grid Controller

## Design Paradigm

**Hexagonal core with a hard real-time/non-real-time boundary.** One platform-neutral C++ core owns everything that must behave identically on both platforms: project model, engine (transport, scheduler, mixer graph, voices), DSP, sequencer, undo, and export. Windows (test bed) and Android (Fold7 APK) are thin shells that implement the core's ports and drive it. The UI is a client of the core — it issues commands and renders telemetry; it is never a second owner of state. Inside the core, one boundary splits the audio thread (RT) from everything else (non-RT). Every mutable state item has exactly one owner and one home (AD-24); every crossing between homes has a named rule.

## Invariants & Rules

### AD-1 — One core target, two thin shells [ADOPTED — spec constraint]

- **Binds:** all capabilities; spec constraint "one shared DSP and sequencer core", "platform-specific code is limited to audio I/O, file access, lifecycle, and UI shell"
- **Prevents:** DSP, sequencing, project, or undo logic being re-implemented or forked per platform; behaviour drift that breaks the CAP-13 null test and the CAP-1 identical-content guarantee
- **Rule:** All DSP, sequencing, project-model, undo, and export logic lives in one platform-neutral core target compiled into both shells. Platform-specific code may exist only for audio I/O, file/storage access, lifecycle (including fold/reflow handling), and UI shell entry. The shared JUCE component tree in `ui/` is consumed by both shells and owns all pane choreography.

### AD-2 — The engine outlives the UI [ASSUMPTION: mechanism]

- **Binds:** CAP-1 (process-death restore), CAP-14 (fold/unfold uninterrupted)
- **Prevents:** engine teardown or transport loss on fold/unfold, resize, rotation, or UI recreation
- **Rule:** The engine (audio graph + transport) is owned by a process-lifetime component, never by the Activity/Window. Configuration changes and UI recreation re-attach to the running engine without stopping, rebuilding, or reconfiguring it. The shell preserves selection, scroll position, and in-progress edits across re-attach. Process death recovers from the last autosave (CAP-1). OS interruptions (focus loss, calls, screen-off, sleep) follow AD-25, not this rule.

### AD-3 — The RT/non-RT boundary: lock-free, snapshot-exchanged [ASSUMPTION: queue discipline details]

- **Binds:** spec constraint "no allocate/lock/block on the real-time thread; lock-free cross-thread communication"; CAP-4 (±5 ms timing); CAP-11/CAP-12 (no dropouts)
- **Prevents:** allocation or mutexes on the audio callback; the UI mutating engine state directly; silent glitches
- **Rule:** The audio callback performs no allocation, locking, file I/O, or blocking wait. UI→engine traffic enters only via lock-free SPSC command queues and atomics; engine→UI traffic (playhead, meters, peaks) leaves only via lock-free telemetry snapshots. Engine state read by the RT path is exchanged as immutable copy-on-write snapshots swapped at buffer boundaries. No shared mutex crosses the RT boundary, and the UI never holds a mutable reference into engine state. The thread inventory is fixed: one UI thread, one engine thread, one RT audio callback, and a bounded set of analysis workers — command producers serialise onto the engine thread; the RT side reads only snapshots.

### AD-4 — Single time authority: sample position, both directions

- **Binds:** CAP-4 (±5 ms), CAP-8 (swing/probability), CAP-9 (quantise, count-in), CAP-10 (launch sync within one buffer), metronome
- **Prevents:** a second clock in the UI drifting from the audio clock; sync bugs between playhead display and audio; input timing that cannot be measured
- **Rule:** The engine owns the transport and derives all musical time from the audio stream's sample position. The UI reads time from engine telemetry, must not run a competing musical clock, and never acts on a deadline derived from telemetry — capture start, count-in completion, launch-quantise windows, and follow actions are scheduled by the engine from sample position. Live input events carry their capture timestamp from the shell; the core converts it to sample time via one documented input-latency model, identical per platform — the UI never synthesises musical time.

### AD-5 — Fixed-capacity audio graph: reserved capacity, refusal at the limit

- **Binds:** budgets (64 voices, 32/program, 8 tracks, 4+2 inserts, 4 sends); spec rule "degrade by refusing, with a visible reason, never silently"
- **Prevents:** silent degradation; per-platform differences at the limit; allocation in the playback path
- **Rule:** The mixer graph, voice pool, and effect instances are capacity-reserved at budget maxima and reused — reservation, not eager commit of every maximum (pool hydration is on-demand; AD-6). Exceeding any budget is refused with a visible reason, identically on both platforms. Nothing in the playback path allocates. Effect instances are never created or destroyed by undo/redo: each insert slot preallocates one instance per built-in type, type switches reselect the variant at a buffer boundary, and parameter-only undo restores parameters without resetting DSP tails. The metronome voice is preallocated outside the user voice budget and never competes with it.

### AD-6 — Sample data is immutable and shared [ASSUMPTION]

- **Binds:** 512 MB sample pool; CAP-2/3/6/7 (sample playback), CAP-11 (8 × 2-minute stereo tracks)
- **Prevents:** per-voice copies blowing the pool; OOM-vs-dropout behaviour differing per platform; unbounded RAM growth
- **Rule:** Voice-playable sample data is immutable and shared: it lives in the bounded RAM pool, voices reference it without copying, and it is decoded/resampled to the project rate once at import or first use — never per voice. Audio-track regions stream from disk through fixed preallocated ring buffers. Pool-entry lifetime and reclamation follow AD-19.

### AD-7 — Deterministic DSP

- **Binds:** CAP-13 (null test to ±1 LSB across platforms)
- **Prevents:** x64/ARM64 float-result divergence from fast-math or FMA contraction differences
- **Rule:** The core builds with strict IEEE settings on both targets — no fast-math, controlled FMA contraction — and runs identical algorithm code everywhere. Optimisation tables and seed constants are fixed. The cross-platform null test is the arbiter; if it fails, the build is wrong.

### AD-8 — Budget constants live once, in the core

- **Binds:** spec constraint "Windows 11 is a test bed held to the same ceiling"
- **Prevents:** a Windows-only build path allowing more voices/rates/features than the device
- **Rule:** Every budget constant (voices, tracks, inserts, sends, pool size, sample rates) is defined once in the core and is identical for both targets. The test bed is compiled to the device ceiling, so a test-bed pass predicts device behaviour.

### AD-9 — Project container: one versioned file, canonically hashed assets [ASSUMPTION]

- **Binds:** CAP-1 (cross-platform open, relink without path editing); spec constraint "structurally identical container, no absolute paths"
- **Prevents:** platform-proprietary fields; broken relink; two serializers drifting; two definitions of "the same asset"
- **Rule:** One core serializer produces a single versioned project file with a `format_version` field, no absolute paths, and no platform-proprietary fields; the doc is self-contained state (AD-10). Audio assets are referenced by content hash resolved through the sample library (AD-26). The content hash is computed only by the core over a canonical form defined once — raw source bytes for imported files, the core-produced WAV container for captured audio, evaluated before trim/normalise — and every import path (file, share sheet, microphone, export round-trip) routes through the single importer, so identical audio always yields one hash. Save and autosave are atomic (temp file + rename).

### AD-10 — All edits are commands through the core's undo stack

- **Binds:** CAP-1 (exact restore), CAP-5 (lane edits survive), CAP-9 (quantise undo restores timing exactly), multi-level undo/redo across edit and mixer
- **Prevents:** the UI mutating project state directly; undo gaps; memory/disk divergence; replay-log drift
- **Rule:** Every project mutation — edits, mixer moves, lane writes, tier changes, quantise — is a command executed by the core and pushed to a multi-level undo stack. The UI issues commands and renders telemetry. Serialization always writes post-command state (AD-17 gates when). A continuous gesture (fader drag, lane drag, region move) is exactly one command whose undo restores the pre-gesture state; intermediate preview values travel the command channel as non-undoable previews, so no state the user ever heard exists outside the command record. The project doc is the single source of truth; the undo stack stores inverse diffs, never a replay log.

### AD-11 — Storage access through a file-access port

- **Binds:** CAP-2 (SAF import, share sheet, drives), CAP-13 (export location), spec constraint (app-scoped storage, SAF)
- **Prevents:** absolute paths leaking into the core; filesystem assumptions that break on Android; two concurrent writers on one project
- **Rule:** The core operates on logical files only through a file-access port (open/read/write/enumerate/stream). Windows supplies a plain-FS adapter; Android supplies SAF plus app-scoped directories. No core module calls a platform path API. A project file is opened under an exclusive lock; a second instance opens the project read-only with a visible reason.

### AD-12 — One output device, engine-enforced routing rules

- **Binds:** CAP-15; spec constraint "Bluetooth playback-review only, sole output"; latency-flagging rule
- **Prevents:** split-output attempts; recording while Bluetooth is active; silent latency degradation; transport loss on device change
- **Rule:** Exactly one active output device at a time. Output changes (Bluetooth, USB-C, speakers, Windows default-device change) reopen the stream through the backend's callback with transport position preserved — playback continues, never a silent fallback. The engine renders at the project rate; the output backend converts to the device rate when it differs. Device-change detection is shell-owned and must not rely on a single framework notification (Windows reactivation gaps in stock JUCE). While the active output is Bluetooth, the engine gate (AD-21) disables performance capture and microphone recording and publishes a persistent timing-warning flag that the UI must show; WASAPI-shared and AAudio-legacy fallbacks are flagged visibly too.

### AD-13 — The latency envelope is a pinned contract on both targets

- **Binds:** platform-targets latency table; CAP-4; CAP-11/CAP-12
- **Prevents:** quietly unreliable timing; per-shell buffer/rate choices; measurement ambiguity
- **Rule:** The 128–256 frame buffer window is a request, not an acceptance gate: the app keeps requesting 256 frames and never silently clamps a device grant, which is reported with its numbers. The shipped grants are accepted — 3840 frames (80 ms, test bed) and 1536 frames (32 ms, Fold7) in exclusive mode. The enforced, measured timing clause is the ±5 ms touch-to-real-time input envelope (CAP-4); round-trip output latency is not measured, and the former 10 ms / 20 ms round-trip targets and 15 ms / 25 ms worst cases are retired as acceptance numbers. A configuration that misses a limit is reported to the owner with the numbers — never degraded silently. (Reconciled 2026-12-24, story 24 / retro A8a; spec memlog 124.)

### AD-14 — Build topology: CMake core, two consumers [ASSUMPTION]

- **Binds:** the Windows-test-bed-to-APK workflow
- **Prevents:** forked core build logic between platforms; unbuildable device builds from the same source
- **Rule:** CMake drives the core and the Windows shell; Gradle + CMake drives the Android shell; both consume the same core sources with no forked core build logic. The APK is signed with a self-managed key and installed by adb or shared as an APK - no store.

### AD-15 — Step semantics have one authority, with render-scoped seeds

- **Binds:** CAP-8 (probability 45–55%, swing, ratchet), CAP-13 (export = in-app playback)
- **Prevents:** the scheduler and the RT path each rolling the dice; export differing from live playback on probabilistic steps; mid-bar edits re-rolling resolved steps
- **Rule:** Probability, ratchet, swing, choke grouping, and pattern length are resolved in exactly one place — the core scheduler — against explicitly seeded RNG streams that are part of project/transport state and advance once per resolved event. The RT path consumes resolved events from the snapshot and never re-evaluates step semantics. Export resolves through the same scheduler and the same streams. Each render pass — live or export — seeds its streams deterministically from the project seed and pass start, so exports are reproducible and the null test is well-defined.

### AD-16 — One render path: export is live playback minus the sink

- **Binds:** CAP-13 ("sample-accurate to in-app playback")
- **Prevents:** an offline render loop that nulls cross-platform but not against in-app playback
- **Rule:** Export renders through the core engine — same scheduler, voice, mixer, and effect code paths, same block-boundary discipline, same latency compensation as live playback — with only the sink (file vs device) and wall-clock speed differing. The null test includes export-vs-live of the same project to ±1 LSB, not only platform-vs-platform.

### AD-17 — Serialization and export begin only at command-quiescent points

- **Binds:** CAP-1 (exact restore, no corrupt state); autosave and export correctness
- **Prevents:** a half-applied command or in-flight gesture being persisted or rendered; an un-undoable restored state
- **Rule:** Save, autosave, and export begin only when no command is mid-application, no gesture is in flight, and no capture session is pending commit — and they capture the project doc and undo-stack boundary atomically, so any restored autosave is a complete, undo-consistent state.

### AD-18 — Voice lifetime is decided only on the RT side

- **Binds:** CAP-6 (choke within one buffer), voice-budget accounting
- **Prevents:** the sequencer and the RT pool disagreeing about which voice is "previous"; choke/mute/steal semantics split across two components
- **Rule:** Trigger, choke cut, mute cut, and steal decisions are made exclusively on the RT side against the RT voice pool, reading only immutable snapshots of authored rules; live hits and sequenced hits share one enforcement point. The non-RT side may request termination, effective at the next buffer boundary, but never models or mutates voice state. An authored choke cut lands within one audio buffer of its trigger.

### AD-19 — Sample-pool entries: refcounted, reclaimed only after RT release

- **Binds:** 512 MB pool discipline; CAP-3 (trim/normalise); undo of sample edits; memory safety
- **Prevents:** eviction of an entry an RT voice is playing; two incompatible readings of "immutable sample data"
- **Rule:** Pool entries are immutable and refcounted; acquires and releases are performed by the RT voice pool on the RT thread; the non-RT library owner reclaims an entry only after the RT-visible refcount reaches zero. Trim and normalise never mutate an entry in place — they mint a new entry with a new content hash; undo of a sample edit restores the prior entry by reference, not by copy.

### AD-20 — Streaming reads are versioned to the snapshot that requested them

- **Binds:** CAP-11 (edit regions during playback)
- **Prevents:** an in-flight disk read landing audio outside the edited region; clicks at edit-during-playback seams
- **Rule:** Every streaming read is versioned to the region bounds of the snapshot that requested it; region commands never re-target reads in flight. The RT path transitions old→new bounds at a buffer boundary with a defined seam (play-out or boundary crossfade); reads re-issued after an edit restart from validated bounds.

### AD-21 — The output gate is continuous, engine-owned, evaluated per buffer

- **Binds:** CAP-3 (dropout-free takes), CAP-15 (clean disable/restore)
- **Prevents:** recording "succeeding" over Bluetooth; a half-open capture stream; gate truth split between shell and engine
- **Rule:** The output-mode gate is one engine-owned flag evaluated at every buffer boundary on the RT side. While Bluetooth is active, performance input is refused and an in-progress capture is finalised (committed truncated or rolled back, stated visibly) at the next boundary. Shells report device changes but never enforce or duplicate the gate; a gate change can never leave a half-open capture stream.

### AD-22 — Commands carry target states and sequence numbers

- **Binds:** CAP-10 (launch/stop correctness), undo trust
- **Prevents:** TOCTOU double-launches from stale telemetry; a user stop lost to a same-boundary follow action; double undo
- **Rule:** Commands carry explicit target end-states (never bare toggles) and a monotonic sequence number. The engine applies each at most once and resolves command-vs-scheduled-event conflicts at the same buffer boundary by command sequence. Telemetry frames carry the last-applied sequence watermark so the UI never issues a command based on state older than its last acknowledgement.

### AD-23 — Performance input enters through one note-ingress port

- **Binds:** CAP-4 (±5 ms on both platforms); AD-8's "a test-bed pass predicts device behaviour"
- **Prevents:** pad hits entering via the edit-command queue on one shell and a direct call on the other; test bed passing what the device fails
- **Rule:** All performance input (pad hits) enters through one core-defined note-ingress port with a lock-free, bounded-latency contract identical on both platforms. Hits may not route through the edit-command queue or direct engine calls. Touch-to-RT-trigger latency is budgeted and measured on both test bed and device.

### AD-24 — Every mutable state item has exactly one owner and one home

- **Binds:** CAP-4 (pad states), CAP-14 (re-attach consistency), undo/autosave scope
- **Prevents:** two components claiming one flag; "muted" meaning two different things; flags lost or resurrected across re-attach
- **Rule:** State lives in exactly one of three homes: project (persisted, command-mutated, undoable), engine (snapshot/telemetry-exchanged), or UI-transient (shell-preserved across re-attach, never in engine state, autosave, or undo). Bank and pane selection are UI-transient; pad mute and mute-group activity are engine state enforced on the RT path against sequenced and manual hits alike; every pad flag the UI renders comes from exactly one named home.

### AD-25 — One interruption path: OS events are engine commands

- **Binds:** Android focus loss, calls/alarms/notifications, screen-off; Windows sleep/resume, session lock
- **Prevents:** each shell inventing interruption handling; engine teardown on suspend; auto-resume after focus loss
- **Rule:** Audio focus loss pauses playback, preserves position, and never auto-resumes without user action; calls, alarms, and notifications follow the same path. Screen-off continuation is governed by a foreground service whose lifetime rules are pinned; mic capture is never assumed to survive backgrounding. Windows sleep/resume and session lock re-open the stream without engine teardown or transport loss. Interruption events enter the engine through the same command channel as every other mutation — exactly one interruption path.

### AD-26 — The sample library is one core-owned, hash-keyed index

- **Binds:** CAP-2 (searchable 500-file library, tags, metadata preserved); CAP-1 relink
- **Prevents:** tags living in project files on one platform and an app-scoped index on the other; two enumeration contracts
- **Rule:** The library index is core-owned, app-scoped, content-hash keyed, and versioned like the container, accessed through the file port (AD-11). Tags and search metadata live there, never in project files; project containers reference hashes only.

### AD-27 — The RT path keeps reserved headroom; background work yields

- **Binds:** 30-min sustained acceptance at 50% voice budget; thermal reality of the Fold7
- **Prevents:** long-running background analysis stealing CPU from audio; thermal saturation mid-session
- **Rule:** The RT path carries reserved CPU headroom on the device; background analysis is chunked, yieldable, and preemptible by RT, and is never scheduled as unbounded work during playback. Verified by the 30-minute sustained acceptance run.

## Consistency Conventions

| Concern | Convention |
| --- | --- |
| Naming | Namespace `gc::core::*`, one namespace per module (`project`, `engine`, `dsp`, `seq`, `undo`, `io`); entities carry stable 64-bit IDs assigned once by the core, never recycled |
| Data & formats | Persisted musical time is integer samples at project rate (`int64`); velocity is integer 1–127 with locked tier constants Soft 50 / Medium 90 / Hard 120, Medium the default for a new project; the project doc is UTF-8 JSON in a single container with a `format_version` field; asset references are hex content hashes; every refusal surfaces a visible reason string — never silent fallback |
| State & cross-cutting | All project mutation via core commands (AD-10); RT/non-RT only through AD-3 channels; logging goes to an app-scoped log directory off the RT thread; budget limits are core constants (AD-8); acceptance thresholds (200 ms audition, 500-file import, ≤5 s load, ≤6 s cold start, 30-min sustained, latency worst cases) are measured by the test plan — the spine binds the mechanisms |

## Stack

| Name | Version |
| --- | --- |
| C++ | C++20 |
| Licence rule | permissive only - MIT / BSD / zlib / Apache-2.0 / public domain; AGPL/GPL inadmissible (owner decision 2026-12-25) |
| UI and core toolkit | own code (`ui/fw/`, `core/base/`, `core/project/audio/`); JUCE 9.0.6 (AGPLv3) being removed - Epic 3, stories 40-50 |
| doctest | 2.4.12 (MIT) |
| minimp3 | commit 43ca0d8b20ff6a03c69de11f355364fc290c0cb7 (CC0-1.0 / public domain; single header vendored in story 44 under third_party/minimp3/) |
| miniz | 3.1.2, commit 77d0dce8627735138c51770d1799a1ef48f2117d (MIT; amalgamation vendored in story 43 under third_party/miniz/) |
| stb_truetype | v1.28, commit 21866938dc8288aec83f31bb02e655a0d3847cd7 (public domain / MIT-0; vendored in story 41; the ui/fw text stack in story 45 is built on it via gc_stb_truetype) |
| Windows toolchain | MSVC (VS 2022); WASAPI exclusive via the own port |
| Android toolchain | NDK r30 (LTS), AGP 8.13.2 / Gradle 9.5.1 (corrected from 8.13 — see memlog); 16 KB-aligned (default from r28+, never assume 4 KB `PAGE_SIZE`) |
| Android API | compile/target 37, minSdk 36 [ASSUMPTION — device baseline corrected to Android 17 / One UI 9.0 by owner] |
| Build | CMake ≥ 3.28 pinned for Windows long-path Ninja; Gradle + CMake (Android shell) |

## Structural Seed

```mermaid
flowchart TD
  W["Windows shell<br/>test-bed exe"] -- "drives" --> C["Core<br/>project · engine · dsp · seq · undo"]
  A["Android shell<br/>APK"] -- "drives" --> C
  C -- "defines ports" --> P["audio I/O · file access ·<br/>lifecycle / platform services"]
  W -. "implements" .-> P
  A -. "implements" .-> P
```

```mermaid
flowchart LR
  UI["UI thread"] -- "SPSC commands" --> E["Engine (non-RT)"]
  E -- "swap at buffer boundary" --> S[("immutable snapshots")]
  RT["Audio callback (RT)"] -- "reads only" --> S
  E -- "lock-free telemetry" --> UI
```

```text
grid-controller/
  core/          # platform-neutral C++ target — the single source of behaviour
    project/     # container, undoable commands, serializer, library index
    engine/      # transport, scheduler, mixer graph, voice pool, output gate
    dsp/         # built-in effects, instruments, determinism-critical math
    seq/         # patterns, steps, clips, follow actions, RNG streams
    io/          # port interfaces: audio I/O, note ingress, file access, platform services
  ui/            # shared JUCE component tree — a client of the core
  shells/
    windows/     # test-bed exe: WASAPI adapter, plain-FS adapter, device-change polling
    android/     # APK: AAudio adapter, SAF adapter, foreground service, fold handling
  tests/         # core unit tests + cross-platform determinism/null tests
```

## Capability → Architecture Map

| Capability | Lives in | Governed by |
| --- | --- | --- |
| CAP-1 project container, autosave | core `project` + shell storage adapters | AD-9, AD-10, AD-11, AD-17 |
| CAP-2 sample library, import | core pool/decode + library index + shell (SAF, share sheet, drives) | AD-6, AD-19, AD-26 |
| CAP-3 microphone sampling | shell audio input + core trim/normalise | AD-19, AD-21 |
| CAP-4 pad grid, timing | shell UI + core engine | AD-2, AD-3, AD-4, AD-23 |
| CAP-5 velocity tiers, lane | core (authored data) + shell UI | AD-10 |
| CAP-6 drum program | core `engine`/`dsp` | AD-5, AD-6, AD-18 |
| CAP-7 melodic instrument | core `engine`/`dsp` | AD-5, AD-6 |
| CAP-8 step sequencer | core `seq` | AD-4, AD-15 |
| CAP-9 real-time record, quantise | core + shell | AD-4, AD-10, AD-17 |
| CAP-10 clips, follow actions, capture | core `seq` | AD-4, AD-22 |
| CAP-11 audio tracks | core streaming + shell storage | AD-6, AD-20 |
| CAP-12 mixer, inserts, sends | core `engine`/`dsp` | AD-5, AD-7, AD-8, AD-18 |
| CAP-13 export | core | AD-7, AD-15, AD-16, AD-17 |
| CAP-14 fold lifecycle | shells + core engine | AD-2, AD-24 |
| CAP-15 Bluetooth playback | shell routing + engine gate | AD-12, AD-21 |
| Latency envelope (both targets) | shells + core engine | AD-13, AD-27 |
| OS interruptions, lifecycle | shells + core engine | AD-25 |

## Deferred

- **Per-effect DSP internals** (filter topologies, reverb algorithm, compressor design) — build-time decisions; only AD-7 determinism and AD-5 capacity bind now.
- **Project-doc field names, schema details, container compression** — the code owns these once it exists; only AD-9's version field, hash canonicalisation, and atomicity bind.
- **Background-analysis worker design** (waveform peaks, normalisation analysis) — must respect AD-3 and AD-27 (chunked, yieldable, preemptible); design deferred to build.
- **UI toolkit internals** (layout system, theming, pane choreography) — deferred pending the on-device JUCE-UI spike; **gate: both fold-state layout stories wait on the spike's outcome before starting**. Edge-to-edge inset handling is part of this spike (targetSdk 37 enforces it).
- **Velocity-capture experiments** (contact-area, accelerometer, repeated-tap) — deferred by the spec; not architecture scope now.
- **CI pipeline and device farm** - none needed for the single-owner workflow; revisit if a second machine or more devices appear.
- **Import decoder robustness** — JUCE's built-in MP3 decoder is patent-free and cross-platform but not fully standards-compliant; import decodes defensively (bounded, off-RT, reject with visible reason). Windows Media Foundation as fallback via the file port if needed — verify at the first build spike.

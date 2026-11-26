# Adversarial Architecture Review — Grid Controller Spine

- **Reviewed:** `ARCHITECTURE-SPINE.md` (AD-1…AD-14) against `SPEC.md`, `capability-scope.md`, `platform-targets.md`, `velocity-model.md`
- **Method:** For each state item and each crossing point the spine leaves underdetermined (who owns a mutable entity, which thread computes a semantic, when a snapshot may be observed), two units one level down were constructed such that **each unit independently satisfies every AD to the letter**, yet the pair cannot be merged without one of them changing. Every pair found is recorded as a hole with the AD that closes it.
- **Date:** 2026-11-26

---

## Verdict

**HOLES FOUND — the spine is not yet a sufficient build substrate.** AD-1…AD-14 correctly fix the *topology* (one core, two shells, RT boundary, command path, budgets) but underdetermine *ownership of mutable entities one level down*: who computes step semantics, when the serializer may observe the doc, who reclaims sample memory, whose hands may cut a voice, what a command means when telemetry is stale. 16 incompatibility pairs found: 4 critical, 6 high, 4 medium, 2 low. Remedy: **10 new ADs (AD-15…AD-24) + 4 tightenings (AD-4, AD-5, AD-9, AD-10)**, each with a proposed one-line Rule below.

---

## Critical findings

### F1 — Two roll-of-the-dice authorities: scheduler pre-resolves probability, RT re-rolls at trigger time
**Severity: CRITICAL** · Breaks: CAP-8 acceptance (45–55% over 1000 triggers), CAP-13 (export vs in-app playback), AD-7's purpose

- **Unit A — `core/seq::StepScheduler` (non-RT engine thread).** Resolves each step one buffer ahead: evaluates probability with an xoshiro128** stream seeded `hash(projectSeed, stepId, absoluteStepIndex)`, expands ratchets into sub-events with spacing, applies swing offsets, and publishes the resolved event list into the next immutable snapshot. Compliant: no allocation/lock on RT (AD-3 — it isn't on RT), all musical time from sample position (AD-4), fixed seed constants (AD-7), no project mutation (AD-10).
- **Unit B — `core/engine::VoiceDispatcher` (RT callback).** Receives raw step fields (probability, ratchet count) in the snapshot and re-evaluates at trigger time using a stateless hash `hash(samplePos, voiceId)` as the roll, because pre-resolved lists cannot honour a step edit committed inside the current lookahead window. Compliant: pure computation from snapshot data — no allocation, no lock, no I/O (AD-3); sample-time derived (AD-4); deterministic fixed hash (AD-7); reads only (AD-10).
- **Collision.** Both units are individually correct readings of AD-3/AD-4/AD-7 ("random seeds are fixed constants" pins *seeds*, not *which component owns the stream*). Consequences of the pair: the scheduler rolls "no hit" for a 50% step but the RT dispatcher re-rolls and fires it (or vice versa) → the sequenced pattern the user hears is not the pattern any component modelled; export (which follows A) and live playback (which follows B) diverge, so an export is no longer "sample-accurate to in-app playback" (CAP-13 success) even though the cross-platform null test passes; a mid-bar step edit re-rolls steps that already resolved. Also unowned: ratchet sub-event spacing and probability re-roll on undo/redo of a step edit.
- **AD implied — NEW AD-15.** Rule: *"Step semantics (probability, ratchet, swing, choke grouping, pattern length) are resolved in exactly one place — the core scheduler — against explicitly seeded RNG streams that are part of project/transport state and advance once per resolved event; the RT path consumes resolved events from the snapshot and never re-evaluates step semantics, and export resolves through the same scheduler and the same streams."*

### F2 — Autosave serializes between the halves of one command: half-applied state persisted, un-unbable after restore
**Severity: CRITICAL** · Breaks: CAP-1 (exact restore, no corrupt state), AD-10's guarantee after process death

- **Unit A — `core/project::AutosaveService` (timer thread).** Every 60 s takes the project doc, serializes it with the one core serializer to a memory buffer under a plain non-RT mutex, then writes temp+rename through the file-access port off-thread. Compliant: atomic write (AD-9), file port only (AD-11), same serializer both platforms (AD-1), nothing RT crosses the mutex (AD-3 — the mutex guards non-RT doc state only).
- **Unit B — `core/undo::CommandExecutor` (engine executor thread).** Applies commands to the doc and pushes to the undo stack, including compound operations applied in stages: a capture-take commit builds the command from the RT capture ring, applies the notes to the doc, then pushes the undo record; `QuantiseApply` computes then applies per track. Compliant: every mutation is a command on the stack (AD-10), post-command state is what's serialized *whenever the serializer runs between commands* (AD-10's letter).
- **Collision.** No AD orders the autosave timer against command application. The timer can serialize (a) between "applied to doc" and "pushed to undo stack" — the file then contains notes the restored session cannot undo (undo stack was RAM-only; process death wiped it), or (b) mid-compound-command — the file contains a quantise applied to tracks 1–3 of 4, with no undo record to reverse any of it. CAP-1's "restores with no corrupt state" and "resume exactly where they left off" fails on a plain unlucky timer tick. AD-10's "serialization always writes post-command state" is ambiguous exactly when it matters: between the two halves of one logical operation.
- **AD implied — NEW AD-17.** Rule: *"Serialization (save, autosave) and export begin only at command-quiescent points — no command mid-application, no gesture in flight, no capture session pending commit — and the snapshot captures the project doc and the undo-stack boundary atomically, so any restored autosave is a complete, undo-consistent state."*

### F3 — Export render loop and live playback loop obey every AD and still produce different audio
**Severity: CRITICAL** · Breaks: CAP-13 success ("sample-accurate to in-app playback"), the headline acceptance signal

- **Unit A — `core/export::OfflineRenderer`.** Drives the engine in a pull model at 2048-frame blocks for speed, through a file-sink implementation of the audio-I/O port, with lookahead horizon sized to its block; because there is no listener, it renders without dry-path delay alignment. Compliant: identical DSP code, strict IEEE, fixed seeds (AD-7); file sink via port (AD-11); no allocation issue since there is no RT constraint to violate (AD-3 vacuously holds); budgets untouched (AD-5/AD-8).
- **Unit B — `core/engine::LiveGraph`.** Renders at 128–256-frame device blocks (AD-3/AD-6); a look-ahead built-in effect (compressor with 5 ms look-ahead) delays the dry path to keep internal alignment, i.e. latency compensation is part of the live render.
- **Collision.** AD-7 pins float arithmetic; nothing pins *render-path identity*. The two loops differ in block size (per-buffer smoothing/one-pole state update rates differ unless DSP is strictly per-sample), look-ahead compensation (A omits it, B bakes it in → export starts at a different alignment or offsets the whole mix), and scheduling horizon (A resolves events on a 2048-frame horizon, B on 128 — interacts with F1's RNG streams if stream advance is per-buffer). Cross-platform export nulls fine (both platforms run A identically) while export-vs-livePlayback fails — and no current AD tests that pair.
- **AD implied — NEW AD-16.** Rule: *"Export renders through the core engine — same scheduler, voice, mixer, and effect code paths, same block-boundary discipline, and the same latency compensation as live playback — with only the sink (file vs device) and wall-clock speed differing; the null test includes export-vs-live of the same project to ±1 LSB, not only platform-vs-platform."*

### F4 — Two owners of sample-pool entry lifetime: eviction on the library side, references taken on the RT side
**Severity: CRITICAL** · Breaks: memory safety (use-after-free class), CAP-3 normalise/trim, undo of sample edits, 512 MB pool discipline (AD-6)

- **Unit A — `core/project::SampleLibraryManager` (non-RT pool owner).** Owns the 512 MB pool; LRU-evicts entries whose refcount (an atomic, touched at snapshot-build time by the executor when it builds a snapshot referencing the sample) reaches zero, so an import that would exceed 512 MB reclaims unused takes instead of refusing. Compliant: immutable shared data, no per-voice copies (AD-6), atomics only, no RT lock (AD-3), refusal-with-reason only for genuinely unallocatable cases (AD-5).
- **Unit B — `core/engine::VoicePool` (RT).** On voice start reads the sample pointer from the current snapshot and plays; a pad hit can start a voice at any buffer, including one *after* the snapshot that authorised it was superseded. Compliant: preallocated pool, no allocation in the playback path (AD-5), reads snapshots/atomics only (AD-3).
- **Collision.** The ADs never say **who acquires the reference and when**. Timeline: executor builds snapshot S1 (refcount on sample X reflects S1's users) → user's pad hit starts a voice on X in buffer N+3 → a pattern edit in S2 drops X's refcount → Unit A evicts and frees X while the RT voice is mid-playback → glitch or UAF. Variant pair inside the same hole: `project::EditOps::Normalise` writes its gain pass **in place** over a 30 s pool entry (no allocation, no RT involvement — claims AD-6's "immutable" means "post-assignment to voices"), keeping a private undo copy; whereas the alternative reading (AD-6 literal: voice-playable data is immutable, period) requires minting a new entry per edit. The two readings produce incompatible memory models and incompatible undo identity (copy-in-record vs by-reference), and the in-place variant is only safe under a refcount protocol that no AD defines.
- **AD implied — NEW AD-19.** Rule: *"Sample pool entries are immutable, refcounted with acquires and releases performed by the RT voice pool itself on the RT thread, and reclaimed only by the non-RT library owner after the RT-visible refcount reaches zero; trim/normalise never mutate an entry in place — they mint a new entry with a new content hash, and undo of a sample edit restores the prior entry by reference, not by copy."*

---

## High findings

### F5 — Choke groups and voice stealing: seq models voice lifetime, RT enforces it, live pad hits know neither
**Severity: HIGH** · Breaks: CAP-6 ("choke group cuts the previous voice within one audio buffer"), voice-budget accounting

- **Unit A — `core/seq::ChokeEnforcer` (non-RT).** When a step in a choke group fires, the scheduler marks the previously sounding voice of that group for immediate cut by writing a termination request into the next snapshot. Compliant: snapshot exchange (AD-3), sample-time scheduling (AD-4), no project mutation (AD-10).
- **Unit B — `core/engine::VoicePool` (RT).** Owns stealing (65th voice evicts the oldest-releasing) and choke cuts at trigger time by scanning its active-voice list, because only the RT side knows which voices are actually sounding right now. Compliant: preallocated pool, refusal at the limit with reason (AD-5), no lock/allocation (AD-3).
- **Collision.** "Which voice is 'the previous voice'?" has two answers: A's model list (pattern-derived, blind to live pad hits — a pad-triggered voice in the same choke group is invisible to it) and B's active list (authoritative but unknown to the scheduler). With 128-frame buffers the snapshot-routed cut (A) can land one to two buffers late when the executor is busy, missing the one-buffer CAP-6 bound; a live-hit-versus-step choke pair is enforced by B only if B happens to know the group — a rule table split across two components. Steal decisions also silently change which voices survive at the 64-voice limit, and nothing says the non-RT side may not *model* voice state (it will, inevitably, for the UI's pad glow).
- **AD implied — NEW AD-18.** Rule: *"Voice lifetime decisions — trigger, choke cut, mute cut, steal — are made exclusively on the RT side against the RT voice pool, reading only immutable snapshots of authored rules; the non-RT side may request termination, effective at the next buffer boundary, but never models or mutates voice state, and authored choke semantics are enforced at trigger time so live hits and sequenced hits share one enforcement point."*

### F6 — Region move/trim during streaming playback: an in-flight disk read belongs to a region version that no longer exists
**Severity: HIGH** · Breaks: CAP-11 (trim/move/loop against the grid while playing), seam correctness at buffer boundaries

- **Unit A — `core/engine::StreamFeeder` (non-RT I/O worker).** Reads region audio through the file-access port and fills fixed preallocated ring buffers; each fill positions itself from the *latest* snapshot's region bounds. Compliant: file I/O off the RT thread (AD-3), fixed rings (AD-6), logical files only (AD-11).
- **Unit B — `core/project::RegionCommands`.** `MoveRegion`/`TrimRegion`/`LoopToggle` mutate the doc and publish a new snapshot at the next buffer boundary. Compliant: command path (AD-10), snapshot exchange (AD-3), no RT blocking.
- **Collision.** A fill request issued against old bounds completes *after* the swap: the ring now holds samples beyond the trimmed region end, or from the old region start (possibly a different asset after a relink), and the RT path loops at ring content — a click or wrong audio at every edit-during-playback seam. Nothing in AD-3/AD-6 versions a streaming read to the snapshot that requested it, defines the old→new transition seam, or says whether a region under active playback may be edited at all (refuse-with-reason is one legal reading, buffer-boundary transition another — both compliant, incompatible).
- **AD implied — NEW AD-20.** Rule: *"Every streaming read is versioned to the region bounds of the snapshot that requested it; region commands never re-target reads in flight — the RT path transitions old→new bounds at a buffer boundary with a defined seam (play-out or boundary crossfade), and reads re-issued after an edit restart from validated bounds."*

### F7 — Bluetooth output flips mid-take: shell closes the mic, engine keeps the take, the project keeps the silence
**Severity: HIGH** · Breaks: CAP-3 (dropout-free 30 s takes), CAP-15 (clean disable/restore), AD-12's intent

- **Unit A — `shells/android::AudioRouter`.** On Bluetooth becoming the active output, stops and closes the AAudio input stream (platform-correct: never hold an open mic into a routing change), then reports the device change upward. Compliant: audio-I/O management is shell territory (AD-1), file/stream access via ports (AD-11), it is *assisting* AD-12's disable rule.
- **Unit B — `core/engine::CaptureController`.** Evaluates the output-gate only where AD-12 says — at command time: `RecordStart` while Bluetooth is active is refused with a visible reason; a take already in progress continues, because its capture ring is fed from the audio-I/O port, which — after Unit A acted — now delivers silence. Compliant: gate enforced engine-side per AD-12's letter, no RT violation.
- **Collision.** AD-12 says *what* is disabled while Bluetooth is active but not (a) whether shells may additionally enforce it, (b) what happens to an **in-progress take** when the gate closes, (c) who owns gate truth. Outcomes of the pair: half-real/half-silence take committed as a normal asset; or 10 seconds of silence autosaved (via F2's unsupervised writer) with no undo; or, in the mirror pairing (shell relies on the engine gate, engine assumes the shell closed the stream), recording "succeeds" audibly over Bluetooth — the exact scenario AD-12 exists to make impossible, and it fails silently. Mid-take output switching also has no defined take-finalisation semantics (commit truncated? roll back? visible reason?).
- **AD implied — NEW AD-21.** Rule: *"The output-mode gate is one engine-owned flag evaluated at every buffer boundary on the RT side: while Bluetooth is active, performance input is refused and an in-progress capture is finalised (committed truncated or rolled back, stated visibly) at the next boundary; shells report device changes but never enforce or duplicate the gate, and a gate change can never leave a half-open capture stream."*

### F8 — Telemetry is one buffer stale and commands are toggles: double-tap launches a clip twice, undo un-does the wrong edit
**Severity: HIGH** · Breaks: CAP-10 (launch/stop correctness), multi-level undo trust

- **Unit A — `ui::ClipGrid`.** Renders play state from telemetry (up to one frame + one buffer stale) and debounces double-taps against that stale render; `LaunchClip` is issued as a toggle because the engine "knows better". Compliant: SPSC commands (AD-3), commands through the core (AD-10), no UI clock (AD-4).
- **Unit B — `core/seq::SessionLauncher`.** Evaluates each command against engine state at execution time: `LaunchClip` on a playing clip stops it. Compliant: launch quantisation from sample time (AD-4), same-boundary application within one buffer (CAP-10's letter).
- **Collision.** TOCTOU: user taps launch, telemetry still says "stopped", user taps again to *stop*, first command executes then the second arrives → net effect re-launch (voices burned, follow actions re-armed). Inverse pairing (UI sends target-state, engine also re-derives) yields double application. Second scenario, same hole: a user `StopClip` and a scheduler follow-action `Launch` land in the same buffer-boundary window; command ordering vs scheduled-event ordering within one boundary is unspecified, so the engine applies both — losing the user's stop. Third: two fast Undo presses; UI reads stack depth from stale telemetry, second Undo executes against a newer stack position than the UI assumed. AD-3 defines the *channels*; no AD defines command *semantics* (target-state vs toggle), deduplication, ordering, or UI acknowledgement.
- **AD implied — NEW AD-22.** Rule: *"Commands carry explicit target end-states (never bare toggles) and a monotonic sequence number; the engine applies each at most once, resolves command-vs-scheduled-event conflicts at the same buffer boundary by command sequence, and telemetry frames carry the last-applied sequence watermark so the UI never issues a command based on state older than its last acknowledgement."*

### F9 — A fader drag is forty "mixer moves" or one gesture: undo granularity, autosave, and export all observe different answers
**Severity: HIGH** · Breaks: CAP-12 (mixer state round-trips exactly), CAP-13 (export = what was heard), undo usefulness

- **Unit A — `ui::FaderController`.** Streams drag position via an atomic parameter path (AD-3-compliant: "atomics" are a sanctioned channel) and issues one `SetLevel` command on release, so undo collapses a whole gesture.
- **Unit B — `core/undo::CommandLog`.** Applies AD-10 literally — "every … mixer move … is a command" — and logs each received level change as its own undoable command, because a streamed value that mutated the mix *was* a project mutation, and AD-10 forbids mutations outside commands.
- **Collision.** The two readings of "mixer move" are both compliant and mutually exclusive: undo granularity (gesture vs per-tick), undo-stack depth burned by one drag, and — sharper — what the *serializer and exporter may observe*: A's mid-gesture atomic writes changed the audible mix without any command existing, so an autosave or export started mid-drag persists/renders a transient state that no command ever recorded (undo after restore doesn't contain it; export differs from the pre-drag project state). The same ambiguity applies to velocity-lane drags and region moves. AD-10 needs the gesture boundary written down.
- **AD implied — TIGHTEN AD-10.** Append: *"A continuous gesture (fader drag, lane drag, region move) is exactly one command whose undo restores the pre-gesture state; intermediate preview values travel the same command channel as non-undoable previews, so no state the user ever heard exists outside the command record."* (Pairs with AD-17, which makes serialization/export wait out an in-flight gesture.)

### F10 — Pad hits enter through the command queue on one shell and a direct note port on the other: the test bed passes what the device fails
**Severity: HIGH** · Breaks: CAP-4 (±5 ms), AD-8's purpose (test bed predicts device), AD-1's spirit

- **Unit A — `shells/windows::TouchAdapter`.** Synthesises pad hits from mouse/touch and calls a core note-entry function directly from the UI thread (engine queues internally). Compliant: shell entry/lifecycle is sanctioned platform code (AD-1), no RT violation (the core does its own queuing), UI shell scope (AD-3 untouched).
- **Unit B — `shells/android::PadBridge`.** Sends pad hits as `TriggerPad` SPSC commands through the same queue as edits, because "the UI issues commands" (AD-10) and that is the one documented ingress. Compliant: SPSC only (AD-3), commands (AD-10).
- **Collision.** Nothing names the performance-ingress path, so the two shells legitimately diverge: Windows hit latency = UI→executor wake (~1–5 ms jitter), Android = command queue→executor→RT (~10+ ms under load) → CAP-4's ±5 ms passes on the test bed and fails on the device, defeating AD-8's "a test-bed pass predicts device behaviour". Both shells are "thin" by their own reading; the core never declared the one true hit port or its latency contract.
- **AD implied — NEW AD-23.** Rule: *"All performance input (pad hits) enters through one core-defined note-ingress port with a lock-free, bounded-latency contract identical on both platforms; shells and UI may not route hits through the edit-command queue or direct engine calls, and touch-to-RT-trigger latency is budgeted and measured on both test bed and device."*

---

## Medium findings

### F11 — Undo of an insert swap meets the preallocated effect instance: variant-pool vs blob-reinit read AD-5's "reused" oppositely
**Severity: MEDIUM** · Breaks: CAP-12 (mixer state round-trips exactly; reverb tails), undo exactness for stateful DSP

- **Unit A — `core/engine::FxRack` (variant pool).** Preallocates one instance of each built-in type per insert slot (6 × (4×8+2) = 204 instances, fixed at construction); a type change just reselects the variant — no allocation, ever (AD-5's letter: "preallocated at budget maxima and reused"). Compliant.
- **Unit B — `core/engine::FxRack` (blob reinit).** One generic processing slot per insert; the effect is a stateless kernel plus a parameter blob; type change reinitialises the blob at a buffer boundary — also no allocation (a different, equally literal reading of "reused"). Compliant.
- **Collision.** AD-10 says undo restores state; for stateful DSP, "state" is undefined. A's undo of "remove Delay" re-selects the Delay variant whose feedback buffer holds stale audio from before the edit → the reverb/delay tail pops back, and the restored mix differs audibly from the pre-edit mix; B's undo wipes smoothing and tail state on *every* parameter restore → zipper noise and a truncated tail after any undo. Both satisfy AD-5, AD-7, AD-10; neither can satisfy "mixer state round-trips exactly" for tails without a rule.
- **AD implied — TIGHTEN AD-5.** Append: *"Effect instances are never created or destroyed by undo/redo — each insert slot preallocates one instance per built-in type, type switches reselect the variant at a buffer boundary, parameter-only undo restores parameters without resetting DSP tails, and the metronome voice is preallocated outside the user voice budget and never competes with it."*

### F12 — Bank selection and pad mute: two ownership claims for the same glowing squares
**Severity: MEDIUM** · Breaks: CAP-4 ("always seeing whether each pad is assigned, playing, muted, or selected"), CAP-14 re-attach consistency

- **Unit A — `core/engine::PadState`.** Bank index, mute-group activity, and per-pad mute live in engine snapshots because mute must cut RT voices; the UI renders pad flags purely from telemetry. Compliant: engine owns playback-relevant state, UI renders (AD-3, AD-10).
- **Unit B — `ui::PadGridModel`.** Bank and selection are UI session state (AD-2 itself says "the shell preserves selection…", implying UI ownership), and pad "muted" means "pads won't trigger" — enforced by the UI declining to send hits, with sequencer steps on the muted pad still sounding. Compliant: not a project mutation, so AD-10 doesn't claim it; no engine state touched (AD-3).
- **Collision.** After fold/unfold re-attach (AD-2), Unit A's UI asks the engine for the bank while Unit B's shell restores its own copy — two disagreeable sources for one flag. Worse, "muted" means two different things: A silences the pad entirely (RT-enforced, choke-group aware); B only suppresses manual hits while the sequencer keeps firing the pad — the user sees "muted" and still hears it, or vice versa after re-attach. CAP-4's four pad states have no owner assignment, and AD-2/AD-10 point at different owners for overlapping flags.
- **AD implied — NEW AD-24.** Rule: *"Every mutable state item has exactly one owner and one home — project (persisted, command-mutated), engine (snapshot/telemetry-exchanged), or UI-transient (shell-preserved across re-attach, never in engine state, autosave, or undo): bank and pane selection are UI-transient; pad mute and mute-group activity are engine state enforced on the RT path against sequenced and manual hits alike; each pad flag the UI renders comes from exactly one named home."*

### F13 — Count-in owned twice: the UI starts recording when its rendered beat ends, the engine when the sample says so
**Severity: MEDIUM** · Breaks: CAP-9 (count-in, first-hit placement), CAP-3 (sample-accurate against metronome)

- **Unit A — `ui::CountInOverlay`.** Renders the 4-beat count-in from telemetry playhead and, when the fourth rendered beat completes, sends `RecordStart`. Defensible: it *reads* time from telemetry (AD-4's letter) and runs no second clock.
- **Unit B — `core/engine::RecordController`.** Treats `RecordStart` as "begin count-in now"; the engine schedules capture start at the exact post-count-in sample boundary and publishes count-in state for the UI to render. Compliant: engine owns musical time (AD-4).
- **Collision.** Both units believe they own "when does the take begin". A's render-driven decision jitters by a frame and can start the take one buffer early/late; paired with B's engine-side scheduling, the first pad hit lands relative to a start neither agreed on, and undo/quantise inherit the skew. AD-4 bans a "competing musical clock" but not *acting* on telemetry-derived deadlines — the loophole A drives through.
- **AD implied — TIGHTEN AD-4.** Append: *"The UI renders time but never acts on a deadline derived from telemetry: capture start, count-in completion, launch-quantise windows, and follow actions are scheduled by the engine from sample position."*

### F14 — The content hash has two definitions: raw bytes vs canonical audio, file importer vs capture pipeline
**Severity: MEDIUM** · Breaks: CAP-1 (relink), CAP-2 (library dedup), 512 MB pool accounting

- **Unit A — `core/project::FileImporter`.** Hashes raw source file bytes (header, metadata chunks and all) — the honest identity of "this file". Compliant: core-only hashing, content-hash refs (AD-9).
- **Unit B — `core/io::CapturePipeline` + `core/project::LibraryIndex`.** Mic takes (CAP-3) have no source file until someone writes one; the pipeline hashes the canonical WAV container it produces *before* trim/normalise, and the share-sheet import path re-wraps containers before hashing, so "the same audio" can enter with two different hashes — or, worse, metadata-only-differing files dedup to one hash and one of two audibly identical assets silently disappears from the library index.
- **Collision.** AD-9 mandates content-hash refs but never defines the hash's canonical input or who computes it. Consequences: the same take imported twice occupies two pool entries (pool pressure at 512 MB); a project moved between platforms relinks to a different-but-equivalent asset or fails relink; normalisation identity (pre- vs post-gain) is decided differently by each unit.
- **AD implied — TIGHTEN AD-9.** Append: *"The content hash is computed only by the core, over a canonical form defined once (raw source bytes for imported files; the core-produced WAV container for captured audio, evaluated before trim/normalise), and every import path — file, share sheet, microphone, export round-trip — routes through the single importer so identical audio always yields one hash."*

---

## Low findings

### F15 — Autosave content depends on the undo design: full doc vs base+replay-log
**Severity: LOW** · Breaks: AD-9's "one versioned project file" predictability across versions

- **Unit A — `core/undo::DiffStore`.** Undo records store inverse diffs; autosave serialises the doc alone. Compliant everywhere.
- **Unit B — `core/undo::ReplayLog`.** State = base + folded commands; autosave serialises base+log (smaller files, same "single versioned file"). Compliant everywhere — until replay semantics drift across `format_version` upgrades and CAP-1's "resume exactly" quietly depends on replay determinism that AD-7 never promised.
- **Collision.** Both write one versioned file; the *contract* of that file (self-contained state vs replayable log) is unspecified, and the two designs are incompatible at restore time.
- **AD implied — TIGHTEN AD-10** (third clause): *"The project doc is the single source of truth; the undo stack stores inverse diffs, never a replay log, and no doc state exists outside a command boundary."*

### F16 — The metronome counts against the voice budget it is measured by
**Severity: LOW** · Breaks: CAP-8 (swing measured against the click), silence-free refusal semantics at the 64-voice limit

- **Unit A — `core/engine::ClickVoice`.** Metronome preallocated outside the user budget, always audible at the limit. Compliant (a defensible reading of AD-5).
- **Unit B — `core/engine::ClickTrack`.** Click occupies one of the 64 preallocated voices. Also compliant — the budget maxima are just maxima.
- **Collision.** At 63 user voices + click needed: one design keeps the click, the other refuses it (or drops it silently — the worst outcome, and swing measurement against the click dies exactly when the arrangement gets full).
- **AD implied:** covered by the AD-5 tightening in F11 (metronome clause).

---

## AD delta summary

| # | AD | Status | Closes |
|---|----|--------|--------|
| 1 | AD-15 | New — single step-event/RNG authority | F1 |
| 2 | AD-16 | New — one render path (export = live minus the sink) | F3 |
| 3 | AD-17 | New — command-quiescent snapshot gate | F2, F9, F15 |
| 4 | AD-18 | New — RT voice-lifetime authority | F5 |
| 5 | AD-19 | New — sample-pool reclamation protocol | F4 |
| 6 | AD-20 | New — streamed-region versioning | F6 |
| 7 | AD-21 | New — continuous engine-owned output gate | F7 |
| 8 | AD-22 | New — target-state commands, sequence watermarks | F8 |
| 9 | AD-23 | New — single performance-ingress port | F10 |
| 10 | AD-24 | New — state-ownership taxonomy | F12, part of F8 |
| 11 | AD-4 | Tighten — UI renders, never acts on telemetry deadlines | F13 |
| 12 | AD-5 | Tighten — effect-instance lifecycle under undo; metronome outside budget | F11, F16 |
| 13 | AD-9 | Tighten — hash canonicalisation, single importer | F14 |
| 14 | AD-10 | Tighten — gesture = one command; doc is source of truth; no replay log | F9, F15 |

## Cross-cutting observation

The dominant failure class is **ownership ambiguity at crossing points**: the spine fixes channels (AD-3), the command rule (AD-10), and budgets (AD-5/AD-8) but leaves "who computes, who reclaims, who gates, who starts" undecided for entities that live exactly at those crossings (RNG streams, voice lifetime, pool entries, region reads, the output gate, the count-in). Nine of sixteen pairs are two units each claiming one side of the same crossing. The proposed AD-24 (ownership taxonomy) plus the per-crossing ADs above close the class, not just the instances.

## Residual risks (could not break, but watch)

- **JUCE UI tree ownership vs engine snapshots on fold/unfold** — AD-2's re-attach contract looks sound; the risk is UI rebuilding from a telemetry frame older than the last acknowledged command (closed by AD-22 once adopted).
- **Windows multi-instance read-only guard** (platform-targets.md) — a shell-level file lock could collide with AD-9's atomic rename on the same file; verify the lock is advisory and renamed-with, or held on a sidecar.
- **AAudio disconnect during BT handover** — the shell may receive stream-death events the engine must treat as device-change (AD-21's report path), not as engine teardown (AD-2); the proposed AD-21 wording covers it, but device testing must include take-in-progress handover explicitly.

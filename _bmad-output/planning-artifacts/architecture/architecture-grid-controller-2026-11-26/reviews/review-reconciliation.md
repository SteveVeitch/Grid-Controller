# Input Reconciliation Review — ARCHITECTURE-SPINE.md (bmad-architecture Finalize, step 2)

- Date: 2026-11-26
- Reviewer: input-reconciliation (read-only)
- Object: `ARCHITECTURE-SPINE.md` (AD-1..AD-14, Conventions, Stack, Capability Map, Deferred)
- Inputs: `SPEC.md`, `platform-targets.md`, `capability-scope.md`, `velocity-model.md`, `HANDOFF.md`
- Test applied: (a) contradiction with the spine; (b) spine silence where an architecture decision is actually needed. Pure build detail the spine correctly defers is excluded.

## Verdict

| Input | Verdict | Findings |
|---|---|---|
| SPEC.md | Not clean | R1, R2, R4, R5, R6 (substantive); R9, R10, R11 (minor) |
| platform-targets.md | Not clean | R2, R3, R4, R5, R6, R7 (substantive); R8 (minor) |
| capability-scope.md | Clean | — |
| velocity-model.md | Clean | R12 (shared, minor) |
| HANDOFF.md | Clean except one minor note | R12 |

No hard contradictions found; one soft tension (R7). The dominant failure mode is **dropped acceptance thresholds**: platform-targets.md opens with "Every number here is an acceptance threshold, not an aspiration," and the spine binds the *budget constants* (AD-5/AD-6/AD-8) but drops the *performance envelope numbers* (device latency worst case, load, cold start, sustained playback, audition latency).

## Findings

### R1 (High) — No AD converts input timestamps into sample time
- Input: SPEC CAP-4 success — "continuous 16th notes at 180 BPM for 60 s produce no timing error beyond ±5 ms"; CAP-9 — "A take recorded at 90 BPM and quantised at 50% moves each note halfway to the nearest grid line" (the recorded position must be sample-accurate); velocity-model — "A live take records the current tier's value on every hit."
- Spine state: AD-4 makes sample position the sole time authority and forbids a competing UI clock, but says nothing about how a touch event arriving on the UI thread with an OS input timestamp acquires its musical position. CAP-4 → AD-2/AD-3/AD-4 and CAP-9 → AD-4/AD-10 inherit the gap.
- Why architecture, not build detail: the anchoring rule (which clock the input timestamp is translated against, at which boundary, with what fixed per-platform input-latency constant) determines whether CAP-4's ±5 ms and CAP-9's quantise are even measurable, and it is a cross-cutting convention shared by every pad/record path.
- Missing AD: companion rule to AD-4 — "Input events acquire musical time only by translating the shell input timestamp against the engine sample clock at a defined buffer boundary; the translation is a fixed, platform-declared constant, verified by the CAP-4/CAP-9 acceptance tests."

### R2 (High) — Android interruption and screen-off semantics are named in AD-2's Binds but never decided
- Input: SPEC — "Android must survive audio focus loss, phone calls, notifications, screen-off, and fold/unfold without losing transport state." platform-targets — "Audio focus loss pauses playback and preserves position; regain does not auto-resume without user action." / "Incoming call, alarm, or notification follows the same path as focus loss." / "Screen-off with the app foregrounded continues playback if the user enabled it; otherwise it pauses and saves."
- Spine state: AD-2's Rule covers fold/unfold, configuration changes, UI recreation, and process death; "Android lifecycle obligations" appears only in the Binds line. The pause-and-preserve / no-auto-resume contract, the screen-off-continues-if-enabled policy, and the engine's home during screen-off (a foreground service — hinted by "service + intents" in the Structural Seed, never stated as a rule) are undecided.
- Missing AD: extend AD-2 or add "Interruptions are transport commands": focus loss / call / notification = pause + preserve position via the lifecycle port, never auto-resume without user action; screen-off continues only per a user setting; the engine lives in a process-lifetime foreground service, so interruption handling is engine state, not Activity state.

### R3 (Medium) — Windows sleep/resume and session lock have no owner
- Input: platform-targets — "Sleep/resume and session lock preserve state; no engine teardown across them."
- Spine state: AD-2's no-teardown guarantee is scoped to configuration changes and UI recreation (an Android-shaped problem). Nothing extends it to OS suspend/resume and WASAPI exclusive-stream invalidation on the test bed.
- Missing AD: one clause — extend AD-2 ("the engine outlives device suspension; the audio adapter revalidates or reopens the stream without transport loss") or put stream recovery into the audio-I/O port contract (AD-13's neighbourhood).

### R4 (Medium) — AD-12 stops at "reopen the stream"; transport continuity across output switching is not bound
- Input: SPEC CAP-15 — "switching to speakers or USB-C restores both without restarting playback." platform-targets — "Audio device change (unplug, default-device switch, sample-rate change) re-opens the stream without losing transport position."
- Spine state: AD-12's Rule binds output changes as "reopen the stream through the backend's callback — never a silent fallback." That lands the flagging tone but not continuity; "without restarting playback" / "without losing transport position" appears in no AD. (AD-2 covers UI re-attach, not backend stream swaps.)
- Missing AD: extend AD-12 — "a stream reopen preserves engine transport state; playback continues across output-device changes on both platforms."

### R5 (Medium) — The Fold7 latency envelope is unbound; AD-13 is test-bed-only
- Input: platform-targets — "Buffer 128–256 frames" (both platforms), "Round-trip target ≤ 10 ms / ≤ 20 ms", "Worst case allowed 15 ms / 25 ms", "A configuration that misses the worst case is reported to the owner rather than degraded silently — timing must never be quietly unreliable"; measurement protocol "round-trip at 48 kHz with the default kit and two inserts per track." SPEC — "Audio I/O uses 128–256 frame buffers, with round-trip latency ≤ 20 ms on Fold7 and ≤ 10 ms expected on Windows."
- Spine state: AD-13 binds only "test-bed latency budget (≤10 ms round-trip)". The visibility tone generalizes (Conventions: "every refusal surfaces a visible reason string — never silent fallback"; AD-12 flags WASAPI-shared and AAudio-legacy fallbacks), but the device-side thresholds, the worst-case reporting duty, and the 128–256 frame window appear in no AD or convention.
- Missing AD: extend AD-13 to both targets, or add a "Latency envelope" AD: buffer window 128–256 frames; per-platform target/worst-case numbers; a configuration that misses worst case is surfaced to the owner, never silently degraded; measurement condition fixed (48 kHz, default kit, two inserts).

### R6 (Medium) — Sustained-thermal acceptance survives only as a Deferred note
- Input: SPEC — "Fold7 must sustain 30 minutes of continuous playback at 50% of its voice budget with no dropout, so long-running background analysis cannot be assumed." platform-targets — "Sustained playback before glitch: 30 min at 50% voice budget", "assume the device is not charging and not thermally saturated." capability-scope — "64 stereo voices with two inserts per track is the realistic sustained figure ... once thermal headroom is reserved."
- Spine state: the architectural consequence is acknowledged in Deferred ("Background-analysis worker design ... must respect AD-3 ... chunked and yieldable"), but the acceptance threshold itself and the headroom principle ("thermal headroom is reserved"; background work strictly subordinate to RT) are bound nowhere.
- Missing AD: either a one-rule invariant (RT path carries reserved CPU headroom; background analysis is chunked, yieldable, and preemptable by RT — verified by the 30-min/50% acceptance run) or an explicit statement that the threshold is handed to the acceptance test plan. Decide, don't drop.

### R7 (Medium, soft tension) — Load/cold-start budgets absent; AD-5's wording reads as eager commit
- Input: platform-targets — "Project load, 8-track session ≤ 5 s", "Cold start to playable ≤ 6 s", "Sample pool in RAM 512 MB" (a cap, not a working set).
- Spine state: no AD or convention records either budget. AD-5's Rule — "The mixer graph, voice pool, and effect instances are preallocated at budget maxima and reused" — if read as eager allocation of all maxima (including the 512 MB pool), is in tension with cold-start ≤ 6 s.
- Missing AD: qualify AD-5 ("preallocated" = capacity reservation and reuse, not eager commit) and bind the load/cold-start budgets or hand them explicitly to the test plan. Also affects AD-9: pool hydration at load (lazy decode vs decode-at-load) is exactly the choice the ≤5 s number polices.

### R8 (Low) — Second-instance / project-file exclusivity has no owner
- Input: platform-targets — "Multiple instances of the app must not corrupt the same project file; a second instance opens read-only or warns."
- Spine state: AD-9's atomic save (temp + rename) prevents torn writes but not two concurrent writers; no AD states an instance/locking policy.
- Missing AD: a rule under AD-9/AD-11 (single-instance policy or lock file, shell-implemented via the platform-services port; second instance opens read-only or warns).

### R9 (Low) — Stochastic sequencer decisions are not tied to export determinism
- Input: SPEC CAP-8 success — "a step at 50% probability triggers between 45% and 55% of the time across 1000 triggers" (live randomness) × CAP-13 success — exports "null ... to within ±1 LSB" across platforms (render must be reproducible).
- Spine state: AD-7 fixes "random seeds" as constants but never states that probabilistic triggering outcomes must be render-scoped and seeded so both platforms make identical trigger decisions during export.
- Missing AD: one clause in AD-7 (or AD-4): probability and any stochastic effect resolve from a render-scoped seed, so the null test is well-defined.

### R10 (Low, borderline build detail) — CAP-2 audition threshold dropped
- Input: SPEC CAP-2 success — "A 500-file library imports with metadata preserved; auditioning any sample starts within 200 ms of tap."
- Spine state: absent. Architectural residue if kept: the library must be an indexed, non-blocking cache with decode-on-demand audition (interacts with AD-6's decode-once policy). If the spine means to defer this to the test plan, say so explicitly.

### R11 (Low, borderline build detail) — Choke cutoff window unbound
- Input: SPEC CAP-6 success — "a choke group cuts the previous voice within one audio buffer."
- Spine state: AD-5 governs capacity, not the choke contract; "within one buffer" shapes where choke resolution happens in the RT cycle (buffer start). One clause in AD-5 or the CAP-6 row's governed-by note would bind it.

### R12 (Low) — Locked velocity-tier constants are not restated anywhere in the spine
- Input: velocity-model — Soft 50 / Medium 90 / Hard 120, "Medium is the default for a new project." HANDOFF (locked): "Three capture tiers (Soft 50 / Medium 90 / Hard 120)."
- Spine state: Conventions record only "velocity is integer 1–127." The locked tier values and the default tier appear nowhere. Spec constants rather than architecture — but HANDOFF marks them do-not-reopen, so one line in Conventions would pin them where implementers actually look.

## Benign silences (checked; correctly omitted or deferred — not findings)
- Offline / no-network / no accounts (SPEC): nothing to decide; the stack adds no network dependency.
- MIDI / external-clock / sync exclusion (SPEC, capability-scope, HANDOFF): permanent absence; AD-4's internal sample clock is the positive statement.
- Touch targets ≥ 44 dp, no dense button array, pane layouts, 120 Hz display specs, selector placement in the performance view: UI build detail, correctly inside the deferred UI-toolkit spike (which the spine names as an open question).
- Autosave cadence, note-repeat internals, follow-action detail, send/return tail plumbing, per-effect DSP: build detail under existing ADs.
- ASIO: platform-targets lists "WASAPI exclusive or ASIO" for the test bed; AD-13 narrows to WASAPI-exclusive with a licensing rationale — a deliberate, documented narrowing consistent with the ≤10 ms budget, not a contradiction.
- Deferred-vs-non-goal wording drift between SPEC ("stem separation", "plugin hosting" as non-goals) and capability-scope (same items "Deferred"): no architectural consequence; the spine is consistent with both.
- LE Audio / Auracast non-goal: AD-12 treats Bluetooth generically as the unreliable-output case; nothing further to decide.
- "ARM64 native is not required" (SPEC assumptions): refers to Windows-on-ARM; the spine's MSVC x64 test bed matches.

## Suggested spine edits (one line each)
- AD-4: add the input-timestamp → sample-time anchoring rule (R1).
- AD-2: add interruptions (focus/call/notification/screen-off) and the foreground-service statement (R2); extend no-teardown to Windows suspend/resume and session lock (R3).
- AD-12: add transport continuity across stream reopen (R4).
- AD-13: extend to both targets with target/worst-case/buffer-window numbers and the worst-case reporting duty (R5).
- AD-5: qualify preallocation as capacity reservation; bind load ≤ 5 s / cold-start ≤ 6 s or hand them explicitly to the test plan (R7).
- AD-7: add render-scoped seeding for stochastic sequencer decisions (R9).
- Conventions: pin tier constants 50/90/120 and the Medium default (R12).
- Decide-and-state (invariant or explicit test-plan handoff): sustained-thermal acceptance and background-work subordination (R6); second-instance policy (R8); 200 ms audition (R10); choke ≤ one buffer (R11).

# Rubric-Walker Review — Grid Controller Architecture Spine

- **Artifact:** `ARCHITECTURE-SPINE.md` (architecture-grid-controller-2026-11-26, status: draft)
- **Memlog:** `.memlog.md` (updated 2026-11-26T19:40)
- **Driving spec:** `_bmad-output/specs/spec-grid-controller/` — SPEC.md + platform-targets.md + capability-scope.md + velocity-model.md
- **Reviewer:** rubric-walker (very thorough)
- **Date:** 2026-11-26

---

## Verdict

**CONDITIONAL PASS.**

The spine is substantively strong: 14 ADs that are mostly crisp and enforceable, a complete Capability → Architecture Map for CAP-1..CAP-15, assumptions honestly labelled, an ops envelope that is appropriately scoped for a personal, offline, non-distributed product, and no contradictions with any existing codebase (greenfield confirmed). The two mermaid diagrams plus the structural seed give the level below enough shape to decompose epics without inventing the paradigm.

It does not fully pass because **one whole dimension the initiative altitude owns is left silent** — OS-interruption and background-audio lifecycle (audio focus loss, calls/alarms, screen-off/foreground service, Windows sleep/resume). This is a named acceptance obligation in `platform-targets.md` ("Android must survive audio focus loss, phone calls, notifications, screen-off… without losing transport state" / "Sleep/resume and session lock preserve state"), acknowledged generically in AD-2's Binds line but never decided by any Rule, deferral, or open question. Three medium gaps (multi-instance file safety, sample-library metadata persistence, touch-timestamp → sample-time mapping) should also be closed before epic/story breakdown; each is a place where two build units could otherwise diverge.

Fix F-1 (and preferably F-2..F-4) and this spine is ready to feed the epic breakdown.

---

## Checklist Scorecard

| # | Checklist item | Verdict |
|---|---|---|
| 1 | Fixes the real divergence points, misses none | **PARTIAL** — F-1, F-2, F-3, F-4, F-7, F-8 |
| 2 | Every AD's Rule is enforceable and prevents its stated divergence | **PASS** (one wording nit: F-5) |
| 3 | Nothing under Deferred could let two units diverge | **PASS with a gate note** (F-6) |
| 4 | Named tech verified-current (obvious staleness only) | **PASS** — no obvious staleness; defer to version reviewer |
| 5 | Ratifies rather than contradicts existing codebase | **PASS** — greenfield confirmed (repo holds only BMAD tooling + spec artifacts, no app code) |
| 6 | Covers the driving spec's capabilities CAP-1..CAP-15 | **PASS with gaps** — all 15 bound and mapped; CAP-2/CAP-4 gaps (F-3, F-4) and platform-targets obligations (F-1, F-2) |
| 7 | Every dimension the altitude owns is decided / deferred / open question | **PARTIAL** — F-1 is a silent dimension; ops/deployment/infra otherwise adequately covered |

---

## Findings

### F-1 — HIGH — OS-interruption and background-audio lifecycle is a whole silent dimension (items 1, 7; AD-2, AD-12)

The spec package makes these acceptance obligations, not aspirations:

- SPEC.md Constraints: "Android must survive audio focus loss, phone calls, notifications, screen-off, and fold/unfold without losing transport state."
- platform-targets.md Lifecycle obligations (Android): "Audio focus loss pauses playback and preserves position; regain does not auto-resume without user action. Incoming call, alarm, or notification follows the same path as focus loss. Screen-off with the app foregrounded continues playback if the user enabled it; otherwise it pauses and saves."
- platform-targets.md Lifecycle obligations (Windows test bed): "Sleep/resume and session lock preserve state; no engine teardown across them."

The spine covers fold/unfold, resize/rotation, UI recreation (AD-2) and output *device* changes (AD-12) — but audio focus loss, calls/alarms, screen-off continuation, and sleep/resume appear in **no Rule, no deferral, and no open question**. AD-2's Binds line even says "Android lifecycle obligations" generically, which makes this a named-but-not-decided obligation rather than a covered one. AD-12 does not help: focus loss is an OS-level preemption mechanism, distinct from device changes.

Why this is a divergence risk at the level below: the structural seed hints at "service + intents" in the Android shell, but nothing decides **who owns the foreground service, its FGS type, the focus callback path, or the screen-off policy**. Two build units (Activity shell vs audio service vs engine) could each assume another owns focus handling and the re-attach path — exactly the kind of split AD-2 exists to prevent for folds.

**Required fix (spine-sized, not story-sized):** one new AD (or an explicit extension of AD-2) stating: (a) audio focus loss pauses playback, preserves position, and never auto-resumes; calls/alarms/notifications follow the same path; (b) screen-off continuation is governed by a foreground service whose lifetime rules are pinned (including that mic capture is never assumed to survive backgrounding); (c) Windows sleep/resume re-opens the stream without engine teardown or transport loss; (d) focus/interruption events enter the engine through the same command channel as every other mutation (AD-10/AD-3), so there is exactly one interruption path.

### F-2 — MEDIUM — Multi-instance project-file safety missing (items 1, 6)

platform-targets.md (Windows test bed): "Multiple instances of the app must not corrupt the same project file; a second instance opens read-only or warns." The spine's AD-9 (atomic temp+rename save) prevents *corruption* but never decides the second-instance behaviour: single-instance enforcement, read-only open, or warn-and-proceed are three different architectures (process mutex vs file lock vs advisory). Nothing binds it, defers it, or asks it as a question — silent. A build agent must invent it, and there is nothing to stop the "warn" path being implemented twice in two different ways (Windows test bed only, but it is in the contract).

**Fix:** one sentence in AD-9 (or a small AD): second instance opens the project read-only with a visible reason (consistent with the spine's "never silent" convention), or the shell enforces single instance — pick one.

### F-3 — MEDIUM — Sample-library metadata persistence is undecided (items 1, 3, 6; boundary of AD-6/AD-9)

CAP-2 requires a "searchable on-device library" with tags and metadata surviving a 500-file import. The spine covers sample *data* (AD-6: immutable, pooled, decoded once) and the project *container* (AD-9: one versioned file, content-hash assets resolved "through the shared sample library") — but the **library itself** (its index, tag/metadata store, on-device location, library-level versioning, and enumeration contract used by audition, pad assignment, and CAP-1 relink) has no AD and no deferral. Two build units could put tags in project files vs an app-scoped index, or invent two enumeration contracts — which would break relink ("audio assets relink without manual path editing") and CAP-2's metadata-preservation criterion.

**Fix:** either a short AD (library index is app-scoped, core-owned through AD-11's file port, content-hash keyed, versioned like the container) or an explicit Deferred entry stating what binds now (hash keying, file-port access, single owner) so the divergence point is pinned even if the schema is deferred. Note item 3's rule: as it stands today, this is deferral-by-silence, which is exactly what the checklist forbids.

### F-4 — MEDIUM — Touch-event timestamp → sample-time mapping undecided (items 1, 6; adjacent to AD-4)

CAP-4 grades "no timing error beyond ±5 ms" for live pad hits, and CAP-9 records real-time takes. AD-4 correctly makes sample position the single time authority, but the *input* side is silent: where a touch is timestamped (UI event time), how that timestamp is mapped into engine sample time (input-latency alignment/compensation), and what the shell must deliver per event. This is a genuine architecture-level decision — a UI-timestamped event consumed by an engine clock needs a pinned domain conversion, or two units (input layer vs scheduler) will each pick their own mapping and CAP-4's ±5 ms and CAP-9's quantise-accuracy acceptance become untestable-by-construction.

**Fix:** extend AD-4 with one rule: every live input event carries its capture timestamp from the shell; the core converts it to sample time using a single documented input-latency model; the UI never synthesises musical time.

### F-5 — LOW — AD-1 allow-list wording vs the spec's "UI shell" and the seed's "fold handling" (item 2/6; AD-1)

AD-1 adopts the spec constraint but rewrites its allow-list: spec says platform code is limited to "audio I/O, file access, lifecycle, and **UI shell**"; the spine's Rule says "audio I/O, file/storage access, lifecycle/intents, and **shell entry**". Meanwhile the structural seed assigns "fold handling" to the Android shell, and CAP-14 needs fold-specific reflow. Read strictly, the spine's list bans the platform UI-shell code the spec permits and the seed implies. The intent is probably fine (fold/unfold *is* a lifecycle event; UI choreography belongs to the shared `ui/`), but the rule as written is ambiguous enough that a builder could either be blocked by it or exploit the ambiguity to fork UI logic per platform.

**Fix:** reconcile the wording — either restore "UI shell" to the allow-list or state explicitly that fold/pane reflow is lifecycle code living in the shell, with the shared `ui/` tree owning everything else. One sentence.

### F-6 — LOW — Deferred UI-choreography needs an explicit gate so the two fold states don't diverge (item 3; Deferred list)

Deferring "UI toolkit internals (layout system, theming, pane choreography across fold states)" pending the on-device JUCE spike is legitimate and the open question is recorded. But as written, nothing stops a cover-screen story and an unfolded-screen story from starting in parallel and each inventing pane architecture. Add one gate sentence: both layout stories wait on the spike's outcome. Item 3 is otherwise satisfied — per-effect DSP internals, project-doc schema, background worker, decoders, velocity experiments, and CI each have a single owner or a binding constraint (AD-7/AD-5, AD-9, AD-3, AD-11) that prevents unit-level divergence.

### F-7 — LOW — Output-stream policies left implicit (items 1, 6; AD-12)

Two backend-policy details are undecided and could be solved differently per shell: (a) a 44.1 kHz project on a device/stream opened at 48 kHz — exclusive WASAPI and AAudio both need a pinned policy (reopen at project rate vs an SRC in the output path); (b) AD-12 says output changes "reopen the stream" but never states the platform-targets obligation that transport position survives the reopen ("re-opens the stream without losing transport position" — Windows lifecycle table; CAP-15 requires switching away from Bluetooth "without restarting playback"). One sentence each in AD-12 closes both.

### F-8 — LOW — Non-RT thread inventory is implicit (item 1; AD-3)

AD-3's SPSC queues only enforce their guarantee if producer and consumer threads are fixed, but the spine never states the thread inventory (UI thread, engine non-RT thread, RT callback, deferred analysis workers). The diagrams imply it; a Rule would pin it. One line ("the engine commands are serialised onto one UI-thread producer; the engine consumes on one engine thread") removes the last free variable in the discipline.

---

## Positive assurance (what the spine gets right)

- **AD set quality (item 2):** every Rule is written as an enforceable invariant — single core target (AD-1), process-lifetime engine ownership (AD-2), RT-boundary channel discipline (AD-3), single time authority (AD-4), preallocation + visible refusal (AD-5, with the spec's "never silent" convention correctly generalised), immutable shared sample data (AD-6), strict-IEEE determinism with the null test as arbiter (AD-7), once-defined budget constants with the test bed compiled to the device ceiling (AD-8), one serializer + content-hash assets + atomic saves (AD-9), command-only mutation with multi-level undo (AD-10), file-access port (AD-11), engine-enforced single-output routing with Bluetooth gates (AD-12), WASAPI-exclusive test bed / ASIO out (AD-13), and a build topology that forbids forked core build logic (AD-14). Each genuinely prevents its stated divergence; several (AD-7's "if it fails, the build is wrong", AD-8's "a test-bed pass predicts device behaviour") are exemplary spine-grade formulations.
- **Spec coverage (item 6):** all 15 capabilities are bound in frontmatter and mapped with governing ADs; the velocity model's authored-tier semantics are correctly absorbed (AD-10's "tier changes" as undoable commands; conventions pin velocity as integer 1–127); the BT routing rules in AD-12 match CAP-15 and the platform-targets latency analysis (including the rejection of delay-matching workarounds by omission of any such mechanism).
- **Ops/environmental envelope (item 7, except F-1):** deployment is decided (self-managed-signed APK via adb, no store, no distributable Windows build — matching the spec's non-goals); infra/provider strategy is correctly N/A (offline, no cloud, no accounts); operations are covered by the app-scoped log directory off the RT thread, and the CI deferral is honest with a revisit trigger. For a single-owner offline instrument this is the right amount of ops, not too little.
- **Memlog consistency:** all 14 ADs trace to memlog decisions, assumptions are labelled identically in both artefacts (mechanism, queue discipline, container, sample pool, build topology, Android API levels), and both open questions (UI-stack spike, MP3 decode/licensing) are mirrored in Deferred. No drift between artefacts.
- **Tech currency (item 4):** versions are recorded with verification dates (2026-11-26) in the memlog and match the Stack table. No obvious staleness to flag: JUCE 8.0.x with WASAPI-exclusive support, NDK r28+ 16 KB alignment, API 36/35 against an Android-16 Fold7, CMake 3.28+, C++20, MSVC 2022 — all plausible-current. Detailed version verification is another reviewer's lane.
- **Greenfield ratification (item 5):** the repo contains only BMAD tooling and spec artifacts — no app code exists to contradict. Nothing in the spine presumes code that isn't there.

---

## Required actions before epic breakdown

1. **F-1 (HIGH, blocking):** add the OS-interruption/background-audio lifecycle AD (focus loss, calls/alarms, screen-off/foreground service, Windows sleep/resume) — decided, not deferred.
2. **F-2..F-4 (MEDIUM, strongly recommended):** pin second-instance behaviour (AD-9), library metadata ownership (new short AD or explicit Deferred with bindings), and the input-timestamp domain (extend AD-4).
3. **F-5..F-8 (LOW):** wording and one-line policy fixes; all can land in a single spine edit.

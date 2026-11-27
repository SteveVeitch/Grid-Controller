# Handoff Brief

Read this first when starting a new session on this project. It exists so a fresh session does not have to re-derive settled decisions.

**Update this file whenever a locked decision changes.** A stale handoff is worse than none.

## Project

"Grid Controller" — a personal, standalone, touch-only music production app for a Samsung Galaxy Z Fold7 (12 GB / 512 GB), built and validated on Windows 11 (x64) and installed as an APK. Personal use only: no distribution, no accounts, no store.

- **Repo:** https://github.com/SteveVeitch/Grid-Controller (private)
- **Working copy:** `C:\Users\steve\Documents\Grid Controller`
- **Branch:** `main` · **Shell:** pwsh · **BMAD installed**
- Spec complete as of commit `a3677e0` (CAP-15); architecture spine complete 2026-11-26; check `git log -1` for the current head.
- **Device fact:** the acceptance Fold7 runs Android 17 (API 37) / One UI 9.0 — the spec's "Android 16, One UI 8" was the shipping baseline; corrected 2026-11-26.

## Architecture — read after the spec

`_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/`

| File | Contents |
|---|---|
| `ARCHITECTURE-SPINE.md` | Hexagonal RT/non-RT core paradigm, AD-1..AD-27 invariants, stack, capability map |
| `.memlog.md` | Decision log for the run, incl. corrected pins (JUCE 9.0.6, NDK r30, API 37, Gradle 9.5.1) |
| `reviews/` | Reviewer-gate outputs (rubric, versions, adversarial, reconciliation) |

Binding headline: one platform-neutral C++20 core (JUCE 9, AGPLv3) behind ports; Windows and Android shells implement audio I/O, file access, lifecycle, and UI-shell entry only; RT thread is allocation-free and snapshot-exchanged; every mutable state item has one owner (AD-24). Assumption tags that need the owner's confirmation are marked `[ASSUMPTION]` in the spine.

## Spec — read these first

`_bmad-output/specs/spec-grid-controller/`

| File | Contents |
|---|---|
| `SPEC.md` | 15 capabilities (CAP-1..CAP-15), constraints, non-goals, success signal. Zero open questions. |
| `capability-scope.md` | In / in-limited / substituted / deferred / out |
| `platform-targets.md` | Device baseline, latency and compute budgets, fold form factor, lifecycle, Bluetooth limits |
| `velocity-model.md` | How dynamics are authored |
| `ui-framework.md` | **Binding UI contract** — navigation model, seven tabs, design tokens, component inventory, honesty rules, story compliance checklist |
| `.memlog.md` | Append-only decision log |

## UI framework — read before any UI story

`ui-framework.md` is **binding for every story that renders or extends a screen** (owner decision, 2026-11-27):

- One navigation model on all devices: pane switching via a fixed bottom tab bar; exactly seven tabs in fixed order — **Perform, Steps, Mix, Program, Session, Arrange, Library**. No rail, no scroll-to-reveal navigation, no horizontal scroll on the 6.5" cover.
- Windows 11 mimics the Fold7 **unfolded** layout on purpose: the desktop is a test bed rehearsing the device UI.
- Export is not a tab — it is a card inside Arrange on every device.
- Palette, type, track colours, the component inventory, and the honesty rules (latency/budgets visible, refusals name reasons, Bluetooth warning state) are tokens/inventory — extend them by UI-framework decision, never per story.
- Visual reference: `_bmad-output/ux/target-ui/index.html` (browser-viewable target state).
- Every UI story must pass the §5 checklist in `ui-framework.md` and extend the shared `ui/` tree — never fork per-shell UI (AD-1).

## Critical rule

`SPEC.md` is **derived** from `.memlog.md`. Never hand-edit `SPEC.md`. Append to the memlog, then re-derive with the `bmad-spec` skill.

## Implementation — stories 1–6 done, story 7 next

- Story artifacts live in `_bmad-output/specs/spec-grid-controller/stories/` (one file per story; status in frontmatter; frozen intent block is owner-locked) and `_bmad-output/implementation-artifacts/deferred-work.md` (append-only ledger — append at the end, never splice mid-file).
- Story 1 (core/shell skeleton + WASAPI-exclusive tone) and story 2 (Android bring-up + on-device JUCE spike) are done, reviewed, and pushed. Story 2's spike outcome unblocked story 17 (fold lifecycle), which must now also solve two recorded findings: JUCE's window does not follow the fold to the cover display (needs shell display-move work), and locked-screen playback needs the AD-25 foreground service.
- **Android build facts:** Gradle wrapper 9.5.1 / AGP 8.13.2 (Gradle 8.13 cannot run on the only JDK — the Studio JBR, OpenJDK 25); builds must run from a VS dev shell (`vcvars64.bat`) with `JAVA_HOME` = `C:\Program Files\Android\Android Studio\jbr` — the wrapped command is in story 2's Verification section. NDK r30.0.16248370 and CMake 3.31.6 installed via sdkmanager. First-party `-Werror` survives via `-isystem`/SYSTEM + `-w` on JUCE module sources (root and Android CMake both carry it — keep them in sync).
- **Locked identity (never change):** app id `uk.steveveitch.gridcontroller`; signing keystore `shells/android/keystore/grid-controller.jks`, committed, password `grid-controller`, alias `grid-controller`. Changing either forces uninstall+reinstall and app-scoped data loss.
- **Remaining checkpoints:** story 16 spec+done_checkpoint · story 19 done_checkpoint.
- Story 3 is done, reviewed, and pushed (2026-11-26, commit `eeb87c7`): the versioned project container (`gc::core::project` — UTF-8 JSON, `format_version` 1, atomic temp+flush+rename saves, quiescence-gated autosave with prefer-autosave restore, relink report), the bounded inverse-diff undo stack (`gc::core::undo` — inverse diffs, never a replay log; persisted with the doc), and the file-port atomicity extensions (`flush/exists/entryType/rename/remove/openExclusiveCreate` — settles the story-1 flush/entry-type ledger item). Review: 36 findings triaged — 21 patch groups applied, 3 defers, 2 rejected; no loopback. 34 test cases / 587 assertions green; Windows smoke exit 0; on-device consume smoke resolving (Fold7 `RFCY71NTX8Y`).
- Story 4 is done, reviewed, and pushed (2026-11-26, commit `21958a4`): CAP-2's core — the single SHA-256 importer (bounded defensive WAV/AIFF/MP3 decode, byte-identical content-addressed blob store, idempotent re-import), the v2 library index (tags, search, migration), asset commands with `doc()` const, the one-shot audition source, the Android SAF read adapter, and on-device `appfs_adapter_tests` (story-3 ledger settles a+b done). Review: 23 findings triaged — 7 patch groups applied (channel cap, truncation guard mirrored into audition, MP3 success pinned, hasMeta survives persistence, asset hashes canonicalized at the doc boundary), nothing deferred beyond the ledger; no loopback. 51 test cases / 867 assertions green; smoke exit 0; Fold7 import hash identical to Windows, audition streamed through exclusive AAudio, 5/5 adb legs green.
- **Story-4 facts that bind story 5+:** the single importer (SHA-256 over raw source bytes, lowercase canonical hex per AD-9) feeds a byte-identical content-addressed blob store at `<appData>/library/<hash>`; the library index is v2 (tags, search, decoded-format metadata, v1→v2 migration on load). Asset add/remove commands exist and `ProjectController::doc()` is const — every doc mutation goes through the stack. `juce_audio_formats` + `juce_cryptography` are now in the core's headless JUCE whitelist (the only modules added since story 1). Budgets landed in `core/Constants.h`: `kMaxImportBytes` 256 MiB, `kMaxDecodedSamples` 30 min per channel, `kMaxImportChannels` 2 (the app is mono/stereo end to end). Truncation posture: WAV/AIFF truncation is refused (JUCE clamps WAV to length 0; the guard catches AIFF's claimed-payload overrun); MP3 is frame-atomic — mid-frame truncation is indistinguishable from a shorter valid file (story-4 triage row 23). Audition (`core/io/AuditionSource`) is the first non-tone `AudioClientCallback`: one audition voice, and the shell MUST close its stream before `load()` (documented; the restart UX story owns enforcement — story-4 triage row 22). The engine pool (AD-6/AD-19) is still story 5+ — audition decode is transient, not pool-integrated. Ledger items from this paragraph since settled: the shell timer for `ProjectController::tick()` landed in story 6 (both shells' UI timers), and the Android share-sheet receive was re-targeted to story 17 by owner decision at story-6 planning.
- Story 5 is done, reviewed, and pushed (2026-11-27, commit `5dd4779`): the `gc::core::engine` subsystem — one engine thread (`ThreadRole::engineThread`) draining a bounded lock-free SPSC command channel (AD-22: sequence-numbered, explicit target states; doc commands apply *on* the engine thread via `executeDocCommand`, making it the single doc mutator while running), immutable copy-on-write snapshots exchanged to RT through a lock-free 3-slot triple buffer, two single-writer seqlock telemetry frames, the fixed-capacity mixer graph (8 strips → reserved insert passthrough → master, 4 send buses with unity returns), a 64-voice preallocated stereo one-shot pool with visible budget refusal (never steal), transport anchored to the callback's `samplePosition` (the only time authority), a metronome voice outside the user budget, and the refcounted immutable sample pool (`SamplePool`) hydrated off-RT from the story-4 blob store at project rate (512 MB gate refuses with the numbers; reclaim only after RT refcount zero *and* RT past the removal generation). A minimal AD-23 note-ingress ring exists — story 6 wires the pad UI to it. Review: three layers, 29 findings triaged — 24 patch groups applied (headline: metronome clicks continue across sub-block/buffer boundaries; the metronome is silent while stopped; one-shot transport ops apply in command-sequence order; pending hits re-request hydration instead of sticking silently), 1 defer (the ARM64 golden re-run stays a manual adb step), 2 false, 2 rejected. 76 test cases / 1,717 assertions green; deterministic golden `affb3e0eddf2a747` bit-identical Windows x64 ↔ Fold7 ARM64; smokes exit 0 on both platforms.
- **Story-5 facts that bind story 6+:** performance input must enter through the note-ingress ring (`Engine::triggerSample` — validated, canonicalizing, lock-free, consumed at buffer start), never through the doc-command channel or direct calls (AD-23). Doc mutation while the engine runs goes through `Engine::executeDocCommand` (the engine thread is the single doc mutator); UI-thread `undo().push` is only safe while the engine is stopped. Budget constants live once in `core/Constants.h` (`kMaxVoices` 64, `kMaxSamplePoolEntries` 256, `kEngineSubBlockFrames` 256 — the RT renders in fixed 256-frame sub-blocks so output is bit-identical whatever the device grant). `ProjectController::tick()` still has no shell timer; audition is still separate from the pool. The deterministic golden re-pins ONLY with a recorded justification (the pinned-hash comment's own rule).
- Story 6 is done, reviewed (2 iterations: one bad_spec loopback + one patch round), and committed (2026-11-27, final `a103b1b`): CAP-4's pad grid — the shared `ui/` tree (`gc_ui`: `PadGrid` + `AssignPane`) hosted by both shells (Windows `--ui` mode on the console exe, default path still the exit-0 smokes; Android `PadSession` replaces the spike content), pad assignment as project state (container **format_version 2** with v1→v2 migration; `SetPadAssignmentCommand` **auto-adds the asset — the assignment⇔asset invariant** — its persisted record carries the remove-if-added fact; the loader refuses asset-less pad entries and duplicate (bank,pad); `RemoveAssetCommand` cascades pad refs), pad mute as engine state (`padMuteSet` AD-22 target-state command → snapshot mask → RT blocks triggers AND cuts active voices at the next buffer; unmute never resurrects), pad playing as an RT telemetry mask, ingress extended with `padId` + a capture stream position converted by the ONE documented input-latency model (`core/io/InputLatency.h` — OS event timestamps via each adapter's anchor pair; per-hit deltas measured: **Fold7 mean 0.08 / max 2.00 ms at the 1536-frame grant, inside ±5 ms, envelope enforced; Windows mean 0.21 / max 3.40 ms at the 3840-frame grant, printed against the open buffer-grant decision**). The shells' UI timers finally drive `ProjectController::tick()` (story-3 ledger item settled). Review: 56 triage rows over 2 iterations — the loopback settled the assignment⇔asset invariant and the commanded-overlay mute derivation (the spec's non-frozen sections carry both designs; the frozen matrix row "staleness bounded by ring depth" is factually corrected by triage #10, awaiting owner renegotiation); iteration 2 applied 11 patch groups (restored-session assignment clobber, assign-choice/pending-hit test pins, per-trigger sequence + observe-per-sequence legs with a stall timeout, identity-command refusals, corrupt-index refusal, pane close on bank switch). Final verification: 94 core + 9 UI test cases / 2,102 assertions green, `/W4 /WX` clean, golden `affb3e0eddf2a747` unchanged, smoke exit 0, Fold7 `engine_tests` 13 legs / 0 failed. New ledger entries: the assignment-copy re-sync condition (first second doc-mutation surface), the QuiescenceGate cross-thread atomicity (undo/gate story), the spike-diagnostics retirement (story 17 re-derives its own), the capture-overflow maybe-false (saturating arithmetic would settle).
- **Story-6 facts that bind story 7+:** `triggerSample(hashHex, trackId, velocity, padId, captureStreamPosition)` — padId ≥ 0 is the pad surface (0..127 = bank×16+pad), −1 is a hash-level hit; pad hits pass `kNoTrackId` (−1) and render to the master strip — **story 7 owns pad→track routing**. A pad's assignment is a single sample hash today — story 7's up-to-4-layers model replaces it (container format implication: expect version 3 or a layers extension of the pad record). Pad mute is engine state, never persisted, never undoable; story 7's choke/mute GROUPS extend the same RT-side enforcement point (AD-18). The `ui/` tree is the home for all pane choreography (AD-1) — story 7's program editor extends it, and its pad editor consumes the UI-transient selection (last-touched pad auto-selects, owner decision). The RT frame carries `padActiveMask` + `lastTriggerSequence/lastTriggerPadId/lastTriggerDeltaSamples` — story 7's per-layer telemetry rides the same seqlock frames. `gc_ui_tests` (headless PadGrid semantics) exists beside `gc_core_tests`.

## Locked decisions — do not reopen

- **Touch-only and permanently standalone.** No external controllers, no MIDI I/O, no MIDI clock, no MPE, no sync protocols. Permanently, not just v1.
- **The Fold7 sets the capability ceiling.** Windows 11 is a test bed held to the same limits, not a second product.
- **Budgets:** 64 stereo voices at 48 kHz, 4 inserts per track + 2 master, 8 stereo audio tracks, 512 MB sample pool.
- **Sampling sources:** built-in microphone and file import only. No USB audio input, no external audio interfaces.
- **Velocity is authored, not sensed.** Three capture tiers (Soft 50 / Medium 90 / Hard 120) plus a per-step and per-note velocity lane. Contact-area sensing, accelerometer tap detection and repeated-tap cycling are deferred experiments.
- **Bluetooth is playback-review only (CAP-15).** Sole output, persistent timing warning, performance and mic recording disabled while active. Split output and Bluetooth for performance or recording monitoring are permanent non-goals.
- **No third-party product or brand names** anywhere in the spec artifacts, and no reference to any commercial instrument. Independent implementation: no trade dress, no patented input techniques.

## Conventions

Spec changes follow this order:

1. Append to the log:

   ```
   uv run _bmad/scripts/memlog.py append \
     --workspace "_bmad-output/specs/spec-grid-controller" \
     --type <decision|constraint|capability|assumption|question|direction|note|event> \
     --text "..."
   ```

2. Re-derive `SPEC.md` with the `bmad-spec` skill.
3. Commit and push.

`.gitignore` excludes `.agents/` (generated skill renders), `.opencode/node_modules`, `.bmad-loop/runs`, `_bmad/config.user.*`, and audio files.

## Next step

- **Start here: dispatch story 7** (drum program: up to four layers per pad, velocity switching, choke and mute groups) through the `bmad-build` skill. `stories.yaml` is the top-to-bottom story list. Its invoke-dev notes: read the spine first; voice-lifetime decisions are RT-only (AD-18); non-RT requests terminate at the next buffer boundary at most. **Story 7's program editor is UI — it must follow `ui-framework.md` (Program tab, component inventory, §5 checklist).**
- Story 2 is done and reviewed (2026-11-26, commits `ad40f08` + `58c155a` + `140156f`): Gradle+CMake Android shell consuming the same core, AAudio exclusive-first adapter, APK on the Fold7 (exclusive MMAP granted, 1536-frame buffer), on-device JUCE spike recorded (software renderer, ~80 Hz release pacing, insets delivered by JUCE, reflow without recreation). Review: 34 findings triaged — 16 patch groups applied, 2 new defers, 10 rejected; no loopback.
- Owner residuals from story 2: ~~physical hinge fold~~ **done 2026-11-26** — no crash, no recreation, but two findings recorded for story 17: JUCE's window does not follow the fold to the cover display (no GUI while folded; display-move handling is required shell work, beyond layout reflow) and audio stops while locked because the cached process freezes (AD-25 foreground service, story 17 scope). ~~Output-route-change reopen~~ **deferred by the owner 2026-11-26** to the story-18 CAP-15 device test (already the ledger's alternate settle path). Remaining owner checks: audible tone by ear, and the budget-vs-device decision (Windows 3840-frame grant, Fold7 1536-frame grant, both outside the 128–256 AD-13 window).
- Owner residual from story 3: the cross-device container round-trip — a Windows-saved project + index copied into the Fold7's app-scoped dir and opened there with the relink report resolving — was not run (each platform's own save→reopen and the on-device relink are proven). It can be an owner hands check any time, or settle within the story-19 acceptance run.
- Owner residuals from story 4: SAF picker import on the Fold7 (pick a file → imported → audition audible); audition by ear with the 200 ms start budget noted (measured properly at story 19); a real-world MP3 import check (the pinned fixture is a minimal synthesized frame pair — JUCE's MP3 decoder is not fully standards-compliant; Media Foundation fallback via the file port only if a real file fails).
- Owner residuals from story 5: the engine's sample trigger and metronome clicks audible by ear on both devices (smokes exercised them but no human listened yet); the buffer-grant decision now carries corrected numbers — one buffer boundary is 32 ms (Fold7 1536-frame grant) / 80 ms (Windows 3840-frame grant) of UI→RT command latency, outside the ±5 ms CAP-4 envelope, which is exactly why the AD-23 note-ingress path bypasses the engine thread; the story-19 acceptance run measures it properly.
- Owner residuals from story 6: hands-checks on the Fold7 — 16-finger simultaneous touch (as many as the panel reports; the app imposes no cap below 16), pad hits/mute audible by ear, an assignment round-trip by hand through Assign mode; optional release-APK re-run of the latency leg (the recorded numbers came from a debug build); the buffer-grant decision stays open (Windows ingress deltas 0.21/3.40 ms — the 3840-frame grant's cost lives in the output chain, reported with the numbers); the frozen matrix row's "bounded by ring depth" wording awaits renegotiation (triage #10 corrected the facts in the code and the change log).

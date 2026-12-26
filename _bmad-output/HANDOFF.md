# Handoff Brief

Read this first when starting a new session on this project. It exists so a fresh session does not have to re-derive settled decisions.

**Update this file whenever a locked decision changes.** A stale handoff is worse than none. Keep this file a short brief: current state, open work, locked facts and where to look. Per-story history belongs in the story files, `deferred-work.md`, the hands-check lists and `routines/logs/`, not here.

> Compacted 2026-12-25. The previous long-form ledger (per-story implementation notes, superseded RESUME blocks, hands-check session logs) is in git history: `git show c7c3415:_bmad-output/HANDOFF.md`.

## Project

"Grid Controller" - a standalone, touch-only music production app for a Samsung Galaxy Z Fold7 (12 GB / 512 GB), built and validated on Windows 11 (x64) and installed as an APK. **Sharing unlocked 2026-12-25** (owner decision): the app may be shared - source and/or binaries - with no copyleft obligation on project code. No accounts, no store.

- **Repo:** https://github.com/SteveVeitch/Grid-Controller (private)
- **Working copy:** `C:\Users\steve\Documents\Grid Controller`
- **Branch:** `main` - **Shell:** pwsh - **BMAD installed**
- **Device fact:** the acceptance Fold7 (`RFCY71NTX8Y`) runs Android 17 (API 37) / One UI 9.0 - the spec's "Android 16, One UI 8" was the shipping baseline.
- **Locked identity (never change):** app id `uk.steveveitch.gridcontroller`; signing keystore `shells/android/keystore/grid-controller.jks`, committed, password `grid-controller`, alias `grid-controller`. Changing either forces uninstall+reinstall and app-scoped data loss.

## Current status (2026-12-26, story 42 `review`)

- **Story 42 (core/base String and value types) is implemented and in `review`** (commits `637489a`..`8966606`, all `[no-manual]`; manual untouched). New `core/base/` (`String`, `Array`, `StringArray`, `Path`, `Time`, `AudioBuffer`, `Math`); `tests/BaseTests.cpp` (71 cases). Gate: ctest 4/4; `gc_core_tests` **478 cases / 568,361 assertions**; `gc_ui_tests` **265 / 14,543**; fixtures **50/50** byte-identical (two runs); goldens unchanged; `build-fold7.bat assembleDebug` green. Three-lens review gate NOT yet run (Triage Log "(none yet)"), so no `done` stamp.
- **AC4 residual (documented, not empty):** `juce::Array<juce::var>` 94 + `juce::Array<juce::File>` 2 (`shells/windows/PlainFsAdapter.cpp:214`, `shells/android/AppFsAdapter.cpp:209`); `core/ToolkitTextBridge.h` string/time/file helpers (`ToolkitString`, `ToolkitTime`, `toolkitText`, `fromToolkitText`, `toolkitFile`); `shells/windows/PlainFsAdapter.cpp:33` latent `juce::String (juce::CharPointer_UTF32 ...)` cast (ledgered in `deferred-work.md`, moves with story 48). No other `juce::int64/ignoreUnused/jlimit/jmin/jmax/MathConstants/Time/AudioBuffer/StringArray` tokens remain. `ToolkitTextBridge.h` stays until story 49 (last toolkit-typed consumer), not story 44.

- **Sharing is unlocked (owner decision, 2026-12-25).** The earlier "personal use only: no distribution" scope is superseded: the app may be shared (source and/or binaries), no accounts, no store. SPEC.md re-derived from spec memlog 155 (events 156-157); the permissive-dependency rule (MIT/BSD/zlib/Apache-2.0/public domain only) is a SPEC constraint. `HANDOFF.md` locked decisions updated.
- **Epic 3 - JUCE exit - is the active workstream (stories 40-50, `epic-3: in-progress`).** JUCE (AGPLv3 / commercial EULA) is no longer an admissible dependency and is being removed completely. Blueprint (`_bmad-output/implementation-artifacts/epic-3-blueprint.md`) and epic view (`_bmad-output/planning-artifacts/epics/epic-3.md`) are landed; story files 40-50 exist. Status: **40 `review`** (pre-cutover fixtures, gate green, QA-checked at `c4870ad`); **41 `review`** (host spike implemented 2026-12-26; automated Windows + Fold7 evidence recorded; owner legs W152 and F168 OPEN); **42 `review`** (core/base String + value types; gate green; QA-checked at `7afb3fe`; AC4 documented residual above); **43-50 `backlog`**. Stb_truetype v1.28 is vendored in `third_party/stb/` by story 41 (stack-table row updated; story 45 scope notes it); no other third-party file added yet. JUCE surface after story 42: `core/` remaining refs are the story-43/44 types plus `juce::Array<juce::var>` 94 (census in story 42 Verification); `ui/` uses `juce_gui_basics`; shells still carry `juce_core`/file and UI types for stories 48-49. Audio I/O (WASAPI, AAudio) and the engine are already JUCE-free and golden-pinned.
- **Story 41 host spike (implemented 2026-12-26, `review`):** `ui/fw/` (`PixelBuffer`, `Root`, `SpikeCanvas`, `SpikeCard`) + `shells/windows/Win32Host.{h,cpp}` + `shells/android/AndroidHost.{h,cpp}` + `GcSurfaceView.java` behind `GC_HOST_SPIKE` (OFF by default; no new ctest cases; manual untouched). `build-host-spike` release selftest 6/6; Windows 1180x900 @ 100% full paint p50 0.273 ms / present p50 0.341 ms; Fold7 release full paint p50 1.225 ms + present p50 4.284 ms (max total 8.453 ms < 12.5 ms target, interval p50 8.375 ms ~119 Hz), dirty 64x32 paint p50 0.249 ms / present p50 6.823 ms; 50 adb taps counted (dispatchLag 0-2 ms, mean 0.48 ms); drag-outside, scrollbar drag, soft keyboard show/commit/hide, surface destroy/recreate on HOME/return (no activity recreation), keep-screen-on, BACK, synthetic `wm size` reflow and fonts recorded in the story Verification block and architecture memlog 63. **OPEN owner legs: W152 (real OS mouse/keyboard, scaled-DPI run) and F168 (16 fingers, pinch, physical hinge fold, display move); F168 still gates story 47.** Android font finding: sans and sans-bold both resolve to the same variable `Roboto-Regular.ttf` (2,336,500 B); mono `DroidSansMono.ttf`; Windows Q-j recorded Verdana/verdana.ttf, Verdana Bold/verdanab.ttf, Lucida Console/lucon.TTF.
- **Epic 1 is complete** (`epic-1: done`). Stories 1-23 and 25-27 are `done` (1-20 plus 9a, 16a, 18a; post-v1 20, 21, 22, 23, 25, 26, 27). v1 shipped 2026-12-13 (story 19 owner-stamped) and release v1.0.1 was staged 2026-12-21. The Epic 1 retrospective (`epic-1-retro-2026-12-21.md`, verdict `accepted-with-open-items`) is done and its action items A1-A14 are all implemented/recorded.
- **Two Epic 1 stories are not `done`:**
  - **24 (Epic 1 close-out) `in-progress`** - code, A8 spec reconciliation and the A9 record are done; owner legs W53 / W137-W139, F25-F30 and the A9 waiver confirmation are open.
  - **28 (chrome honesty cells) `review`** - implemented and reviewed; owner legs W140-W143 / F155-F158 are open (F155 + the display-change half of F156 passed on Fold7 2026-12-25).
- **Epic 2 (stories 29-39, product features) is implemented and in `review`.**
  - **No done stamps yet.** The mandatory three-lens review gate ran 2026-12-25 and its fixes landed in `c7c3415`; every story 29-39 stays `review` until the owner legs close.
  - Summary of what shipped: 29 redo (hold Undo, 350 ms) - 30 LEN steppers + step LEN reach to 6400 % - 31 Arrange cover grip/scroll bar/short hint - 32 Program editor viewport + compact rows - 33 streamer fill stability - 34 project store (`projects/<name>.gcp` + registry) - 35 project browser (`PROJECTS` cell, full-pane screen) - 36 Steps narrow-cell marks + melodic note bar - 37 sample editor pinch zoom + IN/OUT steppers - 38/39 `.gcpat` pattern file (core + UI, SAVE FILE/LOAD FILE, EXPORT/IMPORT pickers).
  - Container format stays **v12**. Android pinch bridge + keep-screen-on landed in `c280f9a` (owner-reported, 2026-12-25).
- **Gate at HEAD (Windows, `build-windows.bat test`, `CMAKE_BUILD_PARALLEL_LEVEL=2`):** ctest 4/4 - `gc_core_tests` **407 cases / 567,199 assertions**, `gc_ui_tests` **265 cases / 14,543 assertions**, `manual_source_check` passed, `shell_twin_parity_check` passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences). Goldens `affb3e0eddf2a747` + `0x87a86aeb5a008909` + `0x1e4528859f1d50fa` unchanged (story 40 touched no `core/`/`ui/`/`shells/` code; `gc_capture_epic3` is a non-ctest target; story 41 adds only the non-ctest `grid-controller-host-spike` behind `GC_HOST_SPIKE=ON` and leaves the default build untouched). `build-fold7.bat` default debug/release and `build-fold7.bat spike-release` green; the default release APK was installed and launched on the Fold7 (old shell path).
- **Story 40 QA (2026-12-25, `c4870ad`):** AC1 PASS (all D40-b sets present under `tests/fixtures/epic3/`, 48 data files + README + .gitattributes; regenerate instructions in its README). AC2 PASS on the diff (no `core/`, `ui/`, `shells/`, `docs/manual/` change in `e944b89..HEAD`; ctest 4/4 and counts per the story's recorded run, not re-run by QA). AC3 PASS: `build\tests\gc_capture_epic3.exe` run twice into empty dirs gave 48/48 identical files, and all 48 match the committed fixtures. Manual untouched; all three commits carry `[no-manual]` and no user-facing change was made.
- **Owner calls Q-h..Q-k answered 2026-12-25:** Q-i = MIT for `LICENSE` (`Copyright (c) 2026 Steve Veitch`; applied in story 50); Q-h = keep the track-removal confirmation (manual line 254 is wrong - the sentence fix is its own small story after Epic 3, next free id 51); Q-j = keep the Windows text face the current toolkit selects (story 41); Q-k = tap places the caret, double-tap selects the word (story 46). Stale spine/README wording fixed in `32ba2a3`.
- **Device APK:** the Fold7 now runs the default release APK rebuilt and installed 2026-12-26 at the story-41 HEAD (old shell path confirmed). The story-41 spike APK was installed for the device measurements and then replaced by the default release.

## Next step (resume here)

0. **Epic 3 (JUCE exit, stories 40-50) is the active workstream** - execute the Epic 3 blueprint (`_bmad-output/implementation-artifacts/epic-3-blueprint.md`) story by story. Order: story 40 is `review` (its three-lens gate record is written; flip to `done` only when the owner accepts it), story 41 is `review` (host spike implemented; Windows + Fold7 automated evidence recorded; **W152 open = real OS mouse/keyboard + scaled-DPI run; F168 open = 16 fingers, pinch, physical hinge fold, display move**), story 42 is `review` (core/base; three-lens gate not yet run). **Next: story 43** (`stories/43-core-var-json-xml-zip.md`: core/base var/JSON/XML/zip replacements; stories 42-50 order unchanged). Story 42's AC4 residual is documented above; `ToolkitTextBridge.h` stays until story 49 and `PlainFsAdapter.cpp:33` moves with story 48. F168 still gates story 47 (`ui-migration`); story 46 may proceed on Blueprint R4 while F168 is open. Everything below is the pre-existing backlog, still live.
1. **Epic 2 review-gate device re-check** (the default release APK is now rebuilt/reinstalled on the Fold7; the W144-W151 / Fold7 re-checks are still owed).
2. **Epic 2 owner legs (all open unless noted):**
   - Windows twin legs **W144-W151** - none run.
   - Fold7: **F156** physical hinge fold during playback (human check; display-change half P), **F157** blocked (no Bluetooth hardware), **F158** not driven (headless-pinned), **F25-F30** microphone take (quiet room, open since story 19), **ARM64 `engine_tests`** re-run for story 33 (3 release acceptance runs F163 passed 2026-12-25, 0 underruns each).
   - Fold7 rows already P on 2026-12-24/25: F153, F154 (relink 8 resolved / 0 missing), F159-F167, F155, F135/F136 pinch re-confirmed.
3. **Story 28 legs:** W140-W143 OPEN; F155 P, F156 display-change half P, F157 blocked, F158 not driven.
4. **Story 24 legs:** W53, W137-W139 OPEN; F153/F154 P; F25-F30 OPEN.
5. **Epic 3 owner calls (answered 2026-12-25, from the blueprint section 4.3):**
   - **Q-h** - keep the confirmation (the manual line 254 sentence is fixed in its own small story after Epic 3, story 51).
   - **Q-i** - MIT for `LICENSE`, `Copyright (c) 2026 Steve Veitch` (applied in story 50).
   - **Q-j** - keep the Windows text face the current toolkit selects (story 41 records which face).
   - **Q-k** - as described: tap places the caret, double-tap selects the word (story 46).
   - **Earlier owner calls (defaults implemented, each decision its own story if changed):** Q-a (touch-to-output round-trip measurement or unmeasured permanent?), Q-b (re-scope CAP-4's 16-touch clause to a counted ten-touch run?), Q-c (tick ui-framework section 5 boxes / close item-12 nit?), Q-d (RESET placement - PROJECTS in the band, RESET inside the project screen), Q-e (expanded Program value cells 24 px), Q-f (streamer ring doubling if F163 still shows drops), Q-g (pattern file one bank / no tempo). Also **A9 waivers confirmation** (proposed in the story-24 record; only F25-F30 and the 3-minute live capture remain OPEN, the rest proposed waived).
6. **Done stamps** for stories 29-39 (and 24, 28) once owner legs close; the review gate is already recorded in each story file's `## Review Triage Log`. Story 23's older W136/F152 rows were never recorded and name the pre-story-35 band (`RESET`); treat them as stale/superseded by F155.
7. **Manual line 254 fix (Q-h answered: keep the confirmation):** its own small story after Epic 3 (story 51) - the sentence says no confirmation is asked, but the app confirms. (Stale spine/README wording was fixed in `32ba2a3`.)
8. Next free ids: story **51+** (stories 40-50 are used); hands-check rows **W156+ / F172+** (W152-W155 / F168-F171 are reserved for Epic 3); spec memlog and architecture memlog: append after the current tail (check `.memlog.md` tail before writing).

## Locked decisions - do not reopen

- **Touch-only and permanently standalone.** No external controllers, no MIDI I/O, no MIDI clock, no MPE, no sync protocols. Permanently, not just v1.
- **The Fold7 sets the capability ceiling.** Windows 11 is a test bed held to the same limits, not a second product.
- **Budgets:** 64 stereo voices at 48 kHz, 4 inserts per track + 2 master, 8 stereo audio tracks, 512 MB sample pool.
- **Sampling sources:** built-in microphone and file import only. No USB audio input, no external audio interfaces.
- **Velocity is authored, not sensed.** Three capture tiers (Soft 50 / Medium 90 / Hard 120) plus a per-step and per-note velocity lane. Contact-area sensing, accelerometer tap detection and repeated-tap cycling are deferred experiments.
- **Bluetooth is playback-review only (CAP-15).** Sole output, persistent timing warning, performance and mic recording disabled while active. Split output and Bluetooth for performance or recording monitoring are permanent non-goals.
- **No third-party product or brand names** anywhere in the spec artifacts, and no reference to any commercial instrument. Independent implementation: no trade dress, no patented input techniques.
- **Sharing unlocked (2026-12-25, owner decision).** Supersedes the earlier "personal use only: no distribution". The app may be shared (source and/or binaries) with no copyleft obligation on project code; accounts and a store stay out of scope. Every dependency must permit free sharing (permissive licences - MIT / BSD / zlib / Apache-2.0; public domain) and must be recorded in the architecture spine stack table. **JUCE (AGPLv3 / commercial EULA) is no longer an admissible dependency and is being removed completely (Epic 3, stories 40+).** AGPL/GPL dependencies are inadmissible from here on.

## Rules that bind every change

- **SPEC is derived.** Never hand-edit `SPEC.md`: append to `_bmad-output/specs/spec-grid-controller/.memlog.md`, then re-derive with the `bmad-spec` skill. The command:
  `uv run _bmad/scripts/memlog.py append --workspace "_bmad-output/specs/spec-grid-controller" --type <decision|constraint|capability|assumption|question|direction|note|event> --text "..."`
- **UI contract.** `ui-framework.md` is binding for any story that renders or extends a screen. One navigation model on all devices: fixed bottom tab bar, exactly seven tabs in fixed order - **Perform, Steps, Mix, Program, Session, Arrange, Library**. No rail, no scroll-to-reveal, no horizontal scroll on the 6.5" cover. Windows mimics the Fold7 **unfolded** layout on purpose. Export is a card inside Arrange, not a tab. Extend the shared `ui/` tree - never fork per-shell UI (AD-1). Pass the section 5 checklist.
- **User manual currency (hard rule).** `docs/manual/GridController-User-Manual.md` is the ONE authored master; the build generates the in-app content and HTML from it - never hand-edit generated files (`build/ui/manual/*`). Any change that adds, removes, renames or alters a user-facing control, label, gesture, default, range/limit, confirmation/refusal/warning, workflow or version updates the master in the SAME commit. `scripts/generate_manual.py` (run by the build and by ctest `manual_source_check`) fails on non-ASCII text, broken structure, stale `**NAME**` labels, undocumented ALL-CAPS `ui/` labels, and generated drift. Push guard `.githooks/pre-push` refuses code changes under `ui/`, `core/`, `shells/` without a manual change unless a commit message carries `[no-manual]` (enable once: `git config core.hooksPath .githooks`). Authoring rules: `docs/manual/README.md`.
- **Review gate before any `done` stamp** (including small, UI-only and post-v1 stories): three-lens review (blind, edge-case, verification-gap - the `bmad-review` lenses) over the story diff, with the triage log written into the story file's `## Review Triage Log` in the story-21 format. A placeholder log is not `done`.
- **Session log:** end every story's dev session with the `write-run-logs` skill into `_bmad-output/routines/logs/`.
- **Shell twins:** new shell-adjacent logic goes into `ui/` by default; a shell change must change its twin. `scripts/shell_twin_parity.py` (ctest `shell_twin_parity_check`) fails on drifted same-signature twins without a reasoned allow-list entry and ratchets duplicated lines down (ratchet 1,794).
- **Deferred work:** append to `_bmad-output/implementation-artifacts/deferred-work.md` at the end; never splice mid-file, never rewrite old entries.
- **Story status:** update `_bmad-output/implementation-artifacts/sprint-status.yaml` (and the story frontmatter) when a story changes state. Story ids are project-wide and stable (`1`...`39`, plus `9a`, `16a`, `18a`), not epic-relative.
- **Android tab order** for adb-driven checks: Perform, Steps, Mix, Program, Session, Arrange, Library (index 2 is Mix).
- `.gitignore` excludes `.agents/`, `.opencode/node_modules`, `.bmad-loop/runs`, `_bmad/config.user.*`, and audio files.

## Implementation invariants worth knowing before editing code

- **Architecture:** one platform-neutral C++20 core behind ports; shells implement audio I/O, file access, lifecycle and UI-shell entry only; RT thread is allocation-free and snapshot-exchanged; every mutable state item has one owner (AD-24). Read `ARCHITECTURE-SPINE.md` (AD-1..AD-27) before core/engine work. **Dependency rule (2026-12-25): permissive licences only (MIT / BSD / zlib / Apache-2.0 / public domain); AGPL/GPL inadmissible. JUCE 9.0.6 (AGPLv3) is being removed completely - Epic 3, stories 40+; until cutover, do not add new JUCE API surface.**
- **Golden pins:** deterministic engine golden `affb3e0eddf2a747` and export goldens `0x87a86aeb5a008909` (24-bit/48 kHz) and `0x1e4528859f1d50fa` (24-bit/44.1 kHz) must stay bit-identical across targets; re-pin only with a recorded justification. RT renders in fixed 256-frame sub-blocks.
- **Doc path:** container `format_version` 12; every doc mutation is an undoable command in `core/undo/` (per-domain headers + `DocCommandFactory`), applied on the engine thread (single doc mutator) via `Engine::executeDocCommand`; loader and commands share one validator per record; clips id-ascending / spans `(startBar, clipId, endBar)`-ascending; region ids max+1.
- **Performance ingress** rides the AD-23 lock-free note-ingress ring (`triggerSample` / `triggerPadNote`), never the doc-command channel; engine state changes are AD-22 target-state commands (`padMuteSet`, `setPlaybackOnly`, etc.). Audition previews must keep `IngressSource::audition` (silently refused on Bluetooth otherwise). Mic gate is composed once in `refreshMicGate()` (`micCaptureRequested && !playbackOnly`).
- **Effects:** one insert validator `isValidInsertSlot`; effect parameter tables live in `core/Constants.h`; per-slot DSP state resets only on a type change (`stateStamp`) - a parameter edit never resets the tail; send returns are fixed-function.
- **Audio regions** stream on their own path (AD-20) and never enter the clip composite; stream caches are derived data; locate prefill at the target (`serviceStreamersAt`) is the one deliberate AD-20 exception.
- **Android pinch:** `MainActivity` runs a `ScaleGestureDetector` and forwards over JNI `onPinchGesture` -> `peer->handleMagnifyGesture`; `ui/MultiTouchGuard.h` keeps the raw two-finger stream away from drags/taps. Keep-screen-on holds `FLAG_KEEP_SCREEN_ON` as a window flag only - the app never edits the system timeout setting.
- **Synchronous smokes opt-in:** Windows `--latency-leg`; Android `--ez latency_leg true` and `--ez startup_smokes true` (a plain launch logs `latency leg: off` / `startup smokes: off`).
- Per-story binding facts live in each story file's Implementation Notes; the detailed record of completed work is in git history and the story files.

## Where everything lives

| Artifact | Path |
|---|---|
| Navigation map / rules | `_bmad-output/README.md` |
| Epic 1 (stories 1-28, coverage map) | `_bmad-output/planning-artifacts/epics/epic-1.md` |
| Epic 2 (stories 29-39, workstreams W1-W5) | `_bmad-output/planning-artifacts/epics/epic-2.md` |
| Story files (intent, implementation notes, triage logs) | `_bmad-output/specs/spec-grid-controller/stories/` |
| Machine story registry | `_bmad-output/specs/spec-grid-controller/stories.yaml` |
| Live status | `_bmad-output/implementation-artifacts/sprint-status.yaml` |
| Deferred work (append-only ledger) | `_bmad-output/implementation-artifacts/deferred-work.md` |
| Hands-check lists (rows W### / F###) | `_bmad-output/implementation-artifacts/hands-checks/` |
| Epic 1 retro | `_bmad-output/implementation-artifacts/epic-1-retro-2026-12-21.md` |
| Blueprints | `_bmad-output/implementation-artifacts/epic-2-blueprint.md`, `epic-3-blueprint.md` (JUCE exit), `story-25-structural-hardening-blueprint.md` |
| Run/session logs | `_bmad-output/routines/logs/` |
| Spec: `SPEC.md`, `capability-scope.md`, `platform-targets.md`, `velocity-model.md`, `ui-framework.md`, `.memlog.md` | `_bmad-output/specs/spec-grid-controller/` |
| Architecture: `ARCHITECTURE-SPINE.md`, `.memlog.md`, `reviews/` | `_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/` |
| User manual master + rules | `docs/manual/GridController-User-Manual.md`, `docs/manual/README.md` |
| Target-state mockup (reference only) | `_bmad-output/ux/target-ui/index.html` |
| Release artifacts | `dist/` (`SHA256SUMS.txt`) |

## Build/test facts (this machine)

- **Close the Windows client before running `build-windows.bat`** - a running client holds the exe, the build prints OK and the old image stays on disk.
- **Always set `CMAKE_BUILD_PARALLEL_LEVEL=2`** (MSVC ICEs at higher parallelism here).
- `build-windows.bat test` = build + ctest only (headless, never launches the UI client). `build-windows.bat ui` launches the shell.
- Start the client with `build-windows.bat ui` (or the exe with `--ui`); a plain launch is silent.
- The test-bed desktop has **no trackpad** (pinch rows are Fold7/headless only) and **no touch digitizer** (Windows touch-injection returns error 87).
- **Android build** (needs a VS dev shell env + `JAVA_HOME` = `C:\Program Files\Android\Android Studio\jbr`; the batch handles it): Gradle 9.5.1 / AGP 8.13.2, NDK r30.0.16248370, CMake 3.31.6. `build-fold7.bat install` / `release` / `assembleDebug`; `build-fold7.bat spike` / `spike-release` build the story-41 host-spike card (`-Pgc.hostSpike=true`, not for the default gate). Do not run `build-fold7.bat` unless a Fold7 is attached (compile gate is `assembleDebug`).
- **Host spike (story 41, option OFF by default):** Windows spike exe in a separate dir `cmake -G Ninja -B build-host-spike -S . -DCMAKE_BUILD_TYPE=Release -DGC_HOST_SPIKE=ON` -> target `grid-controller-host-spike` (`--selftest`, `--bench full|dirty --frames N`, `--size WxH`); `build-host-spike` is scratch and not tracked. Fold7 spike launch extras: `am start ... --es spike_bench full|dirty --ei spike_frames 240`; logs under `adb logcat -s GridController | grep host-spike:`. Delete `build-host-spike` before committing.
- Fold7 pane height ~624 dp for the editor (800 dp JUCE content - safe area 48 - transport 72 - tab 48).
- ARM64 `engine_tests` binary: `shells/android/app/build/intermediates/cxx/Debug/.../obj/arm64-v8a/engine_tests`, pushed to `/data/local/tmp/engine_tests`.
- Acceptance harness: `scripts/run-fold7-acceptance.ps1 [-UnlockPin <pin>] [-SkipInstall]`.
- A plain `adb input tap` cannot pinch; use the headless cases or a two-finger human check. Never edit/delete the system `screen_off_timeout` setting in a test pass, and target `am instrument` at the injector's own package (targeting the app restarts its process).

## Current device/test-bed state (2026-12-26)

- **Fold7 `RFCY71NTX8Y`:** runs the default release APK rebuilt/installed 2026-12-26 at the story-41 HEAD (old shell path confirmed; force-stopped). Story 41 mattered: the Fold7 was unlocked by the owner for the spike run; the device was left on the default release APK. Projects store holds `Project-1` + `Test-A`; `patterns/Pattern-1.gcpat` + `Download/Pattern-1.gcpat.json`; one 5 s mic take (`Take 5`) committed in the library; acceptance project rebuilt by the three `run` legs (relink 8 resolved / 0 missing); screen-timeout setting restored to 60000 ms (owner to set their preferred value in Settings).
- **Windows test bed:** `%APPDATA%\GridController\` autosave `ui-grid.gcp-*.autosave` is v12 from the 2026-12-14 story-21 pass (scratch edits: pattern length 64->17, three step records, 67 undo entries); `library-index.json` repaired (47 entries; backup `.bak-20261214`). Stale looping audio regions on tracks 1-8 in the test-bed project - delete them in Arrange.
- **Read first, in order:** this file's locked decisions -> `SPEC.md` -> `ARCHITECTURE-SPINE.md` -> the story file you are touching -> `deferred-work.md` for what is already known-open. `ui-framework.md` before any UI change.

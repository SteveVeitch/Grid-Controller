# Grid Controller

A standalone, touch-only beatmaking app for the Samsung Galaxy Z Fold7 (12 GB / 512 GB), built and validated on Windows 11 before the APK is installed on the device. Shared under the MIT License (see `LICENSE`).

## Status

**Epic 1 — all stories done** (1–20 plus 9a, 16a, 18a and the post-v1 stories 21 and 22).
**v1.0.1** (2026-12-21): v1 is complete and accepted on the Fold7; both targets build and run today. v1.0.1 adds the in-app user manual and the release manual page (story 23, post-v1).
**Epic 2** (stories 29–39, product features) is implemented and in `review` (owner device legs open).
**Epic 3** (stories 40–50, the UI-toolkit exit) is implemented and in `review`: `core/`, `ui/`, `shells/windows/`, `shells/android/` and the test suite are toolkit-free, the build fetches only doctest, the app runs on the own `ui/fw/` framework and own Win32/Android hosts, and story 50 completed the cutover (toolkit deleted from every build file, `no_juce_check` ctest added, project licence MIT, `THIRD-PARTY-NOTICES.md`, records re-derived). Owner device legs remain open; see [`HANDOFF.md`](_bmad-output/HANDOFF.md) for the live per-story state.

The **user manual** covers every deployed v1 feature (plus the post-v1 stories 20-23): it opens in both clients from the Library tab's `?` cell and ships as the standalone page [`docs/manual/GridController-User-Manual.md`](docs/manual/GridController-User-Manual.md) (rendered to `dist/GridController-v1.0.1-User-Manual.html`).
The Epic 1 retrospective is complete (`accepted-with-open-items`) and its fix-now hardening items A1–A7 are done (note-move command, preset dormant-record validation, reset refusal ordering + serialised two-phase reset, reset verdict in both shells + Android shell drift sync, step-editor LEN drag round-trip). The remaining action items are owner/spec ledger items (A8–A14).

| Story | Status | Capability |
|---|---|---|
| 1 | done | Core/shell skeleton, ports, WASAPI-exclusive first sound |
| 2 | done | Android bring-up (AAudio exclusive) and on-device UI spike |
| 3 | done | Project container, bounded undo stack, quiescence-gated autosave |
| 4 | done | Sample library and import (SHA-256 importer, content-addressed store) |
| 5 | done | Engine core — voices, mixer graph, transport, sample pool |
| 6 | done | Pad grid and performance ingress (CAP-4) |
| 7 | done | Drum program — layers, velocity bands, choke/mute groups (CAP-6) |
| 8 | done | Velocity authoring — capture tiers Soft 50 / Medium 90 / Hard 120 (CAP-5) |
| 9 | done | Step sequencer — probability/ratchet/swing/length + the step velocity lane (CAP-8) |
| 9a | done | Steps beat header and grid zoom — absolute beat numbers, pinch/pan, playhead follow (UI-only) |
| 10 | done | Real-time record and quantise — count-in, note repeat, exact undo (CAP-9) |
| 11 | done | Microphone sampling — record, trim, normalise, assign (CAP-3) |
| 12 | done | Melodic instrument — multisampled zones, shared filter/env, NOTE mode, the note lane (CAP-7, CAP-5) |
| 13 | done | Mixer and built-in effects — typed insert chains, master bus, send returns, pad→track routing, mute/solo (CAP-12) |
| 14 | done | Clips and arrangement capture — per-track clip launch/stop at bar boundaries, follows, armed capture, arrangement playback (CAP-10) |
| 15 | done | Audio tracks — timeline regions on the 8 mixer strips: bar-aligned placement, sample-accurate trim/fade/loop, disk streaming, no voice-budget cost (CAP-11) |
| 16a | done | Library end-user UI and kit-pack import — platform pickers, tag editing/filtering, MPC kit packs as named banks (CAP-2) |
| 16 | done | Export and null-test harness — 16/24-bit WAV at 44.1/48 through the live render path, stems, export-vs-live null (CAP-13) |
| 17 | done | Fold lifecycle — display move, foreground service, share-sheet receive, cover-screen geometry (CAP-14) |
| 18 | done | Bluetooth playback review — engine-owned playback-only gate, route detection in both shells, persistent timing warning, performance/mic disabled (CAP-15) |
| 18a | done | Tempo control — editable transport tempo, ±1/±10 BPM drawer, one undoable command per tap |
| 19 | done | Success-signal acceptance run on the Fold7 — automated leg A3/A4/A5/A7 PASS, A6 PARTIAL (keyguard PIN not supplied); A1/A2 accepted as a small startup/transition underrun residue (8/8 strips sounding, continuous 120 s, peak 10/64 voices, drops 1/3/4 on tracks 6/7/8 inside the first ~2.4 s); owner accepted 2026-12-13 |
| 20 | done | Step pattern presets — 13 built-in drum patterns matched to bank sample names (CAP-16, post-v1) |
| 21 | done | Recorded note length — a take captures each note's held length; step gate becomes length (0 = natural, cap 6400), container v12, the Steps LEN cell (post-v1) |
| 22 | done | Reset project - a danger-token RESET cell in the Library top band with an in-pane confirmation; one engine command clears engine state, stops at bar 0, cuts voices and writes a fresh default project (history cleared, autosave superseded); the sample library is kept (post-v1) |
| 23 | done | User manual - a `?` cell in the Library top band opens a full-pane manual overlay in both clients (not an eighth tab); one authored master (`docs/manual/`) generated at build time into compiled content + a standalone HTML page; control names validated against the `ui/` paint code; release v1.0.1 (post-v1) |

The acceptance-device hands-check pass ran in full on both lists (Windows
complete; Fold7 **131 rows pass, 0 fails, 6 blocked** — the six microphone rows
were then closed by the story-19 acceptance run). Bluetooth was exercised with
real earbuds (route detection, the gate, refusals that name the reason, audition
and sequenced playback still sounding, disconnect/reconnect, and a 10 min 37 s
sustained run with no dropout).

The project container is at **format_version 12** (stories 7/9/10/12/13/14/15/16a
each migrated it, and story 21 migrated v11 gate → length; older files load and
re-stamp).

**Planning & tracking:** the epic breakdowns are
[`epic-1.md`](_bmad-output/planning-artifacts/epics/epic-1.md),
[`epic-2.md`](_bmad-output/planning-artifacts/epics/epic-2.md) and
[`epic-3.md`](_bmad-output/planning-artifacts/epics/epic-3.md); the machine
registry is [`stories.yaml`](_bmad-output/specs/spec-grid-controller/stories.yaml);
live status is
[`sprint-status.yaml`](_bmad-output/implementation-artifacts/sprint-status.yaml).

New session? Start with [`_bmad-output/README.md`](_bmad-output/README.md) for the
map, then [`_bmad-output/HANDOFF.md`](_bmad-output/HANDOFF.md) for settled
decisions.

## The contract

- [`_bmad-output/specs/spec-grid-controller/SPEC.md`](_bmad-output/specs/spec-grid-controller/SPEC.md) — 15 v1 capabilities plus post-v1 CAP-16, constraints, non-goals, success signal
- [`capability-scope.md`](_bmad-output/specs/spec-grid-controller/capability-scope.md) — what is in, limited, deferred, or out
- [`platform-targets.md`](_bmad-output/specs/spec-grid-controller/platform-targets.md) — device baseline, latency and compute budgets, fold-form-factor rules
- [`velocity-model.md`](_bmad-output/specs/spec-grid-controller/velocity-model.md) — how dynamics are authored without pressure-sensitive hardware
- [`ui-framework.md`](_bmad-output/specs/spec-grid-controller/ui-framework.md) — **binding UI contract**: one navigation model, seven tabs, design tokens, component inventory
- [`.memlog.md`](_bmad-output/specs/spec-grid-controller/.memlog.md) — append-only decision log; `SPEC.md` is derived from it
- [`ARCHITECTURE-SPINE.md`](_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md) — the binding ADs (RT/non-RT core, one owner per state, ports)
- [`epic-1.md`](_bmad-output/planning-artifacts/epics/epic-1.md) — Epic 1, containing every story with its status and coverage map
- [`epic-2.md`](_bmad-output/planning-artifacts/epics/epic-2.md) — Epic 2, product features (stories 29–39)
- [`epic-3.md`](_bmad-output/planning-artifacts/epics/epic-3.md) — Epic 3, the UI-toolkit exit (stories 40–50) and its blueprint [`epic-3-blueprint.md`](_bmad-output/implementation-artifacts/epic-3-blueprint.md)

## Target state — what the finished app looks like

A browser-viewable UI mockup shows the **target state** of the finished instrument — every implemented story (1–20, 16a, plus 9a, 18a and the post-v1 stories 20 and 21), plus everything the spec still holds. Open
[`_bmad-output/ux/target-ui/index.html`](_bmad-output/ux/target-ui/index.html) in any browser (no build, no server) for the interactive version. Rendered views:

![Windows 11 test bed — Perform view with bottom tab bar](_bmad-output/ux/target-ui/shots/windows.jpeg)

*Windows 11 test bed — pane switching from a bottom tab bar, mimicking the device (the desktop is a rehearsal for the APK, not a second product).*

![Fold7 folded and unfolded side by side](_bmad-output/ux/target-ui/shots/fold7-both.jpeg)

*Fold7: unfolded (8.0″) keeps pads, sequencer and program visible together in the Perform view; folded (6.5″) runs the same seven tabs as one column.*

- **The seven tabs are identical everywhere:** **Perform · Steps · Mix · Program · Session · Arrange · Library**, with Export as a card inside Arrange.
- The mockup is interactive (pad states, banks, velocity tiers, transport, panes, sequencer playhead, mixer) and is explicitly labelled *illustrative target state, not a build screenshot* — the built app implements every story, and all seven tabs are live (Session and Arrange are real panes, not placeholders). The mockup does not yet show the Steps beat header/zoom, the PRESET chooser, the LEN cell, or the Library RESET PROJECT control (UX follow-up).
- The layout, tokens, component inventory and navigation are **binding for future stories**: [`ui-framework.md`](_bmad-output/specs/spec-grid-controller/ui-framework.md) is the contract, the mockup is the reference.

## In one line

Touch-only, offline, permanently standalone, 64 stereo voices at 48 kHz, no external controllers, no MIDI I/O. Bluetooth is playback-review only.

## Build

Requirements: Windows 11, the Visual Studio C++ workload (MSVC 14.5x), CMake >= 3.28, Ninja, and - for Android - Android Studio's JDK 25, SDK, NDK r30, and CMake 3.31. doctest v2.4.12 is pinned and fetched at first configure (network needed once); minimp3, miniz and stb_truetype are vendored under `third_party/` (see `THIRD-PARTY-NOTICES.md`).

Our code compiles under `/W4 /WX` on MSVC and `-Wall -Wextra -Werror` under the NDK; doctest and the vendored third-party headers are demoted to external/system headers so their warnings can never fail our build.

### Windows test bed

From a VS dev shell (`vcvars64.bat`), at the repository root:

```bat
set CMAKE_BUILD_PARALLEL_LEVEL=2
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

`CMAKE_BUILD_PARALLEL_LEVEL=2` is not cosmetic: MSVC intermittently ICEs at
higher parallelism on this machine, so do not raise it.

Run the app:

```bat
.\build\shells\windows\grid-controller-windows.exe          :: console smoke, exit 0
.\build\shells\windows\grid-controller-windows.exe --ui     :: pad grid window
```

The no-argument path is the exit-0 smoke (audio device, tone, import, engine legs). `--ui` opens the touch UI; a plain launch is silent, and the 60-second automated latency leg is opt-in (`--latency-leg`).

### Android (Fold7)

From `shells/android/`, in a VS dev shell with `JAVA_HOME` set to `C:\Program Files\Android\Android Studio\jbr`:

```bat
gradlew.bat assembleDebug --no-daemon
gradlew.bat assembleRelease --no-daemon
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n uk.steveveitch.gridcontroller/.MainActivity
```

Debug builds are for iteration; release (`RelWithDebInfo` C++) is the only build whose pacing and latency numbers are meaningful.

Diagnostic legs are opt-in on Android too: a plain launch is silent, `--ez latency_leg true` runs the latency leg, and `--ez startup_smokes true` runs the startup diagnostic smokes (they write scratch files and never touch the production library index).

Locked identity — do not change: app id `uk.steveveitch.gridcontroller`; keystore `shells/android/keystore/grid-controller.jks`.

### Release v1.0.1 (2026-12-21)

Version 1.0.1: root CMake `VERSION 1.0.1`, Android `versionName "1.0.1"` / `versionCode 3` (upgrades over the 1.0.0 build, code 2). The only functional change is the in-app user manual (story 23): no engine, doc, container or undo change; the deterministic golden and both export goldens are unchanged.

- **In the app:** Library tab, tap `?` (left of `RESET`) to open the manual as a full-pane overlay; `CONTENTS` returns to the chapter list, `CLOSE` closes. It covers the pane, transport strip and tab bar while open, never the Bluetooth playback-only warning band, and never blocks playback.
- **In the release:** `GridController-v1.0.1-User-Manual.html` (the generated standalone page - self-contained, has print styles for print-to-PDF) plus an unversioned `GridController-User-Manual.html` copy in `dist/`; the authored master is [`docs/manual/GridController-User-Manual.md`](docs/manual/GridController-User-Manual.md) and renders on GitHub.
- **Build:** `scripts/generate_manual.py` (Python 3 stdlib) generates the compiled manual content and the HTML at build time from the master; it validates ASCII, chapter structure, tab coverage and that every `**NAME**` control label exists in the `ui/` paint code. `scripts/stage-manual.ps1` copies the HTML into `dist/` and rewrites `SHA256SUMS.txt`.
- **Artifacts:** `GridController-v1.0.1-Windows-x64.exe` (self-signed as for v1.0.0, same certificate, exported as `GridController-v1.0.1-codesign.cer`), `GridController-v1.0.1-Android-arm64.apk` (keystore as for v1.0.0) and `GridController-v1.0.1-User-Manual.html`, with a `SHA256SUMS.txt` over the four. The release artifacts are attached to the GitHub `v1.0.1` release; `dist/` is git-ignored and rebuilt from the tag.

### Release v1.0.0 (2026-12-21)

Version 1.0.0: root CMake `VERSION 1.0.0`, Android `versionName "1.0.0"` / `versionCode 2` (upgrades over the 0.2.0 build, code 1).

| Artifact | Built from | Signature |
|---|---|---|
| `GridController-v1.0.0-Windows-x64.exe` | `build-windows.bat` (Release, Ninja/MSVC) | Authenticode SHA-256, **self-signed** code-signing certificate `CN=Grid Controller (Steve Veitch)` (thumbprint `74B2C08D73BD1C990D688D060958ABCE35AB6F47`); public certificate exported as `GridController-v1.0.0-codesign.cer` |
| `GridController-v1.0.0-Android-arm64.apk` | `build-fold7.bat release` (gradle `assembleRelease`, arm64-v8a) | APK Signature Scheme v2 by the committed keystore `shells/android/keystore/grid-controller.jks` (cert `CN=Grid Controller, OU=Personal, O=Steve Veitch, C=GB`, cert SHA-256 `0c85f4d78756a4082adb9035d335d2893761ba892e0eee6daf41fc89a84303c6`) |

A `SHA256SUMS.txt` accompanies the artifacts (SHA-256 of the exe and the apk). The Windows signature is self-signed (no public-CA certificate is available for this personal project): Windows shows "unknown publisher" unless the exported `.cer` is trusted; the Android APK verifies with `apksigner verify --verbose --print-certs`. The release artifacts are attached to the GitHub `v1.0` release; `dist/` is git-ignored and rebuilt from the tag.

## Repository layout

| Path | Contents |
|---|---|
| `core/` | Platform-neutral C++20: `base/` (String, Path, Array, var, Json, Time, AudioBuffer, Math, SHA-256, Utf8), `engine/` (RT voices, mixer, transport, telemetry, disk streaming), `project/` (container, own XML/zip, WAV/AIFF/MP3 readers, resampler), `seq/` (scheduler + presets), `undo/`, `export/` (mixdown + stems), `io/` (ports, latency model, capture, audition), `dsp/` |
| `ui/` | Shared headless-testable panes on `ui/fw/` (own canvas, text, component tree, input, timers, TextEditor, Viewport): `PadGrid`, `AssignPane`, `ProgramEditor`, `Sequencer`, `LibraryPane`/`SampleEditor`, `Mixer`, `SessionGrid`, `ArrangeTimeline`, `MainView`, `ManualPane`/`ManualContent`, `ConfirmCard`, `PlatformPickers` - all pane choreography lives here |
| `docs/manual/` | The authored user manual master (generated into compiled content and `dist/` HTML at build time) |
| `scripts/` | The manual generator (`generate_manual.py`), manual staging (`stage-manual.ps1`), the Fold7 acceptance runner, shell-twin parity (`shell_twin_parity.py`) and the toolkit-free check (`no_juce_check.py`) |
| `shells/windows/` | WASAPI-exclusive adapter, output-route classifier (test-bed name heuristic), plain filesystem (`std::filesystem`), own Win32 host/pickers/keyboard, console smoke + `--ui` |
| `shells/android/` | AAudio adapter + output-route classifier (JNI/AudioManager), SAF/app-scoped files, own Android host/pickers and SAF bridge, activity + shell session, on-device tests |
| `third_party/` | Vendored permissive dependencies: `minimp3/` (CC0), `miniz/` (MIT), `stb/` (`stb_truetype.h`, MIT/public domain); see `THIRD-PARTY-NOTICES.md` |
| `tests/` | doctest suites: `gc_core_tests`, `gc_ui_tests` (toolkit-free fixtures via `tests/TestSupport.h`); pre-cutover fixtures under `tests/fixtures/epic3/` |
| `_bmad-output/` | Spec, Epic 1–3 + all stories, architecture spine, handoff, sprint status, deferred-work ledger. Start at [`_bmad-output/README.md`](_bmad-output/README.md). |

## Verification today

- Windows gate (`build-windows.bat test`, `CMAKE_BUILD_PARALLEL_LEVEL=2`, story 50 cutover): **ctest 5/5** — `gc_core_tests` **509 cases / 569,454 assertions**, `gc_ui_tests` **390 cases / 43,813 assertions**, `manual_source_check`, `shell_twin_parity_check` and `no_juce_check` (325 files scanned) all green. `no_juce_check --self-test` PASS. Goldens `affb3e0eddf2a747` + both export goldens unchanged; container stays v12.
- Story 50 cutover: the former AGPL UI toolkit is gone from every build file and the test tree (test-only `gc::testsupport::TestFile`), `ToolkitTextBridge.h` and the story-40 capture tool are deleted (fixtures kept), and a fresh detached worktree with an empty fetch cache builds 208 targets and passes ctest 5/5 fetching only doctest. `LICENSE` is MIT (`Copyright (c) 2026 Steve Veitch`); `THIRD-PARTY-NOTICES.md` lists doctest 2.4.12 (MIT), minimp3 (CC0-1.0), miniz 3.1.2 (MIT) and stb_truetype v1.28 (MIT or public domain).
- Story 23 manual: `scripts/generate_manual.py` validates the 15-chapter master (ASCII, chapter/section structure, tab coverage, every `**NAME**` control label present in the `ui/` paint code) and `manual_source_check` byte-compares the built content against a fresh generation; the master is pinned `text eol=lf` so fresh checkouts stay LF. Android `build-fold7.bat assembleDebug` green (story 50 re-run).
- Deterministic engine golden `affb3e0eddf2a747` bit-identical Windows x64 ↔ Fold7 ARM64, unchanged through every story since story 5; the on-device suite (`engine_tests`, **21 legs / 0 failed** at story 49) runs it on the device, alongside `appfs_adapter_tests` (6/0 at story 49) and both export goldens.
- Export nulls: cross-platform whole-WAV FNV-1a `0x87a86aeb5a008909` (24-bit/48 kHz) and `0x1e4528859f1d50fa` (24-bit/44.1 kHz); export-vs-live is exact sample identity. Both goldens pass on **ARM64 as well as x64**.
- Measured touch-to-RT latency inside the ±5 ms CAP-4 envelope: Fold7 **min 0.00 / mean 0.34 / max 2.00 ms** (1536-frame grant, 535 hits), Windows mean 0.21 / max 3.40 ms (3840-frame grant). The buffer-grant decision is settled in the story-19 run.
- Story-19 acceptance run (2026-12-12/13, Fold7): 8-track / 5-region / 2-clip scenario over 120 s — 8/8 strips sounding, continuous playhead, voice peak 10/64; automated A3/A4/A5/A7 PASS, A6 PARTIAL (keyguard PIN not supplied), A1/A2 accepted as a small startup/transition underrun residue (remaining full-zero work is a ledgered post-v1 streamer task). The owner stamped story 19 done on 2026-12-13.
- Story-21 device pass (2026-12-14, Fold7 via adb): F149–F151 by injected touch (2-hit take as one undoable command; short/half-bar/melodic hold lengths; one Undo empties the grid), Windows W133–W135 automated, ARM64 `engine_tests` 21/0. A device-found melodic step-editor defect (drag commits carried the drum sentinel note) was fixed with a regression test; the `PROB 100%` cell now fits at the 355 px cover width.
- 2026-12-15 fixes verified on Windows + Fold7 by the owner: the preset reset rule (a preset clears the whole selected bank, drum + note-keyed records) and story 22 RESET PROJECT (Library-pane control, confirmation, fresh empty project with the sample library kept).
- 2026-12-21 Epic 1 retrospective hardening (A1–A7): melodic note moves are one `SetStepNoteCommand`; presets accept legal dormant records; reset refuses before touching engine state, is serialised against the autosave tick and two-phase on disk; both shells reconcile the reset verdict on the Library card and the Android shell matches Windows mirror/refusal behaviour; the step-editor LEN drag preserves exact recorded lengths inside its notch. New regression cases cover each fix; W53/F60 and the Fold7 touch checks for the new build remain owner device legs.
- Windows smoke exits 0 (library, container/undo, engine, sequencer, record/quantise, note repeat, mic capture, melodic, mixer, clip/arrangement, audio-track, export and playback-only/Bluetooth legs incl. the stream-cache mint, assign, trim/move/loop, save/reload bar-grid alignment).
- One defect found and fixed by the device pass (2026-12-10): the input-latency model assumed wall-clock event stamps, while the Fold7 stamps touch events in the monotonic base, so a rare hit published an epoch-scale delta. The model now picks the base by the nearest clock and refuses nonsense stamps (see `core/io/InputLatency.h`).
- Earlier Windows hands-check pass (2026-12-10) fixed nine defects found by touch testing (stream-cache mint overrun, library-row use-after-free, region-card grip mapping/preview, prewarm memo + self-heal, underrun display + lane-edge resize); all are covered by tests or pinned traces.

Owner hands-checks: **Windows complete**; **Fold7 131 pass / 0 fails / 6 blocked**
before story 19, which closed the microphone rows and the cross-device round
trip; story-21 rows F149–F151 and Windows W133–W135 passed and the story is
stamped done. Per-story device legs are recorded in
[`HANDOFF.md`](_bmad-output/HANDOFF.md) and
[`hands-checks/`](_bmad-output/implementation-artifacts/hands-checks/).

## Keeping the user manual current

`docs/manual/GridController-User-Manual.md` is the one authored master of the in-app manual (rules: [`docs/manual/README.md`](docs/manual/README.md)). **Any change that adds, removes, renames or alters a user-facing feature - controls, labels, gestures, defaults, ranges, limits, confirmations, refusals, workflows, the version - updates that master in the same commit**, because the build generates the in-app content and the release HTML from it.

The build is the guard rail: `scripts/generate_manual.py` (run on every build and by the `manual_source_check` ctest) fails when the manual is non-ASCII, breaks chapter structure, references a `**NAME**` label that no longer exists in `ui/`, or when `ui/` paints an ALL-CAPS control label the manual never mentions. A label that is genuinely never user-facing goes in the script's `NON_MANUAL_UI_LITERALS` allow-list with a reason. The QA pass spot-checks the changed manual wording against the code.

The push guard `.githooks/pre-push` (enable once per clone: `git config core.hooksPath .githooks`) refuses a push that changes `ui/`, `core/` or `shells/` code without changing the manual master - unless a commit message carries `[no-manual]` for a non-user-facing change - and validates the master before the push leaves.

## Tooling

Project scaffolding is BMAD. `.agents/` holds generated skill renders and is not committed — regenerate it with the BMAD installer after cloning. OpenCode configuration lives in `.opencode/`.

This project is shared under a permissive licence; every dependency must be MIT / BSD / zlib / Apache-2.0 / public domain. The former AGPL toolkit was removed in Epic 3; dependencies are listed in `THIRD-PARTY-NOTICES.md`, the `no_juce_check` ctest keeps the tree free of it, and the project licence is MIT (`LICENSE`).

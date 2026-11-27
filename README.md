# Grid Controller

A personal, standalone, touch-only beatmaking app for the Samsung Galaxy Z Fold7 (12 GB / 512 GB), built and validated on Windows 11 before the APK is installed on the device.

## Status

**Stories 1–6 of 19 complete.** The repository builds and runs on both targets today:

| Done | Capability |
|---|---|
| 1 | Core/shell skeleton, ports, WASAPI-exclusive first sound |
| 2 | Android bring-up (AAudio exclusive) and on-device JUCE spike |
| 3 | Project container (v2), bounded undo stack, quiescence-gated autosave |
| 4 | Sample library and import (SHA-256 importer, content-addressed store) |
| 5 | Engine core — voices, mixer graph, transport, sample pool |
| 6 | Pad grid and performance ingress (CAP-4) |

**Next:** story 7, drum program (up to four layers per pad, velocity switching, choke and mute groups). The full top-to-bottom list is [`stories.yaml`](_bmad-output/specs/spec-grid-controller/stories.yaml).

New session? Start with [`_bmad-output/HANDOFF.md`](_bmad-output/HANDOFF.md).

## The contract

- [`_bmad-output/specs/spec-grid-controller/SPEC.md`](_bmad-output/specs/spec-grid-controller/SPEC.md) — 15 capabilities, constraints, non-goals, success signal
- [`capability-scope.md`](_bmad-output/specs/spec-grid-controller/capability-scope.md) — what is in, limited, deferred, or out
- [`platform-targets.md`](_bmad-output/specs/spec-grid-controller/platform-targets.md) — device baseline, latency and compute budgets, fold-form-factor rules
- [`velocity-model.md`](_bmad-output/specs/spec-grid-controller/velocity-model.md) — how dynamics are authored without pressure-sensitive hardware
- [`ui-framework.md`](_bmad-output/specs/spec-grid-controller/ui-framework.md) — **binding UI contract**: one navigation model, seven tabs, design tokens, component inventory
- [`.memlog.md`](_bmad-output/specs/spec-grid-controller/.memlog.md) — append-only decision log; `SPEC.md` is derived from it
- [`ARCHITECTURE-SPINE.md`](_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md) — the binding ADs (RT/non-RT core, one owner per state, ports)

## Target state — what the finished app looks like

A browser-viewable UI mockup shows the **target state** of the finished instrument — stories 1–6 as built today, plus everything the spec still holds. Open
[`_bmad-output/ux/target-ui/index.html`](_bmad-output/ux/target-ui/index.html) in any browser (no build, no server) for the interactive version. Rendered views:

![Windows 11 test bed — Perform view with bottom tab bar](_bmad-output/ux/target-ui/shots/windows.jpeg)

*Windows 11 test bed — pane switching from a bottom tab bar, mimicking the device (the desktop is a rehearsal for the APK, not a second product).*

![Fold7 folded and unfolded side by side](_bmad-output/ux/target-ui/shots/fold7-both.jpeg)

*Fold7: unfolded (8.0″) keeps pads, sequencer and program visible together in the Perform view; folded (6.5″) runs the same seven tabs as one column.*

- **The seven tabs are identical everywhere:** **Perform · Steps · Mix · Program · Session · Arrange · Library**, with Export as a card inside Arrange.
- The mockup is interactive (pad states, banks, velocity tiers, transport, panes, sequencer playhead, mixer) and is explicitly labelled *illustrative target state, not a build screenshot* — the built app today implements stories 1–6 only.
- The layout, tokens, component inventory and navigation are **binding for future stories**: [`ui-framework.md`](_bmad-output/specs/spec-grid-controller/ui-framework.md) is the contract, the mockup is the reference.

## In one line

Touch-only, offline, permanently standalone, 64 stereo voices at 48 kHz, no external controllers, no MIDI I/O. Bluetooth is playback-review only.

## Build

Requirements: Windows 11, the Visual Studio C++ workload (MSVC 14.5x), CMake ≥ 3.28, Ninja, and — for Android — Android Studio's JDK 25, SDK, NDK r30, and CMake 3.31. JUCE 9.0.6 and doctest v2.4.12 are pinned and fetched at first configure (network needed once).

Our code compiles under `/W4 /WX` on MSVC and `-Wall -Wextra -Werror` under the NDK; JUCE and doctest are demoted to external/system headers so their warnings can never fail our build.

### Windows test bed

From a VS dev shell (`vcvars64.bat`), at the repository root:

```bat
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

Run the app:

```bat
.\build\shells\windows\grid-controller-windows.exe          :: console smoke, exit 0
.\build\shells\windows\grid-controller-windows.exe --ui     :: pad grid window
```

The no-argument path is the exit-0 smoke (audio device, tone, import, engine legs). `--ui` opens the touch UI and runs the 60-second automated latency leg.

### Android (Fold7)

From `shells/android/`, in a VS dev shell with `JAVA_HOME` set to `C:\Program Files\Android\Android Studio\jbr`:

```bat
gradlew.bat assembleDebug --no-daemon
gradlew.bat assembleRelease --no-daemon
adb install -r app/build/outputs/apk/debug/app-debug.apk
adb shell am start -n uk.steveveitch.gridcontroller/.MainActivity
```

Debug builds are for iteration; release (`RelWithDebInfo` C++) is the only build whose pacing and latency numbers are meaningful.

Locked identity — do not change: app id `uk.steveveitch.gridcontroller`; keystore `shells/android/keystore/grid-controller.jks`.

## Repository layout

| Path | Contents |
|---|---|
| `core/` | Platform-neutral C++20: `engine/` (RT voices, mixer, transport, telemetry), `project/`, `undo/`, `io/` (ports, latency model, audition) |
| `ui/` | Shared headless-testable components (`PadGrid`, `AssignPane`) — all pane choreography lives here |
| `shells/windows/` | WASAPI-exclusive adapter, plain filesystem, console smoke + `--ui` |
| `shells/android/` | AAudio adapter, SAF/app-scoped files, activity + pad session, on-device tests |
| `tests/` | doctest suites: `gc_core_tests`, `gc_ui_tests` |
| `_bmad-output/` | Spec, stories, architecture spine, handoff, deferred-work ledger |

## Verification today

- 94 core test cases / 2,040 assertions and 9 UI cases / 62 assertions green; release `ctest` 100% pass.
- Deterministic engine golden `affb3e0eddf2a747` bit-identical Windows x64 ↔ Fold7 ARM64.
- Measured touch-to-RT latency inside the ±5 ms CAP-4 envelope: Fold7 mean 0.08 / max 2.00 ms (1536-frame grant); Windows mean 0.21 / max 3.40 ms (3840-frame grant, buffer-grant decision still open).
- Windows smoke exits 0; on-device `engine_tests` 13 legs / 0 failed.

Owner hands-checks still outstanding: 16-finger simultaneous touch, pad hits/mute audible by ear, and an assignment round-trip by hand through Assign mode on the device.

## Tooling

Project scaffolding is BMAD. `.agents/` holds generated skill renders and is not committed — regenerate it with the BMAD installer after cloning. OpenCode configuration lives in `.opencode/`.

This is a personal, non-distributed project; JUCE 9.0.6 is used here under AGPLv3.

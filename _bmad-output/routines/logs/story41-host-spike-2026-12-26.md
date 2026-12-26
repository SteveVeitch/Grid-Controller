# Run: Story 41 - host spike (Win32 + Android windows, canvas, touch, pinch, text entry) — 2026-12-26

## Summary
Story 41 was planned, implemented, built and verified end-to-end behind the OFF-by-default `GC_HOST_SPIKE` option: an own `ui/fw/Root` + software canvas/test card, a Win32 host and an Android `GcSurfaceView`/`AndroidHost`, with stb_truetype v1.28 vendored for the three system faces. The default Windows gate stayed unchanged (ctest 4/4, core 407/567,199, UI 265/14,543, manual/twin checks green), default Android debug/release builds stayed unchanged, the Windows spike selftest passed 6/6, and the Fold7 release measurements were captured after the owner unlocked the device. QA verified the diff and records as clean; the story is in `review` with W152 and F168 owner legs still open.

## Agents

### 🔧 build (primary)
**Tools used:** read (~25×), edit/write (~20×), shell (~30×), subagent (2×), skill (1×)
**Files changed (commit 44d8372):**
`ui/fw/{PixelBuffer.h,Root.h,Root.cpp,SpikeCanvas.h,SpikeCanvas.cpp,SpikeCard.h,SpikeCard.cpp}`, `third_party/stb/stb_truetype.h`, `shells/windows/{Win32Host.h,Win32Host.cpp,HostSpikeMain.cpp,CMakeLists.txt}`, `shells/android/{AndroidHost.h,AndroidHost.cpp,CMakeLists.txt,SpikeUi.cpp}`, `shells/android/app/build.gradle.kts`, `shells/android/app/src/main/java/uk/steveveitch/gridcontroller/{GcSurfaceView.java,MainActivity.java}`, `build-fold7.bat`, `ui/CMakeLists.txt`, `_bmad-output/specs/spec-grid-controller/stories/{41-host-spike.md,45-ui-fw-canvas-text.md}`, `_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/{ARCHITECTURE-SPINE.md,.memlog.md}`, `_bmad-output/implementation-artifacts/{sprint-status.yaml,deferred-work.md,epic-3-blueprint.md}`, `_bmad-output/implementation-artifacts/hands-checks/{hands-check-windows.md,hands-check-fold7.md}`, `_bmad-output/HANDOFF.md`
**Commands run:** Windows spike configure/build (`build-host-spike`, `GC_HOST_SPIKE=ON`), `grid-controller-host-spike.exe --selftest`/`--bench full|dirty --frames 240`, `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`), `gc_core_tests.exe`/`gc_ui_tests.exe` count checks, `build-fold7.bat`/`release`/`spike-release`, adb install/launch/logcat, 50 taps, swipes, `input text`/keyevent, `wm size` reflow, `uv run _bmad/scripts/memlog.py append`, git commit.

#### Actions
- Planned story 41 via the `plan` subagent; adopted the recommended stb_truetype early-vendoring exception and updated the stack table, blueprint and story 45 scope.
- Implemented the minimal shared `ui/fw` Root/canvas/card (logical coords, dirty-rect repaint, bench, fonts through `Root::Backend::systemFont`), Win32 DIB/message host with mouse, WM_POINTER, keyboard, wheel and in-process selftest, and Android ANativeWindow RGBA_8888 host with AFontMatcher, JNI bridges, GcSurfaceView touch/key/InputConnection/Choreographer/Handler.
- Wired the option OFF-by-default in CMake/`ui`/`shells`, Gradle property `-Pgc.hostSpike=true` with explicit ON/OFF CMake arg and BuildConfig, `build-fold7.bat spike|spike-release`; default code paths untouched.
- Ran the default gates and the Windows spike tests; ran the Fold7 automated measurements after the owner unlocked the device; reinstalled the default release APK on the Fold7.
- Recorded measurements in the story Verification block, architecture memlog entry 63, sprint-status, hands-check evidence lines and deferred-work; updated HANDOFF.

#### Narrative
The main session followed the BMAD workflow plan -> implement -> test -> QA -> handoff. The only deviation from the blueprint was vendoring `stb_truetype.h` in story 41 rather than story 45 so D41-b's clipped text could exercise the real system-font path; the change was recorded in the spine stack table, blueprint and story 45. Default builds were kept isolated by an explicit OFF CMake argument and a scratch `build-host-spike` directory (deleted before commit). The initial device run was blocked by the Fold7 secure keyguard; after the owner unlocked it, adb captured frame pacing, tap latency, drag/scrollbar/keyboard, surface lifecycle, back, keep-screen-on, synthetic reflow and font resolutions. QA (below) spot-checked all claims against logs and the working tree and found no blocking defects.

### 📋 plan (`opencode-go/glm-5.4#high`)
**Tools used:** read/search/grep (~20×), shell (~5×)
**Files changed:** none (planning only)
**Commands run:** read-only git/adb checks.

#### Actions
- Produced a file-by-file story 41 blueprint: minimal `ui/fw` Root/canvas/card, Win32Host/AndroidHost/GcSurfaceView, CMake option mechanics, Gradle BuildConfig property, log-line formats, measurement/verification sequence, and the stb_truetype vendoring decision.
- Found concrete facts used by the implementation: JUCE `setContentView` only from a window peer, Windows face Verdana/Lucida Console, compact threshold 1160 logical px, Fold7 1968x2184 @ 2.625, no separate Roboto Bold file, adb cannot inject multi-touch.

#### Narrative
The plan subagent read the story, blueprint, framework, shell/build files and the pinned toolkit behaviour (clean-room: behaviour only) and delivered an actionable blueprint, including a clear recommendation and cost for the stb_truetype attribution exception.

### ✅ bmad-qa (`opencode-go/glm-5.3-flash`)
**Tools used:** shell (~10×), read/grep (~10×)
**Files changed:** none (HANDOFF verified accurate)
**Commands run:** git status/diff, cache/log inspections, read-only adb check of installed APK.

#### Actions
- Verified AC1-AC4: Windows selftest/bench and fonts; Fold7 automated evidence and OPEN F168 items; architecture memlog entry 63 and story Verification match raw logs; default gate and Android default caches OFF; installed base.apk matches the local default release APK.
- Confirmed no manual or top-level `ui/*.h|cpp` diff, no identity/keystore/manifest changes, no default-gate leakage, `build-host-spike` absent.
- Verdict: PASS, no blocking defects; HANDOFF accurate as-is; reminder that commit messages need `[no-manual]`.

## Test Results
- Windows default gate (`build-windows.bat test`, `CMAKE_BUILD_PARALLEL_LEVEL=2`, `GC_HOST_SPIKE=OFF`): ✅ ctest 4/4 — `gc_core_tests` 407 cases / 567,199 assertions, `gc_ui_tests` 265 cases / 14,543 assertions, `manual_source_check` passed, `shell_twin_parity_check` passed (1,794 ratchet). Goldens unchanged.
- Windows spike release (`build-host-spike`): ✅ `--selftest` 6/6 pass (tap-cell, drag-outside, keyboard `Gri`, scrollbar, wheel, resize/compact 1000x700=1 -> 1180x900=0); full bench paint p50/p95/max 0.273/0.370/0.650 ms + present 0.341/4.288/6.239 ms + interval 0.648/4.687/6.513 ms; dirty paint 0.101/0.129/0.246 ms + present 0.011/0.063/0.286 ms.
- Android builds: ✅ default debug `build-fold7.bat`, ✅ default release `build-fold7.bat release`, ✅ spike release `build-fold7.bat spike-release`; default release installed and confirmed old shell path (`grid-controller android shell - story 10`, no spike card).
- Fold7 release (RFCY71NTX8Y, locked by keyguard at first, unlocked by owner): ✅ full 240-frame bench paint 1.225/1.511/2.373 ms + present 4.284/5.877/6.080 ms (max total 8.453 ms < 12.5 ms target), interval 8.375/10.308/10.868 ms (~119 Hz); dirty paint 0.249/0.312/2.327 ms + present 6.823/8.072/13.817 ms; 50 taps counted (dispatchLag 0-2 ms, mean 0.48 ms); drag outside continued=1/releaseOutside=1; scrollbar 79.4; keyboard shown (`mInputShown=true`), `Grid`+DEL -> `Gri`, hidden (`mInputShown=false`); HOME/return surface destroyed/recreated no onCreate; keep-screen-on on/off/on; BACK finishes Activity; synthetic `wm size 1080x2160` reflow 411x823 -> 750x832 no recreation. ⏳ Owner legs OPEN: W152 (real OS mouse/keyboard, scaled DPI), F168 (16 fingers, pinch, physical hinge fold, display move).

## Commits
- `44d8372` feat(epic3): story 41 - Win32 and Android host spike (ui/fw Root + backends, stb_truetype, measurements) [no-manual]
- Story session-log commit (this file) [no-manual]

## Notes
- Story 41 stays `review`; three-lens review gate not yet run (required before any `done` stamp); F168 still gates story 47.
- Android font finding for story 45/47: sans and sans-bold resolve to the same variable `/system/fonts/Roboto-Regular.ttf` (2,336,500 B); mono `/system/fonts/DroidSansMono.ttf`; recorded in architecture memlog 63 and deferred-work.
- `build-host-spike` is a scratch directory (not tracked); recreate per HANDOFF Build/test facts if re-measuring Windows.
- Fold7 left on the default release APK (force-stopped); the story-41 spike APK was replaced.

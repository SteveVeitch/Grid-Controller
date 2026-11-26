---
title: 'Story 2 — Android bring-up and on-device spike'
type: 'feature'
created: '2026-11-26'
status: 'in-progress'
route: 'dispatch'
baseline_commit: 4d205c9bda40bef0740fde9a111c8fd2bc80950d
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The app exists only as a Windows test-bed exe. Nothing proves the Android shell can consume the same core on the Fold7, and no fold-state layout work may start before the on-device JUCE UI spike outcome is recorded (spine Deferred gate).

**Approach:** Add a Gradle+CMake Android shell (AD-14) that compiles the same `gc_core` sources for arm64-v8a, implements the audio-I/O port with AAudio (low-latency-first, visible shared fallback), sideloads the APK on the Fold7 to play the identical 440 Hz test tone, and runs the on-device JUCE UI spike (high-refresh frame pacing, fold-reflow, edge-to-edge insets) whose measurements are recorded against the deferred gate.

## Boundaries & Constraints

**Always:**
- AD-14: Gradle + CMake drives the Android build; it consumes the same `core/` sources through the same core target definition — no forked core build logic. The root `CMakeLists.txt` is not the Android entry point; `shells/android/CMakeLists.txt` is.
- AD-3/AD-7: the AAudio data-callback thread performs no allocation, locking, file I/O, or blocking wait; the non-MSVC build keeps strict IEEE (`-ffp-contract=off`, never fast-math) and gains `-isystem` treatment for fetched third-party headers so first-party `-Werror` survives the NDK build (settles the story-1 deferred-work ledger item).
- AD-13/AD-12: AAudio low-latency first (EXCLUSIVE/low-latency attempt, then SHARED fallback with a visible reason naming the latency impact — mirroring the WASAPI adapter contract); granted rate and buffer reported honestly, never silently degraded; output-route changes reopen the stream with the continuous sample counter preserved.
- AD-2: the manifest declares fold/resize configuration changes so the activity is not recreated on fold/unfold; the spike verifies and records what JUCE 9.0.6 actually delivers.
- Every refusal and mode change prints a visible reason through `IPlatformServicesPort::log` (logcat via the shell's services adapter). 16 KB page-size compatibility (NDK r30 default; never assume 4 KB).
- App id `uk.steveveitch.gridcontroller`, label "Grid Controller" — chosen once here because changing it later forces uninstall+reinstall (app-scoped data loss).

**Never:**
- No user features: no project model, no engine, no samples, no pad grid; the only UI is the throwaway spike component (the shared `ui/` tree starts with the first UI story, after this spike's outcome).
- No SAF adapter or file-port-on-Android work (CAP-2 / story 4), no foreground service or focus/screen-off handling (story 17 / CAP-14), no Bluetooth gate (story 18 / CAP-15).
- No `juce_audio_devices`; the AAudio adapter is hand-written in the shell, like the WASAPI adapter was.
- No fold-state layout work (story 17) — this story only produces the spike evidence that gates it.
- No emulator acceptance: the Fold7 is the only acceptance target.

**Decisions (owner, 2026-11-26):**
- Full spec kept (~3,000 tokens, above the 1600 planning target) — size risk accepted; the Code Map is the mitigation.
- NDK: install `ndk;30.0.16248370` (the spine's "NDK r30 (LTS)" pin) via sdkmanager — not the pre-existing r27.2.
- minSdk 36 confirmed (spine [ASSUMPTION] resolved); compile/target stay 37.
- APK signing: a dedicated keystore committed to this private repo, generated in this story; keeps update continuity so app-scoped data is never lost to a key change.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Low-latency open | Free output device | 440 Hz tone plays; logcat reports mode, 48 kHz, granted buffer frames | N/A |
| Exclusive denied | MMAP/exclusive unavailable | Opens SHARED with low-latency performance mode; warning names reason + latency impact | Visible, never silent |
| Output route changes mid-tone | Speaker/headphone/BT switch | Stream reopens via the error-callback path; tone phase + continuous sample counter continue | Log line on reopen |
| Stream error | AAudio `onError` fires | Non-RT poll path sees the flagged state and reopens with the same client | Visible reason |
| Fold/unfold mid-run | Configuration change (size/density) | Activity not recreated; spike logs what JUCE delivers (resize/insets/restart); playback continues | Recorded in spike findings |
| NDK build under `-Werror` | JUCE/doctest headers on clang | Third-party warnings suppressed via `-isystem`; first-party code still fails on warning | Loud build failure if suppression is wrong |

## Code Map

- `CMakeLists.txt` (root) -- non-MSVC block (L25–29) gains `-isystem` treatment for `${juce_SOURCE_DIR}` / `${doctest_SOURCE_DIR}` include dirs, mirroring the MSVC `/external:W0` block (L48–53). Do NOT touch the JUCE pin (L33–46) or subdirs (L55–59) — `shells/android` is not added there; Gradle is its only driver (AD-14).
- `core/` -- unchanged; `gc_core` is consumed as-is from the Android CMake via `add_subdirectory(../../core ...)`.
- `core/io/IAudioIoPort.h` -- the contract the AAudio adapter implements: `open/close/currentInfo/pollDeviceChange/renderedSamplePosition`; `AudioClientCallback::processAudio(buffer, samplePosition)`; `AudioStreamInfo.modeReason` must always explain mode/rate/buffer.
- `shells/windows/WasapiAudioPort.h` -- pattern to mirror (adapter implements the port; `TestToneSource` is the client; atomic continuous position; visible `modeReason`). Do not modify.
- `shells/windows/main.cpp` -- wiring pattern to mirror (services → port → tone prepare → open; poll loop; close + summary log). Do not modify.
- `shells/android/` (new) -- Gradle project: `settings.gradle.kts`, root + app `build.gradle.kts`, wrapper (AGP 8.13.2 / Gradle 8.13 per spine stack), `gradle.properties` + `local.properties` (SDK dir, not committed), manifest (activity, fold `configChanges`, label), `CMakeLists.txt` (Android entry: core subdirectory + android shell target linking `juce_gui_basics` for the spike UI only).
- `shells/android/AudioPort.{h,cpp}` (new; name flexible) -- `gc::shell::android::AaudioAudioPort : gc::core::io::IAudioIoPort` mirroring the WASAPI adapter's shape; libaaudio; the data-callback thread fills the RT role; the error callback sets a flag that `pollDeviceChange` consumes.
- `shells/android/PlatformServices.{h,cpp}` (new) -- `IPlatformServicesPort` → logcat; `appDataDirectory()` = app-scoped files dir.
- `shells/android/` spike UI + activity glue (new) -- minimal JUCE component: repaints at display rate, logs per-frame deltas + `Display.getRefreshRate()`, logs inset changes, logs fold-driven resize events; JUCE Android activity glue per JUCE 9 CMake/Android docs.
- `tests/` -- unchanged; `gc_core_tests` must stay green (no new core logic).

## Tasks & Acceptance

**Execution:**
- [x] `CMakeLists.txt` (root) -- add non-MSVC `-isystem` treatment for fetched deps -- settles the story-1 deferred ledger item at the first Android configure (note: `-isystem`/`SYSTEM` for headers **plus** source-level `-w` for the module INTERFACE sources — the header treatment alone tripped loudly; see the bring-up record)
- [x] `shells/android/` Gradle project -- wrapper (AGP 8.13.2 / Gradle 8.13 per the spine stack; wrapper pinned to Gradle 9.5.1 per Implementation-Note-88's pre-authorized fallback — 8.13 cannot run on the JBR's OpenJDK 25), manifest with fold `configChanges`, app id + label, signing per the open question -- AD-14 bring-up
- [x] `shells/android/CMakeLists.txt` -- Android core consumption: same `core/` sources, arm64-v8a, `juce_gui_basics` added in the shell target only -- no forked core build logic
- [x] AAudio adapter -- exclusive-first/shared-fallback, error-callback-driven reopen, continuous sample position, honest mode/rate/buffer reporting -- AD-13/AD-12
- [x] Platform services + spike UI + activity glue -- logcat logging; refresh/frame-pacing, inset, and fold-reflow measurement -- the deferred gate's evidence
- [x] Fold7 build + install + run -- tone audible, spike measurements recorded in Implementation Notes and the spike outcome appended to the deferred-work ledger

**Acceptance Criteria:**
- Given the NDK toolchain, when Gradle builds the debug APK, then it assembles for arm64-v8a with no forked core build logic, and Windows `ctest` stays green.
- Given the Fold7 connected with USB debugging, when the APK is installed and launched, then the 440 Hz tone plays and logcat reports mode/rate/granted buffer.
- Given low-latency/exclusive mode is unavailable, when the stream opens, then the SHARED fallback logs a visible reason and latency impact.
- Given the Fold7 connected, when fold/unfold happens mid-tone, then playback continues, the activity is not recreated, and the spike findings (refresh rate, frame pacing, inset behavior, reflow events) are recorded.
- Given the spike ran, then its outcome is recorded against the spine's deferred gate: findings in Implementation Notes and the deferred-work ledger updated.

## Implementation Notes

- Toolchain facts (verified 2026-11-26): SDK at `%LOCALAPPDATA%\Android\Sdk` (platforms android-36/37.0, build-tools 35/36, platform-tools 37.0.1, NDK per the open-question decision); `JAVA_HOME` is not set globally — use the Android Studio JBR (`C:\Program Files\Android\Android Studio\jbr`, OpenJDK 25.0.2) per invocation. Gradle is not installed; the wrapper fetches Gradle 8.13 (first run needs network). No device was attached at plan time — device steps require the Fold7 plugged in (owner).
- Gradle 8.13 on OpenJDK 25 is unverified; if the daemon refuses, fall back within AGP 8.13's supported Gradle range or a pinned toolchain JDK, and record the working pair here.
- AAudio grants buffers as multiples of the device burst; requested 256 frames may be granted larger — report honestly (AD-13); the 128–256 budget is a target, never a silent clamp.
- Spike methodology: repainting component logging per-frame deltas over fixed windows plus `Display.getRefreshRate()`; insets via whatever JUCE 9.0.6 exposes (window-inset APIs / listeners); fold events as JUCE resize/configuration callbacks; record restart-vs-resize behavior explicitly. The spike component is throwaway measurement code, not the start of the shared `ui/` tree.

### On-device spike findings (recorded against the spine's Deferred gate, 2026-11-26)

All measurements on the Fold7 (`SM-F966B`, Android 17 / API 37, inner display 1968×2184 @ 420 dpi), via `adb logcat -s GridController`. Release APK numbers are the headline; debug-APK numbers are kept to separate "JUCE pipeline" cost from "-O0 rasterizer" cost.

**Audio (AC: mode/rate/buffer, honest AD-13 reporting):**
- The Fold7 **grants AAUDIO_SHARING_MODE_EXCLUSIVE with AAUDIO_PERFORMANCE_MODE_LOW_LATENCY** for float32 stereo 48 kHz (`audio stream opened: mode=exclusive rate=48000 Hz buffer=1536 frames (capacity 3072, burst 96) channels=2`). No silent downgrade occurred; the grant was verified post-open (sharing mode + format + channels re-read and refused if different).
- The granted 1536-frame buffer is far above the 128–256 AD-13 budget → the loud budget warning fired with the numbers (same pattern as the Windows test bed's 3840-frame exclusive grant; the budget-vs-device decision remains the owner's deferred call). Burst is 96 frames (2 ms callback cadence); the effective output-buffer latency is ~32 ms.
- The 120 ms realtime probe (silent, pre-attach) confirmed device consumption tracks realtime with 0 xruns before the client attaches.
- Poll loop ran at 10 Hz throughout; `no change: output route unchanged` was the only poll result — no spurious reopens, no device errors across the whole session. The exclusive-denied→SHARED-fallback branch did **not** fire on this device (exclusive is available), so that branch is verified by code review against the WASAPI contract, not by a live run.
- Playback continued untouched through both synthetic reflows (no reopen, no error lines) — AD-12's transport-preserved reopen contract has no counter-evidence on device.

**Frame pacing (the deferred gate's headline):**
- JUCE 9.0.6 on Android renders **software** (`getAvailableRenderingEngines()` = "Software Renderer"): the paint path is message-thread invalidate → Android UI-thread `onDraw` → full-window rasterisation into an int array → `Canvas.drawBitmap`. There is no GPU/OpenGL path without juce_opengl.
- Release (optimized) build: sustained **~80 Hz** (windows: 88.9, 83.3, 81.3, 105.4, 89.3, 80.0, 80.8, 80.5, 79.1, 86.1 Hz; mean delta 9.5–12.6 ms; max ≤ 17.5 ms after the launch transient; **0 long frames (>1.5× mean) in 9 of 10 windows**). Debug (-O0) build: only **~28–38 Hz** (mean delta 26–35 ms) — the same code, so the rasterizer cost dominates; release builds are mandatory for any UI work.
- The display reports **120 Hz** (`Display.getRefreshRate()`, active state) but JUCE's paint cadence tops out near ~80–105 Hz on this full-screen spike component: the pipeline is not vsync-locked at 120 through JUCE's Android path. It exceeds 60 Hz comfortably and is *stable* (few outliers), so JUCE UI work is viable, but pane choreography must not assume 120 Hz.
- **`Displays::Display::verticalFrequencyHz` is `<null>` on Android** — JUCE 9.0.6 does not expose the refresh rate there (the field is Linux-only today). `Display.getRefreshRate()` must come from the activity glue (or a small JNI helper) when a story needs it.
- The device modulates the *reported* refresh rate: while locked/idle the display reported **30 Hz**; active it reports 120 Hz. Any refresh-rate reading must be re-read when relevant, not cached.
- The device's outer display (1080×2520 @ 60 Hz, displayId 1) was OFF (device unfolded); `am start --display 1` is security-denied from the shell, so the **physical fold/unfold test (display swap, hinge) remains the owner's manual check** — per the story's own Manual checks list.

**Edge-to-edge insets (targetSdk 37 enforces them):**
- JUCE 9.0.6 **does deliver insets on Android**: `Displays::Display::safeAreaInsets` matched the physical bars (status bar 89 px → T=34 logical; gesture nav 126 px → B=48 logical at scale 2.62). `keyboardInsets` exposed (0 without a keyboard). `userBounds == logicalBounds` (full screen; JUCE draws edge-to-edge behind the bars).
- Insets update on configuration changes and were re-read correctly during the reflow probe (T 34 → 42 → 34).
- No `OnApplyWindowInsetsListener` from the shell was needed or wanted — JUCE's ComponentPeer owns the decor view's listener; the Java glue reads insets via `WindowMetrics` at lifecycle/configuration events only (also logs the physical px values).

**Fold reflow / lifecycle (AD-2):**
- Manifest `configChanges` (keyboard|keyboardHidden|navigation|orientation|screenSize|smallestScreenSize|screenLayout|uiMode|density) kept the activity alive: synthetic reflow via `wm size 1080x2160` → back produced `onConfigurationChanged` + JUCE `resized()` (748×804 ⇄ 409×795 logical) with **no `onCreate`, no activity recreation, no audio interruption**. The physical hinge fold still needs the owner's hands (above).
- `launchMode="singleTask"` works as expected: relaunching the running instance delivers the intent to the existing activity (no second onCreate).
- Process lifetime follows the Android cache: with the activity gone (BACK), the process died as a cached process ("Process has died: cch") with no crash. There is no foreground service in this story (per the Never list, that is story 17/CAP-14) — backgrounded playback persistence is therefore not a story-2 property and must not be assumed.

**Provenance of the spike evidence:** one full session was captured per build type (debug then release), including install, launch, ~20 s of pacing windows, the synthetic reflow both directions, and process exit. Log excerpts are quoted verbatim above; no emulator was involved (physical Fold7 over USB, `adb devices` = `RFCY71NTX8Y SM_F966B`).

### Build bring-up record (2026-11-26)

- **Working toolchain pair (Implementation-Note-88 fallback exercised):** Gradle 8.13 refuses to run on the Android Studio JBR (OpenJDK 25.0.2 — daemon aborts). The working pair is **AGP 8.13.2 / Gradle 9.5.1** — the same pairing JUCE 9.0.6's own Android example ships (`AudioPerformanceTest/Builds/Android/gradle/wrapper/gradle-wrapper.properties`). Wrapper pinned to `gradle-9.5.1-bin.zip`.
- **Host toolchain requirement:** the JUCE CMake API builds its `juceaide` host tool during configure; under the NDK toolchain it re-invokes cmake for the HOST and needs a compiler on PATH. The Gradle build must therefore run from a VS dev environment (`vcvars64.bat`), which is how it was verified. Wrapped command:
  `cmd /c "call ""C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"" && set JAVA_HOME=C:\Program Files\Android\Android Studio\jbr&& gradlew.bat assembleDebug --no-daemon"` (from `shells/android/`).
- **SDK additions installed via sdkmanager:** `ndk;30.0.16248370` (the spine pin, replacing the pre-existing r27.2) and `cmake;3.31.6` (the target-level `SYSTEM` property needs CMake ≥ 3.25; AGP pins the version in `app/build.gradle.kts`).
- **Third-party suppression settles the story-1 ledger item:** the `-isystem` include treatment alone was verified *not* sufficient for the module **sources** (JUCE module cpps are INTERFACE sources compiled into every consumer, so first-party `-Werror` hit them — `juce_gui_basics.cpp` tripped `-Wunused-function` loudly, exactly as the story's matrix predicted). The working treatment is: `-isystem` for the JUCE modules dir + `SYSTEM ON` on every JUCE module target (headers), plus `COMPILE_OPTIONS "-w"` on the module sources set in each consuming target's directory (`set_source_files_properties ... TARGET_DIRECTORY <consumer targets>`; CMake resolves a target name to its directory — a directory-path argument does not resolve there). Verified in `compile_commands.json`: first-party TUs keep `-Wall -Wextra -Werror -ffp-contract=off` with no `-w`; JUCE module TUs get `-w` (after `-Werror`); JUCE headers arrive via `-isystem`.
- **AGP 8.13.2 warns it was tested only up to compileSdk 36.1**; the spine pins compile/target 37 (device baseline Android 17), so the mismatch is silenced via `android.suppressUnsupportedCompileSdk=37.0` in `gradle.properties`.
- **JUCE java glue vendored:** `app/src/main/java/com/rmsl/juce/{Java,JuceApp}.java` are copied from JUCE 9.0.6 `modules/juce_core/native/javacore/{init,app}` (with provenance comments) because AGP must resolve java source dirs at Gradle configure time while the CMake fetch of JUCE lands during its own configure phase. The Projucer's Android export copies the same files into every generated project. Not forked core build logic: the C++ core is still consumed through the single FetchContent source.
- **MainActivity is a plain `Activity`, not `JuceActivity`:** JUCE discovers the main activity via the MAIN intent filter and drives the app lifecycle through `com.rmsl.juce.JuceApp` + its `ActivityLifecycleCallbacks`. `JuceActivity` would additionally require the push-notification native glue (its `onResume` calls private native methods that are only registered when `JUCE_PUSH_NOTIFICATIONS_ACTIVITY` + `juce_gui_extra` are wired in), which this story deliberately does not pull in. The edge-to-edge init JuceActivity does is replicated in `MainActivity`.
- **Signing:** `shells/android/keystore/grid-controller.jks` generated with the JBR keytool (RSA 2048, 30-year validity, committed per the owner decision). Store/key password `grid-controller`, alias `grid-controller`; SHA-256 cert fingerprint `0C:85:F4:D7:87:56:A4:08:2A:DB:90:35:D3:35:D2:89:37:61:BA:89:2E:0E:EE:6D:AF:41:FC:89:A8:43:03:C6`. Both debug and release build types sign with it (update continuity).
- **Device fact (spike-relevant):** the Fold7 reports `PAGE_SIZE 4096` (`getconf PAGE_SIZE`) — the 16 KB page-size compatibility rule remains a build-time guarantee (NDK r30 default alignment + explicit `-Wl,-z,max-page-size=16384`), not a device runtime fact yet.

## Spec Change Log

## Review Triage Log

## Verification

**Commands:**
- `cmd /c "call ""C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"" >nul 2>&1 && set JAVA_HOME=C:\Program Files\Android\Android Studio\jbr&& gradlew.bat assembleDebug --no-daemon 2>&1"` (from `shells/android/`) -- expected: debug APK under `app/build/outputs/apk/debug/`, zero first-party warnings under `-Werror` (the VS dev shell is required: juceaide's host bootstrap needs a PATH compiler)
- `ctest --test-dir build --output-on-failure` (Windows build tree) -- expected: `gc_core_tests` still green
- `adb install -r <apk>` then `adb shell am start -n uk.steveveitch.gridcontroller/.MainActivity` -- expected: install success, activity launches
- `adb logcat -s GridController` -- expected: mode/rate/buffer lines, then spike measurement lines

**Manual checks (if no CLI):**
- Tone audible on the Fold7 speakers.
- Fold/unfold mid-playback: audio continues; no activity recreate in logcat.
- Record spike numbers (refresh Hz, frame pacing, inset behavior, reflow events) in Implementation Notes and update the deferred-work ledger.

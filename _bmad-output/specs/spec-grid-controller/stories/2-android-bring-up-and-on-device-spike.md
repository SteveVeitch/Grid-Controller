---
title: 'Story 2 — Android bring-up and on-device spike'
type: 'feature'
created: '2026-11-26'
status: 'done'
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
- `shells/android/` (new) -- Gradle project: `settings.gradle.kts`, root + app `build.gradle.kts`, wrapper (AGP 8.13.2 / Gradle 9.5.1 — Gradle 8.13 per the spine stack cannot run on the JBR's OpenJDK 25; corrected pair per the pre-authorized Gradle fallback note in Implementation Notes), `gradle.properties` + `local.properties` (SDK dir, not committed), manifest (activity, fold `configChanges`, label), `CMakeLists.txt` (Android entry: core subdirectory + android shell target linking `juce_gui_basics` for the spike UI only).
- `shells/android/AudioPort.{h,cpp}` (new; name flexible) -- `gc::shell::android::AaudioAudioPort : gc::core::io::IAudioIoPort` mirroring the WASAPI adapter's shape; libaaudio; the data-callback thread fills the RT role; the error callback sets a flag that `pollDeviceChange` consumes.
- `shells/android/PlatformServices.{h,cpp}` (new) -- `IPlatformServicesPort` → logcat; `appDataDirectory()` = app-scoped files dir.
- `shells/android/` spike UI + activity glue (new) -- minimal JUCE component: repaints at display rate, logs per-frame deltas + `Display.getRefreshRate()`, logs inset changes, logs fold-driven resize events; JUCE Android activity glue per JUCE 9 CMake/Android docs.
- `tests/` -- unchanged; `gc_core_tests` must stay green (no new core logic).

## Tasks & Acceptance

**Execution:**
- [x] `CMakeLists.txt` (root) -- add non-MSVC `-isystem` treatment for fetched deps -- settles the story-1 deferred ledger item at the first Android configure (note: `-isystem`/`SYSTEM` for headers **plus** source-level `-w` for the module INTERFACE sources — the header treatment alone tripped loudly; see the bring-up record)
- [x] `shells/android/` Gradle project -- wrapper (AGP 8.13.2 / Gradle 8.13 per the spine stack; wrapper pinned to Gradle 9.5.1 per the pre-authorized Gradle fallback note in Implementation Notes — 8.13 cannot run on the JBR's OpenJDK 25), manifest with fold `configChanges`, app id + label, signing per the open question -- AD-14 bring-up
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
- JUCE 9.0.6 on Android renders **software**: the paint path is message-thread invalidate → Android UI-thread `onDraw` → full-window rasterisation into an int array → `Canvas.drawBitmap`. There is no GPU/OpenGL path without juce_opengl. (Provenance of this fact: observed outside the committed measurement code — it comes from the debug-session bring-up, where the JUCE window is drawn by `ComponentPeerView.onDraw` and no GPU path appears, and from the paint path in JUCE 9.0.6's `juce_Windowing_android.cpp`; the committed spike measures the resulting cadence but does not log the renderer kind.)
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

**Provenance of the spike evidence:** one full session was captured per build type (debug then release), including install, launch, ~30 s of pacing windows per build type, the synthetic reflow both directions, and process exit. Log excerpts are quoted verbatim above; no emulator was involved (physical Fold7 over USB, `adb devices` = `RFCY71NTX8Y SM_F966B`).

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

### Physical hinge fold — owner's manual-check outcome (2026-11-26, post-done)

Both scenarios the owner ran (fold → lock screen; fold → lock → unlock on the cover screen → unfold) ended with **no crash, no process death, and no activity recreation** — one PID and activity record throughout (empty crash buffer; `input_focus leaving … reason=NO_WINDOW` explains "app disappeared"). Two findings go to story 17 via the deferred-work ledger: the window does not follow the fold to the cover display (JUCE's Display info updates to the outer geometry, but the window stays on the inner display — cover-screen rendering needs shell display-move work, beyond layout reflow), and audio stops while locked because the cached process is frozen (the AD-25 foreground-service gap this story explicitly excludes). Unlock unfreezes the process and the tone resumes with no reopen. Full evidence in the ledger's physical-fold entry.

## Spec Change Log

## Review Triage Log

| # | Layer | Location | Finding | Verdict | Evidence / disposition |
|---|-------|----------|---------|---------|------------------------|
| 1 | blind-hunter | `shells/android/AudioPort.cpp` pollDeviceChange | `errorFlagged_` never cleared after a successful reopen → teardown+reopen roughly every 1 s forever after the first flagged error (dropouts, log flood, blocking probe on the message thread) | high | Verified: the only stores are the error callback and the failed-reopen path, both `true`; success path, `open()`, `teardownStream()`, `close()` never clear it. Group A → patch. |
| 2 | blind-hunter | `shells/android/AudioPort.cpp` teardownStream/buildAndStartStream | `xrunBaseline_` stale across reopens: shared-fallback attempt never resets it to the new stream's counter → mid-session reopen into shared mode undercounts lifetime xruns | low | Verified: probe (the only baseline reset) runs exclusively on the exclusive attempt; teardown keeps the old stream's final count. Diagnostics-only accounting defect. Group D → patch. |
| 3 | blind-hunter | `shells/android/AudioPort.cpp` close() | Oversized-frame guard's comment promises the clamped-passes count in the close summary; the summary omits it — the promised bring-up bug signal is unobservable | low | Verified: `lifetimeClampedPasses_` has one increment, zero reads. Group C → patch. |
| 4 | blind-hunter | `shells/android/AudioPort.h/.cpp` | `clientAttached_` (plain bool) written on the message thread, read on the RT callback thread with no synchronization — data race (UB) | medium | Verified: `attachClient()` flips it after the stream is already running, so no thread-creation ordering covers it; `client_` is safe (written before each stream start creates the RT thread), but the flag is a genuine race on the RT path. Group B → patch. |
| 5 | blind-hunter | `shells/android/AudioPort.h` | Android target uses `juce::AudioBuffer` without linking `juce_audio_basics`; compiles only via the suppression `-isystem` path | false | `gc_core` links `juce::juce_audio_basics` PUBLIC (core/CMakeLists.txt) and the Android target links `gc_core` — the dependency is present transitively. |
| 6 | blind-hunter | `shells/android/AudioPort.h` comment | Typo `AAUDIO_SHARING_EXCLUSIVE` (real constant is `AAUDIO_SHARING_MODE_EXCLUSIVE`) | low | Verified in the header comment. Group J → patch. |
| 7 | blind-hunter | `shells/android/CMakeLists.txt` | `cmake_minimum_required 3.22` but the file needs `SYSTEM` (≥3.25) and `TARGET_DIRECTORY` (≥3.26); the root-3.22 half of the claim is wrong (root is 3.28) | low | Verified for the Android file only; it is reached exclusively through Gradle, which pins CMake 3.31.6, so nothing breaks today — the floor is just misstated. Group K → patch (bump to 3.26). |
| 8 | blind-hunter | root `CMakeLists.txt` non-MSVC block | Block unreachable in the real topology; `TARGET_DIRECTORY` names Windows-only targets that "don't exist" under a non-MSVC root configure (configure error); suppression duplicated across two files | low | The configure-error claim is refuted: all three named targets are created unconditionally (core, shells/windows, tests) so they exist under any root configure. The duplication is real but documented ("mirrors the root CMakeLists") and both copies are verified in their respective builds; consolidation is a refactor, not a direct fix. Rejected per the low rule. |
| 9 | blind-hunter | `shells/android/build.gradle.kts` + story Code Map | Stale "Gradle 8.13" references disagree with the wrapper's 9.5.1 and the corrected spine/memlog | low | Verified in both files. Group L → patch. |
| 10 | blind-hunter | `shells/android/gradle/wrapper/gradle-wrapper.properties` | Only `distributionUrl` present — "may not install the distribution on a fresh checkout" | false | The wrapper's defaults cover the missing keys, and the distribution demonstrably installed — both story-2 builds ran from exactly this file. Adding a sha256 sum is optional hygiene, not a defect. |
| 11 | blind-hunter | `shells/android/gradle.properties` | `suppressUnsupportedCompileSdk=37.0` may not match `compileSdk = 37`, so the AGP warning may still print | maybe-false | Would only be low if true (a suppressed warning that isn't). Settle by observing any gradle task's output for the "tested up to compileSdk" warning. Rejected per the maybe-false-low rule. |
| 12 | blind-hunter | `shells/android/app/build.gradle.kts` | Signing passwords hardcoded in tracked script + spec text; JKS instead of PKCS12 | false | The keystore itself is committed to the same private repo by owner decision — the password adds no marginal exposure, so there is no boundary for externalization to protect. |
| 13 | blind-hunter | `AndroidManifest.xml` | Application-level `hardwareAccelerated="false"` vs activity-level `"true"` looks contradictory; activity flag "may undermine" the software canvas | maybe-false | Would only be low if true; both builds rendered and paced cleanly on device, so no bad outcome was demonstrated. Settle by toggling the application flag and re-measuring. Rejected per the maybe-false-low rule. |
| 14 | blind-hunter | `.gitignore` | Only `.cxx/` added; `local.properties`/`.gradle/`/`app/build/` "not guaranteed covered" | false | Pre-existing lines 38/46/47 already ignore `build/`, `.gradle/`, `local.properties`; the tree was verified clean. |
| 15 | blind-hunter | `_bmad-output/implementation-artifacts/deferred-work.md` | Story-2 entries spliced ahead of the remaining story-1 entries, breaking the ledger's append order | low | Verified: the subagent inserted mid-file instead of appending. Group M → patch. |
| 16 | blind-hunter | story Tasks section | Dangling reference to "Implementation-Note-88" — the Implementation Notes bullets are unnumbered | low | Verified: no numbered notes exist. Group N → patch. |
| 17 | blind-hunter | `shells/android/SpikeUi.cpp` | Tone prepared at the default rate only; an off-rate grant shifts the pitch, contradicting the "identical 440 Hz tone" intent | low | Real, and the same gap story 1 deferred for Windows ("re-prepare/conversion lands with engine-rate work"; AD-12 assigns device-rate conversion to the output backend). Not caused anew by this story — extends the same deferred item to Android. Defer (story-2 ledger entry). |
| 18 | blind-hunter | story Verification | No `assembleRelease` command despite release being mandatory for UI numbers; Manual checks omit the output-route-change check that the ledger hands to the owner | low | Verified in the spec text. Group O → patch. |
| 19 | blind-hunter | story spec headings | Empty `## Spec Change Log` / `## Review Triage Log` headings should be filled or removed | false | The template mandates both sections; the triage log is being populated by this very pass, and the change log stays empty until a bad_spec loopback by design. |
| 20 | blind-hunter | story Implementation Notes provenance | "~20 s of pacing windows" vs the quoted windows' arithmetic (~30 s); software-renderer fact cites `getAvailableRenderingEngines()` which the committed spike code never logs | low | Verified: both provenance slips are in the notes text. Group P → patch (correct the wording; state the renderer fact's provenance). |
| 21 | edge-case | `shells/android/AudioPort.h:85` | `clientAttached_` plain-bool cross-thread race (RT thread may keep rendering silence) | medium | Same defect as #4 (independent discovery). Group B → patch. |
| 22 | edge-case | `shells/android/AudioPort.cpp` open | Granted rate not verified like mode/format/channels — "accepted silently" | false | `logGrants()` re-reads the granted rate, reports it in the open log and fires the AD-8 warning on mismatch — the grant is never silent; refusing a working open would contradict AD-12's convert-at-backend design. |
| 23 | edge-case | `shells/android/AudioPort.cpp` buildAndStartStream | AAudio getters returning negative error results post-start would feed divisions and print nonsense | low | The pathological case is a stream dying immediately after a successful start; the consequence is a nonsense diagnostic line, not audio harm, and the guard adds branches to a happy path. Rejected per the low rule. |
| 24 | edge-case | `shells/android/AudioPort.cpp` open() | Out-of-range `requestedBufferFrames`/`outputChannels` silently clamped by `jlimit`, unlike grant downgrades which are reported | low | Verified: both clamps are silent; no current caller hits them (the shell requests 256/2), but the fix is a direct two-line visible-warning addition. Group I → patch. |
| 25 | edge-case | `shells/android/AudioPort.cpp` pollDeviceChange | `errorFlagged_` stored release then loaded relaxed while `flaggedError_` is read separately — a stale `AAUDIO_OK` can be logged as "(result 0)" | low | Verified ordering hazard; one-word acquire load fixes it. Group E → patch. |
| 26 | edge-case | `shells/android/AudioPort.cpp` pollDeviceChange | Stream-state check covers only DISCONNECTED/UNINITIALIZED; a stream reaching INVALID/CLOSED/UNKNOWN without an error callback polls as "no change" forever | maybe-false | Medium if true (silent dead audio, the story-1 ledger's same-id-invalidation twin). All observed Android dead-stream paths fire the error callback or reach DISCONNECTED; an error-callback-less INVALID state post-start is unproven. Defer (story-2 ledger entry; settle with story-18 device tests or an error-threshold reopen design). |
| 27 | edge-case | `shells/android/AudioPort.cpp` pollDeviceChange | First successful reopen leaves the flag set → reopen every cadence window; fix must also reset `flaggedError_` | high | Same defect as #1 (independent discovery, adds the `flaggedError_` reset to the fix). Group A → patch. |
| 28 | edge-case | `shells/android/AudioPort.cpp` buildAndStartStream | `callbackChannels_` is stored after `requestStart`; an early RT callback sees 0 and returns WITHOUT zeroing the device buffer → one buffer of uninitialized garbage | low | Verified ordering window between requestStart and the store; fix is moving the store (and scratch sizing) above `requestStart`. Group F → patch. |
| 29 | edge-case | `AndroidManifest.xml` | `configChanges` omits `fontScale|locale|colorMode` → those changes recreate the activity, outside the measured no-recreate set | low | Verified in the manifest; the fix is a direct string addition (keep-alive is also the right semantics for a music app). Group G → patch. |
| 30 | edge-case | `shells/android/SpikeUi.cpp` initialise | The poll loop (display/inset snapshot logging) only starts when the initial open succeeds — a failed open loses all spike diagnostics | low | Verified: the reset is inside the success branch; `pollDeviceChange()` is safe with no stream (returns "nothing to poll"). Group H → patch. |
| 31 | verification-gap | AAudio reopen path (headline 1) | The error-callback→poll reopen contract has no verification at all — nothing under `tests/` compiles the Android adapter, and the live path never fired | defer | Already recorded: the matrix-audit deferred-work entry covers this 1:1 (same location, same claim, same settle path — owner route-change check or the story-18 CAP-15 device test). No duplicate appended. |
| 32 | verification-gap | Shared-fallback branch (headline 2) | The exclusive-denied→SHARED branch never executes under any checked evidence; no assertion that the shared request/warning behave as the matrix defines | defer | Already recorded: the spike-outcome audio-path ledger entry states the branch did not fire on the Fold7 and is code-review-verified only; a shared-mode device run belongs with future device work (story 18 / owner hands). |
| 33 | verification-gap | `shells/android/AudioPort.cpp:387-433` (other 1) | Reopen loop after a successful reopen (with the WASAPI self-clearing contrast cited) | high | Same defect as #1/#27 — the WASAPI adapter's trigger clears itself, the flag-based Android trigger does not. Group A → patch. |
| 34 | verification-gap | `shells/android/AudioPort.cpp:325-335` (other 2) | `lifetimeClampedPasses_` never read anywhere — the promised bring-up signal is unobservable | low | Same defect as #3 (independent discovery). Group C → patch. |

Routing summary: Group A (#1/#27/#33, high) → patch · Group B (#4/#21, medium) → patch · Group C (#3/#34, low) → patch · Group D (#2, low) → patch · Group E (#25, low) → patch · Group F (#28, low) → patch · Group G (#29, low) → patch · Group H (#30, low) → patch · Group I (#24, low) → patch · Group J (#6, low) → patch · Group K (#7, low) → patch · Group L (#9, low) → patch · Group M (#15, low) → patch · Group N (#16, low) → patch · Group O (#18, low) → patch · Group P (#20, low) → patch · Defer: #17 (off-rate pitch, story-1 group-P precedent), #26 (state-breadth, maybe-false), #31/#32 (already ledgered). Rejected: #5, #8, #10, #11, #12, #13, #14, #19, #22, #23. No intent_gap, no bad_spec — no loopback; `review_loop_iteration` stays 0.

## Verification

**Commands:**
- `cmd /c "call ""C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"" >nul 2>&1 && set JAVA_HOME=C:\Program Files\Android\Android Studio\jbr&& gradlew.bat assembleDebug --no-daemon 2>&1"` (from `shells/android/`) -- expected: debug APK under `app/build/outputs/apk/debug/`, zero first-party warnings under `-Werror` (the VS dev shell is required: juceaide's host bootstrap needs a PATH compiler)
- `cmd /c "call ""C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat"" >nul 2>&1 && set JAVA_HOME=C:\Program Files\Android\Android Studio\jbr&& gradlew.bat assembleRelease --no-daemon 2>&1"` (from `shells/android/`) -- expected: release APK under `app/build/outputs/apk/release/` (optimized C++ via RelWithDebInfo — the only build whose pacing numbers are meaningful; see the spike findings)
- `ctest --test-dir build --output-on-failure` (Windows build tree) -- expected: `gc_core_tests` still green
- `adb install -r <apk>` then `adb shell am start -n uk.steveveitch.gridcontroller/.MainActivity` -- expected: install success, activity launches
- `adb logcat -s GridController` -- expected: mode/rate/buffer lines, then spike measurement lines

**Manual checks (if no CLI):**
- Tone audible on the Fold7 speakers.
- Fold/unfold mid-playback: audio continues; no activity recreate in logcat.
- Output-route change mid-tone (plug/unplug wired headphones, or toggle Bluetooth output): the stream reopens through the error-callback path with the continuous sample counter preserved and a visible reopen log line (AD-12; the AAudio error callback covers the device-disconnect path).
- Record spike numbers (refresh Hz, frame pacing, inset behavior, reflow events) in Implementation Notes and update the deferred-work ledger.

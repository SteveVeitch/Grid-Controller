# Fact-Verification Review — Architecture Spine (Grid Controller)

- **Reviewer role:** fact-verification (web-researched, not from training data)
- **Date of verification:** 2026-11-26
- **Document reviewed:** `ARCHITECTURE-SPINE.md` (created 2026-11-26)
- **Method:** every Stack-table entry and each named technology claim was checked individually against live web sources (JUCE GitHub releases/forum/README, juce.com licensing pages, Android developer docs, NDK releases, AGP release notes, JUCE forum bug threads, 2026 practitioner sources). Sources cited inline.

## Overall verdict: OUT-OF-DATE (version pins) — corrected values below

The architecture decisions themselves (hexagonal core, RT/non-RT boundary, WASAPI exclusive test bed, CMake topology) are all consistent with what the verified stack supports. But every versioned pin in the Stack table predates the current ecosystem: **JUCE 9 shipped in July 2026 and the v8 line has moved twice past 8.0.13, the NDK is now on r30 (r29/r28 are already unsupported), and Android 16 QPR2 (API 36.1) exists.** The pins are not wrong about capabilities — they are wrong about currency, and one (NDK r28c) points at a toolchain Google no longer supports.

---

## Per-item verdicts

### 1. JUCE 8.0.13 — current release? Android (AAudio/low-latency) + WASAPI exclusive support?
**Verdict: OUT-OF-DATE (version pin); capabilities verified.**

- JUCE 8.0.13 was released **2026-05-19**. It exists but is not current (GitHub tags; release tracker):
  - JUCE **9.0.0** released **2026-07-21** (focus: UI, SVG via lunasvg, variable fonts, Windows touch-gesture handling by default, software-renderer speedups). Current stable is **9.0.6 (2026-11-19)**; 9.0.5 (2026-11-02) added Opus read/write and WebP.
  - The v8 line continued: **8.0.14 (2026-06-22)**, **8.0.15 (2026-07-21)** — 8.0.15 "Updated Oboe to 1.10.0", fixed Windows GUI scaling — plus a security-patch branch: **8.0.17-security (2026-11-02)**.
- The 8.0.17-security release matters to this project: it fixes *"a crash reading AIFF and WAV files with malformed channel counts"* — CAP-2 imports user WAV/AIFF files, so a pin on 8.0.13 ships a known crash vector the maintainers already patched.
- Android low-latency: verified. JUCE 8/9 on Android uses **Oboe under the hood** (8.0.15 ships Oboe 1.10.0), which selects AAudio (MMAP/low-latency, exclusive-capable on API 27+) with OpenSL fallback. An independent 2026 Android-audio guide confirms: "In 2026, JUCE on Android targets Oboe under the hood… the performance is good" (audiolab.tools, 2026-06-05).
- WASAPI exclusive on Windows: verified supported as a first-class mode — `WASAPIDeviceMode { shared, exclusive, sharedLowLatency }`, all available by default since 6.0.2 (`JUCE_WASAPI_EXCLUSIVE` flag removed; see BREAKING-CHANGES and current `juce_audio_devices` docs).
- **Correction:** pin **JUCE 8.0.15 minimum, ideally the 8.0.17-security patch** for the v8 line, or adopt **JUCE 9.0.6** (licence terms identical to JUCE 8 per the 9.0.0 announcement; JUCE 9's Windows touch-gesture work and Android windowing fixes fit CAP-4/CAP-14). Do not start a new project on 8.0.13 when a maintained patch fixing a WAV/AIFF crash exists one branch over. If staying on v8, the 8.0.x changes since .13 (8.0.14 "reduced build tree depth" — relevant on Windows path limits; 8.0.15 Oboe 1.10.0) are worth taking.

### 2. JUCE AGPLv3 — still dual-licensed? Usable for personal non-distributed APK?
**Verdict: VERIFIED.**

- JUCE remains **dual-licensed (AGPLv3 / commercial JUCE licence)** — confirmed by the current licensing FAQ ("JUCE is dual licensed under both the JUCE licence and the AGPLv3"), the JUCE 9 announcement ("Pricing and licensing terms have been kept identical to JUCE 8"), and the module headers in current master (`license: AGPLv3/Commercial`, JUCE 9 EULA link: `juce.com/legal/juce-9-licence/`).
- AGPLv3 obligations (§13) trigger on **conveying** the software to others. An APK built from AGPLv3-licensed JUCE, self-signed and installed by adb onto the author's own Fold7, is private use within the meaning of the licence — no source-publication duty arises. The FAQ frames the same boundary as "propagating or conveying closed-source software containing JUCE outside of your organisation."
- Bonus fallback the spine doesn't mention: JUCE 8/9 added a free **Starter licence** (revenue ≤ $20k, perpetual, splash-screen requirement removed in JUCE 8) — if the project were ever shared with a friend or posted, the Starter tier covers non-commercial use without invoking AGPL at all.
- Caveat for the record: this is licence-reading, not legal advice; the deciding fact is "never distributed," which AD-14 already states ("personal use, no store").

### 3. Android NDK r28c+/r29 — current? 16 KB default from r28+? Required in 2026?
**Verdict: OUT-OF-DATE (version pin); 16 KB mechanics verified.**

- Current NDK: **r30** is the latest LTS (`ndkVersion "30.0.16248370"`, released 2026-09-08). **r29** (29.0.14206865, 2025-10-06) is already listed under "old unsupported versions"; **r28c** likewise. So "r28c+" names a toolchain Google has dropped from support.
- 16 KB page-size alignment: **verified**. The 16 KiB compatibility option was added in r27 and is **default-on from r28** ("NDK version r28 and higher compile 16 KB-aligned by default"; `PAGE_SIZE` is no longer defined for arm64/x86_64). AGP **8.5.1+** handles the 16 KB zip-alignment of uncompressed `.so` files on the packaging side.
- Play/target-device requirement: for Play distribution, apps targeting Android 15+ (API 35+) must support 16 KB page sizes (enforced since 2025-11-01 for new submissions; hard cutoff 2027-02-01 for updates). **This app is sideloaded, so Play policy does not bind it** — but the alignment is still the right call: it costs nothing with r28+ defaults, future-proofs against 16 KB kernels (2025+ flagships may use them), and One UI 8/Android 16 devices are exactly the class of hardware this targets. Note also: code must not assume a 4 KB `PAGE_SIZE` (it's undefined under r28+ flexible-page-sizes).
- **Correction:** change the pin to **NDK r30 (current LTS) or r29** — not "r28c+". JUCE 9's README names Android Studio Narwhal 3 (2025.1.3), **AGP 8.13.2, NDK 28** as its tested baseline, so anything ≥ r28 is compatible with JUCE; r30 is simply the current one. Keep 16 KB default (do **not** set `ANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=false`).

### 4. Android API levels — API 36 for Android 16? compile/target 36 + minSdk 35 sensible?
**Verdict: VERIFIED-WITH-CAVEAT.**

- Android 16 = **API level 36**: verified (developer.android.com setup-sdk: `compileSdk = 36`, `targetSdk = 36`). Play requires target 36 for new submissions since 2025-08-31 — irrelevant here, but the pin is on the right side of policy regardless. There is also **Android 16 QPR2 = API 36.1** (`BAKLAVA_1`, minor API level); plain 36 is correct for this app, and 36.1 only becomes interesting if Fold7-specific QPR2 APIs are ever needed (compileSdk 36.1 additionally requires AGP 8.13.0+).
- Fold7/One UI 8 = Android 16 out of the box: verified (Samsung Newsroom: "Launching with the all-new One UI 8 on Android 16"; it was the world's first phone shipping Android 16). The device premise of the spec holds.
- **minSdk 35 caveat:** Android 15 (API 35) never ran on a Fold7 — the device shipped with Android 16. `minSdk 35` therefore permits installs on hardware the project explicitly refuses to accept (a Fold7-only-acceptance app). It is harmless but imprecise; **`minSdk 36` is the pin that matches the stated acceptance criterion.** minSdk 35+ does matter for one thing: edge-to-edge is enforced from targetSdk 35 and the opt-out attribute (`windowOptOutEdgeToEdgeEnforcement`) is **disabled entirely when targeting 36** — a JUCE app must consume system-bar/cutout insets (JUCE improved Android safe-area reporting in commit f904fd3, 2025-05). Fold that into the deferred on-device UI spike.

### 5. CMake 3.28+ — still supported/required by JUCE 8 and current AGP?
**Verdict: VERIFIED-WITH-CAVEAT (supported, but the stated floor is inflated).**

- JUCE: minimum CMake is **3.22** (README; breaking change since 7.0.7). 3.28+ is fully supported, just not the requirement — "3.28+" is an arbitrary inflation of a 3.22 floor. JUCE 9 additionally made juceaide dependency-free, easing headless CMake configuration.
- Current AGP: **AGP 8.13.x** is the current line (8.13.0 Sept 2025; 8.13.2 adds Kotlin 2.3/R8 support; max supported API **36.1**; Gradle 8.13, JDK 17, default NDK 27.0.12077973). Android's SDK-Manager CMake default is **3.22.1**, and any newer CMake (including current 4.x, e.g. 4.1.2/4.4.3 in use in 2026) can be pinned via `externalNativeBuild.cmake.version`. Newer CMake is even recommended on Windows because the bundled 3.22.1's Ninja lacks long-path support (a real hazard for this repo's path depth).
- **Correction (minor):** write the pin as "**CMake ≥ 3.22 (JUCE floor); current release (4.x) fine**" rather than 3.28+ — or keep 3.28+ if the intent is "new enough for Ninja long-path fixes," but say so.

### 6. C++20 — does JUCE 8 require/support it cleanly?
**Verdict: VERIFIED.**

- JUCE 8's minimum C++ standard is **C++17**; support for **C++20 and C++23 was added in 8.0.2** (CHANGE_LIST). JUCE 9 keeps the same floor (C++17, per README), with one exception: **C++20 is required only when `JUCE_USE_WINDOWS_MIDI_SERVICES` is enabled** (not used by this project — MIDI is touch-only pad grid, no external MIDI hardware in scope).
- MSVC VS 2022 handles C++20/C++23 with the standard `/std:c++20` switch; JUCE 8.0.12 even made VS 2026 the Projucer default, so the toolchain side is current.
- Building the core at C++20 with JUCE modules is clean: the JUCE 9.0.6 module headers advertise `minimumCppStandard: 17` and compile under C++20. No conflict with AD-7's strict-IEEE/no-fast-math requirement (MSVC `/fp:strict` and clang `/ffast-math`-free are orthogonal to the language level; verify the spike actually sets these — the spine already commits to the null test as arbiter).

### 7. MP3 decode on Windows and Android (CAP-2)? Licensing caveat?
**Verdict: VERIFIED-WITH-CAVEAT.**

- JUCE ships a built-in software MP3 decoder: `JUCE_USE_MP3AUDIOFORMAT` (**default 1**) in `juce_audio_formats`. It is pure C++, so it decodes identically on Windows and Android — no platform decoder dependency, which also suits AD-7 (identical decode → identical samples on both platforms).
- Licensing: the old MP3 royalty concern is **extinct** — Fraunhofer/Technicolor core MP3 patents expired April 2017 (the JUCE forum thread itself records this). No per-decoder licence applies in 2026. The spine's deferred item "import decoder set beyond WAV/AIFF/MP3 and its licensing" already scopes this correctly.
- **Caveats (should be reflected in CAP-2's import design):**
  1. JUCE's own developers describe the bundled decoder as **"not fully standards compliant"**; it historically asserts (`jassertfalse`) on "free format" bitrate-index-0 files and had release-build access violations in `layer2Step1` on malformed MP3s (2020 Loopcloud report). Since CAP-2 ingests arbitrary user files, import must decode defensively (bounded, off-RT, reject-with-visible-reason) — which the spine's AD-3/AD-11 shape already supports, but the failure case should be named.
  2. `JUCE_USE_WINDOWS_MEDIA_FORMAT` (Windows Media codecs) is a separate, default-on Windows-only codec set (WMA/ASF, not MP3 decode) — irrelevant to MP3 but present in the default build.
- Alternative if robustness becomes a problem: Windows Media Foundation MP3 decode via a shell adapter (system decoder, user-side royalties moot post-2017), keeping the core format-agnostic through the file-access port. Defer to the build spike; the spine already marks this open.

### 8. Is JUCE still the going choice in 2026 vs Flutter/Compose + native core, or Qt?
**Verdict: VERIFIED (contest sustained).**

- 2026 practitioner and analysis sources converge on the same shape of answer as the spine:
  - **Flutter is eliminated for this app class**: bridging a real-time audio callback through Flutter's platform-channel model "is a non-starter… doesn't end well" (2026 FretPractice write-up); the Rust×Flutter DAW postmortem (2026-06) chose a native Rust engine *with* Flutter only because they accepted a UI/engine bridge, and explicitly rejected React Native for real-time bidirectional data overhead. Grid Controller's AD-1 (one C++ core, two shells) makes that bridge unnecessary — JUCE gives the shared C++ UI tree too.
  - **KMP/Compose Multiplatform** duplicates the Windows UI story (CMP desktop is JVM-based; the going advice is KMP + native UI per platform, i.e. two UI codebases — the thing AD-1 forbids drifting).
  - **Qt** was not found positioned as a 2026 front-runner for real-time audio apps; JUCE remains the audio-native default with plugin/host ecosystems none of the alternatives have.
  - The 2026 Android-audio guide's summary matches the spine's bet: "For an app that needs to ship on Android and iOS and macOS and Windows, JUCE is the path of least resistance… DSP code is the same; JUCE handles the platform-specific audio bring-up," with the honest counterpoints: JUCE's Android abstractions are leaky for Android-specific APIs, and it adds binary size — acceptable here since the app *is* cross-platform and personal-use (no store size pressure).
- The spine's own hedge (deferred "on-device JUCE-UI spike") is the right guard: JUCE's touch UI on a Fold7's large canvas is the one genuinely unproven element (a 2020-era but still-cited JUCE forum view holds JUCE UIs trail native Android look-and-feel). JUCE 9's default Windows touch-gesture handling and improved software renderer make that spike slightly more favourable than it was at JUCE 8.0.13.

### 9. WASAPI exclusive via JUCE on Windows 11 — showstoppers?
**Verdict: VERIFIED-WITH-CAVEAT (no showstoppers found; three caveats to carry).**

- Exclusive mode is an official, default-enabled device mode (`WASAPIDeviceMode::exclusive`) and the 2021-era complaint of shared-mode recording dropouts notes glitches were *"almost impossible to reproduce in exclusive mode"* — exclusive is the more reliable path, consistent with AD-13's choice. No Windows 11 exclusive-mode showstopper reports were found for current JUCE.
- Caveats the test bed should absorb:
  1. **Shared-mode fallback quirks (AD-12's flagged fallback):** commit `83e3cd8` (2025-11-27) fixed a buffer-size misreport in non-low-latency non-exclusive mode, and a **2026-05 regression report** says shared-mode buffer-size selection has had no effect since that commit. Expect the flagged shared fallback to ignore buffer-size choices on current JUCE builds — display it honestly (the spine's visible-reason rule already demands this).
  2. **Device-change re-open (AD-12):** a 2025-01 report shows JUCE's WASAPI handling misses the device-*reactivation* notification after a Windows sample-rate change (`OnSessionDisconnected` handled, reactivation not). AD-12's "output changes reopen the stream through the backend's callback" must not assume JUCE's stock notification fires in every Windows 11 case; the Windows shell should poll/re-verify on default-device change rather than trust a single event.
  3. **Input-only streams:** a 2025-11 report shows input-only Windows Audio streams with non-default buffer sizes delivering fewer samples than the sample rate (RME device, JUCE 8.0.10). CAP-3 (mic sampling on the test bed) should prefer full-duplex or default buffers, or measure and flag.
- None of these block the architecture; they name where AD-12's "never a silent fallback" rule needs actual shell code, not just intent.

---

## Corrected Stack table (proposed)

| Name | Spine says | Corrected (verified 2026-11-26) |
| --- | --- | --- |
| C++ | C++20 | **C++20** — verified (JUCE floor is 17; C++20/23 supported since 8.0.2) |
| JUCE | 8.0.13 (AGPLv3) | **8.0.15 minimum / 8.0.17-security** for the v8 line (WAV/AIFF malformed-file crash fix), or **JUCE 9.0.6** (current; licence terms unchanged). AGPLv3 dual licence confirmed |
| Windows toolchain | MSVC VS 2022; WASAPI exclusive via JUCE | verified; add: shell owns device-change re-open (JUCE notification gaps) |
| Android toolchain | NDK r28c+ (16 KB-aligned), AGP + Gradle current | **NDK r30 (LTS, 30.0.16248370)** or r29 — r28c unsupported; 16 KB default from r28+ confirmed (don't opt out); **AGP 8.13.2 / Gradle 8.13** |
| Android API | compile/target 36, minSdk 35 | compile/target **36** verified; consider **minSdk 36** (Fold7 never ran 15); edge-to-edge forced at target 36 |
| Build | CMake 3.28+ | JUCE floor is **3.22**; current CMake 4.x works; state the real floor or keep 3.28+ deliberately (long-path Ninja) |

## Findings summary

1. **JUCE 8.0.13 is stale** — JUCE 9 shipped 2026-07-21 (current 9.0.6); v8 moved to 8.0.15 + 8.0.17-security, and the security patch fixes a malformed WAV/AIFF crash that CAP-2 would otherwise import.
2. **NDK pin is dead weight** — r28c and r29 are already in Google's unsupported list; pin r30 (current LTS). The 16 KB default-from-r28 claim itself is correct.
3. **minSdk 35 is imprecise** for a Fold7-only app (the device shipped on Android 16); minSdk 36 is the honest pin, and targetSdk 36 forcibly enables edge-to-edge (opt-out removed) — feed into the UI spike.
4. **Two AD-12-relevant JUCE/WASAPI bug reports found** (missing device-reactivation notification; shared-mode buffer-size no-op since 83e3cd8) — not showstoppers, but the "never silent fallback" rule needs explicit shell handling there.
5. **MP3 import is fine and licence-free** (built-in decoder, patents expired 2017) with a robustness caveat on malformed files; AGPLv3 for a self-installed APK is clean private use, with the free JUCE Starter tier as a fallback if the app is ever shared.

*No items were left unverified; every Stack-table entry was checked against live 2026-11-26 sources.*

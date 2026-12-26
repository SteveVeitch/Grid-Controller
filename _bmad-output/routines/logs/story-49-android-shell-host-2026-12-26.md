# Run: Story 49 - Android shell host and SAF bridge — 2026-12-26

## Summary
Story 49 (Epic 3 P4) replaced the Android shell's toolkit glue with our own
`gc::Root` host, SAF bridge and pickers, so the Fold7 APK now links no toolkit
library or class (`libgridcontroller.so` only). The Android build, install and
on-device walk and test binaries are green; two pre-existing defects surfaced by
the first device run of the story-44 core were fixed (WavReader under-reported
RIFF size; MainView top safe area). The Windows gate is green and QA passed
AC1-AC4; the story sits in `review` with owner legs F169/F170 and the
three-lens review gate still open.

## Agents

### 🔧 build (primary)
**Tools used:** Read/Select-String/Grep (many), Edit/Write (many), Shell (many), subagent (3×)
**Files changed:** `shells/android/{SafUri.h,SafBridge.h,SafBridge.cpp,AndroidPickers.h,AndroidPickers.cpp,AndroidHost.h,AndroidHost.cpp,AndroidShell.cpp,AppFsAdapter.h,AppFsAdapter.cpp,AppFsAdapterTests.cpp,PlatformServices.h,PlatformServices.cpp,SafReadAdapter.*,SafWriteAdapter.*,SafTreeAdapter.*,AudioPort.*,AaudioCapturePort.h,AaudioOutputRouteSource.*,AcceptanceScenario.h,EngineOnDeviceTests.cpp,CMakeLists.txt}`, `shells/android/app/src/main/AndroidManifest.xml`, `shells/android/app/build.gradle.kts`, `shells/android/build.gradle.kts`, `shells/android/app/src/main/java/uk/steveveitch/gridcontroller/{MainActivity.java,GcSurfaceView.java}`, deleted `shells/android/app/src/main/java/com/rmsl/juce/{Java,JuceApp}.java`, deleted `shells/common/JuceWindowBridge.{h,cpp}`, `build-fold7.bat`, `core/project/audio/WavReader.cpp`, `ui/MainView.h`, `ui/ShellOrchestration.h`, `tests/{LibraryTests.cpp,PadGridTests.cpp,EngineScenario.h,AcceptanceScenarioTests.cpp,CMakeLists.txt}`, `scripts/shell_twin_parity.py`, records (`HANDOFF.md`, `deferred-work.md`, `sprint-status.yaml`, story 49, architecture memlog).
**Commands run:** `git mv shells/android/SpikeUi.cpp shells/android/AndroidShell.cpp`, `python scripts/shell_twin_parity.py [--verbose|--self-test]`, `build-windows.bat test` (×4), `gc_core_tests.exe`, `gc_ui_tests.exe`, `build-fold7.bat` / `build-fold7.bat install` (×5), adb (logcat, screencap, input, wm size, am start, run-as, push, engine_tests, appfs_adapter_tests), APK zip/dex/llvm-nm inspection, `rg -i juce shells/android`.

#### Actions
- Delegated the blueprint to the `plan` subagent, then implemented it file by file (SAF bridge/adapters/AppFsAdapter port, production AndroidHost/Shell/Pickers, Java/Manifest/Gradle/CMake, parity script, tests).
- Found and fixed two device-surfaced defects: `WavReader` chunk bounds followed the under-reported RIFF size (F9 blobs failed hydration for all 44 assets) -> scan to the real byte length, plus a reader test; the default Activity ActionBar/top status bar covered the shared UI's top band -> hide the ActionBar and add `MainView::setSafeAreaTop` reported via `onSafeAreaInsetsChanged(topPx, bottomPx, density)`, plus a headless test.
- Ran the Android build/install and an automated adb walk (tabs, synthetic fold resize, HOME/return surface recreate, activity recreate re-attach, keyboard/IME typing filter, picker launch/cancel, keep-screen-on, BACK, route), pushed and ran `appfs_adapter_tests` (6/0) and `engine_tests` (21/0).
- Updated story records, deferred-work, sprint status, architecture memlog and HANDOFF; applied the QA record edits after the QA subagent's edit was permission-blocked.

#### Narrative
The Android shell moved off the toolkit completely: the Activity loads its own
library and drives an explicit lifecycle, `AndroidHost` owns the `Root`/`MainView`
and presents through an ANativeWindow, `AndroidPickers` implements the shared
`ui::PlatformPickers` over the existing SAF intents, and `SafBridge`/`SafUri`
replace the toolkit document classes behind the three SAF adapters. The device
run proved the shell end-to-end and exposed a story-44 WavReader strictness bug
and a missing top safe area, both fixed and pinned. All gates are green; the
story is in `review` without a `done` stamp.

### 📋 plan
**Tools used:** Read/Grep/Shell (read-only discovery across stories, blueprint, story 48 diff, Android shell, ui/fw Root, parity script, build files)
**Files changed:** none
**Commands run:** read-only greps and git shows
#### Actions
- Produced the file-by-file blueprint: SAF bridge API, AndroidPickers, AndroidHost conversion, AndroidShell edits, adapters/AppFsAdapter port, Java/CMake/Gradle changes, parity/test updates, manual impact (`[no-manual]`), risks and open legs.
- Flagged scope under-enumeration (AC1 needs more files than the story list) and the parity ratchet expectation.
#### Narrative
The plan identified that `ApplicationInfo.dataDir` (not `getFilesDir`) matches the old toolkit data directory, that the story scope list under-counted the files AC1 requires, and that the ratchet had to rise - all of which held during implementation.

### ⚙️ bmad-test
**Tools used:** Read/Grep/Edit, Shell (`build-windows.bat test`, parity self-test)
**Files changed:** `tests/CoreTests.cpp`
**Commands run:** `build-windows.bat test`, `python scripts/shell_twin_parity.py --self-test`
#### Actions
- Reviewed the story-49 test diff; added two `SafUri` value-type cases in `tests/CoreTests.cpp` and committed `1f7cbc9`.
- Re-ran the gate: ctest 4/4, `gc_core_tests` 509/569,454, `gc_ui_tests` 390/43,813, manual + parity green, parity self-test PASS.
#### Narrative
The only gate-testable gap was the new pure `SafUri` type; two compact cases now pin its factory kinds, refusal of empty handles, and `treeChild` inheritance. Android-only code remains covered by the device legs.

### ✅ bmad-qa
**Tools used:** Read/Grep/Shell (git diff, census, APK inspection, `build-windows.bat test`)
**Files changed:** none (record edits permission-blocked; applied by build)
**Commands run:** `build-windows.bat test`, parity self-test, APK/dex inspection
#### Actions
- Verified AC1-AC4 against `git diff a4b0ae3..HEAD` and the built APK; confirmed manual diff empty and no user-facing change; checked identity/signing unchanged.
- Reported the story Verification count needed updating to 509/569,454 (post-`1f7cbc9`) and supplied the QA record + HANDOFF text.
#### Narrative
QA passed AC1-AC4 with no blocking defect, accepted AC3 on the device record, and left the story in `review` with the three-lens gate owed.

## Test Results
- Windows (`build-windows.bat test`, `CMAKE_BUILD_PARALLEL_LEVEL=2`): ✅ ctest **4/4**; `gc_core_tests` **509 cases / 569,454 assertions**; `gc_ui_tests` **390 cases / 43,813 assertions**; `manual_source_check` passed; `shell_twin_parity_check` passed (165 shared pairs, 135 identical = 1,798 lines, 30 documented differences); parity self-test PASS.
- Android compile/install: ✅ `build-fold7.bat` assembleDebug and `build-fold7.bat install` green on RFCY71NTX8Y.
- Device: ✅ `appfs_adapter_tests` 6 legs / 0 failed; `engine_tests` 21 legs / 0 failed (export goldens bit-identical); 0 sample-pool hydration failures after the WavReader fix; adb walk green.
- Goldens: `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa` unchanged; container v12.

## Commits
- `3176423` feat(epic3): story 49 - SafUri/SafBridge, SAF adapters and AppFsAdapter off the toolkit [no-manual]
- `f389e78` feat(epic3): story 49 - Android shell host on gc::Root, pickers, Java load and libgridcontroller.so [no-manual]
- `8c86f50` fix(epic3): story 49 - WavReader under-reported RIFF size, MainView top safe area; tests and parity script [no-manual]
- `f8d7d49` docs(epic3): story 49 implementation notes, verification and records [no-manual]
- `1f7cbc9` test(epic3): story 49 - SafUri value-type cases [no-manual]
- `0dac327` docs(epic3): story 49 QA record and HANDOFF [no-manual]

## Notes
- OPEN owner legs: F169 (the walk) and F170 (fold, display move, surface recreate, keyboard, pinch, pickers, share sheet, keep-screen-on, back); F168 still open from story 41; W153 open from story 48.
- Three-lens review gate NOT run; story stays `review`, no `done` stamp.
- The Fold7 now carries the story-49 **debug** APK (`build-fold7.bat install`); rebuild the release before hand-off.
- Scope deviations ledgered in `deferred-work.md` (story-49 entry): AppFsAdapter port, AC1-wins files, native count (12), the WavReader and MainView safe-area-top fixes, spike/ToolkitTextBridge leftovers, pinch/share not adb-driven.
- Next: story 50 (JDK/JUCE cutover, records, LICENSE, THIRD-PARTY-NOTICES, `no_juce_check`; F171).

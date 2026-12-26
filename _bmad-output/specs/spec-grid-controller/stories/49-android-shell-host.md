---
title: 'Story 49 - Android shell host and SAF bridge'
type: 'refactor'
created: '2026-12-25'
status: 'review'
route: 'dispatch'
baseline_commit: e944b89
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-3-blueprint.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/docs/manual/README.md'
---

# Story 49 - Android shell host and SAF bridge

## Intent (frozen)

As the owner, I want the Fold7 shell to run the shared UI on its own
surface with the same storage pickers, keyboard, pinch bridge and fold
behaviour, so the APK needs no toolkit.

Epic 3 phase P4 (blueprint section 1.5). Depends on story 47 (it may run
in a separate worktree from story 48). `[no-manual]`.

## Decisions (frozen)

- **D49-a:** `MainActivity` gains `GcSurfaceView` (a `SurfaceView` with the
  text input connection), the `Choreographer` frame callback, the poll
  handler and the keyboard show and hide; it loads our library itself.
  The manifest loses the old Application class; the two vendored Java
  shims are deleted.
- **D49-b:** `shells/android/CMakeLists.txt` replaces the old app macro
  with a plain shared library of the same sources (name
  `libgridcontroller.so`, same page-size link option); a `JNI_OnLoad`
  caches the `JavaVM`; the twelve `native` method names do not change.
- **D49-c:** `shells/android/SafBridge.{h,cpp}` replaces the toolkit's
  document classes: `fromFile`, `fromTree`, `fromDocument`, child
  enumeration, display names, `openInputStream` / `openOutputStream`
  through `ContentResolver`; `bind` signatures take a `SafUri`.
- **D49-d:** `SpikeUi.cpp` is renamed `AndroidShell.cpp`; the old
  application class becomes `shellMain()`; `getEnv` -> the cached VM;
  `Thread::sleep` -> `std::this_thread::sleep_for`; the
  `DisplaySettleTimer` / `reattachToCurrentDisplay` workaround is deleted -
  `surfaceChanged` is the fold signal and calls `Root::onResize`; the
  safe-area, pinch and picker bridges call `Root` and the SAF bridge
  directly.
- **D49-e:** `gc::ui::PlatformPickers` is implemented over the existing
  SAF intents (`ACTION_OPEN_DOCUMENT` multiple, `ACTION_OPEN_DOCUMENT_TREE`,
  `ACTION_CREATE_DOCUMENT`) and the existing result bridges.

- **Q-h (answered 2026-12-25):** the remove-track confirmation stays (same wording); the manual sentence at line 254 is corrected in its own story (51) after Epic 3.

## Scope (file by file)

- `shells/android/app/src/main/java/uk/steveveitch/gridcontroller/MainActivity.java`
  (the surface view, the input connection, the frame and poll bridges,
  `System.loadLibrary`); new `GcSurfaceView.java` in the same package;
  `PlaybackService.java` unchanged.
- Deleted: `.../com/rmsl/juce/Java.java`, `.../com/rmsl/juce/JuceApp.java`.
- `shells/android/app/src/main/AndroidManifest.xml` (`android:name` of the
  application removed); `shells/android/app/build.gradle.kts` (comment only
  unless the library name needs it).
- `shells/android/CMakeLists.txt`; new `AndroidHost.{h,cpp}` (from story
  41), new `SafBridge.{h,cpp}`, new `AndroidPickers.cpp`; renamed and
  edited `AndroidShell.cpp` (was `SpikeUi.cpp`); edited
  `SafReadAdapter.{h,cpp}`, `SafWriteAdapter.{h,cpp}`, `SafTreeAdapter.{h,cpp}`,
  `AppFsAdapter.cpp`, `PlatformServices.cpp`, `AudioPort.cpp` (stray
  includes only).
- Deleted when this is the second of 48/49: `shells/common/JuceWindowBridge.*`.
- `scripts/shell_twin_parity.py`: `--android` path to the renamed file;
  allow-list entries.
- `build-fold7.bat`: the comment at line 6.

## Acceptance criteria

- AC1: `rg -i juce shells/android` is empty and the APK contains no
  toolkit library or class.
- AC2: `build-fold7.bat assembleDebug` and `install` are green; the app id,
  keystore and signing are unchanged.
- AC3: The SAF adapters pass their device legs (`appfs_adapter_tests`).
- AC4: The Windows gate stays green (ctest 4/4).

## What is NOT touched

`core/`, the engine, the AAudio backends' I/O, keep-screen-on, the app id
and keystore, the manual.

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`).
- `build-fold7.bat install` with a Fold7 attached, then F169 (the walk) and
  F170 (fold, display move, surface recreate, keyboard, pinch, pickers,
  share sheet, keep-screen-on, back). Without a device the rows stay OPEN.

## Risks

- Blueprint R4, R9, R11, R13.

## Implementation Notes

**What landed (story 49, Epic 3 P4).** The Fold7 shell now runs the shared `ui/fw`
tree on its own `SurfaceView` host and links no toolkit library:

- **D49-a (Java):** `MainActivity` loads `libgridcontroller.so` itself
  (`System.loadLibrary("gridcontroller")`), creates the `GcSurfaceView` content
  view and drives the shell lifecycle through `nativeShellLifecycle(event)` (0
  created, 1 suspended, 2 destroyed, 3 quit). `onPause` -> suspended (the old
  toolkit's `onActivityPaused` rule, AD-25 mic finalise), `onDestroy` -> detach,
  `postShellQuit()` posts event 3 so the session is never destroyed inside its
  own Root callback. The manifest loses `android:name="com.rmsl.juce.JuceApp"`;
  the two vendored `com/rmsl/juce/{Java,JuceApp}.java` shims are deleted;
  `build.gradle.kts` drops the `gc.hostSpike` flag / `BUILD_CONFIG` /
  `-DGC_HOST_SPIKE` and sets `buildConfig = false`. The activity hides the
  default ActionBar and reports the top status-bar/cutout inset alongside the
  bottom taskbar inset (`onSafeAreaInsetsChanged(topPx, bottomPx, density)`).
  `GcSurfaceView` keeps the `InputConnection`, `Choreographer` frame callback
  and `Handler` poll, now with an 8 ms periodic poll (mirrors the Windows 8 ms
  poll timer) so shared `gc::Timer`s fire; `nativeConfigure` is removed.
- **D49-b (CMake):** `shells/android/CMakeLists.txt` replaces `juce_add_gui_app`
  with a plain `add_library(grid_controller_android SHARED ...)` producing
  `libgridcontroller.so` with the same `-Wl,-z,max-page-size=16384`; no toolkit
  FetchContent/modules/defines remain. `JNI_OnLoad` caches the `JavaVM`
  (`AndroidHost.h/.cpp: setJavaVm/shellEnv/ScopedEnv`). The 11 existing
  `MainActivity` native names and 6 `GcSurfaceView` natives are preserved; one
  new native `nativeShellLifecycle` is added (the blueprint's "twelve native
  method names" counted the pre-existing 11 as 12 - ledgered).
- **D49-c (SAF):** new `shells/android/SafUri.h` (pure `SafUri`/`SafInfo`
  value types, no JNI, Windows-compilable) and `SafBridge.{h,cpp}` (the cached
  Application context through `ContentResolver`/`DocumentsContract`; stat/access
  for plain files; `ContentResolver.openFileDescriptor` + POSIX fd streams for
  content URIs; `buildChildDocumentsUriUsingTree` child enumeration;
  `SafBridge::info` queries `flags/_display_name/mime_type/document_id/
  last_modified/_size` and checks `checkCallingOrSelfUriPermission` for
  read/write; non-UI threads attach through `ScopedEnv`). `SafReadAdapter`,
  `SafWriteAdapter` and `SafTreeAdapter` bind `SafUri` handles and keep every
  refusal string byte-identical.
- **D49-d (shell):** `SpikeUi.cpp` renamed `AndroidShell.cpp` (history follows
  `git mv`); `SpikeApplication`/`START_JUCE_APPLICATION` -> `shellMain()` /
  `shellSuspended()` / `shellQuit()`; `JNI_OnLoad`; all toolkit file/string
  helpers replaced by `gc::Path` + `shells/common/ShellFiles.h`; `Thread::sleep`
  -> `std::this_thread::sleep_for`; the `DisplaySettleTimer` /
  `reattachToCurrentDisplay` workaround and `MainWindow` are deleted -
  `AndroidHost` owns the `MainView` and the `Root`, `surfaceChanged` drives
  `Root::onResize`, `Root::onScaleFactorChanged` and `Root::onMagnify` are
  called directly, posted work and timers go through `Root::post`/`gc::Timer`,
  the remove-track confirmation uses the shared `ui/ConfirmCard` body
  (`requestRemoveTrackConfirm` / `resolveRemoveTrackConfirm`, same wording),
  `JuceWindowBridge` is deleted. `shells/android/AndroidHost.{h,cpp}` is the
  production host converted from the story-41 spike card host (ANativeWindow
  dirty-rect presentation with the RGBA_8888 swap, AFontMatcher system fonts
  with the candidate fallback, per-pointer touch, frame/poll/text/key/magnify,
  view re-attach on activity recreation).
- **D49-e (pickers):** new `shells/android/AndroidPickers.{h,cpp}` implements
  `gc::ui::PlatformPickers` over the existing SAF intents
  (`launchSafPicker(false)` = `ACTION_OPEN_DOCUMENT` multiple,
  `launchSafExportTree` = `ACTION_OPEN_DOCUMENT_TREE`, `launchSafCreateDocument`
  and the pattern create/open statics) with the existing `onSaf*Picked` result
  bridges; pending callbacks resolve once, empty on cancel. Import stays
  documents-only (a folder pick would be a new gesture -> a manual change).
  `libraryImportRequested`, `beginImport`, `mixerRemoveTrack`,
  `mainViewConfirmChosen` are now identical twin pairs with the Windows shell.

**Scope deviations (AC1-wins, all ledgered in deferred-work.md):**

- `AppFsAdapter` was ported from the toolkit file classes to `std::filesystem` +
  raw POSIX descriptors (same contract and refusal strings; `open` reports
  replace/create failure like before, `remove` is `unlink`, hidden dot-entries
  are skipped in `enumerate`, `close` reports a failed `fsync`). `AppFsAdapterTests`
  drops the toolkit/JVM-less workaround and adds a write-handle flush/close leg
  (6 legs).
- Files outside the story's scope list also needed AC1 edits: `AcceptanceScenario.h`
  (dropped toolkit include), `EngineOnDeviceTests.cpp`, `AppFsAdapterTests.cpp`,
  `AudioPort.h/.cpp`, `AaudioCapturePort.h`, `AaudioOutputRouteSource.{h,cpp}`
  (`shellEnv()`), `PlatformServices.{h,cpp}` (ApplicationInfo.dataDir cached once
  from the Application context - the same directory the toolkit mapped
  userApplicationDataDirectory to; verified on device: Test-A restored, 44
  assets relinked), `tests/EngineScenario.h` (toolkit path helpers -> gc::Path),
  `tests/CMakeLists.txt` (parity path), `scripts/shell_twin_parity.py` (default
  --android path; removed `libraryImportRequested/0` and `mixerRemoveTrack/1`
  allow-list entries; added `importThreadRun/1`; ratchet 1,759 -> 1,798 because
  four more identical twin pairs joined - documented in the script), and
  `build-fold7.bat` (comment + spike modes retired with the Android spike).
- **Device-discovered pre-existing defects fixed in this story** (the first
  device run of the story-44+ core): (1) `core/project/audio/WavReader.cpp`
  bounded its chunk scan by the RIFF-declared size; the F9 pack blobs carry
  metadata chunks after an under-reported RIFF size, so `data` was never found
  and all 44 project assets failed sample-pool hydration on the Fold7. The scan
  now uses the real byte length (GuardedDecode's truncation guard still refuses
  genuinely short payloads) - pinned by a new reader test. (2) `ui/MainView.h`
  gains `setSafeAreaTop` trims `appBounds()` above, mirroring the existing
  bottom inset; the Android shell reports the top status-bar/cutout inset (34 dp
  on the folded Fold7) so the panes' top band is not hidden behind the status
  bar (the old JUCE host hid the ActionBar and drew edge-to-edge). Headless case
  added (`story 49: the main view: the OS top inset moves the pane area below it`).
- `tests/EngineScenario.h` was previously toolkit-typed (Windows-only compile
  path); it is now toolkit-free so `engine_tests` links only `gc_core`.

**Owner legs open:** F169 (the walk) and F170 (fold, display move, surface
recreate, keyboard, pinch, pickers, share sheet, keep-screen-on, back). F168
remains open from story 41; W153 open from story 48. Pinch and the share-sheet
intent were not driven through adb (two-finger injection / a shareable document
URI); an automated adb walk covered launch, tab switching, synthetic fold
(`wm size 1040x2184` -> 396x832 compact -> back to 750x832, no activity
recreation), HOME + return (surface destroyed/recreated, no second onCreate),
activity recreate + view re-attach, keyboard show/typing/filter, picker
launch + cancel, keep-screen-on, BACK, output-route classification.

## Verification

- **Windows gate** (`CMAKE_BUILD_PARALLEL_LEVEL=2`, `build-windows.bat test`):
  ctest **4/4**; `gc_core_tests` **509 cases / 569,454 assertions** (+2 cases /
  +22 assertions from `1f7cbc9` after the initial record: the WavReader
  under-reported-RIFF case and the SafUri value-type cases); `gc_ui_tests` **390 cases
  / 43,813 assertions** (+1 case/+38: safe-area top); `manual_source_check`
  passed (manual untouched); `shell_twin_parity_check` passed (165 shared pairs,
  135 identical = 1,798 Windows lines, 30 documented differences, ratchet
  1,798).
- **Census (AC1):** `rg -i juce shells/android` empty; APK contains only
  `classes.dex`, `classes2.dex` and `lib/arm64-v8a/libgridcontroller.so` (no
  toolkit `.so`); no `rmsl/juce`/`juce_jni`/`JuceApp` strings in any dex; no
  `juce` string in `libgridcontroller.so`; all 18 JNI symbols exported
  (`JNI_OnLoad`, 12 `MainActivity_*`, 6 `GcSurfaceView_*`).
- **Android compile + install (AC2):** `build-fold7.bat` (assembleDebug) green;
  `build-fold7.bat install` green on RFCY71NTX8Y; app id
  `uk.steveveitch.gridcontroller` and the keystore/signing untouched
  (versionCode 3 / versionName 1.0.1).
- **Device launch + walk:** app data directory `/data/user/0/uk.steveveitch.gridcontroller`;
  autosave restore + relink 44 assets; sample-pool hydration 0 failures after the
  WavReader fix; frames paint (Library/Steps/Mix/Perform screenshots reviewed);
  safe area `top=89px (34dp), bottom=126px (48dp)`; keyboard show + typing filter
  (`kick`); IMPORT picker launches DocumentsUI and cancels back to the app;
  keep-screen-on logged; BACK finishes the activity while the process/session
  survives and a relaunch re-attaches the view without a second session; output
  route classified.
- **Device test binaries (AC3):** `appfs_adapter_tests` **6 legs, 0 failed**
  (`write-read round trip`, `flush status`, `write-handle flush and close
  status`, `rename atomic replace`, `exclusive-create lock + stale takeover`,
  `remove`); `engine_tests` **21 legs, 0 failed** (export goldens bit-identical
  with Windows).
- **Goldens:** `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa`
  unchanged; container stays v12.

## QA record (2026-12-26, HEAD `1f7cbc9`)

AC1 **PASS**: `rg -i juce shells/android shells/common` empty; the debug APK holds
only `classes.dex`, `classes2.dex`, `lib/arm64-v8a/libgridcontroller.so`, none
containing `juce`/`rmsl/juce`. AC2 **PASS**: identity unchanged (`applicationId`
`uk.steveveitch.gridcontroller`, versionCode 3, versionName 1.0.1, same keystore
signing block; manifest diff only removes `com.rmsl.juce.JuceApp`); assembleDebug
+ install accepted on the dev record. AC3 **accepted on the record**: the 6-leg
`appfs_adapter_tests` and engine device legs are the dev's on-device record; the
SAF adapter refusal strings were diff-verified byte-identical (only the stream
position accessor name changed). AC4 **PASS**: ctest 4/4; `gc_core_tests`
509 / 569,454; `gc_ui_tests` 390 / 43,813; `manual_source_check` +
`shell_twin_parity_check` green; `shell_twin_parity.py --self-test` PASS.

Manual currency: `git diff a4b0ae3..HEAD -- docs/manual` empty; nothing
user-facing changed (`ui/ShellOrchestration.h` comment only; `ui/ConfirmCard` and
`ui/` behaviour untouched; `ui/MainView.h` is the ledgered safe-area-top fix).
Non-blocking observations: the Verification block was updated to the post-`1f7cbc9`
counts; scope deviations are ledgered in `deferred-work.md` (story-49 entry).
Three-lens review gate NOT run - Triage Log stays "(none yet)", no `done` stamp.
Open owner legs: **F169**, **F170**, **F168** (story 41), **W153** (story 48).

## Review Triage Log

- (none yet)

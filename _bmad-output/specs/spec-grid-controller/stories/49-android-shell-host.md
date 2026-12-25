---
title: 'Story 49 - Android shell host and SAF bridge'
type: 'refactor'
created: '2026-12-25'
status: 'backlog'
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

## Review Triage Log

- (none yet)

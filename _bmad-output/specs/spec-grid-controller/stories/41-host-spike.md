---
title: 'Story 41 - Host spike: Win32 and Android windows, canvas, touch, pinch and text entry'
type: 'spike'
created: '2026-12-25'
status: 'review'
route: 'dispatch'
baseline_commit: e944b89
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-3-blueprint.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/implementation-artifacts/hands-checks/hands-check-fold7.md'
---

# Story 41 - Host spike: Win32 and Android windows, canvas, touch, pinch and text entry

## Intent (frozen)

As the owner, I want the own window, drawing, touch and text-entry layer
proven on the Windows test bed and on the Fold7 before any pane is migrated
to it, so the migration commits to a host that works.

Epic 3 phase P1 (blueprint sections 1.1-1.3). Precedent: the story-2
on-device spike. `[no-manual]`; no production UI changes.

## Decisions (frozen)

- **D41-a:** the spike draws a throwaway test card through `ui/fw/Root`
  and one `Root::Backend` per shell (`shells/windows/Win32Host.cpp`,
  `shells/android/AndroidHost.cpp`), behind a build option that is OFF in
  the default gate. The production `MainView` stays on the old toolkit.
- **D41-b:** the card exercises: full-canvas fill, rectangles, clipped
  text in the three system faces, sixteen simultaneous touches with a
  counted tap test, a drag that leaves its component, the pinch bridge
  (`onPinchGesture` -> `Root::onMagnify`), one text field through the soft
  keyboard and the Windows keyboard, a vertical scrollbar drag and the
  Windows wheel.
- **D41-c:** measured and recorded: frame time in release for a full
  repaint and for a small dirty rectangle (target: full frame under 12.5 ms
  on the Fold7), touch dispatch-to-callback latency, the Windows client
  size and `MainView` compact flag at 100 % and at a scaled DPI, and which
  font files each platform resolved.
- **D41-d:** the Android leg checks: fold and unfold with the card alive
  (the physical hinge fold, not only the display-change signal), the
  display move, keep-screen-on still holding, a surface destroy and
  recreate (home, then return), and that the back button behaves as it does
  today.

- **Q-j (answered 2026-12-25):** keep the Windows text face the current toolkit selects; record which face and file that is at the spike.

## Scope

- New `shells/windows/Win32Host.cpp`, `shells/windows/Win32Host.h`.
- New `shells/android/AndroidHost.cpp`, `shells/android/AndroidHost.h`.
- `shells/android/app/src/main/java/uk/steveveitch/gridcontroller/`:
  `GcSurfaceView.java` (new; the `InputConnection` lives here),
  `MainActivity.java` (the surface view, the frame callback, the poll
  handler, the keyboard show and hide).
- `shells/windows/CMakeLists.txt`, `shells/android/CMakeLists.txt`: the
  option and the new sources.
- `_bmad-output/planning-artifacts/architecture/.../.memlog.md`: one note
  with the measurements.

## Acceptance criteria

- AC1: On Windows the card draws, the mouse drives the drag, the keyboard
  enters text into the field, and the window resizes.
- AC2: On the Fold7 (F168) sixteen touches arrive as sixteen ordered
  streams, the pinch reaches `onMagnify`, the soft keyboard shows, commits
  and hides with focus, and the fold re-lays the card out without the
  process restarting.
- AC3: The measurements in D41-c are recorded in the architecture memlog
  and in this file's Verification block.
- AC4: The default gate (option OFF) is unchanged: ctest 4/4, both case
  counts unchanged.

## What is NOT touched

`core/`, `ui/*.h|cpp` (the panes), the engine, the audio backends, the
manual.

## Implementation notes

- New `ui/fw/` (built only when `GC_HOST_SPIKE=ON`, OFF in the default gate):
  `PixelBuffer.h`, `Root.{h,cpp}`, `SpikeCanvas.{h,cpp}`, `SpikeCard.{h,cpp}`.
  `Root` implements blueprint 1.3's entry points plus `onPoll`,
  `onScaleFactorChanged`, `runBench`, `setFrameLogging` and
  `setSafeAreaBottom`; `Root::Backend` adds the descriptor/collection-index
  outputs of `systemFont`. Story 46 extends `Root` with the Component tree and
  `Timer`; story 45 replaces `SpikeCanvas` (the throwaway card and canvas
  retire in stories 48/49).
- `third_party/stb/stb_truetype.h` v1.28 (commit
  `21866938dc8288aec83f31bb02e655a0d3847cd7`, public domain / MIT-0; licence
  header intact) is vendored here (story 41) instead of story 45 because
  D41-b's clipped text needs the real font path; the stack-table row and story
  45's scope line were updated. No other third-party file.
- Windows: `shells/windows/Win32Host.{h,cpp}`, `HostSpikeMain.cpp`; new
  `grid-controller-host-spike` exe (not a ctest) behind `GC_HOST_SPIKE`
  (per-monitor DPI aware v2, top-down DIB, mouse, `WM_POINTER*` touch/pen
  compiled but untestable without a digitizer, `WM_CHAR`/key handling, wheel,
  posted work). `--selftest` drives the WndProc in-process; `--bench
  full|dirty --frames N`; `--size WxH`.
- Android: `shells/android/AndroidHost.{h,cpp}` (ANativeWindow RGBA_8888 with
  an R/B swizzle, `AFontMatcher` plus candidate-path fallback, JNI bridges),
  `GcSurfaceView.java` (SurfaceHolder, pointer ids and dispatch lag,
  `BaseInputConnection` + key dispatch, Choreographer frame callback, Handler
  poll), `MainActivity` spike branch (`BuildConfig.HOST_SPIKE`, launch extras
  `spike_bench`/`spike_frames`, content view), and `SpikeUi.cpp`
  `#if GC_HOST_SPIKE` branches (skip the JUCE window; route display, safe-area
  and pinch bridges). Gradle `-Pgc.hostSpike=true` sets the BuildConfig field
  and passes an explicit `-DGC_HOST_SPIKE=ON|OFF`; `build-fold7.bat spike` /
  `spike-release` are the modes; the default build passes OFF and does not
  link `gc_fw_spike`/`AndroidHost`.
- The manual master is untouched (`[no-manual]`); `ui/fw/` is outside the
  manual scanner's top-level `ui/*.h|cpp` glob. No pane or production shell
  path changed; the default build stays ctest 4/4 with counts unchanged.
- Android font finding (R9): sans and sans-bold both resolve to
  `/system/fonts/Roboto-Regular.ttf` (a variable font, 2,336,500 B,
  faceIndex 0) - there is no separate bold file, and the spike's stb_truetype
  path draws the default instance (no variation axis). Mono resolves to
  `/system/fonts/DroidSansMono.ttf` (108,128 B). Windows Q-j keeps today's
  face: Verdana / Verdana Bold / Lucida Console.
- Need to know for F168: the physical hinge fold, sixteen simultaneous
  fingers, pinch (adb cannot inject multi-touch) and the display move stay
  owner legs; the automated adb checks cover the rest.

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`, `GC_HOST_SPIKE=OFF`
  in `build/CMakeCache.txt`, 2026-12-26): ctest 4/4 - `gc_core_tests` **407
  cases / 567,199 assertions**, `gc_ui_tests` **265 cases / 14,543
  assertions**, `manual_source_check` passed, `shell_twin_parity_check` passed
  (ratchet 1,794). Goldens unchanged. `rg -c -i juce` file census: core 61,
  shells 38, tests 21, ui 27, root CMakeLists 1 (the new `ui/fw` and host
  files contain none; no new JUCE surface).
- Android compile gates: default `build-fold7.bat` (debug) and
  `build-fold7.bat release` green (`GC_HOST_SPIKE=OFF`, `BuildConfig` false);
  the default release installed and launched on RFCY71NTX8Y and logged the
  old shell path (`grid-controller android shell - story 10`, no host-spike
  card). Spike release `build-fold7.bat spike-release` green
  (`BuildConfig.HOST_SPIKE=true`); `build-fold7.bat spike` (debug install)
  wired.
- Windows spike (`build-host-spike`, release, `GC_HOST_SPIKE=ON`):
  - `grid-controller-host-spike.exe --selftest`: 6/6 pass (tap-cell count 2;
    drag-outside continued=1 releaseOutside=1; keyboard `Gri` after WM_CHAR
    Grid + VK_BACK; scrollbar drag offset >0; wheel offset >0; resize
    1000x700 compactEquivalent=1 -> 1180x900 compactEquivalent=0). Client
    1180x900 @ 100% (dpi 96, scale 1.000); `compactEquivalent=0
    threshold=1160`. Scaled-DPI run not performed (test bed is at 100%).
  - `--bench full --frames 240`: paint p50/p95/max 0.273/0.370/0.650 ms;
    present 0.341/4.288/6.239 ms; interval 0.648/4.687/6.513 ms.
    `--bench dirty --frames 240`: paint 0.101/0.129/0.246 ms; present
    0.011/0.063/0.286 ms; interval 0.115/0.264/1.088 ms.
  - Fonts (Q-j): sans `C:\WINDOWS\Fonts\verdana.ttf` 243,304 B; sans-bold
    `verdanab.ttf` 211,260 B; mono `lucon.TTF` 111,108 B.
- Fold7 spike release (RFCY71NTX8Y, Android 17/API 37, 1968x2184 @ density
  2.625 -> 750x832 logical; buffer RGBA_8888 format=1 stride=1984 swapRB=1;
  device unlocked by the owner during the run):
  - Frame pacing (release, 240 frames): full paint p50/p95/max
    1.225/1.511/2.373 ms, present 4.284/5.877/6.080 ms, paint+present max
    8.453 ms (< 12.5 ms target), interval 8.375/10.308/10.868 ms (~119 Hz);
    dirty 64x32 paint 0.249/0.312/2.327 ms, present 6.823/8.072/13.817 ms,
    interval 9.043/11.439/22.119 ms.
  - 50 adb taps on the tap cell: count reached 50; dispatchLag 0-2 ms (mean
    0.48 ms over 50 down events); touch summary streams=52 maxSimultaneous=1
    outOfOrder=0 across the tap/drag/scrollbar gestures.
  - Drag from the box to outside: `drag outside continued=1`,
    `release outside=1`. Scrollbar swipe: scroll offset 79.4.
  - Soft keyboard: field tap -> `mInputShown=true`, served input connection
    `GcSurfaceView$3`; `input text Grid` + DEL -> `Gri`; outside tap ->
    `mInputShown=false`, logs `ime hide` and `field focus=off`.
  - Lifecycle: HOME -> `surface destroyed` (keep screen on off); return ->
    `surface created` + `surface changed`, onResume, no second onCreate; keep
    screen on on/off/on. BACK -> onPause, surface destroyed, onDestroy
    (launcher resumed) - the default finish behaviour. Synthetic reflow
    `wm size 1080x2160` -> `surface changed 1080x2160`, layout 411x823, no
    activity recreation; `wm size reset` -> 1968x2184, layout 750x832, no
    recreation.
  - Fonts (R9): sans `/system/fonts/Roboto-Regular.ttf` 2,336,500 B
    faceIndex=0; sans-bold resolved to the SAME file (variable font, no
    separate bold file); mono `/system/fonts/DroidSansMono.ttf` 108,128 B.
- OPEN owner legs (rows stay OPEN; story stays `review`):
  - **W152** - real OS mouse and keyboard through the Windows input stack,
    and the scaled-DPI client-size/compact check (test bed at 100%, dpi 96).
    The in-process selftest and 100% numbers above are recorded.
  - **F168** - sixteen simultaneous fingers, pinch zoom (physical multi-touch;
    adb cannot inject), physical hinge fold, display move, and the by-touch
    row. Automated adb evidence above covers the rest. F168 still gates story
    47.

## Risks

- Blueprint R4 (surface and IME behaviour), R5 (frame pacing), R7 (Windows
  DPI), R9 (NDK font API). A failed F168 item re-plans stories 46 and 49
  before story 47 starts.

## Review Triage Log

- (none yet)

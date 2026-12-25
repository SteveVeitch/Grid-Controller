---
title: 'Story 41 - Host spike: Win32 and Android windows, canvas, touch, pinch and text entry'
type: 'spike'
created: '2026-12-25'
status: 'backlog'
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

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`) with the option
  OFF; a manual run with it ON (W152).
- `build-fold7.bat install` and the F168 rows when a Fold7 is attached; the
  rows stay OPEN and the story says so otherwise.
- Release builds only for the frame measurements (the story-2 note: debug
  builds are 3x slower).

## Risks

- Blueprint R4 (surface and IME behaviour), R5 (frame pacing), R7 (Windows
  DPI), R9 (NDK font API). A failed F168 item re-plans stories 46 and 49
  before story 47 starts.

## Review Triage Log

- (none yet)

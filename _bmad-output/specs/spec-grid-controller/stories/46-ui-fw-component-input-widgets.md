---
title: 'Story 46 - ui/fw part 2: component tree, input and widgets'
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

# Story 46 - ui/fw part 2: component tree, input and widgets

## Intent (frozen)

As the owner, I want the component model, the pointer and timer delivery
and the two widgets the panes use to be own code, so the panes keep their
gesture behaviour on the own framework.

Epic 3 phase P3 (blueprint sections 1.2 and 1.3). Depends on story 45.
Built beside the old toolkit; no pane uses it yet. `[no-manual]`.

## Decisions (frozen)

- **D46-a:** `ui/fw/Component.{h,cpp}` - the blueprint 1.2 table: bounds,
  parent and children (children are referenced, owned by their parent
  member as the panes do today), visibility, opacity hint, the virtual
  `paint`, `paintOverChildren`, `resized`, `visibilityChanged`, the mouse,
  magnify and wheel callbacks, focus, `repaint`.
- **D46-b:** `ui/fw/MouseEvent.h` - an aggregate: `position`,
  `eventWallMs` (wall-clock ms stamped when the host delivers the event,
  finding F3), `pointerIndex`, `mods` (`isLeftButtonDown`, `isShiftDown`),
  `getDistanceFromDragStart()`, `getScreenPosition()`.
- **D46-c:** delivery rules (pinned by unit tests): the deepest visible
  child under the point that intercepts clicks receives the down and, for
  that pointer, every later drag and up even outside its bounds; one stream
  per pointer, in order; `repaint()` only marks; painting runs once per
  frame from the root, clipped to the dirty rectangle; timer callbacks and
  posted work run on the UI thread, in order, never re-entered.
- **D46-d:** `ui/fw/Timer.{h,cpp}`, `ui/fw/TextEditor.{h,cpp}` (single line;
  caret, selection, `selectAll`, placeholder text, the five colour ids,
  `setIndents`; a tap places the caret and a double tap selects the word -
  owner call Q-k's default), `ui/fw/Viewport.{h,cpp}` (vertical-only, 44 px
  thumb, thumb drag and the Windows wheel, no drag-to-scroll).
- **D46-e:** `ui/fw/Root.{h,cpp}` and `Root::Backend` (five methods:
  `present`, `requestFrame`, `post`, `startTextInput`/`stopTextInput`,
  `systemFont`), the normalised entry points listed in blueprint 1.3.
- **D46-f:** no `ListBox`: story 47 turns `AssignPane` into a painted list.

- **Q-k (answered 2026-12-25):** touch text editing as described - a tap places the caret, a double tap selects the word.

## Scope (file by file)

- New `ui/fw/Component.{h,cpp}`, `MouseEvent.h`, `Timer.{h,cpp}`,
  `TextEditor.{h,cpp}`, `Viewport.{h,cpp}`, `Root.{h,cpp}`.
- `ui/CMakeLists.txt`: the new sources.
- New `tests/FwComponentTests.cpp` (hit testing and capture, the
  out-of-bounds up, per-pointer streams, dirty-rectangle repaint counts,
  timer order and stop-in-callback, `TextEditor` text entry through
  `Root::onTextInput`/`onKey`, `Viewport` scroll range and thumb);
  `tests/CMakeLists.txt` adds it to `gc_ui_tests`.

## Acceptance criteria

- AC1: Every delivery rule in D46-c has a passing case.
- AC2: A pointer-up delivered outside the component that received the down
  reaches that component (the `PadGrid` release rule).
- AC3: No file under `ui/*.h|cpp` changes; `manual_source_check` green with
  the master untouched; the 265 UI cases unchanged; ctest 4/4.
- AC4: `build-fold7.bat assembleDebug` green when a device is attached.

## What is NOT touched

The panes, `core/`, the shells' behaviour, the manual, user-visible behaviour.

## Verification

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`.

## Risks

- Blueprint R4: if F168 (story 41) is still open, this story may proceed
  (unit tests only) but story 47 may not start.

## Review Triage Log

- (none yet)

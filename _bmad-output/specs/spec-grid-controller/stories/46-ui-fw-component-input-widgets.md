---
title: 'Story 46 - ui/fw part 2: component tree, input and widgets'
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

## Risks

- Blueprint R4: if F168 (story 41) is still open, this story may proceed
  (unit tests only) but story 47 may not start.

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`), 2026-12-26:
  - ctest 4/4 (`gc_core_tests`, `gc_ui_tests`, `manual_source_check`,
    `shell_twin_parity_check` all passed).
  - `gc_core_tests` **503 cases / 569,364 assertions** (unchanged).
  - `gc_ui_tests` **371 cases / 43,598 assertions** (265 existing unchanged +
    45 story-45 + 61 new in `TEST_SUITE ("story 46 fw component")`;
    `-ts="story 46 fw component"` runs 61 cases / 338 assertions).
  - `manual_source_check` passed with the master untouched; every commit
    carries `[no-manual]`.
  - `shell_twin_parity_check` passed (ratchet unchanged).
- Goldens unchanged (`affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`); container format v12; no fixture or `.bin` changed.
- AC1: every D46-c delivery rule has a passing case in
  `tests/FwComponentTests.cpp`: deepest visible child hit test (hidden child
  skipped, front sibling wins, `toFront`); one stream per pointer in order
  (two pointers, interleaved drags, 32 pointers and a 33rd ignored); capture
  keeps drag/up outside bounds; `repaint()` marks only and never paints;
  one `onFrame` paints once from the root clipped to the unioned dirty rect
  with per-component device origins; timer due order (earliest first, start
  order on ties), stop-in-callback, self-restart, delete-in-callback and
  non-reentrant nested `onPoll`; posted work FIFO, next-poll post, worker
  thread posts; focus, key bubbling and `onTextInput`; `TextEditor` caret,
  selection, `selectAll`, placeholder, indents, colours, five colour ids,
  tap caret and double-tap word; `Viewport` scroll range, 44 px thumb,
  thumb drag and wheel; opaque-child clip suppression.
- AC2: a pointer-up delivered outside the component that received the down
  reaches that component (`capture: pointer-up outside bounds reaches the
  component that received the down`), with `position` reported outside its
  bounds and `isLeftButtonDown()` false; the root component receives nothing.
- AC3: `git diff --name-only e2da470..HEAD -- ui | rg '^ui/[^/]+$'` shows
  only `ui/CMakeLists.txt` (no `ui/*.h` or `ui/*.cpp` changed - new files live
  under `ui/fw/`); `docs/manual` untouched; `manual_source_check` green; the
  265 existing UI cases unchanged (`-ts` totals above).
- AC4: `build-fold7.bat assembleDebug` **BUILD SUCCESSFUL** (2026-12-26,
  Fold7 `RFCY71NTX8Y` attached) after the Android clang fix (`Root::Options`
  default constructor instead of a default member initialiser used in a
  default argument). The device was not modified.
- Story-41 spike still builds and runs with its Root pinned as `SpikeRoot`:
  Windows `build-host-spike` `--selftest` **6/6 pass** (scratch dir deleted).
- `juce` census: `core` 0 files; `ui` 27 files / 1,307 lines; `shells` 35 /
  315; `tests` 20 / 363; `CMakeLists.txt` 17 - unchanged from `e2da470`.

## Implementation Notes

- New `ui/fw/` sources (all in `gc_ui`): `MouseEvent.h` (`ModifierKeys`,
  `MouseWheelDetails`, `MouseEvent` with `eventWallMs`, `pointerIndex`,
  `dragStart`, `originInRoot`, `getDistanceFromDragStart`,
  `getScreenPosition`); `Component.{h,cpp}` (referenced children, z-ordered
  `children`, visibility (hidden by default), `setOpaque`, intercept flags,
  focus, `repaint(localRect)` marking the root dirty rectangle,
  `visibilityChanged` on the subtree whose showing state flips, destructor
  detaching children and clearing Root focus/capture); `Timer.{h,cpp}`
  (`Timer`, process-wide `TimerRegistry` with a Root-supplied clock,
  re-arm-before-callback, earliest-due/seq order, reentrancy guard);
  `TextEditor.{h,cpp}` (single line, caret/selection, `selectAll`,
  placeholder, indents, five colour ids, tap at the nearest glyph boundary,
  double tap selects the word, drag extends the selection, listener
  callbacks as `std::function`); `Viewport.{h,cpp}` (vertical only, 44 px
  thumb, thumb drag, wheel, no drag-to-scroll, `ScrollOnDragMode::never`);
  `Root.{h,cpp}` (root component, back buffer, dirty rect, 32-pointer capture
  and double-click (400 ms, 10 px), focus, key bubbling, text-input start/stop
  on TextEditor focus, `Backend` five methods plus `systemFont`, posted queue
  drained before due timers in `onPoll`, `Font::setSystemFontLoader` +
  `Font::loadSystemFonts()` + `loadReport` logging, `onScaleFactorChanged`).
- Story 41's Root was pinned, not ported: `Root.{h,cpp}` renamed to
  `SpikeRoot.{h,cpp}` (class `SpikeRoot`), with include/type-only edits in
  `SpikeCard.{h,cpp}`, `shells/windows/Win32Host.cpp` and
  `shells/android/AndroidHost.cpp`; `GC_HOST_SPIKE` stays OFF by default and
  `gc_fw_spike` compiles no story-46 file.
- `Graphics::getClipBounds()` added (additive to story 45) so the opaque-child
  clip case can be asserted; `Root` paints via `Graphics::setOrigin` +
  `reduceClipRegion` per component, saving/restoring around each subtree, and
  fills the dirty rectangle black once per frame.
- Semantics pinned by the tests: local `position` may be negative/outside
  during a captured drag/up; `mouseUp` has `isLeftButtonDown() == false`;
  double click fires `mouseDoubleClick` after the matching `mouseUp`; wheel
  sign is `viewY - deltaY * singleStepY`; `Root::onResize` resizes the root
  component to the logical surface; `Root` sets the root component visible
  and `TextEditor` defaults `setWantsKeyboardFocus(true)`.
- Deviations ledgered in `deferred-work.md`: spike pinned as `SpikeRoot`;
  process-wide timer registry; opaque clip reduction is a full-cover
  suppression test with a single-rect clip (not a multi-rect hole cut);
  `Component`/`Viewport`/`TextEditor` additive API beyond blueprint 1.2
  (`keyPressed`, `textInput`, `focusGained`/`focusLost`, `isShowing`,
  `getTopLeftInRoot`, `getRoot`, `toFront(bool)`, `removeChildComponent`,
  `getChildComponent`, `setScrollBarsShown` 4-arg, `setSingleStepSizes`,
  `getMaximumVisibleWidth`, `canScrollHorizontally`/`canScrollVertically`,
  `onVisibleAreaChanged`, `onTextChange`/`onReturnKey`/`onEscapeKey`/
  `onFocusLost`); no `mouseMove`/enter/exit, `ListBox`, multi-line or
  shift-select (no pane call site); `Backend::post` callbacks must be dropped
  at shell shutdown.
- User-facing impact: none (no `ui/*.h|cpp` change, no manual change;
  `[no-manual]`).

## Review Triage Log

- (none yet)

---
title: 'Story 47 - ui/ migration to ui/fw'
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

# Story 47 - ui/ migration to ui/fw

## Intent (frozen)

As the owner, I want every shared pane drawn and driven by the own
framework, with the same controls, labels and gestures, so the app no
longer needs the toolkit's GUI.

Epic 3 phase P3 (blueprint section 1.2). Depends on stories 44 and 46, and
on F168 being recorded. `[no-manual]`.

## Decisions (frozen)

- **D47-a:** the panes stay at `ui/` top level (the manual generator scans
  `ui/*.h` and `ui/*.cpp` only); every ALL-CAPS label literal stays in a
  scanned file; the manual master is not edited.
- **D47-b:** scripted change, one substitution per commit: `#include
  <juce_gui_basics/juce_gui_basics.h>` -> `#include "ui/fw/All.h"`,
  `juce::Rectangle` -> `gc::Rect`, `juce::Line` -> `gc::LineSeg`,
  `juce::Point` -> `gc::Point`, `juce::Colour` -> `gc::Colour`,
  `juce::Justification` -> `gc::Justification`, `juce::FontOptions (h)` ->
  `gc::Font (h)`, `juce::Font` -> `gc::Font`, `juce::Graphics` ->
  `gc::Graphics`, `juce::MouseEvent` -> `gc::MouseEvent`,
  `juce::MouseWheelDetails` -> `gc::MouseWheelDetails`,
  `juce::Component` -> `gc::Component`, `juce::Timer` -> `gc::Timer`,
  `juce::TextEditor` -> `gc::TextEditor`, `juce::Viewport` -> `gc::Viewport`,
  `JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (X)` ->
  `GC_DECLARE_NON_COPYABLE (X)`.
- **D47-c:** hand edits: `event.eventTime.toMilliseconds()` ->
  `event.eventWallMs`; `event.source.getIndex()` -> `event.pointerIndex`;
  `Font::getDefaultMonospacedFontName()` call shapes and
  `GlyphArrangement::getStringWidthInt (font, text)` ->
  `font.getStringWidthInt (text)` (`LibraryPane.cpp:208`,
  `ManualPane.cpp:29`); `AssignPane.h` becomes a painted list with its own
  `Cancel` cell (no `ListBox`, no `TextButton`); `juce::Desktop` is not
  used again.
- **D47-d:** pixel behaviour is pinned by the existing pixel tests on
  `gc::Image`; text is drawn by the new rasteriser, so glyph shapes and
  advance widths differ (finding F1) - layout rects do not.

## Scope (file by file)

- Scripted change: all 27 `ui/*.h|cpp` files except the generated
  `ManualContent.*`.
- Hand edits: `ui/AssignPane.h`, `ui/ManualPane.cpp`, `ui/LibraryPane.cpp`,
  `ui/PadGrid.h|cpp` (the event fields), `ui/Sequencer.h|cpp`,
  `ui/SampleEditor.h|cpp` (pointer indices for `MultiTouchGuard`),
  `ui/SessionGrid.h|cpp`, `ui/ArrangeTimeline.h|cpp`, `ui/Mixer.h|cpp`,
  `ui/ProgramEditor.h|cpp`, `ui/MainView.h|cpp` (the `ProgramViewport`
  subclass), `ui/ProjectPane.h|cpp`, `ui/MultiTouchGuard.h`.
- `ui/CMakeLists.txt`: `gc_ui` stops linking the GUI module.
- New temporary `shells/common/JuceWindowBridge.{h,cpp}`; both shell
  `CMakeLists.txt` compile it; `shells/windows/main.cpp` (the `MainWindow`)
  and `shells/android/SpikeUi.cpp` (its `MainWindow`, the pinch forward,
  the display-change path) host `MainView` through it.
- Tests: the 9 `MouseEvent` construction sites and the 7 pixel sites in
  `tests/PadGridTests.cpp`, `SequencerTests.cpp`, `SessionTests.cpp`,
  `LibraryPaneTests.cpp`, `MixerTests.cpp`, `ManualTests.cpp` move to the
  `gc::MouseEvent` aggregate and `gc::Image`.

## Acceptance criteria

- AC1: `gc_ui_tests` passes with all 265 cases (count may rise, never fall).
- AC2: `manual_source_check` green with the master untouched.
- AC3: `rg -i juce ui` is empty.
- AC4: ctest 4/4; goldens unchanged; `build-fold7.bat assembleDebug` green
  when a device is attached.

## What is NOT touched

`core/`, engine behaviour, the manual, any control, label, gesture, default
or refusal. The shells still own the old window, message loop, timers and
pickers until stories 48 and 49. To keep this story green on its own, a
temporary bridge hosts the migrated tree inside the old window: new
`shells/common/JuceWindowBridge.{h,cpp}` (compiled by both shells) - an old
toolkit component that owns a `gc::ui::Root` with a backend presenting into
an offscreen image it draws, and that forwards the old mouse events to
`Root::onPointerDown/Move/Up` (pointer index = the old source index) and
`onPinchGesture` to `Root::onMagnify`. It is deleted by the second of
stories 48 and 49.

## Verification

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`.
- W154, F170: every tab walked at 1180 x 900, 748, 401 and 355 px wide
  (Windows is resizable): every control in its rect, no clipped label, the
  pinches, the scrollbars and the text fields.

## Risks

- Blueprint R3 (a label squeezed or clipped): a finding is a defect of this
  story; the fix is in the drawing or the width rule, never a label rename
  or a manual edit.

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`), 2026-12-26 at
  `4346ebe`:
  - ctest 4/4 (`gc_core_tests`, `gc_ui_tests`, `manual_source_check`,
    `shell_twin_parity_check` all passed).
  - `gc_core_tests` **503 cases / 569,364 assertions** (unchanged).
  - `gc_ui_tests` **379 cases / 43,647 assertions** (was 371 / 43,598 before
    this story: the 6 existing suites unchanged in case count, +6 new
    framework cases, +1 clip-leak regression case and +1 QA flick-scroll case;
    the 265 Epic 1 cases still pass).
  - `manual_source_check` passed with the master untouched; every commit
    carries `[no-manual]`.
  - `shell_twin_parity_check` passed (164 shared pairs, 132 identical =
    1,794 windows lines, 32 documented differences - ratchet unchanged).
- Goldens unchanged (`affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`); container format v12; no fixture or manual change
  (`git diff --stat e944b89..HEAD -- docs/manual` empty).
- AC1: `gc_ui_tests` passes with all existing cases (count rose from 371 to
  379, never fell); the 6 pane test suites moved to `gc::MouseEvent` /
  `gc::Image` / the painted-picker seams.
- AC2: `manual_source_check` green with the master untouched.
- AC3: `rg -i juce ui` is empty (0 files / 0 lines); `core` 0/0; census
  after the story: `shells` 37 files / 400 lines, `tests` 15 / 103 (the
  still-toolkit-typed shell and fixture code), root + 3 CMakeLists still
  name the toolkit fetch/link (stories 48-50).
- AC4: ctest 4/4; goldens unchanged; `build-fold7.bat assembleDebug`
  **BUILD SUCCESSFUL** (2026-12-26, Fold7 `RFCY71NTX8Y` attached; the
  device was not modified). Story-41 spike still builds in a scratch
  `build-host-spike` and its Windows `--selftest` passed **6/6** (scratch
  dir deleted).
- Owner legs OPEN: **W154** (every tab at 1180x900, 748, 401 and 355 px
  wide, pinch, scrollbars, text fields) and **F170** (Fold7 walk incl. IME
  typing). F168 remains OPEN from story 41; the owner instructed story 47
  to start with F168 open.

## Implementation Notes

- D47-b scripted series: `cb7f00e`..`21cc101` (16 commits, one per listed
  substitution, on the 27 `ui/*.h|cpp` files, generated `ManualContent.*`
  excluded): gui include -> `ui/fw/All.h`; `juce::Rectangle`->`gc::Rect`
  (328), `Line`->`LineSeg` (4), `Point`->`gc::Point` (31), `Colour`->
  `gc::Colour` (462), `Justification`->`gc::Justification` (223),
  `FontOptions`->`gc::Font` (49), `Font`->`gc::Font` (133), `Graphics`->
  `gc::Graphics` (36), `MouseEvent`->`gc::MouseEvent` (68),
  `MouseWheelDetails`->`gc::MouseWheelDetails` (7), `Component`->
  `gc::Component` (26), `Timer`->`gc::Timer` (2), `TextEditor`->
  `gc::TextEditor` (38), `Viewport`->`gc::Viewport` (6),
  `JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR`->`GC_DECLARE_NON_COPYABLE`
  (14).
- Framework additions needed by the panes (commit `42d2245` + `782a2c4`):
  new `ui/fw/All.h` umbrella include; `Font::plain` / `Font::bold` style
  constants and a renamed `isBold` local in `Font.cpp`; `Rect::setX/setY/
  translate/withTop` and a `Point<U>` converting constructor;
  `Graphics::fillAll()` (current colour over the current clip);
  `Canvas::clipDepth()` and depth-based `Graphics::saveState/restoreState`;
  **fixed the story-45 `drawTextImpl` clip leak** (it called `saveClip` +
  `reduceClip` + one `restoreClip`, leaking one clip layer per drawText and
  blanking every later paint outside the reduced box - surfaced by the
  Sequencer marks pixel test); `Root::onPointerDown` now moves keyboard
  focus to the nearest focus-wanting component under the pointer or clears
  it (the toolkit behaviour the panes' `onFocusLost` handlers rely on), and
  an empty-space down resets the double-click bookkeeping;
  `Component::textForInput` / `replaceTextForInput` / `setTextInputSelection`
  + `Root` forwarders (the IME shadow-buffer protocol); `Viewport` shows its
  bar only when the content overflows, fires `onVisibleAreaChanged` when the
  visible area changes (resize / child bounds) and has `childBoundsChanged`;
  `Component` private members renamed (`boundsRect`, `parentComponent`,
  `childComponents`, `componentName`, `owningRoot`) because `/W4 /WX`
  C4458 fires for any pane local named `bounds`/`name`/`parent`/... hiding a
  base member. New fw cases in `FwCanvasTests.cpp` / `FwComponentTests.cpp`
  (`story 47` names).
- Hand edits (commit `55f6f56`): `event.eventTime.toMilliseconds()` ->
  `event.eventWallMs` (PadGrid.h); `event.source.getIndex()` ->
  `event.pointerIndex` (Sequencer/SampleEditor/MultiTouchGuard comments);
  `toolkitText`/`fromToolkitText` -> `gc::String` in all of `ui/` (244
  sites) and the 16 `ToolkitTextBridge.h` includes removed; `dontSendNotification`
  -> `false`; `GlyphArrangement::getStringWidthInt` ->
  `Font::getStringWidthInt`; `ManualPane` `toJuceString` renamed
  `manualText`; `MainView::ProgramViewport` subclass deleted (gc::Viewport is
  final) - `programViewport` is a plain `gc::Viewport`; `ShellOrchestration`
  creates the patterns directory with `std::filesystem` (char8_t path,
  errors ignored as before); `ShellOrchestration.h` drops the juce_core
  include; every 3-argument `drawText` in `ui/` got an explicit `, true`
  (178 sites) to keep the toolkit's default ellipsis behaviour; comments
  naming the toolkit reworded (AC3).
- `ui/AssignPane.h` (commit `66c0008`): painted list in a `gc::Viewport`
  (44 px bar = the one Viewport thumb) with a nested `ListBody`: 32 px
  striped rows, name 18 px + hash 12 px, chosen on the pointer-up over the
  row that was pressed; caption and the Cancel cell painted by the pane
  (Cancel fires on up inside the cell); no ListBox/TextButton. Test seams
  `listBody()` and `entryRowBounds(int)`.
- Tests (commit `947870d`): UI CMake drops `juce::juce_gui_basics` and
  `gc_toolkit_bridge` from `gc_ui`; `gc_ui_tests` adds `gc_toolkit_bridge`
  and `juce::juce_core` (ShellOrchestrationTests + PlainFsAdapter still
  toolkit-typed); the 6 pane suites include no toolkit headers; the 6
  `makeMouseEvent` helpers build `gc::MouseEvent (position, position,
  component.getTopLeftInRoot(), wallMs, 0, mods)`; `juce::ModifierKeys` /
  `Point` / `Rectangle` / `Colour` / `MouseWheelDetails` / `Image` /
  `Graphics` -> gc types (Image `(w, h)`); `PadGridTests.cpp` carries the
  doctest main installing the GDI test fonts; `ProjectViewFixture` shows its
  root (`view.setVisible(true)`) so hiding a child pane fires
  `visibilityChanged` as the toolkit window did; Sequencer wheel literals
  are 3-field; `ManualTests.cpp` adds `<ostream>`.
- Temporary bridge (commit `4346ebe`): new
  `shells/common/JuceWindowBridge.{h,cpp}` (juce::Component +
  juce::TextInputTarget + Root::Backend + juce::Timer), compiled by both
  shells; owns the MainView + Root at scale 1.0; present copies the dirty
  rect into a juce::Image painted by `paint`; requestFrame coalesces a
  `MessageManager::callAsync` `Root::onFrame`; timer polls `Root::onPoll`
  at <= 50 ms or the next due timer; pointers/magnify/wheel/keys forwarded
  (wall stamp = the event's `eventTime.toMilliseconds()`; printable keys go
  through `onTextInput`); `TextInputTarget` maps `setHighlightedRegion` to
  the selection and `insertTextAtCaret` to replacing it (`getTextInRange`,
  `getTotalNumChars`, `getHighlightedRegion`, `getCaretPosition`; the
  remaining pure virtuals are stubs); `startTextInput` grabs JUCE keyboard
  focus + `refreshTextInputTarget`; `systemFont` = GDI (Windows) /
  AFontMatcher + candidate fallback (Android, copied from the story-41
  hosts); Android shell forwards pinch via `forwardPinch(logical local)`
  and calls `syncFrame()` on display settle. Windows shell now links
  `juce::juce_gui_basics` explicitly (no longer transitive from `gc_ui`) +
  `gdi32`/`user32`/`advapi32`; Android links `android`/`log` in the default
  build. Both `setContentOwned` lines are identical (parity unchanged).
- Deviations ledgered in `deferred-work.md` (story 47 entry).
- QA finding and fix (commit `d9fe67b`): the QA currency/gesture check
  caught that the picker had lost the old `juce::ListBox` touch
  flick-scroll (`ScrollOnDragMode::never` + `gc::Viewport` has no
  drag-to-scroll) while the manual says "A vertical flick scrolls a list"
  and the assign chooser is a scrolling list; story 47 requires the same
  gestures, so the fix restores drag-to-scroll on the picker's ListBody
  (vertical drag beyond the 8 px slop scrolls `list` by the drag distance in
  root coordinates; a drag never chooses a row; a sub-slop drag is still a
  tap). `gc::Viewport` keeps its no-drag-to-scroll policy (D46-d). New
  regression case `story 47 QA: the assign chooser list flick-scrolls by
  drag and a drag never chooses` (`tests/PadGridTests.cpp`), seam
  `AssignPane::listScrollY()`. QA observations ledgered in `deferred-work.md`
  (IME text-index code points vs UTF-16; the Project list's `never`
  scroll-on-drag predates this story, so manual line 27 was already wrong
  for that list - a pre-existing Epic 2 item, the manual is untouched here).
- `[no-manual]`: no control, label, gesture, default, range, refusal or
  workflow changed; the manual master is untouched.

## Review Triage Log

- (none yet)

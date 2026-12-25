---
title: 'Story 47 - ui/ migration to ui/fw'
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

## Review Triage Log

- (none yet)

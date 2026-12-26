---
title: 'Story 45 - ui/fw part 1: canvas and text'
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

# Story 45 - ui/fw part 1: canvas and text

## Intent (frozen)

As the owner, I want the drawing and value types the shared panes use -
colour, rectangles, points, justification, fonts and the graphics context -
to be own code with a software canvas, so the panes can move off the
toolkit without changing what they draw.

Epic 3 phase P3 (blueprint section 1.2). May run in parallel with stories
42-44 in a separate worktree. Built and unit-tested beside the old toolkit;
no pane uses it yet. `[no-manual]`.

## Decisions (frozen)

- **D45-a:** `ui/fw/` holds `Colour.h`, `Geometry.h` (`Rect<T>`, `Point<T>`,
  `LineSeg<T>`), `Justification.h`, `Font.{h,cpp}`, `Graphics.{h,cpp}`,
  `Image.h`, `Canvas.{h,cpp}` (ARGB8880 pixel buffer, dirty rectangle),
  `TextCache.{h,cpp}` (glyph cache), `FwMacros.h` (`GC_DECLARE_NON_COPYABLE`).
  Namespace `gc`. `Rectangle` is named `Rect` (a Win32 macro collision).
- **D45-b:** text through **stb_truetype** (public domain or MIT-0; licence
  verified in the vendored header), vendored under `third_party/stb/` in
  story 41 (the host-spike card's clipped-text faces; story 45 builds the
  real Font/Graphics/TextCache on it).
  One font file is loaded per (face, bold) pair at start; glyphs are
  rasterised per integer pixel height, cached as 8-bit coverage and blended
  in the draw colour; kerning from the font's kern table.
- **D45-c:** font bytes come from the shell through
  `Root::Backend::systemFont (bool monospace, bool bold)`: Windows via GDI
  `GetFontData` for the face recorded in story 41 (owner call Q-j defaults
  to today's face), Android via the NDK font matcher with the candidate-path
  fallback. No font file ships with the app.
- **D45-d:** `Graphics` provides exactly the blueprint 1.2 table: integer
  and float `fillRect` (float edges rounded to the nearest pixel), `drawRect`,
  `drawText` (centred, centred-left, centred-right and the four corners;
  optional ellipsis), `drawFittedText` (squeeze to fit, then the minimum
  scale), `drawLine`, `drawDashedLine`, `drawVerticalLine`, `fillAll`,
  `reduceClipRegion`, `saveState`/`restoreState`, `setColour`, `setFont`,
  `getCurrentFont`. Lines are anti-aliased where the old renderer drew them
  anti-aliased (waveforms, the playhead); filled rectangles are not.
- **D45-e:** `gc::Image` is a canvas the tests can paint into and read back
  with `getPixelAt`.

## Scope (file by file)

- New `ui/fw/` files above (`third_party/stb/stb_truetype.h` was vendored in story 41).
- `ui/CMakeLists.txt`: the new sources (in `gc_ui`), generated manual
  content untouched.
- New `tests/FwCanvasTests.cpp` (pixel cases: a filled rect, a one-pixel
  border, a clip, a dashed line, text drawn with the right colour at the
  right baseline box, `drawFittedText` squeeze, `getStringWidthInt`
  monotonic in height); `tests/CMakeLists.txt` adds it to `gc_ui_tests`.
- Stack-table row for stb_truetype.

## Acceptance criteria

- AC1: The pixel cases pass; an `Image` painted through `Graphics` reads
  back the colours the cases name.
- AC2: Text width is measured in whole pixels and `drawText` places a
  centred string symmetrically within one pixel.
- AC3: No file under `ui/*.h|cpp` changes; `manual_source_check` is green
  with the master untouched; the 265 UI cases are unchanged.
- AC4: ctest 4/4; `build-fold7.bat assembleDebug` green when a device is
  attached (the Android font path compiles).

## What is NOT touched

The panes, `core/`, the shells' behaviour, the manual, user-visible behaviour.

## Verification

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`.

## Risks

- Blueprint R3 (text metrics): unit tests pin the measurement rules; the
  on-device look is judged in stories 47 and 49 (W154, F170).

## Review Triage Log

- (none yet)

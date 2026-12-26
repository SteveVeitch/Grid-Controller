---
title: 'Story 45 - ui/fw part 1: canvas and text'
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

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`), 2026-12-26:
  - ctest 4/4 (`gc_core_tests`, `gc_ui_tests`, `manual_source_check`,
    `shell_twin_parity_check` all passed).
  - `gc_core_tests` **503 cases / 569,364 assertions** (unchanged).
  - `gc_ui_tests` **310 cases / 43,260 assertions** (265 existing + 45 new in
    `TEST_SUITE ("story 45 fw canvas")`; the 265 existing cases are unchanged -
    `-ts="story 45 fw canvas"` runs 45 cases / 28,717 assertions).
  - `manual_source_check` passed with the master untouched; every commit
    carries `[no-manual]`.
  - `shell_twin_parity_check` passed (ratchet unchanged).
- Goldens unchanged (`affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`); container format v12; no `.bin`/fixture changed.
- AC1: the 45 pixel cases pass; `Image` painted through `Graphics` reads back
  the colours the cases name (opaque fill exact, alpha blend pinned, float
  rect rounding half up, clip algebra, dashed line columns, text ink colour).
- AC2: `Font::getStringWidthInt` is the ceiling of `getStringWidth`, is
  monotonic over pixel heights 8..24 and equal for heights that quantise to
  the same pixel height (12.2 == 12.4, 12.6 == 12.9); "HHHH" centred in a box
  has its ink bounding-box centre within 1 px of the box centre on both axes.
  The baseline, centredLeft/centredRight and four-corner placements are pinned
  in the same suite.
- AC3: `git diff --name-only 740c265..HEAD -- ui | rg '^ui/[^/]+$'` shows only
  `ui/CMakeLists.txt` (no `ui/*.h` or `ui/*.cpp` changed); `docs/manual`
  untouched; 265 existing UI cases unchanged.
- AC4: ctest 4/4 (above); `build-fold7.bat assembleDebug` **BUILD SUCCESSFUL**
  (2026-12-26, Fold7 `RFCY71NTX8Y` attached) - the Android font path and the
  new `ui/fw` sources compile on ARM64. The device was not modified.
- Story-41 spike still links with the stb implementation moved into
  `gc_stb_truetype`: Windows `build-host-spike` `--selftest` **6/6 pass**
  (scratch dir deleted afterwards).
- `juce` census: `core` 0 files; `ui` 27 files / 1,307 lines; `shells` 35 /
  315; `tests` 20 / 363; `CMakeLists.txt` 17 - unchanged from `740c265`.

## Implementation Notes

- New `ui/fw/` sources (all in `gc_ui` unless noted): `FwMacros.h`
  (`GC_DECLARE_NON_COPYABLE`), `Colour.h` (ARGB8888, `withAlpha(uint8/float)`,
  luminance-rounded `contrasting`), `Geometry.h` (`Point<T>`, `Rect<T>`,
  `LineSeg<T>`, `fromXYWH`, integer `getCentreX`), `Justification.h` (the seven
  constants), `Canvas.{h,cpp}` (ARGB8888 surface, clip stack, dirty rect,
  floor-division blend), `Image.h` (copyable offscreen canvas with
  `getPixelAt`), `TextCache.{h,cpp}` (faces, glyph cache keyed by
  (face, pixel height, codepoint) storing 8-bit coverage, `measure`),
  `Font.{h,cpp}` (value type, `pairId` mapping, system-font load policy and
  fallback chain, `loadReport`), `Graphics.{h,cpp}` (the blueprint 1.2 table:
  fills, borders, text with ellipsis, `drawFittedText` squeeze-then-min-scale,
  AA lines, dashed/vertical lines, clip and save/restore).
- `ui/fw/StbTruetype.cpp` (4 lines) is a new one-TU library `gc_stb_truetype`
  linked by `gc_ui` and the spike card; the
  `#define STB_TRUETYPE_IMPLEMENTATION` + include were removed from
  `SpikeCard.cpp` (one file beyond D45-a; ledgered in `deferred-work.md`).
- `tests/FwTestFonts.{h,cpp}`: Windows GDI `CreateFontW` + `GetFontData`
  loader for Verdana / Verdana Bold / Lucida Console, installed through
  `Font::setSystemFontLoader`; `tests/FwCanvasTests.cpp`: 45 cases.
- Semantics pinned by the tests: 0xAARRGGBB; blend `a = (A_src * coverage) /
  255`, `c' = (c_src*a + c_dst*(255-a))/255`, `A' = a + (A_dst*(255-a))/255`;
  float-rect edges rounded half up; `drawRect` border inside the rect;
  clip is the intersection stack; `saveState`/`restoreState` carry colour,
  font and clip; `drawLine`/`drawDashedLine` anti-aliased (coverage per major
  pixel), `fillRect`/`drawRect`/`fillAll`/`drawVerticalLine` crisp; text
  `pixelHeight = max(1, round(height*scale))`; `getStringWidthInt = ceil`;
  ellipsis = longest whole-character prefix plus `...`; squeeze resamples the
  cached coverage in x only (no re-rasterisation).
- Deviations ledgered in `deferred-work.md`: `StbTruetype.cpp` /
  `gc_stb_truetype`; `SpikeCanvas` stays with the spike card until stories
  48/49; `drawFittedText` clamps `maximumNumberOfLines` to 1 (no wrapping);
  kerning from the font's kern table only (Android Roboto has none); Android
  sans-bold resolves to the regular instance of the variable Roboto file (no
  synthetic embolden); `Graphics::setScaleFactor`/`setOrigin` are provided for
  story 46's `Root` and unit-tested (scale 2 case included); `Root`'s
  three-face loop is rewired to `Font::loadSystemFonts()` in story 46;
  `FontFileLoader` carries a descriptor out-param (matching
  `Root::Backend::systemFont`) so `loadReport()` can name the source.
- User-facing impact: none (no `ui/*.h|cpp` change, no manual change;
  `[no-manual]`).

## Review Triage Log

- (none yet)

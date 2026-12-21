---
title: 'Story 23 - User manual'
type: 'feature'
created: '2026-12-21'
status: 'done'
route: 'dispatch'
baseline_commit: a770a1b59fab33d7bed34b50212caeddf4a30720
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

# Story 23 - User manual

## Intent (frozen)

As the owner, I want a user manual covering every deployed v1 feature, available
both as part of the release and inside each client (Windows and Fold7), so that
the app can be used without re-deriving the controls from the source.

Owner request 2026-12-21. Post-v1; it does not gate any v1 acceptance result.
Blueprint: `_bmad-output/implementation-artifacts/user-manual-blueprint.md`.

## Decisions (frozen)

- **D1 Overlay, not a tab.** The manual is a full-pane overlay owned by the
  shared `MainView` (`ui/ManualPane.{h,cpp}`), not an eighth tab (ui-framework
  section 1: seven fixed tabs). It covers the pane, the transport strip and the
  tab bar while open, never the Bluetooth playback-only warning band, issues no
  command, and touches no engine, doc, container or undo state. `MainView::Listener`
  is unchanged; neither shell needs an edit. `CLOSE` is the only dismissal.
- **D2 Entry cell.** A `?` cell (idle token, 48 x 44) in the Library pane's
  52 px top band, immediately left of `RESET`; the search band narrows by a
  further 56 px (still 123 px at a 355 px window, above the existing 120 px pin).
  No new row; nothing scrolls horizontally at 355/401/748 px.
- **D3 One authored source, generated at build time.** The master is
  `docs/manual/GridController-User-Manual.md` (strict markdown subset, ASCII
  only, 15 chapters). `scripts/generate_manual.py` (Python 3 stdlib) validates
  it and generates the compiled content (`ManualContent.cpp` in the build tree,
  embedded in `gc_ui`, so both shells show identical text with no asset/SAF
  plumbing) and a standalone self-contained HTML page for `dist/`. The CMake
  hook lives once in `ui/CMakeLists.txt` (both entry points include `ui/`).
  Validation: ASCII, chapter numbering 1..N, every section has blocks, every
  tab name is a chapter title word, every `**NAME**` control label appears
  inside a quoted string literal in `ui/*.h` or `ui/*.cpp` (or an allow-listed
  run-time prefix), balanced markers. The `manual_source_check` ctest
  byte-compares the built content against a fresh generation.
- **D4 Contents list, not a chip row.** At cover width a chip row cannot hold
  12+ chapters at 44 dp; the manual opens on a full-width 44 dp contents list
  and each chapter has a `CONTENTS` cell back. Reading body: vertical-only
  scroll (44 px scrollbar), wrapped to `W - 44 - 16`, tokens only.
- **D5 Release v1.0.1.** CMake `VERSION 1.0.1`; Android `versionName 1.0.1` /
  `versionCode 3`; the manual HTML staged into `dist/` (versioned + stable copy)
  and `SHA256SUMS.txt` refreshed (`scripts/stage-manual.ps1`); README updated.
  The manual header shows the version from `PROJECT_VERSION` (the Android entry
  point now declares `VERSION` too).

## I/O matrix

| Input state | Action | Expected |
|---|---|---|
| Library tab, no overlay | Tap the `?` cell | The manual overlay opens on the contents list; no engine/doc callback. |
| Manual contents | Tap a chapter row | That chapter opens, scrolled to the top. |
| Manual chapter | Tap CONTENTS | Back to the contents list at the top. |
| Manual open | Tap CLOSE | Overlay closes; the underlying tab is unchanged. |
| Manual open, playback running | Read, scroll | Playback continues; no input reaches the pane/transport/tabs beneath. |
| Manual open, Bluetooth playback-only | Read | The warning band stays visible above the transport; the overlay stops above it. |
| Manual open, Q/tempo drawer open | Open the manual | The drawer closes (one overlay at a time). |
| Manual open, window resize / fold | Resize | Overlay follows the app bounds; open chapter kept. |
| Manual open, contents scrolled | Drag / wheel | Vertical scroll only; clamped; no horizontal extent. |

## Code map

- `docs/manual/GridController-User-Manual.md` - the master content.
- `scripts/generate_manual.py` - generator + validation + `--check`.
- `scripts/stage-manual.ps1` - stages the HTML into `dist/`, rewrites `SHA256SUMS.txt`.
- `ui/ManualContent.h`, `ui/ManualMarkup.cpp` - the content model and the ONE markup reader / ASCII / whole-word helpers.
- `ui/ManualPane.{h,cpp}` - the overlay component.
- `ui/LibraryPane.{h,cpp}` - `manualCell()`, `libraryManualRequested()`, search band 216, paint, hit test.
- `ui/MainView.h` - overlay hosting, open/close, mouse guard, layout, test seams.
- `ui/CMakeLists.txt` - generator hook + sources.
- `tests/ManualTests.cpp`, `tests/LibraryPaneTests.cpp`, `tests/PadGridTests.cpp`, `tests/CMakeLists.txt` - the cases and `manual_source_check`.
- `CMakeLists.txt`, `shells/android/CMakeLists.txt`, `shells/android/app/build.gradle.kts` - the 1.0.1 version bump.
- `_bmad-output/specs/spec-grid-controller/ui-framework.md` - section 3 LibraryPane bullet + section 5 checklist item 12.

## Verification

- Master validation: `scripts/generate_manual.py` passes (15 chapters, ASCII,
  coverage, every label literal in `ui/`).
- Windows gate (`build-windows.bat test`, `CMAKE_BUILD_PARALLEL_LEVEL=2`):
  `gc_core_tests` 362 cases / 556,611 assertions (unchanged; no core change,
  golden `affb3e0eddf2a747` + both export goldens unchanged); `gc_ui_tests`
  162 cases / 6,901 assertions (14 new story-23 cases in `tests/ManualTests.cpp`,
  `tests/LibraryPaneTests.cpp` and `tests/PadGridTests.cpp`);
  `manual_source_check` passed; `ctest` 3/3.
- Review catch fixed: the overlay's first bounds trimmed only the 26 px warning
  height from the bottom of the app area, which still covered the Bluetooth
  warning band (the band sits above the transport strip). `layoutPanes()` now
  ends the overlay at `warningBounds().getY()` (appBounds minus tab bar,
  transport strip and warning band); `MainView::mouseDown` keeps the strip and
  tabs visible below the band inert while the manual is open. Pinned by the
  story-23 warning-band case.
- Android: `build-fold7.bat` assembleDebug green with the generator hook active
  (generated content carries version 1.0.1).
- QA pass (2026-12-21) confirmed D1-D5 in code and spot-checked the manual
  against the paint/gesture code; its findings were fixed the same session:
  three manual statements corrected (Perform bank labels `Bank 0`..`Bank 7` vs
  Steps `B0`..`B7`; clip-editor LEN is a single drag cell; the arrangement
  playback paragraph reworded) and the generator's `**NAME**` check tightened
  from loose single-letter prefixes to exact runtime-label patterns plus
  word-bounded literal matches (dead generator code removed). Gate re-run green
  after the fixes. Ledgered: the `?`-tap-through-to-open-at-355 px single-case
  pin (open/close and geometry are covered separately), and ui-framework
  section 5 item 12 stays unchecked until the owner accepts the overlay on the
  cover.
- Owner legs (device): open the manual from Library on the Fold7 cover, read
  three chapters, scroll, return with CONTENTS, close with CLOSE, confirm the
  tab underneath did not change; the same on the Windows client.

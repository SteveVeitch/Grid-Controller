---
title: 'Story 9a — Steps beat header and grid zoom'
type: 'feature'
created: '2026-12-09'
status: 'done'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
---

# Story 9a — Steps beat header and grid zoom

## Intent (frozen)

As the owner, I want beat numbers across the top of the Steps tab and a pinch-to-zoom
step grid, so that I can tell exactly which beat I am programming and place steps
precisely — including when the pattern length grows toward 64 sixteenths.

Two owner requests (2026-12-09):

1. Beat numbers across the top of the Steps pane; the current grid gives no
   beat/bar orientation.
2. Pinch-to-zoom of the step grid for easy beat placement, particularly as beats
   per lane increase later.

A third request — predefined d&b / house / hardstyle patterns — is deliberately
NOT part of this story; it is parked as story 20 (backlog).

## Decisions (frozen)

- **D1 — the header is data display, not a control.** A 24 px band between the
  record/quantise row and the grid. One label per BEAT GROUP (up to four 16th
  columns), showing the absolute beat number (`col / kSixteenthsPerBeat + 1`).
  Bar starts (`col % 16 == 0`) use the bright text token and gain a 1 px vertical
  separator through header, grid and lane. The name gutter of the header shows
  the EFFECTIVE zoom (`x1.0`, `x2.3`, ...). No tap control lives in the header.
- **D2 — the default zoom still fits every column.** At zoom 1 every column from
  1..64 fits the 401 px cover. CAP-14's "no horizontal scrolling" is therefore
  unchanged; panning happens only inside the grid's own bounds after the owner
  opts in (ui-framework §5 amendment, 2026-12-09).
- **D3 — zoom and window are UI-transient.** `zoom` and `firstCol` are never
  persisted, never commands, never engine state (AD-24). A pan or pinch is not
  undoable and creates no history entry.
- **D4 — the zoom ceiling is a UI rule.** The zoomed column width is capped at 72 px
  (`Geometry::maxColWidth`); there is no zoom-out past fit, so pinch-out returns
  to the all-columns view. The effective zoom (integer column width / fit width)
  is what is displayed and exposed, never the raw float.
- **D5 — the playhead follows the feed, not a UI clock.** On a zoomed grid while
  playing, a telemetry playhead leaving the window scrolls it minimally into view
  (AD-4). An armed owner pan is never overridden; a stopped transport does not
  scroll itself.
- **D6 — bounded hit-testing.** Only the visible column window is hit-tested and
  painted (an off-window column's rect can overlap the row-label gutter).
- **D7 — an empty-slot tap commits on release.** A press stores a pending tap; a
  pointer move beyond 10 px cancels it; `mouseMagnify` always cancels it; the
  release inside the slop fires the one `cellTapped`. This keeps a pinch whose
  first finger lands on the grid from programming a step. Programmed-slot
  selection still happens on press.

## Boundaries

- No new pane, tab, colour, container field, command or engine state.
- No change to the scheduler's sixteenth math or the golden `affb3e0eddf2a747`.
- The 44 dp rule holds for every existing control; the 24 px header is a declared
  data-display exception with a secondary pan gesture (ui-framework §5 item 10).
- Both shells are unchanged: `setPattern`'s signature is stable and neither shell
  reads Sequencer geometry.

## Edge-case matrix

| Case | Expected |
|---|---|
| length 1 | One beat group labelled `1`; no zoom-in past fit (fit column fills the pane). |
| length 2, 5, 7 | Last beat group clipped at the pattern length; label stays inside the grid. |
| length 64 at 401 px | 16 beat groups; 5 px fit columns; labels legible; every group inside the pane. |
| pinch at fit | Anchors the column under the pinch; window clamps to the grid. |
| pinch out | Returns to `x1.0` with `firstCol == 0`. |
| pinch during a value drag | Ignored; the armed drag is untouched. |
| header drag at fit | Inert (nothing to pan). |
| header drag zoomed | Whole-column pan, clamped; no listener call, no history entry. |
| wheel at fit | No horizontal pan; the note axis keeps its vertical wheel. |
| wheel zoomed | `deltaX` or Shift+`deltaY` pans; fractional deltas accumulate. |
| playhead leaves the window while playing | Minimal scroll to keep it visible. |
| playhead feed while stopped | No scroll. |
| length change mid-zoom | `setPattern` re-clamps zoom/window. |
| resize mid-zoom | `resized` re-clamps zoom/window. |
| note strip on a melodic row | Off-window records are skipped and not hit-tested. |

## Code map

- `core/Constants.h` — `kSixteenthsPerBeat = 4` + the one-bar static_assert.
- `ui/Sequencer.h` — `Drag::pan`; `Geometry` (beat band, column window, zoom math,
  beat/bar helpers, bounds); the zoom hooks (`zoomFactor`, `firstVisibleColumn`,
  `visibleColumns`, `setZoomFactor`, `panColumns`, `mouseMagnify`); the playhead
  follow-scroll in `setPlayhead`; the zoom/pan UI-transient state.
- `ui/Sequencer.cpp` — `recomputeGeometry`, `applyZoomAt`, header paint + labels +
  readout, clipped grid/lane paint, bar separators, visible-column hit-testing,
  pan drag, wheel pan, magnify, playhead tick/visibility.
- `tests/SequencerTests.cpp` — the geometry pin + ten story-9a cases.
- Docs — memlog entry 112; ui-framework §1/§3/§5; sprint/epic/HANDOFF/stories.

## Tasks

1. Add `kSixteenthsPerBeat` and the static_assert.
2. Extend `Geometry` with the beat band, zoom/window fields and the ONE column
   math; keep `compute(width, height, length)` call sites compiling via defaults.
3. Implement the header paint (labels, bar starts, separator, zoom readout).
4. Implement pinch zoom (focal anchoring), header-drag pan, wheel/Shift pan, and
   the playhead follow-scroll.
5. Bound painting and hit-testing to the visible window; clip the grid, lane and
   header.
6. Update the existing geometry pin and add the ten headless cases.
7. Record the owner decision in the memlog and amend ui-framework §1/§3/§5.

## Acceptance criteria

1. On a 401 px cover pane at every pattern length 1..64, the beat header shows the
   correct absolute beat numbers, bar starts are emphasised, and every label,
   column and interactive row stays inside the pane at the default zoom.
2. A pinch on the step grid zooms with the focal column held under the focal
   point; pinch-out returns to the all-columns fit; the zoomed column width never
   exceeds 72 px.
3. A header drag or a horizontal / Shift wheel pans a zoomed grid through whole
   columns, clamped to the pattern, with no listener call and no undo entry.
4. Off-window columns are neither painted nor hit-tested; a tap on the row-label
   gutter or a scrolled-out column programs nothing.
5. While playing on a zoomed grid the playhead stays visible; while stopped it
   does not move the window; an armed pan is never overridden.
6. A length change or a resize re-clamps the zoom and window.
7. An empty-slot tap programs exactly one step on RELEASE; a pinch or a drag
   starting on that cell programs nothing.
8. `build-windows.bat test` is green with the golden unchanged; `gc_core_tests`
   299 cases, `gc_ui_tests` 116 cases (11 new).

## Implementation notes

- `Geometry::compute` gained two defaulted arguments (`zoomIn`, `firstColIn`), so
  every existing call site and test compiles unchanged.
- The column width is `lround(fitColW * zoom)`, clamped to
  `max(fitColW, 72)`; a length-1 pattern keeps `effectiveZoom == 1` because the
  ceiling never drops below the fit width.
- Anchoring uses `newFirst = ceil(focalCol - (focalX - gridLeft) / newColWidth)`
  so the column under the pinch is identical before and after (no +/-1 drift).
- The header label cell spans a beat group but is clipped into the grid width,
  so a partially scrolled group keeps a readable number.
- The header's own band is outside the grid/lane clip; the grid, lane and bar
  separators share `columnsBounds()` clipping.
- The note strip keeps its vertical clip and now also skips off-window steps.
- Empty-slot taps moved from press to release (`PendingTap`, 10 px slop); a
  magnify cancels the pending tap unconditionally, so a pinch that starts on the
  grid never programs a step.

## Verification

- Gate (2026-12-09): `build-windows.bat test` with
  `CMAKE_BUILD_PARALLEL_LEVEL=2` (this machine's MSVC intermittently crashes under
  high parallelism) — `gc_core_tests` 299 cases / 264,197 assertions;
  `gc_ui_tests` 116 cases / 4,520 assertions; golden `affb3e0eddf2a747`
  unchanged. The final run is after the empty-slot tap moved to release, so the
  pinch-cancellation case is included.
- Windows smoke: `grid-controller-windows.exe` exit 0.
- Android: `build-fold7.bat assembleDebug` green (no Java/JNI change).
- Owner device legs (hands-checks W118-W121 + W129-W130 / F135-F138 + F146):
  header labels at 16 and 64 steps on the cover; pinch by touch (focal anchoring,
  pinch-out, no zoom-out past fit); a pinch starting on an empty cell programs
  nothing; header drag pans with no undo entry; the zoomed playhead follows; the
  note axis still scrolls vertically; the editor row remains reachable on the
  cover and at 355/401 px.

## Addendum - pinch root cause and bridge (2026-12-25)

The owner report on the sample editor pinch (F166) exposed a JUCE 9.0.6 Android
gap that also affected this story's Steps pinch: JUCE's Android peer never calls
`ComponentPeer::handleMagnifyGesture` (only the Windows/macOS peers do), so
`Sequencer::mouseMagnify` could not fire from a touch pinch on the Fold7. Fix
(shell + shared ui/): `MainActivity` runs a `ScaleGestureDetector` over every
window touch and forwards the incremental scale + focal point over JNI
(`onPinchGesture` -> `PadSession::onPinchGesture` -> `peer->handleMagnifyGesture`,
the same peer path Windows uses); `ui/MultiTouchGuard.h` keeps the raw two-finger
pointer stream from committing a tap/drag (Sequencer and SampleEditor). Verified
on the Fold7 with a temporary UiAutomation two-finger injector (uninstalled
afterwards) on bank B2: pinch-out x1.7 -> x1.0, pinch-in x1.0 -> x1.7 (the
ceiling at length 16 = 72 px column), no step programmed. **Owner re-confirmed
F135/F136 by touch on the pinch-bridge build 2026-12-25 (unfolded and cover:
"pinch to zoom works fine on both").** The focal anchoring and zoom clamp code
paths are unchanged.

---
title: 'Story 17 — Fold lifecycle'
type: 'feature'
created: '2026-12-03'
status: 'done'
route: 'dispatch'
baseline_commit: 92e02865d401af9ff8d8440fdf26001506756c83
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** CAP-14 unimplemented: full workflow must work on the 6.5" cover screen with denser layout unfolded, and playback/UI state must survive the fold transition. JUCE's window does not follow the fold to the cover display (shell display-move work required); locked-screen playback needs the AD-25 foreground service. Share-sheet receive was re-targeted here from story 6 by owner decision. Cover-screen geometry items deferred from earlier stories (DG1) must be settled.

**Approach:** Shell display-move work so the window follows the fold; AD-25 foreground service for locked-screen playback; share-sheet receive (SAF/file) into the library; settle DG1 geometry (Steps grid cell sizing, mixer geometry, region overview) on the cover screen.

## Decisions

- **D1 Display-move.** Shell handles display changes when folding; no Activity recreation.
- **D2 Foreground service.** AD-25 keeps playback alive on lock.
- **D3 Share-sheet receive.** Re-targeted from story 6; lands imported content into the library.
- **D4 DG1 geometry.** Steps grid, mixer, region overview sized for the 6.5" cover.

## Boundaries & Constraints

**Always:** AD-2, AD-24, AD-25; ui-framework §5 (≥ 44 dp, no horizontal scroll on cover).
**Never:** No changes to the golden scenario or voice budget.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Fold transition | Unfolded → cover | UI state preserved; playback uninterrupted | Refuse naming reason |
| Locked playback | Screen lock | Playback continues via foreground service | Service failure stops visibly |
| Share-sheet | External file share | Imported into library | Refusal named |
| Cover geometry | 6.5" cover | All controls ≥ 44 dp, no horizontal scroll | - |

## Code Map

- `shells/android/MainActivity.java` + display-move glue
- `shells/android/` foreground service (AD-25)
- `shells/android/SafReadAdapter` — share-sheet path
- `ui/Steps`, `ui/Mixer`, `ui/ArrangeTimeline` — DG1 geometry

## Tasks & Acceptance

**Execution:**
- [x] Display-move handling
- [x] AD-25 foreground service
- [x] Share-sheet receive
- [x] DG1 geometry settle

**Acceptance Criteria:**
- Given a fold transition, playback and UI state are uninterrupted.
- Given screen lock, playback continues via the foreground service.
- Given a shared file, it lands in the library.
- Given the 6.5" cover, all controls ≥ 44 dp with no horizontal scroll (DG1 items settled).

</frozen-after-approval>

## Implementation Notes

Implemented 2026-12-03 (status done; the Fold7 legs F107-F114 and F134 were recorded P on 2026-12-10).

**D1 display move (shell).** `MainActivity` registers a `DisplayManager.DisplayListener` and also signals from `onConfigurationChanged`; both call `signalDisplayChange(reason)`, which logs the activity/decor display ids, current window metrics and density, then calls the native `onDisplayChanged(displayId, widthPx, heightPx, density)`. The C++ bridge coalesces signals with a 150 ms single-shot `DisplaySettleTimer` and `PadSession::reattachToCurrentDisplay()` re-creates JUCE's heavyweight window (`removeFromDesktop()` → `addToDesktop(peer->getStyleFlags())` → `setFullScreen(true)` → `setVisible(true)`) so it resolves the current Activity's `WindowManager`. The engine/transport/selection are untouched — the Activity is never recreated (AD-2). Diagnostics for the R2 risk (the Activity itself may not follow the fold): JUCE's primary display bounds/scale are logged before and after, and the Activity/decor display ids are logged on every signal.

**D2 foreground service + AD-25 focus.** New `PlaybackService` (mediaPlayback foreground service, low-importance channel, system media icon, content intent to `MainActivity`, `START_NOT_STICKY`); permissions `FOREGROUND_SERVICE` + `FOREGROUND_SERVICE_MEDIA_PLAYBACK`; `POST_NOTIFICATIONS` deliberately not requested (the service still runs; decision recorded in the memlog). The 10 Hz tick calls `PadSession::updatePlaybackForegroundState(hasRt && rt.playing)` — telemetry, never a commanded overlay. Rising edge: start the service + request audio focus; falling edge: stop both. `MainActivity` requests `AUDIOFOCUS_GAIN` (USAGE_MEDIA/MUSIC, pause-when-ducked false); `AUDIOFOCUS_LOSS` and `LOSS_TRANSIENT` call native `onAudioFocusLost(kind)` → `engine->transportStop()` (the same path as the Stop button, so a take commits and position is preserved); `LOSS_TRANSIENT_CAN_DUCK` is ignored; a gain never auto-resumes. A denied focus request is treated as a loss.

**D3 share-sheet.** Manifest intent filters for `ACTION_SEND`, `ACTION_SEND_MULTIPLE`, `ACTION_VIEW` (audio/*, zip/x-zip-compressed/octet-stream; content/file schemes). `MainActivity.handleShareIntent` collects `data` + `ClipData` URIs, takes a persistable read grant when offered, resolves display names, and calls native `onSharedReceived(uris, names)`. Cold launches (the Activity's `onCreate` runs before JUCE's `initialise`) queue in C++ and are delivered after `PadSession::setup`; warm shares go through `onNewIntent` (`singleTask`). The URIs reuse `beginImport` → `SafReadAdapter` → the ONE importer (AD-9); `beginImport` now returns `bool`, so a busy importer refuses visibly instead of silently dropping the share. A successful start switches to the Library tab.

**D4 DG1 geometry (shared `ui/` tree, AD-1).**
- *Density*: `MainView` derives compact/expanded from the pane width (`Mixer::Geometry::expandedMinWidth` = 1160). The 6.5" cover (~355–411 logical px) and the unfolded Fold7 (~748) are compact; Windows `--ui` (1180) is expanded. This supersedes ui-framework §3's "strips on unfolded" wording at 748 px because expanded strips need 18 × 64 = 1152 px and §1/§5 forbid horizontal scroll and < 44 dp controls (memlog decision).
- *Mixer*: compact rows are now three 44 dp lines — line 1 remove/name/mute/solo/route, line 2 level/pan/sends A–D, line 3 the four insert type cells — width-aware and fully inside the pane (the old single-line row needed 1152 px and clipped everything past the sends). The Mix pane is hosted in a vertical-only `juce::Viewport` (44 px bar; drag-to-scroll off; horizontal scrolling impossible because the Mixer's width is the viewport's visible width — the geometry never floors that width, so the 44 px scrollbar at 355 px still leaves every cell inside the visible area; QA's low-end concern is pinned by the 355 px / 8-track MainView case). A compact **insert card** (track/slot steppers, type cycle, four parameter cells reusing the expanded strip's preview/commit path) makes insert parameter editing reachable on the cover. The expanded routing cell moved to the strip's lower right (it used to sit at x ≈ 9872 of a 10000 px strip — off-screen even on Windows).
- *Arrange*: the 256-bar overview keeps the fit-all scale. `Geometry::hitRect` widens a 1 px span/region to ≥ 44 px for SELECTION (clamped to the lane body); the remove zone and resize edge are only offered when the raw block is ≥ 44 px wide. The `RegionCard` gained a START (BAR) ±1 stepper (new 48 dp row; card height 384) and a CLOSE cell. A new `SpanCard` (3 × 48 dp: REMOVE/CLOSE, START ±1, LENGTH ±1) makes tiny clip spans movable/resizable by touch; the pane owns a UI-transient span selection that follows its feed row (drag/card moves re-seed it; a removed span clears and closes the card).
- *Steps*: no geometry change — the 16 (and 64) columns already fit at 401 px; the interactive fixed rows keep 44 dp, and the grid cells are data-display (a 16-column grid cannot also be 44 dp wide in ~400 px without horizontal scrolling; the 44 dp step editor corrects a mis-tap). Pinned by a new test.
- *Export/region cards*: pinned inside 401 × 667; no change needed beyond the region card's extra row.

**Tests (headless, `ui/`-only).** +10 cases in `gc_ui_tests`: Mixer compact fit at 401/355, expanded routing visibility, the compact insert card's selection/type/param gestures, density switching; MainView cover density + tab/transport fit + the Mix viewport's no-horizontal-scroll rule at 355/409/411/748 px with EIGHT tracks (the visible 44 px scrollbar is subtracted, every cell is asserted inside the visible width), and the fold reflow preserving the tab/density; Sequencer cover fit at length 16/64; Arrange 1-bar span selection + SpanCard move/resize/remove, 1-bar region selection + START stepper, and all three cards' 44 dp fit at 401 × 667. QA round fixes: the Mixer width is no longer floored above the viewport's visible width; a busy share now pushes its refusal to the Library card (not logcat only); the span selection follows a moved span only when the clip has exactly one span (no silent sibling re-target); the frozen block is closed. No `core/` changes; the golden `affb3e0eddf2a747` is untouched.

**Known limitations / deferred.** (1) A shared archive whose SAF URI hides the `.xpa` suffix may be treated as a loose document and refused at the audio stage; the URI suffix is the detection (display names are passed through but not yet used for archive detection) — logged in `deferred-work.md`. (2) No automated test target compiles the Java shell or the JNI bridges; `gradlew assembleDebug`/`assembleRelease` compile them and the device legs verify behaviour (the standing shell-harness class). (3) The display-move's R2 outcome (whether the Activity follows the fold) is decided by the Fold7 logcat; the shell logs every id.

**Android safe-area inset (2026-12-05, owner report from the Fold7).** The One UI navigation bar / unfolded taskbar overlays an edge-to-edge window and covered the seven-tab bar, making the tabs untappable. The OS cannot be drawn under or above, so the app reserves the inset: `MainActivity` reads the root-window bottom inset (`getInsetsIgnoringVisibility(navigationBars)`, 126 px = 48 dp on the unfolded display — `WindowMetrics.getInsets(systemBars)` reports 0 there), reports it over the new JNI `onSafeAreaInsetsChanged(bottomPx, density)` at resume and at a 2 Hz foreground poll (the taskbar can show/hide without a configuration change), and the C++ bridge queues it for a session that does not exist yet. The shared `MainView` gained `setSafeAreaBottom(logicalPx)`: every strip/tab/pane lays out inside `appBounds()` (the component minus the inset), so the transport row, both drawers, the warning band and the seven tabs all sit above the system UI at 44 dp. Windows passes 0 (no change). Recorded as ui-framework §5 checklist item 9 and memlog 111.

## Verification

- `build-windows.bat test` — **green 2026-12-03**: `gc_core_tests` 278 cases / 220,153 assertions; `gc_ui_tests` 87 cases / 1,724 assertions (10 new story-17 cases; the 8-track cover loops drive the assertion count); golden `affb3e0eddf2a747` unchanged (no core changes).
- `build\shells\windows\grid-controller-windows.exe` (default smoke) — **exit 0** (all pre-existing legs; the UI is not touched by the smoke).
- `build-fold7.bat` (debug) and `build-fold7.bat release` — **BUILD SUCCESSFUL** 2026-12-03 (Java + CMake, arm64-v8a).
- Owner device legs (recorded P 2026-12-10 as rows F107-F114 and F134; the ARM64 `engine_tests` re-run passed 21 legs / 0 failed): `build-fold7.bat install`; fold/unfold during playback (log one `display settle: window re-attached`, continuous audio, no Activity recreation); lock the screen during playback (service keeps it alive; the notification shows); start a call / lose focus (transport stops, position preserved, no auto-resume); share a WAV and an `.xpa` from another app, cold and warm; touch every pane on the cover (Mix rows + insert card, Arrange tiny span/region cards, Steps editor); push/run `/data/local/tmp/engine_tests` (the ARM64 golden must still read `affb3e0eddf2a747`).
- Story-2 residual settled by design here: locked playback no longer depends on the cached process surviving — the foreground service pins it; the physical-fold window-follow is attempted with logged evidence (R2).

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 17.
- 2026-12-03: DG1's width-derived density, the compact insert card, the span card/START steppers and the Steps grid's data-display exception are recorded in the memlog as story-17 decisions; the ui-framework §3 "strips on unfolded" wording is superseded at 748 px by the no-horizontal-scroll/44 dp rules (memlog 106).

## Review Triage Log

(none yet)

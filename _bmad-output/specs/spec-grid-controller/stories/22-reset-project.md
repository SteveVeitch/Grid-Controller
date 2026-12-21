---
title: 'Story 22 - Reset project'
type: 'feature'
created: '2026-12-15'
status: 'done'
route: 'dispatch'
baseline_commit: 0000000000000000000000000000000000000000
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

# Story 22 - Reset project

## Intent (frozen)

As the owner, I want a RESET PROJECT control so that I can start from scratch with a
brand-new empty project without losing my sample library.

Owner request 2026-12-15: "I need a reset project button, so that I can start from
scratch - please add this." Post-v1; it does not gate any v1 acceptance result.

## Decisions (frozen)

- **D1 Control.** A `RESET` cell in the Library pane's 52 px top band, immediately
  left of `IMPORT` (72 x 44 after the insets; the search field's band narrows by 160
  px). No new tab or row; nothing scrolls horizontally at 355/401/748 px. Danger
  token (`#ff6f61`) on the idle cell and the confirm cell.
- **D2 Confirmation.** A tap opens an in-pane confirmation overlay (static text, no
  shell round trip) naming what it clears (pads, patterns, tracks, clips,
  arrangement, regions, mixer settings, undo history; cannot be undone) and what it
  keeps (the sample library: samples, names and tags). CANCEL (or any tap outside the
  two cells) is inert; only an explicit RESET reaches the shell. The confirm cell is
  bottom-left, far from the top-right invoking cell.
- **D3 What reset does.** A fresh default project: the doc is replaced with its
  default state; the bounded undo/redo history is cleared; the fresh project is
  written to the project file IMMEDIATELY (so the superseded autosave is removed and
  a relaunch cannot restore the old project); the engine-only state is cleared (pad
  mutes, mute groups, held pads, record arm, note repeat, track mute/solo, clip
  states, arrangement playback, armed captures, live previews); the transport stops
  at bar 0; all active voices are cut and pending hits/open press pairs drop at the
  next RT buffer. The sample library (index, blobs, names, tags), `playbackOnly`, the
  mic-capture request and the metronome target are untouched. Not undoable.
- **D4 Mechanism.** ONE engine target-state command `Engine::resetProject()`
  (`CommandKind::projectReset`) applied on the engine thread (AD-3), calling the new
  `ProjectController::resetToNewProject()`. The controller writes the fresh project
  BEFORE mutating memory (a failed write leaves the old project + autosave intact);
  the engine invalidates the revision notice (the revision lands at 0) and bumps a
  monotonic `resetGeneration` in engine telemetry so both shells re-seed every mirror
  (the doc-revision re-sync can miss a 0 -> 0 landing).

## I/O matrix

| Input state | Action | Expected |
|---|---|---|
| Any project | Tap RESET | In-pane confirmation opens; nothing is issued. |
| Confirmation open | Tap CANCEL / outside | Overlay closes; no command, no change. |
| Confirmation open | Tap RESET | ONE reset command; fresh default doc on disk and in memory; undo depth 0; result card `Project reset - sample library kept`. |
| Playing with voices / muted pads / armed record | Confirm reset | Transport stopped at bar 0; voices cut at the next buffer; mute/record/repeat/clip state cleared. |
| Read-only project (lock held elsewhere) | Confirm reset | Refused visibly naming read-only; nothing changes. |
| Write failure | Confirm reset | Refused; the old project file and autosave stand; in-memory doc and history unchanged. |
| Reset, then relaunch | Relaunch | Opens the fresh empty project (never the replaced one). |
| Library index / blobs / tags | Reset | Untouched. |
| Reset mid-export / mid-import / open mic take | Confirm reset | Export cancelled, pack import aborted+joined, mic take committed into the kept library; then reset. |

## Code map

- `core/project/ProjectController.{h,cpp}` — `resetToNewProject()`.
- `core/engine/EngineCommands.h` — `CommandKind::projectReset`.
- `core/engine/EngineSnapshot.h` — `voiceCutSeq`; `core/engine/Telemetry.h` —
  `EngineTelemetryFrame::resetGeneration`.
- `core/engine/VoicePool.{h,cpp}` — `cutAll()`.
- `core/engine/Engine.{h,cpp}` — `resetProject()`, `applyProjectReset()`, the RT
  voice-cut block, the reset generation publish and the forced revision notice.
- `ui/LibraryPane.{h,cpp}` — `resetCell()`, `Overlay::resetConfirm`, the confirm
  paint, `Listener::libraryResetConfirmed/Cancelled`, the copy accessors.
- `ui/MainView.h` — listener defaults + verbatim routing.
- `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp` —
  `libraryResetConfirmed()`, the reset-generation tick re-seed, the result card.

## Verification (2026-12-15)

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` (MSVC ICEs under high
  parallelism on this machine): `gc_core_tests` **348 cases / 555,441 assertions**,
  `gc_ui_tests` **145 cases / 5,344 assertions**; deterministic golden
  `affb3e0eddf2a747` unchanged; new story-22 cases in `tests/ProjectTests.cpp`
  (two), `tests/EngineTests.cpp` (three), `tests/LibraryPaneTests.cpp` (three) and
  `tests/PadGridTests.cpp` (one routing case).
- `build-fold7.bat install` green (debug APK installed and launched).
- Owner legs: **CONFIRMED 2026-12-15 by the owner on both Windows and the Fold7**
  ("all looks good on both windows and fold7") — the RESET cell on the cover by
  touch, confirm/cancel, the fresh project after reset, relaunch stays empty,
  library intact.

### Addendum - A2/A5 hardening (epic-1 retro F1/F3/F4, 2026-12-21)

- **Ordering (A2):** `Engine::applyProjectReset` calls `ProjectController::resetToNewProject()` first. The engine's take/capture/session-hold clears run only after it succeeds, so a refused reset changes nothing.
- **Two-phase on-disk reset (A5/F4):** stage the fresh project to the temp file, check and remove the superseded autosave (failure = refusal, nothing changed on disk), then commit the staged temp over the project. A commit failure after the autosave removal is a refusal; the previous doc is re-autosaved at the next tick (`autosavePending_`).
- **Serialisation (A5/F3):** `ProjectController::serializationMutex_` guards `tick()`, `save()`, `resetToNewProject()` and `close()`. The engine-thread undo-stack push race is a separate open ledger item.
## Addendum - epic-1 retro A3 (F2): reset verdict in both shells (2026-12-21)

The reset handler no longer reports success on queue-accept. It samples the engine's `resetGeneration` and refusal-stamp watermarks before `engine->resetProject()`, and shows a neutral "awaiting the engine verdict" card. A per-tick `serviceResetVerdict` (both shells, same body) confirms on a resetGeneration move, refuses on a newer engine `commandRefused` stamp (the shell's commanded record-arm/note-repeat overlays are restored from the engine frame), and times out after 30 ticks with a logged warning. Reset cards route through the shared `pushImportFeedToPane` feed (`makeResetFeed`, titled "PROJECT RESET:" / "RESET REFUSED:"). The engine's refusal reason travels in the refusal detail (truncated to the 64-byte detail buffer; the card shows the head). Shell glue has no headless harness; the engine refusal path is pinned in `tests/EngineTests.cpp`. Residual: not run on Fold7 here.

---
title: 'Story 48 - Windows shell host, pickers and the confirm card'
type: 'refactor'
created: '2026-12-25'
status: 'backlog'
route: 'dispatch'
baseline_commit: e944b89
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-3-blueprint.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/docs/manual/README.md'
---

# Story 48 - Windows shell host, pickers and the confirm card

## Intent (frozen)

As the owner, I want the Windows test bed to run the shared UI on its own
Win32 host with the same file pickers and the same remove-track
confirmation, so the Windows build needs no toolkit.

Epic 3 phase P4 (blueprint section 1.5). Depends on story 47. `[no-manual]`.

## Decisions (frozen)

- **D48-a:** `shells/windows/Win32Host.cpp` (from the story-41 spike) is
  the window: per-monitor-DPI aware, a native title bar `Grid Controller`,
  centred at 1180 x 900, resizable; the message loop replaces the old
  dispatch loop; close stops it and the session tears down in the same
  order as today (timers, window, stream, engine).
- **D48-b:** pickers through COM: `IFileOpenDialog` for the pack import
  (files and folders, multiple), `IFileOpenDialog` with `FOS_PICKFOLDERS`
  for the stems' folder and `IFileSaveDialog` (overwrite prompt) for the
  mix export and the pattern save; `IFileOpenDialog` for the pattern open
  (filter `*.gcpat;*.gcpat.json`). A shared `gc::ui::PlatformPickers`
  interface in `ui/` names the five pickers; the Android shell implements
  the same interface in story 49.
- **D48-c:** the remove-track confirmation becomes `ui/ConfirmCard.{h,cpp}`
  (blueprint 1.5): same title, same message, `Cancel` and `Remove`; the
  shared body lives in `ui/ShellOrchestration`.
- **D48-d:** `PlainFsAdapter` moves from the old `File` API to
  `std::filesystem`; the port contract (exclusive-create lock, rename
  atomicity, flush status, remove) is unchanged and stays covered by the
  port tests.
- **D48-e:** mouse and `WM_POINTER` touch, `WM_CHAR` text (UTF-16 pairs
  joined), navigation keys; timers and posted work on the UI thread.

- **Q-h (answered 2026-12-25):** the remove-track confirmation stays (same wording); the manual sentence at line 254 is corrected in its own story (51) after Epic 3.

## Scope (file by file)

- New `shells/windows/Win32Host.{h,cpp}`, `Win32Pickers.{h,cpp}`,
  `Win32Keyboard.cpp`; new `ui/PlatformPickers.h`; new
  `ui/ConfirmCard.{h,cpp}`.
- Edited: `shells/windows/main.cpp` - `main()` (the `--ui` branch),
  `MainWindow`, `TickTimer`, `ExportTimer`, `LatencyLegTimer`, the four
  `callAsync` sites, the four `FileChooser` sites (`:3634-3660`, `:4104-4111`,
  `:5825-5833`), the `AlertWindow` block (`:5426-5444`), the pack smoke's
  zip builder (now `gc::ZipWriter`, from story 43), `SystemStats`.
- Edited: `shells/windows/PlainFsAdapter.{h,cpp}`; `shells/windows/CMakeLists.txt`
  (no toolkit targets; `comdlg32` for the dialogs).
- Edited: `ui/ShellOrchestration.{h,cpp}` (the shared confirm body),
  `ui/MainView.{h,cpp}` (the card is a `MainView` overlay).
- `scripts/shell_twin_parity.py`: the allow-list entry text that names the
  old string type is updated; new same-signature pairs need entries.
- Tests: `tests/ShellOrchestrationTests.cpp` gains the confirm-card cases
  (cancel commits nothing; `Remove` issues one `RemoveTrackCommand`; the
  card covers the tab bar and stops above the warning band).

## Acceptance criteria

- AC1: `rg -i juce shells/windows` is empty and the Windows executable
  links no toolkit library.
- AC2: The four pickers return the same results as before (a file list, a
  folder, a save path with its overwrite prompt).
- AC3: The remove-track card shows the same wording; cancel issues no
  command; `Remove` issues one undoable command (the headless cases).
- AC4: The port tests and `build-windows.bat test` are green (ctest 4/4,
  counts not lower); goldens unchanged.

## What is NOT touched

`core/`, the engine, the audio backends, the manual (the card's wording is
the dialog's wording; the manual's line 254 is owner call Q-h).

## Verification

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`, then
  `build-windows.bat ui` and W153.

## Risks

- Blueprint R7 (Windows coordinates), R11 (port behaviour). A failed port
  test is a stop.

## Review Triage Log

- (none yet)

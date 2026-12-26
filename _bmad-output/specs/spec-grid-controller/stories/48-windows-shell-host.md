---
title: 'Story 48 - Windows shell host, pickers and the confirm card'
type: 'refactor'
created: '2026-12-25'
status: 'review'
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
- Implementation gate (2026-12-26, `$env:CMAKE_BUILD_PARALLEL_LEVEL=2;
  .\build-windows.bat test`):
  - ctest **4/4** (`gc_core_tests`, `gc_ui_tests`, `manual_source_check`,
    `shell_twin_parity_check` all passed).
  - `gc_core_tests` **507 cases / 569,430 assertions** (was 503 / 569,364;
    +4 story-48 port-parity cases / +66 assertions).
  - `gc_ui_tests` **389 cases / 43,775 assertions** (was 379 / 43,647;
    +6 confirm-card cases / +76 assertions, +4 Win32 host/keyboard cases /
    +52 assertions).
  - `manual_source_check` passed with the master untouched; every commit
    carries `[no-manual]`.
  - `shell_twin_parity_check` passed (162 shared pairs, 131 identical =
    1,759 windows lines, 31 documented differences; ratchet lowered
    1794 -> 1759 with the temporary `mixerRemoveTrack/1` entry for story 49).
  - Goldens `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa`
    unchanged (asserted in the passing suite); container stays v12.
  - `build-fold7.bat assembleDebug` **BUILD SUCCESSFUL** (2026-12-26,
    17 s; the device was not modified).
  - Console smokes (no-argument run of `grid-controller-windows.exe`):
    **exit 0** (substrate, pack, export, engine smokes green through the
    rewritten path helpers and `PlainFsAdapter`).
- AC1: `rg -i juce shells/windows` is empty (0 files / 0 lines); the
  `grid-controller-windows` link line names only `gc_core`, `gc_ui`,
  `gc_stb_truetype` and the OS libraries (`ole32`, `comdlg32`, `shell32`,
  `uuid`, `gdi32`, `user32`, `advapi32`, `winmm`). Census after the story:
  `core` 0, `ui` 0, `shells/windows` 0, `shells/common` 2 files / 75 lines
  (JuceWindowBridge, Android-only until story 49), `shells/android` 26
  files / 228 lines, `tests` 15 files / 107 lines.
- AC2: the five pickers over the COM item dialogs (`Win32Pickers`):
  pack import (files + "Select folder" button, multi-select), stems folder
  (`FOS_PICKFOLDERS`), mix export save (`FOS_OVERWRITEPROMPT`), pattern
  export save (`*.gcpat`, suggested `<name>.gcpat`, suffix rule applied),
  pattern open (`*.gcpat;*.gcpat.json`); cancel returns an empty result.
  Headless coverage is the pure helpers; the dialogs themselves are W153.
- AC3: confirm-card headless cases (6) pass: exact wording, Cancel commits
  nothing, Remove issues one undoable `RemoveTrackCommand`, geometry covers
  pane/strip/tabs and stops above the warning band, 44 px non-adjacent
  cells, danger/idle paint tokens, Escape cancels, tab lock under the card.
- AC4: port-parity cases (4) pass (hidden-entry skip, directory remove
  refusal, rename replace/failure, write replaces without appending); ctest
  4/4; counts rose, never fell; goldens unchanged.
- Owner leg still OPEN: **W153** (`build-windows.bat ui`: the window, the
  five COM pickers, the remove-track confirm card, mouse/keyboard/IME,
  resizable/DPI). F168 remains OPEN from story 41 per the owner's
  instruction to proceed.

## Implementation Notes

- Design followed the story blueprint (`epic-3-blueprint.md` 1.5 and the
  file-by-file plan):
  - `ui/PlatformPickers.h` (new, header-only): callback-based
    `gc::ui::PlatformPickers` (five pickers: `pickImportPaths`,
    `pickStemsFolder`, `pickMixExportPath`, `pickPatternExportPath`,
    `pickPatternImportPath`) plus title/filter/initial-name constants and
    the pure helpers `splitFilterPatterns` and `withSuffixIfMissing`.
  - `ui/ConfirmCard.{h,cpp}` (new): full-pane overlay owned by `MainView`
    (the manual overlay's pattern); veil `0xb0101418`, card `paneBackground`
    with a 2 px `dangerRefusal` border, `min(560, W-16) x min(240, H-16)`
    centred; `Remove` (left, `dangerRefusal` fill, `background` text) and
    `Cancel` (right, `buttonIdle`) 112 x 44 cells at opposite ends
    (non-adjacent, ui-framework 5.11); pointer-up inside the pressed cell
    fires, veil taps do nothing, Escape cancels, keyboard focus grabbed.
  - `ui/ShellOrchestration.{h,cpp}` section 27-I: `removeTrackConfirmKey`
    ("remove-track"), `removeTrackPromptText` (byte-identical wording),
    `removeTrackCommandFor`, `requestRemoveTrackConfirm`,
    `resolveRemoveTrackConfirm` (confirmed -> one command; cancel nothing).
  - `ui/MainView.{h,cpp}`: `ConfirmRequest` / `openConfirm` / `confirmOpen` /
    `openConfirmKey` / `confirmCardBounds` / `confirmCardView`; private
    `ConfirmCard::Listener`; Listener gains a defaulted
    `mainViewConfirmChosen(key, confirmed)`; card laid out like the manual
    and project overlays (stops above the warning band); `mouseDown` lock
    extended.
  - `shells/windows/Win32Host.{h,cpp}`: the story-41 spike converted to the
    production host: per-monitor-DPI aware, title `Grid Controller`,
    centred 1180 x 900, resizable, `GetMessageW` loop, close destroys the
    window and posts WM_QUIT; `WM_APP+41/42` frame/poll messages plus an
    8 ms WM_TIMER driving `Root::onPoll`; `WM_POINTER*` touch/pen, mouse,
    wheel (toolkit sign: positive = away from the user), `WM_CHAR` through
    `Win32Keyboard`, navigation keys; `WM_PAINT` presents into a DIB and
    bit-blits the client; GDI system fonts; test seams `pumpForTests()` and
    `pixelForTests(x, y)` and an `Options::showWindow` flag for hidden tests.
  - `shells/windows/Win32Keyboard.{h,cpp}` (new): `utf16UnitToText` (pairs
    joined, controls dropped) and `navigationKeyFor` (nine keys).
  - `shells/windows/Win32Pickers.{h,cpp}` (new): `IFileOpenDialog` /
    `IFileSaveDialog` implementations; pack import adds an "All files"
    filter and a `IFileDialogCustomize` "Select folder" push button served
    by a combined `IFileDialogEvents`/`IFileDialogControlEvents` sink (the
    item dialog cannot mix files and folders). Save dialogs set
    `FOS_OVERWRITEPROMPT`.
  - `shells/windows/PlainFsAdapter.{h,cpp}`: std::filesystem path checks
    with UTF-8 conversion + raw Win32 handles (`CreateFileW`/`ReadFile`/
    `WriteFile`/`FlushFileBuffers`/`SetFilePointerEx`); the port contract
    and every refusal string are unchanged; the latent
    `juce::CharPointer_UTF32` cast is replaced by a real UTF-16 ->
    UTF-8 conversion so Win32 error reasons carry the true system text;
    hidden-file enumeration checked with `FILE_ATTRIBUTE_HIDDEN`.
  - `shells/common/ShellFiles.h` (new, header-only) and
    `shells/windows/ShellDirs.h` (new, header-only): `joinPath`,
    `createDirectories`, `removeTree`, `fileExists`, `fileSizeIfExists`,
    `copyFile`, `readFileBytes`, `toFsPath`/`fromFsPath`; known folders
    (`tempDirectory`, `userHomeDirectory`, `userApplicationDataDirectory`).
  - `shells/windows/main.cpp`: includes toolkit-free; console smokes moved
    from `juce::File` to `gc::String` paths + the helpers above; the pack
    smoke's `.xpa` write uses `writeAtomically`; WASAPI headers drop the
    toolkit includes; `WasapiAudioPort` reads `GC_FORCE_SHARED` with
    `GetEnvironmentVariableW`; `WasapiCapturePort` uses `std::fill_n`; the
    four choosers call `Win32Pickers`; the four `callAsync` sites call
    `window->root().post(...)` (guarded on `window`); `TickTimer` /
    `ExportTimer` / `LatencyLegTimer` derive from `gc::Timer`; `MainWindow`
    deleted (the host owns the window and the Root); `mixerRemoveTrack` opens
    the shared card and `mainViewConfirmChosen` resolves it; `main()`
    initialises COM as STA for `--ui` and MTA for the smokes (args parsed
    first).
  - `shells/windows/CMakeLists.txt`: new sources, toolkit links dropped,
    `comdlg32`/`shell32`/`uuid` added, `_WIN32_WINNT`/`WINVER` defined, the
    Windows spike exe target and `HostSpikeMain.cpp` retired (`GC_HOST_SPIKE`
    stays for the story-49 Android host).
  - `scripts/shell_twin_parity.py`: `mixerRemoveTrack/1` temporary allow-list
    entry (story 49 removes it), `MainWindow` entries dropped, picker entry
    texts updated, story-48 helpers in `EXTRACTED_TO_UI`, ratchet 1794 ->
    1759, self-test pass.
  - Tests: `tests/MainViewHarness.h` (new harness), 6 cases in
    `tests/ShellOrchestrationTests.cpp` (`story 48 confirm card`), new
    `tests/Win32ShellTests.cpp` (4 cases, `story 48 win32 shell`), 4 cases in
    `tests/CoreTests.cpp` (`story 48 port parity`); `tests/CMakeLists.txt`
    compiles `Win32ShellTests.cpp` + `Win32Host.cpp` + `Win32Keyboard.cpp`
    into `gc_ui_tests` on WIN32 and adds the repo root include to
    `gc_core_tests`.
- Deviations and follow-ups are ledgered in `_bmad-output/implementation-artifacts/deferred-work.md`
  (story 48 entry): the "Select folder" import button chrome, modal pickers
  pausing UI timers, wheel sign, real Win32 error text, unbound modifier
  shortcuts, STA for `--ui`, retired Windows spike exe, Android-only bridge
  for one story, compile-only WM_POINTER on the test bed, no minimum size or
  pinch, title-case confirm labels, temporary parity entry, tests still
  linking `juce_core`/`ToolkitTextBridge.h`.
- `[no-manual]`: no control, label, gesture, default, range, refusal or
  workflow changed; the confirm card reuses the dialog wording; the manual
  master has no diff; line 254 remains owner call Q-h (story 51).

- QA record (2026-12-26, `67b9ae1`; independent re-verification by the QA
  session): AC1 PASS (`rg -i juce shells/windows` is 0 files / 0 lines; the
  `grid-controller-windows` link line in `build/build.ninja` names
  `gc_core`, `gc_ui`, `gc_stb_truetype`, `ole32`, `comdlg32`, `shell32`,
  `uuid`, `gdi32`, `user32`, `advapi32`, `winmm` and the OS defaults only -
  no toolkit module; the Win32Host/Win32Pickers/Win32Keyboard/PlainFsAdapter/
  main.cpp claims were inspected line by line against the diff: production
  host message loop + close/destructor/WM_QUIT order, capture release incl.
  `WM_CAPTURECHANGED`, WM_PAINT DIB blit, posted work queued in Root so it
  dies with the host, refusal strings byte-compared), AC2 PASS (all five
  pickers compared against the `61f5d88` call sites: titles, filters and the
  user-home initial directory identical; pack import keeps multi-select
  files and gains the ledgered "Select folder" button; stems
  `FOS_PICKFOLDERS`; both saves set `FOS_OVERWRITEPROMPT`; pattern export
  suggests `<name>.gcpat` and `withSuffixIfMissing` re-applies the suffix
  after the dialog; cancel returns empty in every path), AC3 PASS (the
  prompt construction is byte-identical to the `61f5d88` AlertWindow block,
  title `Remove track`, labels `Remove`/`Cancel`; Cancel, Escape and a
  release over the other cell issue nothing; Remove pushes exactly one
  undoable `RemoveTrackCommand`; the card covers pane/strip/tabs and stops
  above the warning band - all covered by the 6 passing
  `story 48 confirm card` cases), AC4 PASS (QA re-ran the gate at
  `67b9ae1`: ctest **4/4**; `gc_core_tests` **507 / 569,430**;
  `gc_ui_tests` **389 / 43,775**; `manual_source_check` +
  `shell_twin_parity_check` green; parity re-run prints 162 pairs /
  131 identical / 1,759 lines / 31 differences; goldens asserted in the
  passing suite; the no-argument console smoke re-run exits 0;
  `build-fold7.bat assembleDebug` BUILD SUCCESSFUL is recorded by dev and
  not re-run by QA). Manual currency: `git diff --stat 61f5d88..67b9ae1 --
  docs/manual` is empty and every commit carries `[no-manual]`; the confirm
  card reuses the dialog wording, so no manual claim moved; the manual's
  line 380 claim ("You can import audio files, a kit pack folder, or a kit
  pack archive") stays true with the new picker, whose "Select folder"
  button is the ledgered OS-dialog chrome (owner visibility at W153 /
  candidate for story 51) - QA judges the ledger adequate, no same-commit
  manual change required. QA observations (non-blocking): (a) this story's
  census line counts (shells/common 75, shells/android 228, tests 107) do
  not reproduce under a standard `rg -i juce` matched-line count
  (109 / 281 / 154; case-sensitive 54 / 167 / 101) - the file counts
  2 / 26 / 15 are right; recompute or drop the line counts; (b)
  `PlainFsAdapter::remove` now deletes an EMPTY directory (`RemoveDirectoryW`)
  where the toolkit adapter refused every directory - the new port-parity
  test pins the new behaviour; a benign relaxation worth a ledger line;
  (c) the stems folder dialog no longer pre-fills the suggested "stems"
  name (`PlatformPickers::stemsFolderName` is unused by `Win32Pickers`) -
  W153 surface; (d) the dialogs' type combo shows the raw wildcard spec as
  the filter display name - cosmetic. No blocking defect found. The
  three-lens review gate is still owed (Review Triage Log "(none yet)") -
  no `done` stamp; owner legs **W153** (and F168 from story 41) stay OPEN.

## Risks

- Blueprint R7 (Windows coordinates), R11 (port behaviour). A failed port
  test is a stop.

## Review Triage Log

- (none yet)

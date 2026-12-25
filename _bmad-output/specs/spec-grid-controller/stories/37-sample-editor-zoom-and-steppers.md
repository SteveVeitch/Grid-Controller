---
title: 'Story 37 - Sample editor: zoom, readouts and trim steppers'
type: 'feature'
created: '2026-12-24'
status: 'review'
route: 'dispatch'
baseline_commit: 5111574
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-2-blueprint.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/docs/manual/README.md'
  - '{project-root}/docs/manual/GridController-User-Manual.md'
---

# Story 37 - Sample editor: zoom, readouts and trim steppers

## Intent (frozen)

As the owner, I want to zoom and pan the sample editor's waveform, read the
handles in time and frames, and nudge each handle by a fixed 10 ms step, so that
trimming is precise by touch and the editor's buttons fit the cover.

Epic 2 workstream W5. The ledger has no open sample-editor entry; finding F4 is
the defect class. Blueprint: `epic-2-blueprint.md` section 2 story 37. UI only;
mint semantics (AD-19) unchanged; container stays v12.

## Decisions (frozen)

- **D37-a:** the editor keeps its two jobs (TRIM and NORMALISE, each one mint)
  and gains zoom and trim steppers. It does NOT gain loop handles: loop points
  belong to a melodic zone (in the stored-rate domain); moving them here would
  need a per-entry field and an index bump for no new capability.
- **D37-b:** zoom follows the story-9a rules - pinch on the waveform, drag the
  waveform body to pan, default fits the whole entry, pinch-out returns to fit;
  zoom is UI-transient and never changes the handles.
- **D37-c:** the shells feed 512 peak buckets per entry (`shell::bucketPeaks`);
  the editor draws one min/max column per pixel from the visible window.
- **D37-d:** four stepper cells `IN -`, `IN +`, `OUT -`, `OUT +` move a handle
  by 10 ms (`kSampleEditorStepMs` = 10) at the entry's stored rate, rounded to
  whole frames; they never cross the other handle or the ends; TRIM still
  commits once.
- **D37-e (gated on F4):** below 560 px wide the button row wraps to two rows
  (`TRIM`, `NORMALISE`, `BACK` / `TRIG`, `ASSIGN`).
- Non-goals: auditioning the trimmed range (ledgered OPEN); saving the zoom; a
  loop editor.

## Scope

- `ui/SampleEditor.{h,cpp}`: zoom window, `mouseMagnify`, pan drag, mapping
  helpers, readout (`IN mm:ss.mmm (frames)`, `OUT ...`, `LEN ...`), four
  steppers, two-line button row.
- `core/Constants.h`: `kSampleEditorStepMs = 10`.
- `ui/ShellOrchestration.{h,cpp}`: `bucketPeaks`.
- Tests in `tests/LibraryPaneTests.cpp`; manual `# 9` and `# 15`;
  ui-framework section 3 SampleEditor; memlog 147.

## Acceptance criteria

- AC1: `frameAtX` / `xAtFrame` round-trip at fit and at 4x zoom; a pinch keeps
  the frame under the fingers; a pinch-out returns to fit and never zooms out
  past fit; a drag on the waveform pans and commits nothing.
- AC2: The steppers move a handle by 10 ms and never past the other handle or
  the ends; the readout formats frames and seconds.
- AC3: Every editor cell is at least 44 px at 355 and 748 px (the cover button
  row wraps below 560 px).
- AC4: Existing trim, normalise and assign cases stay green; manual and
  ui-framework updated; parity and manual checks green.

## Implementation Notes

- **Commits:** `fb5996e` test(ui): pin the sample editor's button row at cover
  widths [no-manual] (the 37.0 spike); `c25f612` feat(ui): sample editor zoom
  and pan (with manual); `9ca8244` feat(ui): sample editor readouts and trim
  steppers (with manual).
- **F4 outcome:** CONFIRMED REAL at 355 px - five fixed cells need 424 px in a
  339 px row and the ASSIGN cell was clipped at x = 346. **D37-e (the
  two-line wrap below 560 px)** is therefore included, and it landed in
  `c25f612`.
- **Deviations from the blueprint:**
  - `shell::bucketPeaks` has a `PeakBucket` overload (the shells' peak type).
  - Parity ratchet 1,850 -> 1,848.
- Manual: `# 9` sample editor, `# 15` glossary; ui-framework section 3
  SampleEditor.
- **New OPEN ledger entry:** audition the trimmed range - ranged audition is
  an engine change (the audition source plays the whole entry).

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; no device run.
- Owner leg **F166** (Fold7, cover): **P** 2026-12-25 (adb-driven touch on the release build) - the editor
  opened with waveform, `IN/OUT/LEN` readout, the four steppers (each tap = exactly 10 ms at 44.1 kHz:
  `OUT -` 22310 -> 21869, `IN +` 0 -> 441, LEN updated) and the wrapped cover button rows. **Two defects found
  on device and FIXED (`0ba3422`)**: (a) the meta line's duration was passed to `%ds` as a double (garbage
  `-224799036s`; now `%.2fs` -> `2ch 44100Hz 0.51s`); (b) the Library search field drew on top of the editor's
  title/meta - it is now hidden while the editor is open (regression: LibraryPaneTests "story 37: the search
  field hides while the sample editor is open").
- **Follow-up (owner report 2026-12-25) - pinch zoom FIXED (commit follows `0ba3422`):** the owner reported the
  two-finger pinch did not zoom the sample editor. Root cause: JUCE 9.0.6's Android peer never calls
  `ComponentPeer::handleMagnifyGesture` (only the Windows/macOS peers do), so `mouseMagnify` never fired on
  Android. Fix: `MainActivity` runs a `ScaleGestureDetector` over every window touch and forwards the
  incremental scale + focal point over JNI (`onPinchGesture`); `PadSession::onPinchGesture` delivers it through
  `peer->handleMagnifyGesture` (the same peer path the Windows peer uses); the shared `ui/MultiTouchGuard.h`
  keeps the raw two-finger pointer stream from starting a drag/handle preview/tap commit (SampleEditor and
  Sequencer), and the sample editor's `mouseMagnify` cancels an armed handle preview. Verified on the Fold7
  with a temporary UiAutomation two-finger injector (uninstalled afterwards): sample editor pinch zoomed the
  waveform; Steps on bank B2 zoomed `x1.7` -> `x1.0` -> `x1.7` with no step programmed. Same root cause
  affected story 9a's Steps pinch (F135/F136 recorded P by touch 2026-12-10 - re-confirm by touch).
  Headless: SequencerTests MultiTouchGuard case; LibraryPaneTests "a pinch cancels an armed handle preview".
- Owner leg **W150** (Windows): OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff:
  - **REV-1 (MEDIUM) - fixed:** a pinch whose first finger landed near a handle restored the drag state but
    left inFrame/outFrame shifted by that first finger (the preview mutated them on press). A handle grab now
    snapshots the pair and mouseMagnify / the second-finger guard restores it. Existing pinch test updated to
    assert the pre-pinch handles (0 / 9600).
  - **REV-2 (MEDIUM) - fixed:** the four steppers committed on mouseDown (a pinch first finger or a slide
    changed the range). They now commit on release inside the same cell within the slop; a drag away or a
    pinch cancels. Tests updated + press-drag-cancel case added.
  - **REV-3 (MEDIUM) - fixed:** a tap in an open chooser's gaps fell through to the steppers/wave behind it.
    An open chooser is now modal (return at the end). Test added.
  - **REV-4 (MEDIUM) - fixed:** the title meta line could ellipsize at 355 px; it now uses drawFittedText
    (0.65 min scale) through a metaText helper, pinned by a test ("1ch 48000Hz 0.20s").
  - **REV-5 (MEDIUM) - fixed:** resized() never re-clamped a zoomed window after a fold/window resize, so
    the 8 px/frame ceiling could be exceeded; resized re-clamps span and first frame. Test added.
  - **REV-6 (LOW) - fixed:** mouseMagnify zoomed behind an open chooser and a malformed entry (length 0)
    looped the per-pixel bucket scan; both guarded. MultiTouchGuard resets on setEntry / hidden pane.
  - **REV-7 (LOW) - fixed:** bucketPeaks' aggregation, empty and Importer::PeakBucket overload paths had no
    test; tests added.
  - **REV-8 (LOW) - accepted/ledgered:** the 512-bucket whole-file peaks cap the visible zoom detail (D37-c;
    a real 3-minute take's max zoom shows blocky buckets). Auditioning only the trimmed range stays the
    ledgered non-goal. Stepper cells have no dimmed inert paint; pan slop is 3 px horizontal-only
    (story-37 D37-b pinned); inverted handles from a drag are allowed and TRIM refuses naming the bounds
    (pre-existing story-11 behaviour). Each ledgered.
  - **REV-9 (LOW) - ledgered (verification gaps):** component-level two-pointer tests cannot create a
    second JUCE MouseInputSource headlessly (the MultiTouchGuard pure test plus the device F135/F136/F166
    confirmations cover it); press-acting buttons (TRIM/BACK/chooser cells) still act on first touch before
    the guard sees a second finger - a residual pinch hazard ledgered.
  - Follow-ups from the device pass (0ba3422 meta format and search-field overlay; c280f9a pinch bridge /
    keep-screen-on) are recorded in the story Verification / hands-check file; this pass caches the screen
    timeout (no Settings IPC on the touch path), keeps the app-work state statically across Activity
    recreation, reuses the location array and gates the Android pinch bridge to the Steps tab / open sample
    editor so a pinch elsewhere cannot inject a synthetic drag.
- Owner device legs: F166 PASSED 2026-12-25 (pinch re-confirmed by owner on both displays 2026-12-25);
  W150 OPEN (re-check the stepper release semantics and picker on the new build). Status review.
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

---
title: 'Story 16 — Export and null-test harness'
type: 'feature'
created: '2026-12-03'
status: 'in-review'
route: 'dispatch'
baseline_commit: a76c6c5406379be2a88dc7390156cb2deec47a76
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** CAP-13 is unimplemented: there is no way to export an arrangement or stems as 16/24-bit WAV at 44.1/48 kHz, and no cross-platform null test or export-vs-live null test exists to prove bit-identical render across platforms.

**Approach:** Implement export as a card inside Arrange (ui-framework.md §1) that renders through the live render path minus the sink (AD-16), plus the cross-platform null test (Windows x64 vs Fold7 ARM64) and the export-vs-live null test to within 1 LSB. Container format stays at v11 (no new project state required; export is derived output).

## Decisions

- **D1 One render path.** Export uses the live engine render path with the sink removed (AD-16); never a second renderer.
- **D2 Export card in Arrange.** Not a tab; placed inside the Arrange pane per ui-framework.md §1 (Export is not a tab).
- **D3 Formats.** 16/24-bit WAV at 44.1 or 48 kHz.
- **D4 Null tests.** Cross-platform (Windows vs Android) bit-identical; export-vs-live to within 1 LSB.
- **D5 No container change.** Export produces derived files; no format_version bump (v11 holds).

## Boundaries & Constraints

**Always:**
- AD-16: one render path; export is live minus the sink.
- ui-framework §1–§5: seven tabs unchanged; export card inside Arrange; ≥ 44 dp; no horizontal scroll on the 6.5" cover.

**Never:**
- No second renderer, no resampling-for-storage beyond the declared rates, no changes to the golden scenario or voice budget.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Export full arrangement | Playing project | 24-bit WAV at 48 kHz written to chosen path | Refuse naming reason on I/O failure |
| Export stems | Per-track | One WAV per track | Missing track refuses |
| Null test cross-platform | Same project on both | Bit-identical output | Report divergence |
| Export-vs-live | Export then live | Within 1 LSB | Fail test if exceeded |

## Code Map

- `core/engine/...` — render path reuse; export sink removal.
- `ui/ArrangeTimeline.{h,cpp}` / `ui/ArrangePane` — Export card.
- `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp` — file save glue.
- `tests/ExportTests.cpp` — null tests.

## Tasks & Acceptance

**Execution:**
- [x] Render path export entry point (AD-16)
- [x] Export card UI in Arrange
- [x] File save glue both shells
- [x] Cross-platform + export-vs-live null tests

**Acceptance Criteria:**
- Given a project, when exported, then a 16/24-bit WAV at 44.1/48 kHz is produced through the live render path.
- Given Windows and Android renders of the same project, they are bit-identical.
- Given an export and a live render, they match to within 1 LSB.
- Given the §5 checklist on the 6.5" cover, ≥ 44 dp, no horizontal scroll.

## Implementation Notes

- Export is derived output; no project mutation; no undo entry.

### Resolved design decisions (implementation session 2026-12-03)

- **Renderer:** a dedicated `Engine` instance (`core/export/MixdownExporter.{h,cpp}`, namespace `gc::core::mixdown` — `export` is a C++20 keyword) that is never started as a thread; the live engine and the device stream are untouched. It is driven with the SAME pull discipline the deterministic golden scenario uses — `runEngineLoopOnce()` then one 256-frame `processAudio` block — which is what makes the export-vs-live pair exact and the exported file bit-identical across targets. Stems ride a per-strip tap in `MixerGraph` (`setStemCapture`/`readStemBlock`) that writes nothing when disabled, so the live path and the story-5 golden `affb3e0eddf2a747` are unchanged.
- **Seeding:** locate 0, metronome OFF, arrangement playback ON, and the caller's `TrackEngineFlags` (the shell copies the live engine's telemetry). Track mute/solo carry over; pad mutes and mute groups are performance gestures and are not reproduced (stated in the card). A fresh engine can never have a take pending; AD-17's gate (`UndoStack::gate()`) refuses while the live session has a command mid-application or a capture pending commit.
- **Length:** bar 0 to `max(clip span endBar, region startBar + lengthBars)` plus `kExportTailBars` (2), clamped to `kMaxArrangementBars`; no clips and no regions refuses naming "nothing arranged".
- **Sink-side rate conversion:** the project rate is 48 kHz, so 44.1 kHz is one deterministic Catmull-Rom pass on the finished stream (the Importer's documented ONE rate rule), per block with a 4-frame history and a final drain clamped to the last input frame; the header's sizes are exact because the length is known before the first sample.
- **Stems:** each track's post-fader/post-insert contribution (exactly what it hands the master bus) — no send returns, no master inserts; a Master-routed pad sounds in the mix and in no stem. One file per doc track, named `Stem N - <track>.wav` by the ONE naming home (`MixdownExporter::stemFileNameFor`), which the Android shell binds its SAF documents to.
- **Threading:** message-thread bounded chunks (`kExportChunkFrames` 16384 per 60 Hz shell timer), so no UI command can interleave with the exporter's doc reads and the card's progress line paints. Cancel closes and REMOVES the partial output.
- **Destinations:** Windows `juce::FileChooser` save mode (mix) / folder mode (stems). Android `ACTION_CREATE_DOCUMENT` (mix) and `ACTION_OPEN_DOCUMENT_TREE` + `DocumentsContract.createDocument` per track (stems), both feeding the new write-only `SafWriteAdapter` through the exporter's optional output port; cancel uses `AndroidDocument::deleteDocument`.
- **Null tests:** export-vs-live asserts EXACT sample identity (the stronger form of ±1 LSB). The cross-platform goldens are FNV-1a over the whole WAV: 24-bit/48 kHz `0x87a86aeb5a008909`, 24-bit/44.1 kHz `0x1e4528859f1d50fa`, asserted in `gc_core_tests` and on ARM64 in `engine_tests`.

### Verification run 2026-12-03 (implementation session)

- `build-windows.bat test` — `cmake --build build` zero warnings/errors under `/W4 /WX`; `ctest` 2/2 suites green: `gc_core_tests` 278 cases / 220,153 assertions (16 story-16 cases in `tests/ExportTests.cpp`, both export goldens among them; the story-5 golden `affb3e0eddf2a747` unchanged), `gc_ui_tests` 77 cases / 885 assertions (2 story-16 Export-card cases in `tests/SessionTests.cpp`, incl. the ≥ 44 dp / ≤ 720 px headless geometry). Re-run confirmed 2026-12-03 in review: 6.85 s total.
- Known test gap: the AD-17 "command mid-application" refusal branch of `MixdownExporter::begin` has no test — only the capture-pending branch is pinned.
- `grid-controller-windows.exe` — exit 0; the export smoke's legs green: 24-bit/48 kHz mix (288,000 frames = 1 arranged bar + the 2-bar tail), 16-bit/44.1 kHz stems, cancel removes the partial, the named refusals.
- `build-fold7.bat` + `build-fold7.bat release` — BUILD SUCCESSFUL; `engine_tests` compiles with the two export-golden legs.
- Owner device hands-checks remaining: open the Export card on the 6.5" cover (≥ 44 dp, no horizontal scroll), export a mix through the system create-document picker and stems into a picked tree, cancel mid-render, and run `/data/local/tmp/engine_tests` over adb (both export goldens must match Windows).

## Spec Change Log

- 2026-12-03: sharded from stories.yaml id 16.

## Review Triage Log

(none yet)

---
title: 'Story 15 - Audio tracks (CAP-11)'
type: 'feature'
created: '2026-12-01'
status: 'in-review'
baseline_commit: 'b561441952becf22a863a15ab727f74761b04e54'
route: 'dispatch'
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

<frozen-after-approval reason="human-owned intent - do not modify unless human renegotiates">

## Intent

**Problem:** CAP-11 is unstarted. `doc.tracks` are mixer strips only (level/pan/sends/inserts since story 13); there is no region model, no timeline audio, and no streaming path anywhere in the engine - `SamplePool` hydrates whole assets into RAM and the file port has no seek, so arbitrary-offset reads are impossible today. `ArrangeTimeline` renders story-14 clip spans only, the Library pane's assign chooser targets pads only, and the story-11 ledger records CAP-3's "assign to an audio track" leg as waiting for this story.

**Approach:** Story 15 completes CAP-11 end to end: a typed region model in the container (format_version 10) referencing library assets by content hash; a canonical PCM cache minted by the ONE importer and streamed by the engine thread through preallocated per-track ring buffers (AD-6/AD-20 - the RT never reads a file, allocates, or blocks); regions rendered into their own track's mixer strip so level/pan/sends/inserts/mute/solo apply unchanged; trim/fade/move/loop as undoable commands; the `ArrangeTimeline` gains region lanes and a region editor card; the Library and capture assign flows gain track targets; and the file port gains `seek` (the story-3 extension precedent).

## Decisions

*Owner decisions - proposed 2026-12-01, locked at approval. Do not reopen once the status flips to ready-for-dev.*

- **D1 Region model:** a region = `{ id, trackId, name, hashHex, startBar, lengthBars, sourceOffsetFrames, sourceLengthFrames, fadeInFrames, fadeOutFrames, loop }` - PROJECT state (persisted, command-mutated, undoable). `hashHex` is a doc asset (the assignment⇔asset invariant extends to regions). Source offsets are PROJECT-RATE frames (the cache's domain; `doc.sampleRate` is fixed at project creation - no command changes it). `name` auto-names "Region N" (lowest free index across all tracks, the D7/D8 naming precedents) and renames via the hosted touch-typable TextEditor.
- **D2 Placement is bar-aligned:** `startBar` is an integer 0..kMaxArrangementBars-1 and `lengthBars` ≥ 1 with `startBar + lengthBars ≤ kMaxArrangementBars` - the story-14 span grid. A move is a whole-bar move, so "moved by one bar remains sample-aligned after save and reload" (CAP-11's success clause) holds by construction: the start sample is re-derived from the bar grid on every load, never stored as a sample index. Trim (the source's in/out points) is sample-accurate inside the region.
- **D3 Streaming storage:** regions stream from disk, never from RAM (AD-6). At assign/prewarm the ONE importer mints a canonical PCM cache for the source asset at the project rate - interleaved little-endian float32, no header, byte-deterministic, written atomically (temp + rename) in bounded 4,096-frame chunks (peak RAM bounded by the source file, not the decoded length; the Catmull-Rom conversion is the SAME rule `SamplePool` hydration uses). The cache is keyed `<storeDir>/stream/<hashHex>-<rateHz>.pcm`, is NOT a library asset (never appears in the index or the Library pane), and is idempotent: an existing cache of the expected byte length is reused. A missing cache is a visible, named state - never silent audio loss.
- **D4 Engine streaming (AD-6/AD-20):** one `TrackStreamer` per doc track, preallocated at construction: a fixed SPSC ring (`kStreamRingFrames` 96,000 frames ≈ 2 s at 48 kHz, stereo interleaved, ≈ 6 MB total for 8 tracks) plus one read handle. The ENGINE THREAD fills rings from the 1 ms poll (open + seek to the source offset, sequential reads, close when the region ends); the RT only copies from the ring into its track's strip accumulator inside the existing sub-block loop. The read window opens `kStreamLookaheadBars` 2 bars before the region's start bar. Every in-flight read is versioned to the snapshot that requested it: an edit publishes new bounds, the RT finishes the current buffer on the old bounds and switches at the next buffer boundary with a fixed 64-frame linear crossfade seam (old tail out, new in) - the reads re-issue from validated bounds.
- **D5 Playback scope:** regions are timeline audio and play whenever the transport plays and the playhead is inside a region - they are NOT gated by story-14's arrangement-play toggle (that toggle only drives clip spans). A region start is sample-exact via the bar grid (a mid-sub-block start begins at its offset); a locate (or a play from a stopped position) INSIDE a region starts at the source frame corresponding to that position (loop-aware), sample-exact; a tempo change re-derives every region's bounds on the next engine tick (the story-10 recompute discipline). Regions do not consume the 64-voice budget (they are track streams, not voices) and they render post-voice, pre-fader into the track's strip, so level/pan/sends/inserts and the story-13 mute/solo apply unchanged.
- **D6 No overlaps on a track:** two regions on the same track may not overlap in bar time - place/move refuses naming both regions and the bars. This keeps exactly one read stream per track (D4) and avoids an ambiguous summing rule; crossfading overlapping regions is a later polish story.
- **D7 Editing surface:** the `ArrangeTimeline` is the OVERVIEW - tap selects, drag moves (whole bars), the selected region's remove zone removes; regions draw as track-coloured blocks with name + a bounded 64-bucket waveform from the shells' peak cache (the story-11 `readPeaks` path; no decode on the UI thread). A REGION CARD (opened by selecting a region, the SessionGrid editor-card precedent) is the precise editor: name, lengthBars, trim in/out handles on a wide waveform strip, fade in/out handles, loop toggle, remove. Trim/fade/loop drags live in the card because a 1-bar region is 1-3 px wide on the 256-bar overview (story-14's ledgered hit-width issue - the card sidesteps it rather than reopening the frozen no-horizontal-scroll rule). Each gesture = ONE undoable `SetRegionCommand`; an unchanged gesture commits nothing.
- **D8 Fades and loop semantics:** fades are LINEAR over the region's OUTER timeline edges (fade-in from the region's start sample, fade-out into its end sample), clamped to the region's total frames; loop repetitions have no internal fades (documented). `loop` on = the trimmed source `[sourceOffset, sourceOffset + sourceLength)` repeats from `startBar` until `lengthBars` elapse (the last repetition truncates at the region end); off = the source plays once, cut at the region end, with silence after if it is shorter than the region.
- **D9 Assign flow (CAP-3's ledgered leg):** both the Library pane's assign chooser and the microphone capture card's assign step gain TRACK targets (the 8 doc tracks). Assigning creates a region at the CURRENT bar (the playhead's bar; 0 when the transport is stopped and has not moved), `lengthBars` = the source duration rounded UP to whole bars at the current tempo, `loop` off, trim = the whole source, fades 0 - ONE `AddRegionCommand`. Assigning to a track that already has a region overlapping that window refuses naming both (D6).
- **D10 Container and budgets:** container **format_version 10** - typed `doc.regions` (the clips/arrangement pattern), strict v10 (a dropped key or out-of-range value refuses naming the field; duplicate ids refuse; an orphan track id or a non-asset hash refuses; overlaps refuse), the v9 migration reads regions as EMPTY and the next save stamps 10. The ONE validator (`isValidRegion` + the doc-level overlap/budget rule) is shared by loader and commands. Budgets in `core/Constants.h`'s story-15 section under `static_assert`s: `kMaxRegionsPerTrack` 16, `kMaxRegionsTotal` 64, `kMaxRegionFadeFrames` 480,000 (10 s), `kMaxRegionNameChars` 32, `kMinRegionLengthBars` 1; `sourceOffsetFrames ≥ 0`, `sourceLengthFrames ≥ 1`, `sourceOffsetFrames + sourceLengthFrames ≤ kMaxDecodedSamples`.
- **D11 Cascades:** removing a track removes its regions in the SAME `RemoveTrackCommand` (the story-14 clip cascade); removing an asset removes every region referencing it in the SAME `RemoveAssetCommand` (the story-6 pad cascade); undo restores all in one step. Every new command carries a persisted record + a `makeCommandPairFromRecord` factory branch (the established pattern).
- **D12 Prewarm and honest state:** the shells mint caches for every region asset at project open (visible progress; a failed mint is a named refusal) and at assign; the engine publishes a per-track stream state (idle/preparing/ready/missing/underrun-count) in a bounded feed. A missing cache leaves the track silent with the named refusal and a "prepare" affordance - never a silent gap and never a fake waveform.
- **D13 Transport loop stays out:** no transport loop, loop brace, or arrangement loop in this story (story 14's D6 posture unchanged); CAP-11's "loop" is the region loop (D8). No time-stretch, pitch-shift, automation, or crossfade editor (deferred).

## Boundaries & Constraints

**Always:**
- AD-1/AD-3/AD-5: regions and streaming are CORE behaviour behind the existing ports; both shells host the SAME shared `ui/` ArrangeTimeline and LibraryPane. All streaming state is bounded and preallocated; the RT path never allocates, locks, blocks, opens a file, or decodes.
- AD-6/AD-20: audio-track PCM lives on disk, streams through fixed preallocated rings, and every read is versioned to the snapshot that requested it; edits switch at a buffer boundary with the defined 64-frame seam.
- AD-4: region start/end samples come from the engine's integer bar grid (the ONE grid helper, shared with story 14's clip boundaries); the UI never runs a competing clock.
- AD-9/AD-10: container v10, one serializer, assets referenced by content hash and never by path; every gesture is ONE undoable command with an inverse diff and a persisted record.
- AD-24: regions are PROJECT state; ring buffers, read positions, stream state and the selected region are their named owners' (engine / UI-transient); the pane renders doc state + the feed only.
- AD-11: source blobs stay read-only and byte-identical; the cache is derived data (deletable, regenerable), never the source of truth.
- AD-13: no change to buffer/rate policy or the latency envelope.
- UI framework §1-§5 is binding: Arrange keeps its ruler/lanes/playhead and gains regions; the seven tabs, transport and tokens are unchanged; ≥ 44 dp controls; no horizontal scroll on the 6.5" cover (the lane overview fits all 256 bars); teal stays reserved for RT playing telemetry.
- Verification: the golden scenario `affb3e0eddf2a747` stays bit-identical (its doc has no regions; the streaming path is dormant); new deterministic legs pin documented values; the allocation sentinel covers the new RT paths.

**Never:**
- No region RAM residency, no second decode path, no per-voice copies, no resampling in the RT path, no `SamplePool` changes beyond sharing its ONE conversion rule.
- No sample-accurate (sub-bar) region placement, no overlap/crossfade between regions, no fades on loop repetitions, no time-stretch/pitch-shift, no automation lanes.
- No transport loop / loop brace / arrangement loop; no export card or export work (story 16); no fold/cover layout refinement (story 17); no Bluetooth gate work (story 18).
- No changes to the story-13 mixer/effect machinery, the story-14 clip/arrangement semantics, `kMaxVoices*`, the enforcement ordering, the golden scenario, suppression/pin blocks, JUCE/doctest pins, the keystore/app id, or `core/io/InputLatency.h`.
- No second serializer, no schema drift, no absolute paths, no loader leniency on v10 records, no fake controls, no silent degradation; refusals name reasons with the numbers.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Assign to track | Assign a library sample (or a just-recorded take) to track 3 while the playhead is at bar 9 | ONE `AddRegionCommand`: a region at bar 9, lengthBars = duration rounded up, whole-source trim, loop off; the cache mints (or is reused) first; the asset auto-adds | A 17th region on the track / 65th total refuses naming the budget; an overlapping region refuses naming both |
| Playback start (CAP-11 clause) | 8 regions on 8 tracks all starting at bar 4; transport plays | All 8 start at the SAME bar-boundary sample position (one sub-block offset), through their own strips; no voice-budget interaction | A region whose cache is missing stays silent with the named refusal + the stream state |
| Move by one bar | Drag a region from bar 9 to bar 10; save; reload | The start sample re-derives from the bar grid; the audio is sample-aligned identically before and after reload (CAP-11's success clause) | A move onto another region on the same track refuses naming both (D6) |
| Trim | Drag the card's in/out handles | `sourceOffsetFrames`/`sourceLengthFrames` change sample-exactly; playback starts/ends on the new frames; ONE command per gesture | A trim past the source end (offset + length > the decoded length) refuses naming the numbers; an unchanged trim commits nothing |
| Fade | Drag fade in/out handles | Linear outer-edge fades; clamped to the region's total frames; audible and sample-pinned | A fade longer than the source refuses naming the cap; an unchanged fade commits nothing |
| Loop | Toggle loop on a 1-bar region with lengthBars 8 | The trimmed source repeats seamlessly for 8 bars, the last repetition truncated at the region end; no internal fades | Loop on a region whose source is longer than the region simply truncates (no refusal) |
| Locate into a region | Locate to the middle of a looped region, then play | Playback starts at the loop-aware source frame for the located position, sample-exact; the ring prefetches from that frame | A locate before the region starts leaves the track silent until the region's bar |
| Edit during playback (AD-20) | Trim/move/loop while the transport plays | The current buffer finishes on the old bounds; the next boundary switches to the new bounds with the 64-frame crossfade; reads re-issue from validated offsets; no click beyond the defined seam | A read failure at the seam publishes a counted underrun and the track continues on the ring's remaining frames, then silence |
| Prewarm / missing cache | Open a project whose region asset has no cache; or delete a cache | The shells mint at open (visible progress); until ready the track reports preparing and is silent; a failed mint names the asset and the stage; "prepare" retries | A cache with the wrong byte length is re-minted (never trusted) |
| Track / asset removal | Remove track 2 (regions on it); or remove an asset a region uses | Regions cascade in the SAME command; undo restores track/asset + regions exactly | A 9th track refusal unchanged (story 13) |
| v9 migration / strict v10 | A v9 file; a v10 file | v9 reads empty regions; playback bit-identical (golden); the next save stamps 10 | A v10 record missing a field, an out-of-range value, a duplicate id, an orphan track, a non-asset hash or an overlap refuses naming the field |
| Arrange §5 checklist | Regions + card on the 6.5" cover | ≥ 44 dp controls, no horizontal scroll (the 256-bar overview), tokens only, mono numbers, seven tabs unchanged | - |

</frozen-after-approval>

## Code Map

- `core/Constants.h` -- the story-14 section ends ~:762; the story-15 section lands after: the region budgets/name cap/fade cap, the stream ring + lookahead + crossfade frame constants, `static_assert`s (the ring nests under the sub-block frame size; the cache path template).
- `core/project/ProjectDoc.h` -- `kCurrentFormatVersion` :143 9 → 10 (the version history :55-143 gains the story-15 paragraph); `kRegionsKey` beside `kClipsKey`; the new `AudioRegion` struct beside `Clip` :387 / `ArrangementSpan` :404; `ProjectDoc` :425 gains `std::vector<AudioRegion> regions;` (structural equality follows); `isValidRegion` beside `isValidClip` :1888, and the doc-level rule beside `isValidClipsAndArrangement` :2034 (the overlap + budget walk); the strict codecs beside `clipFromVar`; `docToVar`/`docFromVar` :2242/:2305 carry the typed array; the v9 migration reads regions as empty.
- `core/io/IFileAccessPort.h` :41-90 -- add `seek (FileHandle, std::int64_t offsetBytes, FileAccessMode whence)` (or an absolute-offset form) + the port-status contract; update `shells/windows/PlainFsAdapter.{h,cpp}` and `shells/android/AppFsAdapter.{h,cpp}` (the SAF read adapter is import-only and need not seek; the store adapters must).
- `core/project/Importer.{h,cpp}` -- the ONE cache mint: `mintStreamCache (hashHex, projectRateHz, outLogicalPath, outFrames, outReason)` - bounded blob read, `openGuardedReader`, chunked decode + the SHARED Catmull-Rom conversion (extract the conversion rule from `SamplePool::hydrate` :145-294 into one helper both call, or document the shared constant + algorithm in one home), interleaved float32 chunks written atomically under `<storeDir>/stream/`; idempotent byte-length check; `streamCachePathFor` static (the story-4 path-form precedent).
- `core/undo/DocCommands.h` -- new classes beside the story-14 block (after `SetSpanCommand` :2812): `AddRegionCommand` (asset auto-add + remove-if-added record), `SetRegionCommand` (any field, before/after region), `RemoveRegionCommand`; `RemoveTrackCommand` :1294 and `RemoveAssetCommand` :1631 grow the region cascade; every class carries `record()` + a factory branch in `makeCommandPairFromRecord`.
- `core/engine/EngineCommands.h` -- no new command kinds unless a prewarm/refresh control is needed; the doc revision drives the region snapshot.
- `core/engine/TrackStreamer.{h,cpp}` (new) -- the per-track ring (interleaved frames), the read handle/offset, the engine-thread `service(region, playheadSample, ...)` (open/seek/read/close, the lookahead window, the versioned read bounds), the RT `mixInto(stripAccumulator, frameOffset, frames, ...)` (sample-exact start, loop wrap, fades, the 64-frame seam), the underrun counter, and the honest state. All storage preallocated at construction (heap, off-RT).
- `core/engine/Engine.h` -- the region snapshot rows (trivially copyable: bounds, source offsets, loop, fades, track, state) beside `SnapshotStrip`; the `TrackStreamer` table + the cache path helpers; the engine-loop service call; the telemetry/feed members.
- `core/engine/Engine.cpp` -- `runEngineLoopOnce` :590 services the streamers each poll (the 1 ms cadence); `noticeDocRevision` re-derives the region rows; `rebuildStripsFromDoc` :1358 unchanged for mixer fields; `publishSnapshot` :3353 carries the region rows; the transport ops re-anchor stream reads on play/stop/locate (the story-14 locate discipline); the RT sub-block loop mixes the streamers into the strip accumulators before `mixer_.process` :4463.
- `core/engine/Transport.h` -- the ONE bar-grid helper (`barStartSamples(bar, rateHz, tempoMilliBpm)`), extracted from story 14's inline math and shared by clips and regions.
- `core/engine/Telemetry.h` -- beside `ArrangeFeed` :376: `TrackAudioRow`/`TrackAudioFeed` (per track: stream state, active region id, underrun count, the playhead bar) + the frame/static_asserts; `EngineTelemetryFrame` :445 gains it.
- `ui/ArrangeTimeline.{h,cpp}` -- region rows in the `Feed` (id/track/bars/name/loop/peaks), the region card (name TextEditor, lengthBars, trim/fade handles on a waveform strip, loop toggle, remove), select/move/remove gestures (ONE command each), the stream-state chips; the existing clip-span gestures and the play toggle are untouched.
- `ui/LibraryPane.{h,cpp}` -- the assign chooser gains TRACK targets (`libraryAssignToTrackChosen (hashHex, trackId)`); the capture card's assign step reuses it.
- `ui/MainView.{h,cpp}` -- no new tab; the Arrange pane's constructor/listener set grows if the card needs a new listener (keep it inside `ArrangeTimeline::Listener`).
- `shells/windows/main.cpp` + `shells/android/SpikeUi.cpp` -- implement the assign listeners (region at the playhead bar), the region-edit listeners, the peak cache (bounded `Importer::readPeaks` per asset on a doc-revision change), the prewarm at open, the feeds in the 10 Hz tick, a story-15 smoke leg (assign an imported WAV to a track, play, trim, move by a bar, loop, save/reload alignment) and the `--ui` leg.
- `tests/ProjectTests.cpp` -- v10 codec/migration/strict legs; the validator (overlap, orphan track, non-asset hash, budgets); the three commands' undo/redo/identity; the factory branches; the track/asset cascades.
- `tests/EngineTests.cpp` -- sample-exact start (mid-sub-block), 8-track simultaneous start, trim offset exactness, loop wrap + last-repetition truncation, fade endpoints, move-by-bar alignment across a doc reload, the AD-20 edit-during-playback seam, the underrun counter, the missing-cache refusal, zero-alloc over the streaming render, golden unchanged.
- `tests/ImporterTests.cpp` (or the existing importer suite) -- cache mint determinism, idempotence, the rate conversion, the bounded chunk walk, the wrong-length re-mint.
- `tests/SessionTests.cpp` -- the pane's region gestures/card/geometry (one command per gesture, unchanged-commits-nothing, ≥ 44 dp, no horizontal scroll), plus the assign-to-track target list.
- `tests/CMakeLists.txt` -- add `TrackStreamer.cpp`/the new sources to the core test target as the CMake lists require.
- Do not touch: the golden scenario, the story-13 effect/insert machinery, story-14 clip/arrangement semantics, `kMaxVoicesPerProgram`, the enforcement ordering, Transport's existing grid math (extract only), suppression/pin blocks, keystore/app id, `core/io/InputLatency.h`.

## Tasks & Acceptance

**Execution:**
- [x] `core/Constants.h` -- the story-15 section: region budgets, stream ring/lookahead/seam constants, name/fade caps; `static_assert`s -- AD-8
- [x] `core/project/ProjectDoc.h` -- format_version 10: `AudioRegion`, the typed vector, the ONE validator + overlap rule, strict codecs, the v9 migration -- AD-9
- [x] `core/io/IFileAccessPort.h` + both store adapters -- `seek` -- AD-11
- [x] `core/project/Importer.{h,cpp}` -- the ONE cache mint + the shared conversion rule -- AD-6/AD-9
- [x] `core/undo/DocCommands.h` -- the three region commands + records + factory branches; the track/asset cascades -- AD-10
- [x] `core/engine/{TrackStreamer.*,Engine.*,EngineSnapshot.h,Telemetry.h,Transport.h}` -- the preallocated rings, the engine-thread service, the RT mix, the bar-grid helper, the feed -- AD-3/AD-4/AD-6/AD-20
- [x] `ui/ArrangeTimeline.{h,cpp}` + `ui/LibraryPane.{h,cpp}` -- region lanes + the editor card + the assign-to-track targets -- UI framework §1-§5
- [x] `shells/windows/main.cpp` + `shells/android/SpikeUi.cpp` -- listeners, peak cache, prewarm, feeds, smoke legs -- AD-1
- [x] `tests/{ProjectTests,EngineTests,SessionTests}.cpp` + the importer legs + the CMake lists -- the v10/stream/edit/assign cases -- verification

**Acceptance Criteria:**
- Given 8 regions on 8 tracks starting at the same bar, when the transport plays, then all 8 start at the same bar-boundary sample position through their own strips and the voice budget is untouched - CAP-11's dropout clause is the owner's device run.
- Given a region moved by one bar, when saved and reloaded, then it plays at the identical sample position (the bar grid re-derives it) - CAP-11's success clause.
- Given trim, fade, loop, move, name and remove gestures, then exactly ONE undoable command lands per gesture, an unchanged gesture commits nothing, and undo restores the exact prior state; records survive save/reload.
- Given an edit during playback, then the current buffer finishes on the old bounds and the next boundary switches with the defined 64-frame seam, with no read re-targeting in flight (AD-20).
- Given a v9 project, when loaded, then regions read as empty and playback is bit-identical (golden `affb3e0eddf2a747` unchanged); the next save stamps 10; a v10 record missing a field, out of range, duplicate, orphaned, non-asset or overlapping refuses naming the field.
- Given a track or asset removal, then its regions cascade in the same command and undo restores all.
- Given the Arrange pane and the assign choosers on the 6.5" cover, then the §5 checklist passes: ≥ 44 dp, no horizontal scroll, tokens only, mono numbers, shared `ui/` tree, seven tabs unchanged.
- Given `ctest`, then all cases are green under `/W4 /WX`, the golden is unchanged, and both shells' smokes exit 0 including the story-15 leg.

## Implementation Notes

## Spec Change Log

## Review Triage Log

Reviewed 2026-12-02, three layers (blind hunter, edge-case hunter, verification gap) over the diff from `b5614419`. Verdicts verified against the tree by the orchestrator.

- VG-1 factory region-cascade branches untested — **medium** (pre-verified: 0 `removedRegions` matches in tests; a broken read loses cascaded regions on reload+undo, all green) — patch
- VG-2 addRegion `addedAsset` round-trip untested — **medium** (pre-verified: the auto-add + remove-if-added fact never crosses save/reload) — patch
- VG-3 assign placement helpers unverified — **medium** (pre-verified: 0 symbol matches; a floor-instead-of-ceil regression ships short regions with the suite green) — patch
- VG-4 mint's stereo branch content-unverified — **medium** (pre-verified: every mint test is mono; the engine tests bypass the mint) — patch
- VG-5 duplicated `resyncMirrorsFromFeed` in SpikeUi.cpp — **low** (verified: the prewarm insertion landed above the original call; the Windows shell calls once) — patch
- BH-1 missing-cache recheck re-opens an always-empty path — **medium** (verified: `openPath_` is cleared by `closeCache` and never set on a failed open, so the D12 re-check can never recover) — patch
- BH-2 non-loop short source repeats frame 0 at full gain past the trim end — **high** (verified: the else-if resets `sourceFrame` to the trim start and gain only reads fades — D8's silence-after is violated with audible wrong audio) — patch
- BH-3 seqlock has no post-copy epoch validation — **medium** (verified: `mixInto` checks the epoch once before the copy; the re-anchor rewrite can land mid-copy) — patch
- BH-4 producer read failures count one underrun per frame — **low** (verified: `fetch_add` with no contiguous-gap edge; the RT half counts per gap) — patch
- BH-5 `playing` parameter is dead — **low** (verified: `juce::ignoreUnused (playing)`; the header comment claims otherwise) — patch
- BH-6 `refreshRegionRows` bounds rows with `kMaxRegionsTotal`, not the per-track budget — **low** (verified: safe today, wrong constant in the one per-track walk) — patch
- BH-7 `ArrangeRegionRow::peaks[64]` is a dead engine-feed payload — **low** (verified: never filled; the shells' peak cache is the D7 one home; ~256 dead bytes per row per copy) — patch
- BH-8 `StreamState::preparing` has two contradictory comments — **low** (verified) — patch
- BH-9 shell mint-form divergence (Windows mixes a fresh `Importer` and `captureImporter()` in one function) — **low** (verified: both bind the same library store, so it is consistency only) — patch
- BH-10 prewarm blocks the message thread — **low** (real but bounded: mints are idempotent, so the cost is first-open/first-assign only; threading adds new machinery) — rejected
- BH-11 stale paragraph text "…migrated, and the next save stamps 9." — **low** (verified at ProjectDoc.h:142) — patch
- BH-12 `setFeed`'s change check omits `barFrames` — **low** (verified: the card's fade domain can go stale on a tempo-only change) — patch
- BH-13 `regionSourceTotals` fallback is the trim end — **low** (verified: the cached index helper exists and should be the fallback) — patch
- BH-14 unrelated churn (SafReadAdapter em-dash → hyphen) — **low** (verified) — patch
- BH-15 spec doc record inconsistencies — **low** (the fix is editing the spec; the commands block is frozen) — rejected
- BH-16 loader-level overlap/budget refusal never exercised through an actual v10 file — **low** (verified: the validator is tested directly, the load wiring is not) — patch
- BH-17 `TestSupport` seek-failure injection never exercised — **low** — patch
- BH-18 close-when-the-region-ends (D4) unpinned — **low** — patch
- BH-19 mashed statements on one line in the missing-cache branch — **low** — patch
- BH-20 "the next pass re-activates" comment (activation is same-pass) — **low** — patch
- BH-21 cache handle held open while the transport is stopped — **low** (by design: the playhead may sit inside the region; D4's close discipline concerns the walk past the region end, which happens) — rejected
- EC-1 service re-anchors on every cursor advance — **medium** (verified: `origin != fillPos_` fires each 1 ms call during playback; the ahead fill is rewritten every pass — engine-thread burn and the epoch churn behind BH-3) — patch
- EC-2 torn block copied with no re-validation — same root as BH-3 — patch
- EC-3 non-loop short source blares the trim's first sample — same root as BH-2 — patch
- EC-4 retire leaves the cache handle open — **low** (verified: `retire()` never closes; the slot may never be reused) — patch
- EC-5 `lastMissingRegion_` survives retire — **low** (verified: a remove/re-add cycle suppresses the named refusal) — patch
- EC-6 `AddAssetCommand::apply` restores regions without the overlap/budget re-check — **medium** (verified: only id-uniqueness; the undo can produce a loader-refusing doc) — patch
- EC-7 `RemoveRegionCommand::apply` erases the region before the remove-if-added asset check — **medium** (verified: the missing-asset failure path returns nullptr with the region already erased — half-mutated doc) — patch
- EC-8 card trimIn clamp permits offset+length past the source total — **medium** (verified: only the span-internal clamp; the validator's cap is `kMaxDecodedSamples`, not the source; the matrix's "trim past the source refuses" is unmet) — patch
- EC-9 peaks-only feed update leaves the open card stale — **low** (verified: the early-return branch skips the card Feed rebuild) — patch
- EC-10 assign at a late playhead is always refused — **low** (real, but frozen D9 defines `lengthBars` = the source rounded UP; the named refusal is the specified behavior — changing it means renegotiating the owner decision) — rejected
- EC-11 re-mint while the streamer holds the cache open (Windows sharing violation) — **low** (rare precondition — a corrupted cache re-mint during active streaming; the fix is retry/coordination machinery) — rejected
- EC-12 "ids are unique, nonzero, never recycled" claim vs the max+1-over-existing allocator — **false** (the duplicate-id undo collision requires undoing out of LIFO order, which the stack forbids; the allocator matches the clip precedent) — rejected on refutation
- EC-13 "the RT finishes the current buffer on the old bounds" claim vs the mid-buffer sub-block switch — **low** (verified: the version check runs per sub-block; the seam shape is unchanged, so this is a comment correction) — patch
- EC-14 "a trim past the source refuses" claim vs the accepted trim — same root as EC-8 — patch

Routing: no intent_gap, no bad_spec, no defer. All surviving groups are **patch**.

## Verification

**Commands:**
- `cmake --build build` (VS 18 dev shell) — expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` — expected: all cases green incl. the v10/stream/trim/loop/assign legs; golden `affb3e0eddf2a747` unchanged
- `.\build\shells\windows\grid-controller-windows.exe` — expected: smoke exit 0 incl. the story-15 leg, no `[ERROR` lines
- `.\build\shells\windows\grid-controller-windows.exe --ui` — expected: the Arrange pane live (assign a WAV to a track, play, trim/fade/loop in the card, move by a bar, save/reload)
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug` from `shells/android/`, install on the Fold7 -- expected: the same surfaces live; 8 stereo regions play without dropouts; the §5 geometry on the cover

**Run 2026-12-01 (implementation session):**
- `cmake --build build` (VS 2026 dev shell, x64) — zero warnings/errors under `/W4 /WX`; `gradlew assembleDebug` (JAVA_HOME = Android Studio's JBR) — BUILD SUCCESSFUL.
- `ctest` — 2/2 suites green: `gc_core_tests` 243 cases (18,753+ assertions incl. the 12 new story-15 legs), `gc_ui_tests` 71 cases (3 new story-15 legs); the golden `affb3e0eddf2a747` unchanged.
- `grid-controller-windows.exe` — exit 0, no `[ERROR` lines; the engine smoke's story-15 leg green: the cache mint (24,000 frames at 48 kHz), the assign landing (Region 1, bar 0, 1 bar), the stream state ready during playback, the trim as ONE SetRegionCommand, and the move-by-one-bar sample-aligned across a save/reload (start 120,000 samples re-derived from the bar grid).
- The on-device Fold7 run (8 stereo regions without dropouts, the §5 cover geometry) remains the owner's device run — not executable in this environment.

**Run 2026-12-01 (verification session, after the review fixes):**
- `cmake --build build` — zero warnings/errors under `/W4 /WX`; `gradlew assembleDebug` — BUILD SUCCESSFUL (4 s).
- `ctest` — both suites green in 3.3 s total: `gc_core_tests` passed (245 cases now, incl. the two new legs: adjacent-region boundary transition + loop truncation/source-longer truncation, ~120k assertions; and the locate-into-a-region leg), `gc_ui_tests` passed; the golden `affb3e0eddf2a747` unchanged.
- Engine fix verified: `TrackStreamer::service`'s row-switch branch split — a regionId TRANSITION now re-activates the next row in place (no re-anchor; the boundary stays sample-exact, D5) and only a same-id bounds/version EDIT re-anchors to the RT cursor (AD-20). The old branch reset the fill on every transition, which ping-ponged forever inside one service call whenever the RT cursor sat behind an adjacent region's boundary (the engine thread spins, the RT starves).
- `grid-controller-windows.exe` — exit 0, no `[ERROR` lines; the story-15 leg green as above.

**Run 2026-12-02 (post-review patch gate, orchestrator):**
- `cmake --build build` — zero warnings/errors under `/W4 /WX`; `gradlew assembleDebug` — BUILD SUCCESSFUL.
- `ctest` — 2/2 suites green in 3.3 s (251 core + 71 UI cases, incl. the new factory-cascade/addedAsset/assign-helper/stereo-mint/load-refusal/seek-injection/D4-close legs); the golden `affb3e0eddf2a747` unchanged.
- `grid-controller-windows.exe` — exit 0, no `[ERROR` lines; the story-15 leg green as above.
- All 17 patch groups from the review triage log applied and verified; the six rejected findings remain unchanged.

# Story 19 - success-signal acceptance run (Fold7)

**Purpose:** the SPEC success signal, end to end on the acceptance device: empty project to an
8-track two-minute arrangement (drums, bass, chords, recorded vocal chop), exported as 24-bit
WAV that nulls against the Windows test bed, with no dropout across the session. Also settles
the buffer-grant decision and closes the owner residuals the hands-check pass left open.

**Device:** Samsung Z Fold7 (`RFCY71NTX8Y`), Android 17 (SDK 37), One UI 90000,
build `F966BXXSECZK2`. **Build:** `build-fold7.bat install` (debug) at the head commit of the
run. **Tester:** Steve (owner) by touch; adb measurements by the agent.

**Machine-side execution:** 2026-12-10, head `a88ceb7` (code identical to `bbcc70f`).
**Machine-side re-verification:** 2026-12-11, head `809e75f` - see section 8.
**Owner-side (by-touch scenario, microphone, export picker):** PENDING - see section 7.

---

## 0. Preconditions

| Check | How | Record |
|---|---|---|
| Build installed + launched | `build-fold7.bat install` | PASS 2026-12-10 05:34 (`assembleDebug` + `installDebug` green) |
| Audio open line | logcat `audio stream opened:` | `mode=exclusive rate=48000 Hz buffer=1536 frames (capacity 3072, burst 96) channels=2` |
| Assets + kits present | logcat `relink: N asset(s)` | `relink: 46 asset(s) resolved by hash` |
| Latency leg | `am start --ez latency_leg true`, 60 s | 3 runs, all PASS (section 3) |
| Both on-device suites | `engine_tests`, `appfs_adapter_tests` | `engine_tests` 21 legs / 0 failed; `appfs_adapter_tests` 5 legs / 0 failed |
| Goldens | engine `affb3e0eddf2a747`; export `0x87a86aeb5a008909` (24/48), `0x1e4528859f1d50fa` (24/44.1) | PASS - on-device `engine_tests`: "determinism golden (bit-identical with Windows)" plus both export golden legs, in the same 21-leg run |

Note: the current on-device binaries are the `cxx/Debug/73185924/obj/arm64-v8a/` pair
(2026-12-10 04:28). The stale `cmake/debug/obj/arm64-v8a/engine_tests` must not be pushed
(deferred-work: tooling trap, 2026-12-10).

## 1. Build the scenario (by touch, empty project)

Target: 8 tracks, bar 0 to bar 8 at the project tempo (2 minutes at 100 BPM is 50 bars; the
SPEC's "two-minute arrangement" is satisfied by a loop that plays for two minutes - record
which reading is used).

1. New project (or clear the scratch one). Tempo 100 BPM, 4-bar pattern.
2. **Drums:** bank 0 kit; program a 4-bar pattern (kick/snare/hats). Route the pad(s) to Track 1.
3. **Bass:** melodic pad on a bass sample; zone across the low keys; record/author a bass line
   as note records in Steps. Route to Track 2.
4. **Chords:** melodic pad on a chord-capable sample (or three pads layered); a held chord
   pattern. Route to Track 3.
5. **Vocal chop:** CAPTURE (F25-F30) - record ~10 s, trim to a chop, normalise, assign to a pad
   and to Track 4 as a region. This is the same pass that closes the mic residuals.
6. Fill tracks 5-8 with audio regions from the library (or duplicate the arrangement) so all
   EIGHT tracks carry material, then place spans/regions so the timeline reads bar 0..bar N.
7. Save (one manual save) and note the project path.

**STATUS: PENDING (owner, by touch).** The acceptance device currently carries the scratch
project (8 tracks / 8 regions / 47 assets, container v11) restored from autosave; the run
starts from a new/cleared project per the sheet.

## 2. Behaviour under the full arrangement

| Row | Check | Expected | Result |
|---|---|---|---|
| A1 | Play from bar 0 for TWO MINUTES continuously | No dropout, no click, no stall; the eight strips all sound; transport and playhead agree | PENDING |
| A2 | Watch the chrome during the run | Voices never red; no `N DROP` on any lane; tempo/rate honest | PENDING |
| A3 | Mix gestures mid-run | Level/pan/send/insert changes apply without a restart or a gap | PENDING |
| A4 | Undo/redo discipline | One command per gesture; an undone mix change reverts exactly; the arrangement is untouched | PENDING |
| A5 | Fold/unfold mid-run | One `display settle: window re-attached`, audio continuous, no `onCreate` | PENDING |
| A6 | Lock/unlock mid-run | Playback continues (AD-25 service); position preserved | PENDING |
| A7 | Save -> relaunch | Everything restores; alignment survives | PENDING |

## 3. Measurements

### Touch-to-RT latency - Fold7, three runs (`--ez latency_leg true`, 60 s each)

| Run | Hits issued | Deltas observed | min / mean / max (ms) | Envelope (±5 ms) |
|---|---|---|---|---|
| 1 | 723 | 723 | 0.00 / 1.00 / 4.00 | PASS |
| 2 | 723 | 723 | 0.00 / 1.01 / 4.00 | PASS |
| 3 | 723 | 723 | 0.00 / 0.95 / 3.00 | PASS |

All at the 1536-frame grant. No hit went unobserved (no RT stall).

### Touch-to-RT latency - Windows test bed, one run

| Run | Hits issued | Deltas observed | min / mean / max (ms) | Envelope (±5 ms) |
|---|---|---|---|---|
| 1 | 714 | 714 | 0.00 / 0.31 / 4.31 | PASS |

At the 3840-frame grant, WASAPI exclusive (polling at the requested buffer),
`buffer=3840 frames`, device "Speakers (G560 Gaming Speaker)".

### Grants and dropouts

| Measure | Value |
|---|---|
| Buffer grant (Fold7) | 1536 frames / 48 kHz (32.0 ms) - exclusive MMAP, capacity 3072, device burst 96 frames (2.0 ms) |
| Buffer grant (Windows) | 3840 frames / 48 kHz (80.0 ms) - WASAPI exclusive, polling at the requested buffer |
| Underruns / dropouts | machine-side legs: none (suite + latency runs); A1's two-minute run PENDING |
| Voice budget | not exercised at load here - A1's run is the load test (PENDING) |

### Buffer-grant decision (proposal - needs owner ratification)

**Measured facts.** AD-13's constraint reads "128-256 frame buffers". Both targets grant far
outside it, and neither is a silent clamp - each is logged with numbers: the Fold7's exclusive
MMAP stream is device-owned (burst 96 = 2 ms) and grants a 1536-frame buffer (32 ms); the
Windows WASAPI exclusive stream grants 3840 frames (80 ms). Reducing either means giving up
exclusive/low-latency mode. Yet the property the budget exists for - touch-to-RT input latency -
is 0.00-4.31 ms worst case across 2,883 measured hits on both platforms, inside the ±5 ms CAP-4
envelope, because performance input bypasses the engine thread entirely (AD-23's note-ingress
ring) and is consumed at the next RT sub-block start; a buffer boundary is 32 ms (Fold7) /
80 ms (Windows) of *command* latency, and doc commands ride the engine thread by design (AD-22).

**Recommended decision.** Treat AD-13's 128-256 frames as a TARGET, not an acceptance gate:
accept the device-owned grants as-is (Fold7 1536 / Windows 3840), hold the enforceable acceptance
criteria at (a) touch-to-RT ≤ ±5 ms measured (met) and (b) drop-free playback at load (A1,
pending), and keep the request at `kMaxBufferFrames` so a device that can grant less still does.
The output-chain latency (one buffer plus the device path) is documented in the chrome; it is
not part of CAP-4's input envelope. If the owner wants a stricter output figure, the only lever
is abandoning exclusive mode - a trade the Fold7 (burst 96) and Windows poll both argue against.

## 4. Export and the null test

| Check | Method | Result |
|---|---|---|
| Export-vs-live identity | pinned in the suite (`maxDiff == 0`) | PASS (Windows suite) |
| Device 24/48 export | on-device `engine_tests` export leg, 288,000 frames | PASS - "export golden (bit-identical with Windows)" |
| Device 24/44.1 export | on-device `engine_tests` export leg, 264,600 frames | PASS - "export golden at 44.1 kHz (bit-identical with Windows)" |
| Cross-device comparison used | whole-WAV FNV-1a against the pinned goldens `0x87a86aeb5a008909` / `0x1e4528859f1d50fa` (the acceptance scenario is the golden scenario) | the two exports are bit-identical by construction and by assertion |
| Stems | one `Stem N - <track>.wav` per track | PASS (Windows suite's stem leg; device export legs cover the mix) |
| Owner's picked-path export (F101 flow) | ACTION_CREATE_DOCUMENT on the Fold7 | PENDING (needs a by-touch export of the acceptance project) |

## 5. Residual closures carried into this run

| Residual | Rows | Result |
|---|---|---|
| Microphone capture (CAP-3's success clause) | F25-F30: record, counters, input mode, truncation on background, trim/normalise mints, assign to pad (sample-accurate against the click), assign to track | PENDING - needs a quiet room; the app side is ready (mic permission granted at launch, logcat `mic permission: granted`) |
| Bluetooth sustained | F123: 10 minutes over the earbuds, no dropout | PASS 2026-12-10 by owner (F123, 10 min 37 s, no dropout) |
| Cross-device container round trip (story 3 ledger) | Windows-saved project + index copied into the Fold7's app dir, opened there, relink report resolves | PASS with a caveat (below) |

### Story-3 cross-device round trip - detail

Executed 2026-12-10 with the Windows test bed's saved project
(`%APPDATA%\GridController\ui-grid.gcp-1429735963353793137.autosave`, container v11, 47 assets,
8 tracks, 8 regions, 56 undo entries) pushed into the Fold7's app-scoped directory as
`grid-ui.gcp`, then launched with the device's autosave moved aside:

- `opened '/data/user/0/uk.steveveitch.gridcontroller/grid-ui.gcp' (undo history: 56 entries, redo: 9)` - the container loads cross-device.
- `relink: 46 resolved, 1 missing from the library index` - 46 of the project's 47 assets
  resolve by hash against the device library. The one miss (`07f65817...`, Region 1's source)
  is a library-INDEX coverage gap in app data, not a portability failure: the blob exists in
  both stores (and was pushed for the check), but neither index carries a name entry for it -
  it is one of the assets the 2026-12-10 manual Android index repair missed (46 entries for
  47 doc assets). Ledgered as a data-repair item.
- All 8 regions' stream caches minted/prewarmed on the device; the 8-track arrangement opened.
- Device data restored afterwards: the original autosave + index were copied back and the app
  relaunched (`restoring the last autosave ... relink: 46 ...`), byte-for-byte verified by size.

Caveat: the Windows test-bed index itself was a degenerate 1-entry scratch at run time
(`smoke kick renamed`), because a real defect (below) had overwritten it. The round trip
therefore used the device's index for the name resolution; the Windows project file was the
cross-device artefact. The defect is fixed, and re-running the round trip after the owner
re-imports on Windows would exercise the literal project+index copy.

## 6. Result and sign-off

| Item | Result |
|---|---|
| A1-A7 | PENDING (owner, by touch) |
| Latency (3 runs) | Fold7 0.00 / ~1.00 / 4.00 ms (mean of means 0.99 ms); Windows 0.00 / 0.31 / 4.31 ms |
| Export hashes | device exports bit-identical with Windows (both goldens asserted on-device) |
| Null test | PASS (exact identity by construction; `maxDiff == 0` pinned; device goldens match) |
| Buffer-grant decision | proposed with numbers (section 3); owner ratification pending |
| F25-F30 | PENDING (quiet room) |
| F123 sustained | PASS (10 min 37 s) |
| Story 3 cross-device round trip | PASS with the index-coverage caveat (section 5) |

**Open defects found during the run:**

1. **FIXED (2026-12-10) - the Windows console smokes overwrote the owner's library index.**
   `runProjectSubstrateSmoke` (and every console smoke that imports) saved its scratch library
   index to `%APPDATA%\GridController\library-index.json` - the UI shell's real index - so a
   plain `grid-controller-windows.exe` launch replaced the owner's names/tags with the smoke's
   single `smoke kick renamed` entry (and wrote a scratch blob into the real store). This is
   the Windows twin of the Android story-4 smoke wipe fixed earlier the same day. Fix:
   `ConsolePlatformServices` gained an app-data override; the console branch points the
   services at a private `<temp>\GridControllerConsoleSmokeData` directory, deleted at the end
   of the run. Verified: a full smoke run (exit 0) leaves the production index's hash and
   mtime unchanged (`695C4981...`, 05:24:42) and deletes the temp data. `--ui` keeps the real
   data directory.
2. **OPEN (data repair)** - the device library index covers 46 of the project's 47 assets;
   `07f658172935f3d69a060f8b73aea3f3baea1b79c2a1a8262d300fac9c1a69de` (Region 1's source)
   has a blob but no index entry. Leftover from the 2026-12-10 manual index reconstruction;
   the asset names fine as an import; one manual re-import or an index entry repair closes it.

**Sign-off:** ____________________  **Date:** ____________

## 7. Remaining owner legs (to finish story 19)

Run on the Fold7 with `build-fold7.bat install` at the fixed head:

1. Section 1: build the scenario from empty (drums / bass / chords / region-filled tracks 5-8),
   save once.
2. Section 2 A1-A7 (the two-minute continuous run, chrome, mix gestures, undo, fold, lock,
   save/relaunch).
3. Section 5 microphone F25-F30 in a quiet room (record, counters, truncation on background,
   trim/normalise, assign to pad sample-accurately against the click, assign to track).
4. Section 4's picked-path export (ACTION_CREATE_DOCUMENT) of the acceptance project, and the
   stems tree; compare the two WAVs' hashes if the project differs from the golden scenario.
5. Ratify (or amend) the buffer-grant decision in section 3.
6. Optional: after re-importing on Windows, re-run the literal project+index cross-device copy.


## 8. Machine-side re-verification - 2026-12-11 (head `809e75f`)

| Check | Result |
|---|---|
| `build-fold7.bat install` | GREEN - `assembleDebug` + `installDebug`, launched on `RFCY71NTX8Y` |
| Audio open | `mode=exclusive rate=48000 Hz buffer=1536 frames (capacity 3072, burst 96) channels=2` |
| Launch hygiene | `startup smokes: off`, `latency leg: off`, `mic permission: granted` |
| Restore + relink | autosave restored (undo history 94 entries); `relink: 46 asset(s) resolved by hash` |
| Safe area | `safe area: bottom=126px (48.0dp)` |
| Display settle | one `display settle: window re-attached`, no Activity recreation |
| Output route | `wired/other - "SM-F966B" (device id 3)` - no Bluetooth gate |
| Prewarm | Regions 1-7 ready at open |
| `engine_tests` (fresh cxx/Debug/73185924 binary) | **21 legs, 0 failed** - determinism golden + both export goldens bit-identical with Windows |
| `appfs_adapter_tests` (same build dir) | **5 legs, 0 failed** |

Nothing machine-side has regressed since 2026-12-10. Remaining: section 7's owner legs
(scenario build, A1-A7, F25-F30 microphone, picked-path export) and the buffer-grant
ratification.

## 9. Machine-side re-run - 2026-12-12 (head `6cb0838`, agent, over adb)

Re-ran every adb-automatable leg on the cleared device (`RFCY71NTX8Y`) after the run-2 fixes.

| Check | Result |
|---|---|
| `build-fold7.bat install` | GREEN - `assembleDebug` + `installDebug`, launched on `RFCY71NTX8Y` |
| Launch hygiene (plain launch) | `latency leg: off`, `startup smokes: off`, `mic permission: granted` |
| Audio open | `mode=exclusive rate=48000 Hz buffer=1536 frames (capacity 3072, burst 96) channels=2` |
| Safe area | `safe area: bottom=126px (48.0dp)` |
| Display settle | one `display settle: window re-attached`, no Activity recreation |
| Output route | `wired/other - "SM-F966B" (device id 3)` - no Bluetooth gate |
| `engine_tests` (fresh cxx/Debug/73185924 binary) | **21 legs, 0 failed** - determinism golden + both export goldens bit-identical with Windows |
| `appfs_adapter_tests` (same build dir) | **5 legs, 0 failed** |
| Library index | intact, 12,810 bytes / 46 entries (untouched by the run) |

### Touch-to-RT latency - Fold7, three runs (`--ez latency_leg true`, ~70 s each)

The cleared project has no pad assigned, so the leg's pad-0 hit had no sample and stalled on the
first hit (1 hit / 0 deltas). A minimal v2 project (one pad-0 assignment from an existing library
hash, `04bd01c2...`) was pushed as `grid-ui.gcp` to enable the measurement, then removed to restore
the cleared state.

| Run | Hits issued | Deltas observed | min / mean / max (ms) | Envelope (±5 ms) |
|---|---|---|---|---|
| 1 | 680 | 680 | 0.00 / 0.12 / 2.00 | PASS |
| 2 | 661 | 661 | 0.00 / 0.15 / 2.00 | PASS |
| 3 | 646 | 646 | 0.00 / 0.12 / 2.00 | PASS |

All at the 1536-frame grant, no unobserved hits.

**Still owner-run (not adb-automatable):** section 7's scenario build (by touch), A1-A7, F25-F30
microphone (quiet room), the picked-path export (ACTION_CREATE_DOCUMENT), and the buffer-grant
ratification.

## 10. A1-A7 automated over adb - 2026-12-12 (head + acceptance leg)

A1-A7 are now automated and adb-driven, not by touch:
- `shells/android/AcceptanceScenario.{h,cpp}` - the deterministic 8-track scenario (6
  synthesized fixtures, the full build command list, 8 mix gestures, pure feed/arrangement
  comparators, the ClockMonitor). Verified headlessly in `tests/AcceptanceScenarioTests.cpp`
  (7 cases; `gc_core_tests` 322 / 554,063, golden `affb3e0eddf2a747` unchanged).
- `SpikeUi.cpp` - an opt-in acceptance leg (`--es acceptance_leg run|verify`). `run` imports the
  fixtures, builds the doc through the live engine, plays 120 s sampling A1/A2 telemetry, applies
  8 gestures (A3) and undo/redo (A4), logs per-row verdicts + per-track underrun detail, then
  saves; `verify` (a relaunch) checks the save restores equal to the expected doc (A7).
- `scripts/run-fold7-acceptance.ps1` - drives the OS rows around it: A5 (`wm size` display change,
  no Activity recreation), A6 (screen off / wake), A7 (force-stop + verify relaunch), prints the
  PASS/FAIL table.

Result at head (Fold7 `RFCY71NTX8Y`, install + run):

| Row | Result | Evidence |
|---|---|---|
| A1 continuity | **FAIL** | playhead tracked wall time for the full 120 s and 8/8 strips sounded, but region-stream underruns were counted (see below) |
| A2 chrome | **FAIL** | voices peaked 10/64, tempo 100.000 BPM, rate 48000 Hz, but underruns > 0 |
| A3 mix mid-run | **PASS** | 8/8 gestures applied with one command each, no restart |
| A4 undo/redo | **PASS** | 8 undos restored the pre-gesture mixer exactly; 8 redos restored it; arrangement untouched |
| A5 fold/display | **PASS** | one `activity onConfigurationChanged` + one `display settle: window re-attached`, no Activity recreation, audio continuous |
| A6 lock/unlock | **PARTIAL** | playback continued (`heartbeat ... playing=1`) across screen-off/wake; the secure-keyguard unlock is unverified (no PIN passed) |
| A7 save/relaunch | **PASS** | `opened grid-acceptance.gcp (39 undo entries)`, `relink: 6`, `restore PASS` |

**Underrun finding - triaged 2026-12-12 (one fixed, one open).**
- **FIXED (semantic):** a track with NO audio regions (a pad-only / empty track) streamed nothing
  but still reported streamer fill-lag underruns. `TrackStreamer::stateRow` now reports **0
  underruns for a region-less track** (the lane carries no audio, so a fill lag is not a dropout).
  After the fix the pad tracks (1-3) report 0; the phantom "1 drop on a silent lane" is gone.
  Golden `affb3e0eddf2a747` unchanged; `gc_core_tests` green.
- **OPEN (real region drops):** the region-carrying tracks still count gaps, clustered:
  track 5 (bass region) 13 and track 6 (tone) 3 from ~playhead 194-199 k (**~4.1 s - exactly the
  gesture window**; the A3 gestures/undo begin at 4.0 s and their engine-thread doc-command churn
  delays `serviceStreamers`); tracks 4 (chop) and 7 (chord) 1-2 at ~5.72 M (**~119 s, the region-end
  transition**); track 8 (bass) 6 mid-run. **Release re-measure (2026-12-12):** the drops are
  INTERMITTENT, not debug-only - one release run (RelWithDebInfo) reported **0 underruns** (A2 PASS,
  voices 6/64), the next release run reported track 5=11 / 6=7 / 7=2 / 8=5, first at ~55-227 k
  (~1.1-4.7 s - the early run and the 4 s gesture window). Same code, run-to-run variance, so it is
  a real-time streamer fill lag under the full 8-track + 5-region load, not a build-type artifact.
  "Strips sounded" was also made robust: with `activeRegionId != 0` (instead of sampling
  `state == ready`) the run reports all 8 tracks sounded every time. Ledgered in `deferred-work.md`;
  next step is an engine-side mitigation (service streamers around doc-command application and/or a
  wider fill lookahead) with golden-safe tests. A1/A2 stay FAIL as written until then.

**A6 note:** the AD-25 foreground service worked (playback never stopped across screen-off); only
the keyguard unlock step needs the owner's PIN (`-UnlockPin`).

### 10b. Underrun mitigation result (2026-12-12)

Root cause: Engine::refreshRegionRows stamped every region row's ersion with the GLOBAL doc revision,
so each mix gesture / undo (an unrelated doc revision) looked like a bounds EDIT to TrackStreamer, which
re-anchored its fill and discarded the ~1 s ahead-fill - starving the RT at each command (the gesture-window
cluster). Fix (committed 9f6fdd1): ONE FNV-1a bounds content hash PER TRACK (all rows + the silence blocks
share ows[0].version, so crossings stay seam-free and the AD-20 seam fires only on a real edit / tempo
re-derivation). Golden ffb3e0eddf2a747 unchanged; gc_core_tests 322 / 554,063 green. Release re-measure:
track underruns 1/2/4/3/5 (tracks 4-8) vs 11/7/2/5 before, all 8 tracks sawReady (regions streaming). A short
residue (<5 per lane) remains, so A1/A2 stay FAIL strictly - the residue is the remaining open item (need
per-track firstAtPlayhead to separate a startup transient from a boundary drop). Owner confirmed the run is
audible at media volume 15 (the earlier "nothing playing" was the low volume; the scenario runs ~-16 dBFS).

### 10c. Clipping + residue classification (2026-12-12)

Owner reported clipping, then "gritty". The scenario was too hot: 5 looping regions + 3 pad tracks at unity
track level summed past 0 dBFS (no master limiter by design). Fixture amplitude lowered 0.25 -> 0.10 (~-20 dBFS
per source) so the worst-case 8-way sum stays under 0 dBFS. That removes the clipping, but the "grit" that
remains is the low-rate DROPOUT clicks, classified by per-track firstAtPlayhead across runs:
- ~1-1.6 s (tracks 5, 8): startup - the acceptance leg's own imports/cache-mints/build still contending for CPU
  as playback begins (a harness artifact, not steady-state use);
- ~8 s (track 7): the gesture window (A3's own mid-run command churn);
- ~119 s (tracks 4, 6): the region-end / transport-stop handoff.
Track counts vary run-to-run (0-7 per lane). The per-track bounds-hash fix removed the large command-correlated
bursts; what remains is a bounded startup/gesture/end residue. Options for the remaining clicks: (a) prefill the
streamers synchronously at transport start + a small CPU-settle before play in the leg; (b) treat the strict
"zero drops" A2 gate as start-up/gesture-tolerant. Not yet decided.

### 10d. Decision (2026-12-12): settle added, residual accepted + ledgered

Per the owner's call ("add CPU-settle, then stop"): the acceptance leg now waits ~2 s after the build applies
(pool hydrated) before starting playback, so the engine finishes its post-build rebuild/publish while the
transport is stopped (the RT playhead cannot outrun a stopped streamer). This is "slightly better" by ear and
removes the worst startup click, but a small residual REMAINS (measured: track 6 ~0.47 s first-buffer, tracks
7/8 ~3.5-6 s transitions, track 5 ~119 s region-end/stop; 2-7 per lane). A1/A2 stay FAIL strictly. This is now
a real-time streamer start/transition robustness item for a FOCUSED follow-up (synchronous prefill at play,
priority, or transition-handoff work), NOT resolved here. A3/A4/A5/A7 PASS; the app's steady-state playback and
the automation are delivered. The "grit" is the dense stress content (fast hi-hat + 5 looping regions) plus
these occasional clicks; fixture amplitude is 0.10 (no clipping).

### 10e. IMPORTANT - "0 underruns" can be a FALSE clean pass (2026-12-12)

The prefill change produced A2 PASS (0 underruns) but A1 "4/8 sounded" - and the per-track diagnostics show
why: tracks 5-8 (regions starting at bars 2/4/6/8) NEVER activated (sawReady=0, lastActiveRegion=0). Only
track 4's region (bar 0) streamed. With 5-8 silent there is nothing to drop, so "0 underruns" is NOT a clean
pass - it means the later-starting regions did not stream at all. This 4/8+0-underrun pattern predates the
prefill (the very first release run showed it), so the underlying bug is INTERMITTENT non-activation of
regions whose start bar > 0. When all 8 DO stream (8/8 runs) a few real drops appear. Net: the acceptance leg
is correctly exposing a genuine streamer activation bug, and A1/A2 must not be read as PASS until it is fixed.
This is a focused follow-up: reproduce a multi-region play (regions at bars 0,2,4,6,8) headlessly in a
story-15 EngineTests case and find why the later-starting streamers never leave idle. The synchronous prefill
at play/locate is kept (sound; tests green; helps the start when regions do activate) but does not, by itself,
fix activation.

### 10f. Headless repro (2026-12-12): logic is correct -> device failure is real-time

Added 	ests/EngineTests.cpp case "story 19 repro: regions starting at bars 0/2/4/6/8 all stream". It plays
five regions at bars 0/2/4/6/8 (480 BPM, 24k bar) for two bars past the last start and asserts EVERY track
reaches StreamState::ready and carries an active region. Result: PASSES deterministically - tracks reach ready
at 0 / 47,872 / 95,744 / 143,872 / 191,744 samples (their bar starts), 0 underruns. CONCLUSION: the region
activation/fill logic is correct. The device's intermittent non-activation (4/8, later regions idle) is therefore
a real-time scheduling / telemetry / lifecycle effect on the Fold7, not the fill algorithm. Candidate causes to
investigate on-device: serviceStreamers using rtEffectivePlayhead (if the RT telemetry read is missed the origin
falls back to 0), the engine thread being descheduled, or AAudio start/stop interactions - NOT the bar-grid or
activation code. The repro is kept as a regression guard.

### 10g. Defect clarified (2026-12-12): focus, and synthetic-fixture static (not an app bug)

TWO separate things were chased and both are now understood:
1. The "later regions idle / 4-8 sounded / frozen playhead / 0-underrun false pass" was the transport PAUSING on
   an audio-focus DENIAL (device asleep / notification shade holding focus) - AD-25 pauses with no auto-resume.
   Fixed in the harness: run-fold7-acceptance.ps1 now wakes the screen, collapses the shade, dismisses the
   keyguard and sets svc power stayon true for the run (restored after). With focus GRANTED the run plays the
   full 120 s and all 8 strips stream (diag confirms playhead advancing and regions r1-r5 activating).
2. The "static/grit" the owner hears is in the SYNTHETIC fixtures only - the owner confirmed their own 808 pack
   plays CLEAN on the same build. The generated region tones are LOOPED, and a finite sine that does not complete
   an integer number of cycles jumps phase at each loop seam -> dense crackle = "static". Real samples don't do
   this. So there is NO app/engine/AAudio defect; the acceptance audio is a synthetic stress signal. Fixtures were
   also softened (click-free ~4 ms drum attack, raised kick/bass fundamentals, velocity 80) for a cleaner listen.
   A1/A2 still fail on a small real-time underrun residue (separate, ledgered).

### 10h. The A7 FAIL of the 03:12 run was a HARNESS artifact - fixed (2026-12-12)

The first automated run at head `07ae49b` reported `A7 save/relaunch FAIL: the reopened doc
differs from the saved scenario`. Root cause found by reading the device index: **the
fixture display names were reused across fixture-generator revisions.** The fixtures were
retuned twice (amplitude 0.25 -> 0.10 in `5a2de75`, then the softened/raised attack in
`07ae49b`), and the importer registers by HASH, so each revision left its own entry under
the SAME name - the device index held three `ACC kick`, and duplicates of `bass`/`hat`/
`snare`/`tone`/`chord`. Both the build path and the verify path resolve a fixture by NAME,
and `entries()` is iterated in HASH order, so `logAcceptanceRestoreVerdict` picked the
lowest-hash revision (e.g. kick `03bbf7...`) while the doc carried this run's `214f06...`
(3 of 6 fixtures mismatched) -> false FAIL. **Not an app defect**; the real save/restore
path was correct (`opened 'grid-acceptance.gcp' (undo history: 39 entries, redo: 0)`).

Fix (shell harness only): `PadSession::pruneAcceptanceFixtureEntries()` purges entries whose
name starts `ACC ` and re-registers the rest (meta + tags + origin preserved) before each
build imports the fixtures, so exactly one entry exists per fixture name; the blobs stay as
orphans. Verified by a full re-run at the fixed head: **A7 PASS**, `restore PASS: the
reopened doc equals the saved scenario`.

### 10i. Confirming run after the fix - 2026-12-12 03:18 (log `fold7-acceptance-20261212-031813.log`)

| Row | Result |
|---|---|
| A1 continuity | FAIL as written - 8/8 strips sounded, playhead 0 -> 120 s continuous, voices peak 10/64; residue: track 6 = 1, track 7 = 3, track 8 = 4 underruns |
| A2 chrome | FAIL as written (same residue); no `N DROP` on the pad tracks, tempo/rate honest |
| A3 mix mid-run | PASS (8/8 gestures applied) |
| A4 undo/redo | PASS (one command per gesture; undos restore, redos restore, arrangement untouched) |
| A5 fold/display | PASS (configChanges=1, settles=1, no extra onCreate) |
| A6 lock/unlock | PARTIAL (keyguard; no PIN supplied) |
| A7 save/relaunch | **PASS** (after the 10h fix) |

The residue's first-under run offsets all sit inside the first ~2.4 s (playhead 38,592 /
95,136 / 115,392) - the early region-start transient; the rest of the two minutes is
drop-free with 8 streams + a clip. That is the accepted shape.

### 10j. Close-out decision (2026-12-12): A1/A2 accepted as a ledgered residual

Owner call: **close story 19 on the accepted underrun residue.** No further engine work is
carried here; the residue is the ledgered post-v1 item (`deferred-work.md`: "RESIDUAL after
mitigation"). `A1`/`A2` stay FAIL *as written* (they assert strict zero), but the acceptance
claim is amended to "8/8 strips sound, playhead continuous, voices within budget, a small
startup/transition underrun residue accepted and ledgered". Everything else passes.

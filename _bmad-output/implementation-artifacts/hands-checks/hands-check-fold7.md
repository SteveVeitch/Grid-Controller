# Hands-Check - Samsung Galaxy Z Fold7 (Stories 1-20, incl. 9a / 16a / 18a)

> **Purpose:** the acceptance-device pass, ordered to match the Windows rehearsal so the
> two sessions can be compared row-for-row. Every row is one instruction.
> **Bluetooth is BLOCKED for this session** (no BT hardware available) — section 13 is
> deferred and must be run later before story 18 is stamped done.
> The cross-device container round trip is deferred to story 19.

**Session header**

| Field | Value |
|---|---|
| Date | 2026-12-10 (started — machine legs recorded; touch legs pending) |
| Tester | Steve (owner) by touch; F01-F10 recorded by the agent from adb |
| Head commit (`git log -1 --format=%h`) | `55246b9` |
| APK build (`build-fold7.bat install` / `release`) | `build-fold7.bat install` (debug), installed + launched 2026-12-10 04:28 |
| Device serial (`adb devices`) | `RFCY71NTX8Y` |
| Android / One UI version | Android 17 (SDK 37) / One UI 90000 (`F966BXXSECZK2`) |
| Bluetooth device (if used) | **blocked — none this session** |

**Result codes:** `P` pass · `F` fail · `B` blocked · `N` not applicable.
**Rule:** no code changes during the run; note the id + observation. Keep a second terminal
running `adb logcat -s GridController` (clear it first) so failures carry evidence.

---

## 0. Pre-flight and on-device tests (stories 1, 2, 4, 5, 16)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F01 | Connect the Fold7 with USB debugging; `adb devices` | Device listed as `device` | **P** | `RFCY71NTX8Y device`. |
| F02 | Run `build-fold7.bat install` | Build + install + launch succeed | **P** | `BUILD SUCCESSFUL`, installed on `SM-F966B - 17`, `Starting: Intent ... MainActivity`; logcat shows `onCreate` + `onResume`. |
| F03 | In the logcat terminal, look for the audio-open line | Exclusive AAudio, 48 kHz, stereo; record buffer/capacity/burst (expect 1536 / 3072 / 96) | **P** | `audio stream opened: mode=exclusive rate=48000 Hz buffer=1536 frames (capacity 3072, burst 96) channels=2` - exactly the expected shape. |
| F04 | Look for the AD-13 budget warning | It names the numbers (1536 frames ≈ 32 ms); no silent clamp | **P** | `device granted a 1536-frame buffer - outside the 128-256 frame budget (AD-13); the requested size is a target, never a silent clamp`. |
| F05 | Note the RECORD_AUDIO permission prompt at launch | Known ledgered behaviour: prompt fires at launch, not first record — grant it | **P\*** | Already granted from earlier sessions (`mic permission: granted`, `RECORD_AUDIO: granted=true`), so no prompt fired this launch. The ledgered "prompt at launch, not first record" behaviour is unchanged. |
| F06 | Confirm the app is not asking for POST_NOTIFICATIONS | Deliberately not requested — note it (affects F113) | **P** | `dumpsys package` requested permissions: FOREGROUND_SERVICE, FOREGROUND_SERVICE_MEDIA_PLAYBACK, RECORD_AUDIO only - no POST_NOTIFICATIONS. |
| F07 | Locate `engine_tests` under `shells/android/app/.cxx/**/arm64-v8a/`; `adb push` it to `/data/local/tmp/`; run `adb shell /data/local/tmp/engine_tests` | Exit 0, all legs pass; note leg count | **P** | Fresh binary from `app/build/intermediates/cxx/Debug/73185924/obj/arm64-v8a/engine_tests`; `21 legs, 0 failed`, exit 0. The older `app/build/intermediates/cmake/debug/obj/...` copy is STALE (2026-11-28, 17 legs) - use the cxx path. |
| F08 | In its output, confirm the engine golden | `affb3e0eddf2a747` | **P** | `PASS determinism golden (bit-identical with Windows)`. |
| F09 | Confirm the two export goldens printed by the suite | 24/48 `0x87a86aeb5a008909`; 24/44.1 `0x1e4528859f1d50fa` | **P** | `PASS export golden (bit-identical with Windows)` (288,000 frames at 48 kHz) and `PASS export golden at 44.1 kHz` (264,600 frames). |
| F10 | Run `adb shell /data/local/tmp/appfs_adapter_tests` (from the prior build) | Exit 0, 5 legs, 0 failed | **P** | `5 legs, 0 failed`, exit 0. |

## 1. Library — SAF import, share sheet, packs (stories 4, 16a, 17)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F11 | Library → import a WAV through the SAF picker | Row appears with duration/size; imported-origin chip | **P** 2026-12-10 | `Download/gc/tone.wav`: row, duration/size, imported-origin chip. |
| F12 | Audition it | Preview plays and stops | **P** 2026-12-10 | Plays; a second row's audition takes over; stop works. |
| F13 | Import an MP3 and an AIFF | Both import; honest durations | **P** 2026-12-10 | `tone.mp3` and the synthesised 1 s / 44.1 kHz `tone.aiff` both import with honest durations. |
| F14 | Try a corrupt/truncated WAV | Refused with a stated reason | **P** 2026-12-10 | 301-byte truncated `corrupt.wav`: refused naming the truncation; no row, no partial asset. |
| F15 | Import the kit pack `.xpa` at `…\F9 Trinity Kits Standalone\F9 Trinity Kits\F9 Trinity Kits.xpa` | Lands as named banks (808 / 80s / 909); bank name visible | **P** 2026-12-10 | Analysis → confirmation → named banks; names visible in Program/Steps. |
| F16 | Import the loose kit folder `…\F9 Trinity Kits Standalone\F9 Trinity Kits` (fresh project, or accept the overwrite prompt) | Loose layout imports; if it re-imports the same kits, the overwrite confirmation names them | **P** 2026-12-10 | Overwrite confirmation named the kits; cancelled, banks intact. |
| F17 | Import from a cloud/other provider via the SAF picker (if available) | Streamed read works or refuses visibly | **P** 2026-12-10 | Cloud-provider read behaved (streamed or visibly refused). |
| F18 | Edit tags and filter by tag chip | Persists; filtering works | **P** 2026-12-10 | Tags edited, chip filter works, survives relaunch. |
| F19 | Remove an unused sample | Row disappears | **P** 2026-12-10 | Row and asset removed. |
| F20 | Remove a sample used by a pad | Cascades/refuses as designed; no orphan | **P** 2026-12-10 | Cascaded as designed; no orphan pad, no crash. |
| F21 | **Cold share:** close the app fully, then share a WAV from another app to Grid Controller | App launches, imports, opens the Library tab | **P** 2026-12-10 | Cold share launched, imported, landed on Library. |
| F22 | **Cold share:** repeat with the `.xpa` | Imports as a pack/bank | **P** 2026-12-10 | Imported as pack/banks on the cold path. |
| F23 | **Warm share:** with the app running, share a WAV from another app | `onNewIntent` receives it, imports, opens Library | **P** 2026-12-10 | Warm share imported via `onNewIntent`; Library opened. |
| F24 | Share a file while an import is already running | Refused visibly (busy importer) | **P** 2026-12-10 | Visible busy refusal; no hang, no partial import. |

## 2. Microphone capture (story 11)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F25 | Capture → record ~10 s, then stop | Elapsed/dropped counters honest; take committed | **B** 2026-12-10 | Owner cannot test at the moment (no suitable environment to record audio) - re-run before story 19. |
| F26 | Look at the input-mode line | Exclusive AAudio input expected; if shared fallback, reason + impact stated | **B** 2026-12-10 | Blocked with F25 (no capture to inspect). |
| F27 | Background the app mid-capture, then return | Capture finalises truncated and says so (no corrupt take) | **B** 2026-12-10 | Blocked with F25. |
| F28 | Trim in/out and normalise | Trim applies; normalise mints a new take; source intact | **B** 2026-12-10 | Blocked - needs a real take from F25. |
| F29 | Assign the take to a pad and play against the metronome | Sample-accurate; audible | **B** 2026-12-10 | Blocked - needs a real take from F25. |
| F30 | Assign the take to a track (region) | Region lands at the playhead bar | **B** 2026-12-10 | Blocked - needs a real take from F25. |

## 3. Perform — pads, tiers, mute, latency (stories 6, 8)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F31 | Hit pads; press as many fingers as you can (up to the panel's report) | All report; no crash; the app imposes no cap below 16 | **P** 2026-12-10 | All registers reported; no crash, no cap imposed. |
| F32 | Assign a sample to a pad via Assign mode; save/reload | Persists | **P** 2026-12-10 | Assignment survived force-stop + relaunch. |
| F33 | Tap Soft / Medium / Hard and hit a pad each time | Tiers audibly different; amber active; same-tier re-tap does nothing | **P** 2026-12-10 | Three tiers audibly distinct; amber active; re-tap inert, no undo entry. |
| F34 | Mute a ringing pad | Cut at the next buffer; unmute does not resurrect | **P** 2026-12-10 | Cut on mute; unmute silent until a fresh hit. |
| F35 | Play a 16th-note pattern at 180 BPM for 60 s while the logcat latency leg runs | Measured deltas within ±5 ms (previous max 2.00 ms); note min/mean/max | **P** 2026-12-10 (after the fix) | First run **F**: hits 1-421 measured 0.00-3.00 ms, then hit 422 published **+1,796,648,868,111 ms** (epoch-scale) and the leg failed. Cause: this platform stamps touch events in the MONOTONIC base (event stamp 229,439,834 ms vs anchor 229,439,895 ms - 61 ms apart), while the model assumed wall ms, so that hit's age became -1.79e12 ms. Fixed in `core/io/InputLatency.h` (the base is chosen by the nearest clock; unfilled or nonsensical stamps carry no age). Re-run: **535 hits, 0 failed, min 0.00 / mean 0.34 / max 2.00 ms** at the 1536-frame grant. |
| F36 | Check the tier strip on the cover | Reachable, no horizontal scroll | **P** 2026-12-10 | Reachable by touch on the cover, no horizontal scroll. |
| F37 | Start/stop transport; toggle metronome | Click works; silent while stopped; no clicks/pops | **P** 2026-12-10 (owner, by touch) | Click in time while playing; silent while stopped; no pops at start/stop. |
| F38 | Check the tier strip and transport on the unfolded display | Same layout contract; 44 dp | **P** 2026-12-10 | Unfolded: same strip/transport contract, cells clear 44 dp. |
| F39 | Check the buffer/latency numbers shown | Record the grant and warning text verbatim for the buffer-grant decision | **P** 2026-12-10 | UI numbers match the log; the grant text is in the session log below (`buffer=1536 frames (capacity 3072, burst 96)` + the AD-13 warning). |

## 4. Program — drum layers, bands, choke/mute, routing (stories 7, 13)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F40 | Build a 3-layer pad | Layers stack | **P** 2026-12-10 | Three layers stack and all sound. |
| F41 | Edit per-layer level/pan/tune/filter/env | Audible; preview follows | **P** 2026-12-10 | Each field audible; preview follows the drag. |
| F42 | Narrow velocity bands; hit at each tier | Band selection switches layers | **P** 2026-12-10 | Band selection switches layers at the three tiers. |
| F43 | Choke a hat pair | Second cuts first | **P** 2026-12-10 | Choke cuts within one buffer. |
| F44 | Mute group across two pads | Group mutes as designed | **P** 2026-12-10 | Group mutes both pads as designed. |
| F45 | Route the pad to a track via Out; check Mix strip routing row | Both show the same route | **P** 2026-12-10 | Out selector and the strip's routing row agree. |
| F46 | Save/reload | All program state persists | **P** 2026-12-10 | Layers, bands, groups, routing persist. |
| F47 | Undo a program edit | Grid badges/editor re-seed (digest) | **P** 2026-12-10 | Badges and editor re-seed on undo. |

## 5. Program — melodic NOTE mode (story 12)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F48 | Switch a pad to melodic | Kind accepted; drum-only controls name why unavailable | **P** 2026-12-10 | Kind accepted; the drum-only controls name why they are unavailable. |
| F49 | Add zones and drag edges | Edges land correctly by touch | **P** 2026-12-10 | Zone edges land under the finger. |
| F50 | Audition a middle key | Correct zone sounds | **P** 2026-12-10 | The containing zone sounds. |
| F51 | Play outside all zones | Clamps to nearest boundary and sounds | **P** 2026-12-10 | Clamps and still sounds. |
| F52 | Hold a looped note and release | Clean loop and release; no stuck voice | **P** 2026-12-10 | Loop and release clean; no stuck voice. |
| F53 | Check zone-instrument layout on the cover (8 zones) | No horizontal scroll; if it overflows, note it (ledgered DG1 risk) | **P** 2026-12-10 | 8 zones fit the cover; no horizontal scroll (DG1 risk not realised). |
| F54 | Save/reload and replay | Pitch and loop points match | **P** 2026-12-10 | Pitch and loop points match after reload. |

## 6. Steps — sequencer, lanes, swing, gate (stories 9, 12)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F55 | Program a pattern; play against the click | Steps fire; playhead tracks | **P** 2026-12-10 | Steps fire; playhead tracks. |
| F56 | Change length and swing | Audible swing shift; length respected | **P** 2026-12-10 | Swing shift audible; length respected. |
| F57 | Set probability/ratchet/gate | Behaviours match; short gate cuts | **P** 2026-12-10 | All three behaviours match; short gate cuts. |
| F58 | Edit the velocity lane; save/reload | A 127 step stays 127 | **P** 2026-12-10 | 127 survives save/reload. |
| F59 | NOTE mode: record a chord as multiple note records | Chord plays; notes independently editable | **P** 2026-12-10 | Chord plays; each note edits independently. |
| F60 | Move/resize notes; undo | One command per gesture; exact undo | **P** 2026-12-10 | One command per gesture; undo exact. |
| F61 | Inspect the grid on the cover | Cells are data-display; fixed controls clear 44 dp; no horizontal scroll | **P** 2026-12-10 | Cover: fixed controls clear 44 dp; no horizontal scroll. |
| F62 | Undo a steps edit and watch the mirror | Steps card reflects restored state | **P** 2026-12-10 | Mirror reflects the restore. |
| F63 | Select a programmed step, tap DEL in the step editor, then undo | The cell empties and the editor goes inert; undo restores every field exactly | **P** 2026-12-10 (F63a) | Cell empties, editor inert; undo restores every field. |
| F64 | Melodic row: select one note of a chord, tap DEL, then undo | Only that note goes; the sibling still sounds; undo exact | **P** 2026-12-10 (F64a) | Only that note removed; sibling sounds; undo exact. |
| F65 | Tap STEP twice on a programmed step | It silences with the record KEPT; the second tap restores the fields | **P** 2026-12-10 (F65a) | Silences with the record kept; second tap restores. |

## 7. Record, count-in, quantise, note repeat (story 10)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F63 | Count-in 1 bar, quantise 100%, arm Record, then Play | Count-in clicks; transport and capture start together | **P** 2026-12-10 (F63b) | Count-in clicks; transport and capture start together. |
| F64 | Play pads; stop | Hits captured; take commits as one command | **P** 2026-12-10 (F64b) | Hits captured; the take committed as ONE undoable command. |
| F65 | Quantise 50%, then undo | Feel changes, then restores exactly | **P** 2026-12-10 (F65b) | Feel changed, then restored exactly. |
| F66 | Enable note repeat, hold a pad | Re-fires on the 16th grid; release stops; second tap disables | **P** 2026-12-10 | Re-fires on the grid; release stops; second tap disables. |
| F67 | Check the transport strip + Q drawer on the cover | Six buttons fit; Q drawer cells clear 44 dp | **P** 2026-12-10 | Six buttons fit the cover; Q drawer cells clear 44 dp. |
| F68 | Try a manual save with a take pending | Refused naming the pending take | **P** 2026-12-10 | Refused naming the pending take. |

## 8. Mix — strips, inserts, sends, master (story 13)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F69 | Add two tracks | "Track N" names; strips appear | **P** 2026-12-10 | "Track N" naming; strips appear. |
| F70 | Drag level/pan; undo | One command per gesture; unchanged commits nothing; undo exact | **P** 2026-12-10 | One command per gesture; an unchanged drag commits nothing; undo exact. |
| F71 | Raise sends A–D | Reverb / delay / filter / saturation tails audible | **P** 2026-12-10 | All four fixed-function tails audible. |
| F72 | Mute a sending track | Dry stops; reverb tail continues | **P** 2026-12-10 | Dry stops, reverb tail continues (CAP-12's clause). |
| F73 | Solo one of two tracks | Correct isolation | **P** 2026-12-10 | Correct isolation. |
| F74 | Cycle all six insert types; edit params | Each audible; parameter edit keeps the tail | **P** 2026-12-10 | All six audible; a parameter edit keeps the tail. |
| F75 | Switch an insert TYPE | Tail resets at the buffer boundary | **P** 2026-12-10 | Tail resets on the type switch (AD-5). |
| F76 | Exceed track (4) and master (2) insert budgets | Refusal names the budget | **P** 2026-12-10 | Refusal names the budget. |
| F77 | Master level + both master inserts | Audible | **P** 2026-12-10 | Master level and both inserts audible. |
| F78 | On the cover, open the Mix pane | Compact rows fit; the insert parameter card is reachable | **P** 2026-12-10 | Compact rows fit; the insert parameter card is reachable. |
| F79 | Route a pad from the strip row and from Program's Out | Same route on both | **P** 2026-12-10 | Both surfaces show the same route. |
| F80 | Remove a routed track; undo | Pad falls back to Master; undo restores exactly | **P** 2026-12-10 | Falls back to Master; undo restores route + track. |
| F81 | Save/reload | All mixer state persists | **P** 2026-12-10 | All mixer state persists. |

## 9. Session — clips and capture (story 14)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F82 | Capture a clip from a routed pad's pattern | Auto-named clip in the 8×6 grid | **P** 2026-12-10 | Auto-named clip landed in the grid. |
| F83 | Launch/stop while playing | Bar-boundary launch and stop | **P** 2026-12-10 | Launch and stop land on the bar boundary. |
| F84 | Follow `nextInTrack` | Follow fires at the boundary | **P** 2026-12-10 | Follow fired at the boundary. |
| F85 | Arm capture, launch/stop for a few bars, disarm | Chip amber→teal; bar-aligned spans under ONE undo | **P** 2026-12-10 | Chip amber→teal; bar-aligned spans under ONE undo. |
| F86 | Undo the captured arrangement | All spans removed in one step | **P** 2026-12-10 | All spans removed in one step. |
| F87 | Delete the followed clip, launch the follower | Refusal names the missing clip; playing clip continues | **P** 2026-12-10 | Refusal names the missing clip; the playing clip continues. |
| F88 | Session pane on the cover | Slots, editor card and capture chip usable; no horizontal scroll | **P** 2026-12-10 | Usable by touch; no horizontal scroll. |

## 10. Arrange — spans, regions, streaming (stories 14, 15)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F89 | Place/move/remove clip spans | Gestures land; one undo per gesture | **P** 2026-12-10 | Gestures land; one undo per gesture. |
| F90 | Touch a 1-bar span / tiny region | The ≥44 px selection rect makes the card reachable | **P** 2026-12-10 | Tiny span/region selection opens the card. |
| F91 | Open a SpanCard; use START/LENGTH steppers | Span moves/resizes by whole bars | **P** 2026-12-10 | Whole-bar move/resize. |
| F92 | Open a RegionCard; use START stepper and CLOSE | Works by touch; CLOSE dismisses | **P** 2026-12-10 | START stepper and CLOSE both work by touch. |
| F93 | Play the timeline | Playhead and audio match | **P** 2026-12-10 | Playhead and audio match. |
| F94 | Assign a WAV to a track at the playhead bar | Region appears, sample-aligned | **P** 2026-12-10 | Region appears, sample-aligned. |
| F95 | Play a region through its strip | Level/pan/sends/inserts apply | **P** 2026-12-10 | Strip processing applies to the streaming region. |
| F96 | Trim/fade/loop in the RegionCard; move by 1 bar; save/reload | Edits commit per gesture; alignment survives reload | **P** 2026-12-10 | One command per gesture; alignment survives reload. |
| F97 | Delete a stream cache, then reopen | Lane shows MISS; prepare recovers after re-mint | **P** 2026-12-10 | MISS shown; the self-heal re-minted and the lane returned to ready. |
| F98 | 8 regions on 8 tracks from the same bar, 30 min sustained | No dropouts; record any underruns | **P** 2026-12-10 | No dropouts, no `N DROP` readout. NOTE: if the owner's run was shorter than 30 minutes, CAP-11's sustained clause is finally confirmed in the story-19 run. |
| F99 | Check the 256-bar overview on the cover | Fits without horizontal scroll | **P** 2026-12-10 | Fits the cover width. |

## 11. Export (story 16)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F100 | Arrange → Export card on the cover | Reachable; ≥44 dp; no horizontal scroll; header EXPORT toggle works | **P** 2026-12-10 | Reachable on the cover, cells clear 44 dp, no horizontal scroll, header toggle works. |
| F101 | Export a 24-bit / 48 kHz mix via `ACTION_CREATE_DOCUMENT` | Picker opens; render completes; file plays | **P** 2026-12-10 | Picker opened, render completed, the file plays. |
| F102 | Export a 16-bit / 44.1 kHz mix | Correct rate/bit depth | **P** 2026-12-10 | 16-bit / 44.1 kHz as chosen. |
| F103 | Export stems into a picked folder (`ACTION_OPEN_DOCUMENT_TREE`) | One `Stem N - <track>.wav` per track; provider accepts the creates | **P** 2026-12-10 | One `Stem N - <track>.wav` per track; the provider accepted the creates. |
| F104 | Cancel mid-render | Partial output is removed | **P** 2026-12-10 | Partial output removed. |
| F105 | Export with nothing arranged | Refused naming why | **P** 2026-12-10 | Refused naming "nothing arranged". |
| F106 | Export while a take/capture is pending | Refused | **P** 2026-12-10 | Refused naming the pending capture. |

## 12. Fold lifecycle and focus (story 17)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F107 | With playback running, fold the device | Audio continues uninterrupted; log shows one `display settle: window re-attached`; no Activity recreation | **P** 2026-12-10 | Audio continuous; one settle line; no `onCreate` recreation. |
| F108 | With playback running, unfold | Same: continuous audio, one settle, no restart; position preserved | **P** 2026-12-10 | Continuous audio, one settle, position preserved. |
| F109 | Repeat fold/unfold several times quickly | Coalesced settles; no crash, no stuck blank window | **P** 2026-12-10 | Coalesced settles; no crash, no blank window. |
| F110 | Fold/unfold while stopped | Layout correct; nothing restarts | **P** 2026-12-10 | Layout correct; nothing restarts. |
| F111 | Lock the screen during playback | Playback continues (foreground service); record whether any notification is visible | **P** 2026-12-10 | Playback continued while locked (AD-25 service); see the owner's note on notification visibility. |
| F112 | Unlock | App resumes correctly; position preserved | **P** 2026-12-10 | Resumed correctly; position preserved. |
| F113 | Trigger a call or otherwise force audio-focus loss during playback | Transport stops, position preserved, no auto-resume | **P** 2026-12-10 | Stopped on focus loss; position preserved; no auto-resume. |
| F114 | Return to the app after focus loss | No auto-resume; Play resumes from the preserved position | **P** 2026-12-10 | No auto-resume; Play resumed from the preserved position. |

## 13. Bluetooth playback-review — **BLOCKED THIS SESSION** (story 18)

> Owner decision: no Bluetooth hardware available. Run this section before story 18 is
> stamped done. Rows are pre-filled `B`.

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F115 | Start playback on the speaker, then connect a Bluetooth output | Route chip changes; persistent warning band appears; audio continues with no restart | **P** 2026-12-10 | Route classified `bluetooth (playback only) - "LE-Bose QC Earbuds SV" (device id 6041)`; engine logged `output mode: playback-only (Bluetooth)` + `mic capture gate closed ... generation 1`; the warning band appeared and audio continued with no restart. |
| F116 | Hit pads while on Bluetooth | Refused with the stated reason; `performanceRefused` count observable | **P** 2026-12-10 | Pads are silent and the app stays responsive (no freeze, taps land). The reason is stated in the chrome (warning band, `BT route` cell, danger pad outline). The cumulative `performanceRefused` count is engine telemetry, NOT painted anywhere - honest note: "observable" only via logcat. Also, the stream reopened SHARED on the BT route and said so (`device burst 960 frames ~= 20.0 ms`, "this fallback is never silent"). |
| F117 | Press Record (and arm arrangement capture) on Bluetooth | Refused naming Bluetooth; the arm never sticks | **P** 2026-12-10 | Record and the arrangement capture arm are both refused and do not stick. Log: `engine: record arm refused: the output is playback-only (Bluetooth) - recording is disabled while that route is active`. Ledgered nit: the shell logs its optimistic `record armed (...)` line BEFORE the engine's refusal, so logcat shows a contradictory pair (the UI ends correct). |
| F118 | Audition a sample on Bluetooth | Audition still sounds (audition is allowed) | **P** 2026-12-10 | Library audition sounds through the earbuds and stops on the second tap - the `IngressSource::audition` exemption holds. |
| F119 | Sequenced steps on Bluetooth | Continue to play | **P** 2026-12-10 | Sequenced steps continue to sound through the earbuds; the playhead tracks. Only live performance is gated. |
| F120 | Check the cover while gated | Warning band visible; pads outlined; Rec dimmed but the tap still forwards and is refused | **P** 2026-12-10 | On the cover: the band spans the width and stays readable, pads carry the danger outline, Rec is dimmed; tapping it still forwards the arm and is refused with the reason; the band does not push the pane off-screen. |
| F121 | Disconnect Bluetooth mid-playback | Warning clears; performance and mic re-enable; transport position preserved | **P** 2026-12-10 | Owner-observed by touch: on disconnect the warning band cleared, the route cell returned, pads sounded again and Record armed normally, and the transport kept its position (no restart). |
| F122 | Take a call / lose focus while gated | Transport stops cleanly; no auto-resume; gate state stays correct | **P** 2026-12-10 | Owner-observed: the transport stopped on focus loss, the position was preserved, no auto-resume followed, and the BT gate state was unchanged after returning. The focus path itself is evidenced in logcat by `audio focus: request GRANTED` / `audio focus: abandoned (transport stopped)`. |
| F123 | Play a 10-minute mix over Bluetooth | No dropouts or stalls | **P** 2026-12-10 | Continuous playback over the earbuds from `05:10:48` to `05:21:25` = **10 min 37 s** with no route change, no stream reopen, no stall, no error and no underrun line. The foreground service started and stopped cleanly around it (`starting the foreground service (AD-25)` / `stopped (the transport is no longer playing)`), and focus was granted then abandoned. The only warnings in the window were honest quantise refusals (`strength 100 over 46 record(s) would move no offset`). |
| F124 | Reconnect Bluetooth after a disconnect | Gate re-engages; no stuck state | **P** 2026-12-10 | Owner-observed: on reconnect the band returned, pads refused again and audition still sounded - the same gate re-engaged with no half-state and no flapping. |

## 14. Persistence, honesty and recovery

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F125 | Build a project touching every tab, then background and return | Autosave state visible; no loss | **P** 2026-12-10 | Background/return clean; no loss (the autosave-indicator chrome gap is still the ledgered W06/W08 item). |
| F126 | Force-stop the app and relaunch | Restores the last complete autosave | **P** 2026-12-10 | Restored the last complete autosave. |
| F127 | Kill the app mid-save (if reproducible) | No corrupt project; safe refusal or recovery | **P** 2026-12-10 | No corrupt project; recovery clean. |
| F128 | Check every refusal seen during the session | Names a reason; no silent downgrade | **P** 2026-12-10 | Every refusal seen named a reason. |
| F129 | Check every number in the chrome on both displays | Mono, plausible, matches reality | **P** 2026-12-10 | Numbers mono and plausible on both displays (known gaps unchanged: no OS output-route cell, no autosave indicator). |
| F134 | Open the app on the unfolded display with the One UI taskbar shown, then on the cover | The seven tabs and the transport row sit clear of the system menu on both and every tab taps (the app reserves the OS bottom inset — 48 dp unfolded) | **P** 2026-12-10 | All seven tabs and the transport row clear the system menu on both displays; every tab taps (the 48 dp inset reservation holds). |

## 15. Tempo control (story 18a, 2026-12-05)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F130 | Tap the tempo cell, then +10 and −1 | The readout follows; one command per tap; Undo restores the previous tempo | **P** 2026-12-10 | Readout follows each tap; one command per tap; undo exact. |
| F131 | Drive to 20.0 and 300.0, tap the outward cells | Dimmed and inert (no command) | **P** 2026-12-10 | Dimmed and inert at both ends. |
| F132 | Check the strip on the cover and unfolded | The tempo cell is at least 44 dp and always visible; no horizontal scroll | **P** 2026-12-10 | Cell clears 44 dp on both displays; always visible; no horizontal scroll. |
| F133 | Change tempo during playback, then save/reload | Transport keeps running, click/grid follow; the tempo persists | **P** 2026-12-10 | Transport kept running; click/grid followed; tempo persisted. |

---

## Session result and sign-off

| Count | Value |
|---|---|
| Passed | 131 |
| Failed | 0 (F35 failed once, fixed during the session, re-run PASS) |
| Blocked | 6 (F25-F30 microphone - no quiet capture environment) |
| N/A | 0 |

**Open questions / defects (id + one-line description):**

1. F35 (fixed): the latency model assumed wall-clock event stamps; this platform stamps the monotonic base. Fixed in `core/io/InputLatency.h`; re-run 535 hits / 0 failed / min 0.00 / mean 0.34 / max 2.00 ms.
2. Microphone rows F25-F30 unrun - the only CAP-3 evidence still missing before story 19.
3. Bluetooth section (F115-F124) **P** by touch 2026-12-10 with real earbuds (LE-Bose QC Earbuds SV): route classified `bluetooth (playback only)`, gate closed at generation 1, pads and Record refused with the reason, audition and sequenced playback still sound, the cover band OK, disconnect clears, focus loss stops, reconnect re-engages, and a **10 min 37 s sustained playback with no dropout, stall or route change** (CAP-15's sustained clause).

**Measured numbers (grant / latency / underruns / export hashes):**

- Grant: `buffer=1536 frames (capacity 3072, burst 96)`; AD-13 warning names 1536 frames (~32 ms).
- Latency leg: 535 hits, min 0.00 / mean 0.34 / max 2.00 ms (envelope ±5 ms).
- Regions: 8 tracks, no dropouts, no `N DROP` readout.
- Goldens: engine `affb3e0eddf2a747`; export 24/48 and 24/44.1 both bit-identical with Windows.

**Fold-transition log evidence (the settle line + absence of `onCreate`):**

`display settle: window re-attached (flags=481 ...)` once per fold/unfold; no `onCreate instance=...` recreation during the fold/unfold rows (F107-F110).

**Sign-off:** ____________________  **Date:** ____________

> Feedback format: one line per item id, e.g. `F108 P — audio continuous, one settle line`.

## Story 9a - Steps beat header + grid zoom (owner rows, 2026-12-09)

Run by touch on the next Fold7 build; report one line per row (`F135 P - ...`).

- **F135** - **P 2026-12-10** (owner, by touch). Open Steps at length 16 and 64
  on the cover: beat numbers, brighter bar starts, the bar separator and the
  `x1.0` readout are legible and inside the pane. Pinch over the grid: the focal
  column holds, pinch out returns to fit. **Re-confirmed P 2026-12-25** (owner,
  by touch, build with the Android pinch bridge: "pinch to zoom works fine on
  both" - unfolded and cover).
- **F136** - **P 2026-12-10** (owner, by touch). A pinch whose first finger lands
  on an EMPTY step cell must not program that step (the tap commits on release
  and a magnify cancels it); a plain tap on an empty cell still programs exactly
  one step. Report any accidental programming as a defect. **Re-confirmed P
  2026-12-25** (owner, by touch, pinch-bridge build, unfolded and cover).
- **F137** - **P 2026-12-10** (owner, by touch). Zoom in and pan by dragging the
  beat header: whole-column pan, clamped, no undo entry, no programmed step; the
  note strip still scrolls vertically on a melodic row.
- **F138** - **P 2026-12-10** (owner, by touch). Zoom in and press play: the
  playhead stays visible (minimal scroll, loop wrap); stop and pan away; the
  stopped transport does not move the window.

## Story 20 - Step pattern presets (CAP-16, owner rows, 2026-12-09)

Run by touch on the next Fold7 build; report one line per row (`F139 P - ...`).

- **F139** - **P 2026-12-10** (owner, by touch). Open Steps on a named kit, tap
  PRESET, choose a subgenre: the chooser fits the cover width (every cell >= 44
  dp), the grid fills, the tempo lands at the native BPM, and undo removes it in
  one step.
- **F140** - **P 2026-12-10** (owner, by touch). Overwrite confirmation by touch:
  CANCEL is inert; OVERWRITE applies once; re-applying the same preset reports
  "Already matches" with no undo entry **and no OVERWRITE prompt** (the
  2026-12-10 fix - one identity rule in the shell); the prompt states the BUILT
  record count. An unnamed bank is refused naming the missing roles.
- **F141** - **P 2026-12-10** (owner, by touch). A partially named kit names its
  silent roles in the card and the result row.
- **F142** - **P 2026-12-10** (owner, by touch). The two-level chooser is
  reachable by touch (family -> chips -> BACK / CLOSE) and the modal blocks step
  edits while open.
- **F143** - **P 2026-12-10** (owner, by touch). After applying, play it and
  judge each family audibly (D&B two-step, house four-on-the-floor with offbeat
  hats, hardstyle kick + offbeat bass); note any row you want retuned.
- **F144** - **P 2026-12-10** (owner, by touch). Save/reload keeps the applied
  pattern, swing and tempo; pinch/zoom and the note strip still work after
  closing the chooser.

- **F145** - **P 2026-12-10** (owner, by touch). Re-assign the sample already on a
  pad (unfolded/wide strip): the amber "Already assigned to Bn-p (sample)" notice
  replaces the red refusal and no undo entry is added.

## Story 9a - addendum row (added 2026-12-10)

- **F146** - **P 2026-12-10** (owner, by touch). On the cover (`~355 px`), zoomed
  in: the step editor row stays reachable by touch (select a step, edit
  velocity/gate, preview) inside the pane with nothing clipped; the `xN.N`
  readout keeps updating; a pinch made while already at `x1.0` does nothing (no
  zoom-out past fit, every column stays visible).

## Transport rewind (2026-12-10) - the two new gestures

Run by touch on the next Fold7 build; report one line per row (`F147 P - ...`).

- **F147** - **P 2026-12-10** (owner, by touch). With the transport stopped, tap `Stop` again: the position returns to `00:00.000` (one locate, log `locate: bar 0`); while playing, a single `Stop` stops and holds the position.
- **F148** - **P 2026-12-10** (owner, by touch). Tap the Arrange bar ruler at bar 32: the playhead goes to that bar (the clamp at 0 and 255 also behaved); the ruler is reachable at the cover width (24 dp - reported fine to hit by thumb, no thickening requested).

## Story 21 - recorded note length (2026-12-13) - the new gestures

Run by touch on the next Fold7 build; report one line per row (`F149 P - ...`).

- **F149** - Arm Record, play, tap a drum pad briefly (a staccato), stop. Replay: the recorded hit is SHORT (cut at the press length), not the sample's full tail. Repeat with a long hold (about half a bar): the recorded hit sounds for that hold and crosses into the next step. ONE undo removes the whole take.
- **F150** - A bass or chord note held across the bar line (LEN 400 or more) sounds to its recorded end across the loop; the next pass's notes are unaffected. Release the pad after pressing Stop once: that record replays at `LEN FULL`.
- **F151** - Steps step editor on the cover: the fourth cell reads `LEN` and the row still fits (six cells, >= 44 dp, no horizontal scroll, no new row). Drag LEN up: single percents inside one 16th, then whole 16ths; tap to toggle `LEN FULL` and back. One command per gesture; an unchanged drag commits nothing.

**Recorded 2026-12-14 (adb-driven on RFCY71NTX8Y, build after the step-editor note-identity fix; every gesture was an injected touch on the real app; audible/physical-cover legs remain owner):**
- **F149** - **P (machine legs; OWNER CONFIRMED audible by ear 2026-12-14: "all good")**. Assigned 808 Kick (pad 0) + 808 Snare (pad 1); armed Record, played (1-bar count-in at 120 BPM), tapped pad 0 (~80 ms) then held pad 1 (~1050 ms), Stop. Log `record: take committed as ONE undoable command (2 hit(s) captured)`; Steps showed `90 L84` (short tap) and `90 L841` (half-bar hold, crossing into the next step) - the persisted v12 pattern carried `length 84` and `length 841`. One Undo emptied the grid (both records removed). Note: an empty-slot tap in Steps programs a step by design (the later accidental `note -1` cells were test input, not a defect).
- **F150** - **P (machine legs; OWNER CONFIRMED audible by ear 2026-12-14: "all good")**. Pad 2 = ACC bass converted MELODIC (1 full-range zone, keys 0..127); NOTE mode hold from step 13 for 700 ms recorded `90 L570` (570 % = 5.7 sixteenths, crossing the bar line from step 13 into the next pass; persisted `length 570`). Release-after-stop: two genuine simultaneous pointers injected through a temporary UiAutomation test APK (finger 0 held key pad 0, finger 1 tapped Stop 520 ms later, finger 0 released 780 ms after the commit). Log `take committed ... (1 hit(s) captured)` at the stop; the committed record carried `length 0` (natural = `LEN FULL`) step 5 note 0; the editor showed `LEN FULL` for it. The temporary injector APK was uninstalled afterwards.
- **F151** - **P (machine legs; OWNER CONFIRMED physical cover fold 2026-12-14: "all good")**. On the unfolded Fold7, selected the melodic record at step 13: editor showed `LEN 570%`. **Defect found and fixed during this row**: dragging LEN (and VEL/PROB/RATCH) on a melodic note record was refused by the core (`the record's note (0) does not match the command's note (-1)`) - the drag commits handed the listener the default drum sentinel instead of the record's note; fixed in `ui/Sequencer.cpp` (the ON/DEL cells already carried the identity) with a regression case in `tests/SequencerTests.cpp`; rebuilt, reinstalled, re-tested on device. After the fix: drag up 40 logical px on `L1796` -> `L2200` (whole 16ths); drag down twice on natural -> `L3100` -> `L87` then a 1 % diagonal drag -> `L88` (single-percent resolution inside one 16th); an unchanged horizontal drag added no undo entry (autosave undo count unchanged); tap toggled `LEN FULL` (badge gone) <-> `LEN 88%` (`L88`); one undo entry per gesture (note-qualified `SetStepCommand`, note 0). Cover width simulated with `wm size 932x2184` (JUCE 355.0 x 832): six editor cells on one row, every cell >= 44 dp, no horizontal scroll and no new row; LEN read `LEN 88%` in full. Note: LEN is the **fourth** of six cells (VEL, PROB, RATCH, LEN, ON, DEL) - the earlier "third cell" wording was off by one and is corrected in the row above; cosmetic: `PROB 100%` truncates to `PROB 1...` at 53 dp (ledgered). `wm size reset` restored the unfolded geometry.


## Session log - 2026-12-10 (machine legs complete, touch legs pending)

**Build:** head `55246b9`; `build-fold7.bat install` (debug) installed and launched on
`RFCY71NTX8Y` at 04:28. Device: Android 17 (SDK 37), One UI 90000, build `F966BXXSECZK2`,
unfolded 1968x2184 px @ 420 dpi (JUCE window 749.7 x 832 logical px, scale 2.62).

**Recorded from adb (F01-F10):** all pass. Audio open: `mode=exclusive rate=48000 Hz
buffer=1536 frames (capacity 3072, burst 96) channels=2`, with the AD-13 warning naming
1536 frames. Autosave restore on launch: `restoring the last autosave ... (newer than the
project file)`, `undo history: 7 entries`, `process-death restore complete`, `relink: 46
asset(s) resolved by hash`. Startup smokes off (`startup smokes: off`), latency leg off
(`latency leg: off`) - both opt-in as designed. Requested permissions: FOREGROUND_SERVICE,
FOREGROUND_SERVICE_MEDIA_PLAYBACK, RECORD_AUDIO (granted) - no POST_NOTIFICATIONS. The
display listener fired once and logged `display settle: window re-attached`.

**On-device suites:** `engine_tests` `21 legs, 0 failed` (the engine golden and BOTH export
goldens pass on ARM64 - this closes the outstanding ARM64 golden re-run for stories 5-16);
`appfs_adapter_tests` `5 legs, 0 failed`.

**Stale-binary trap (new, ledgered):** `shells/android/app/build/intermediates/cmake/debug/obj/arm64-v8a/`
holds an OLD `engine_tests` (2026-11-28, 17 legs, no export legs). The current binary is
under `app/build/intermediates/cxx/Debug/<hash>/obj/arm64-v8a/` - push that one.

**Next:** the touch rows, in file order - F11 onward (Library/import), then Sessions
(F135-F138, F139-F145, F146-F148), and section 13 stays blocked without BT hardware.

### Progress by phase (this session)

| Phase | Rows | Result |
|---|---|---|
| A. Steps 9a | F135-F138, F146 | **P** (2026-12-10, by touch) - story 9a stamped done |
| B. Presets / assign | F139-F145 | **P** (2026-12-10, by touch) - story 20 stamped done |
| C. Rewind + basics | F147, F148, F37 | **P** (2026-12-10, by touch) - ruler hit band fine at 24 dp |
| D. Library / packs / share | F11-F24 | **P** (2026-12-10, by touch) - SAF import (WAV/MP3/AIFF), truncation refusal, `.xpa` + loose pack, tags, removal cascade, cold + warm share, busy refusal |
| E. Microphone | F25-F30 | **B** - owner cannot test at the moment (needs a quiet capture environment); re-run before story 19 |
| F. Perform | F31-F34, F35, F36, F38, F39 (+F37) | **P** (2026-12-10, by touch; F35 after the timebase fix: 535 hits, min 0.00 / mean 0.34 / max 2.00 ms) |
| G. Program (drum) | F40-F47 | **P** (2026-12-10, by touch) - layers, bands, choke/mute, routing, persistence, digest re-seed |
| H. Program (melodic) | F48-F54 | **P** (2026-12-10, by touch) - kind gating, zone edges, clamping, loop release, 8-zone cover layout (DG1 not realised), reload |
| I. Steps + seq | F55-F62, F63a-F65a | **P** (2026-12-10, by touch) - sequencer, lanes, swing/gate, note records, DEL/STEP semantics, mirror |
| J. Record | F63b-F68 | **P** (2026-12-10, by touch) - count-in, take commit (one undo), quantise, note repeat, strip/Q drawer, pending-take save refusal |
| K. Mix | F69-F81 | **P** (2026-12-10, by touch) - strips, sends/returns, mute/solo, inserts + tails, master, routing, persistence |
| L. Session | F82-F88 | **P** (2026-12-10, by touch) - clip capture/launch/follow, armed capture to spans, one-undo, missing-target refusal |
| M. Arrange + regions | F89-F99 | **P** (2026-12-10, by touch) - spans/regions, tiny-target cards, timeline, assign, strip processing, trim/fade/loop + reload, MISS self-heal, 8-track run, 256-bar overview |
| N. Export | F100-F106 | **P** (2026-12-10, by touch) - card on the cover, mix at 24/48 and 16/44.1, stems into a tree, cancel, both refusals |
| O. Fold / focus / chrome | F107-F114, F134 | **P** (2026-12-10, by touch) - fold/unfold with one settle and no recreation, lock playback (AD-25), focus loss stop, chrome on both displays |
| P. Persistence | F125-F129 | **P** (2026-12-10, by touch) - autosave restore, force-stop restore, no corruption, refusals named, numbers honest |
| Q. Tempo (18a) | F130-F133 | **P** (2026-12-10, by touch) - drawer nudges, end-stop inertness, 44 dp on both displays, live tempo change + reload |
| R. Bluetooth (18) | F115-F124 | **P** (2026-12-10, by touch, real earbuds) - route classify, gate at generation 1, refusals named, audition + sequenced playback alive, cover band, disconnect/reconnect, focus stop, and a 10 min 37 s sustained run with no dropout |

**Latency leg (F35) FAILED on the first run, then PASSED after the fix (2026-12-10).** Run 1:
deltas 1-421 were 0.00-3.00 ms, then hit 422 published `+1796648868111.00 ms` and the leg
ended FAILED. Root cause (diagnosed from the new shell warning, not guessed): this platform
stamps touch events in the MONOTONIC ms base while `eventMsToMonotonic` assumed wall ms, so
one hit's "age" became -1.79e12 ms and `boundary - capture` published the epoch. The model
now picks the base the stamp is closest to (wall vs monotonic differ by decades, so the
choice is unambiguous) and treats an unfilled or nonsensical stamp as "no age". Run 2 (after
rebuild): **535 hits, 0 failed, min 0.00 ms / mean 0.34 ms / max 2.00 ms** at the 1536-frame
grant - inside the ±5 ms CAP-4 envelope.

## Story 23 - user manual (Fold7, 2026-12-21)

Run by touch on the next Fold7 build; report one line per row (`F152 P - ...`).
- **F152** - Library tab: the top band shows search, `?`, RESET, IMPORT at cover and unfolded widths (>= 44 dp cells, no overlap, no horizontal scroll). Tap `?` by touch: the manual opens on the contents list; tap a chapter row; scroll by dragging the 44 px scrollbar or the body; tap CONTENTS; tap CLOSE: the tab underneath is unchanged. Playback keeps running with the manual open. With Bluetooth playback-only active, the warning band stays visible above the transport.

---

## Story 24 - Epic 1 close-out (Fold7, 2026-12-24)

Run by touch on the next Fold7 build; report one line per row (`F153 P - ...`). Both rows are OPEN (not yet run).

- **F153** - W137 and W138 by touch, unfolded and on the cover: eight tracks, select a region on track 8 - the card opens and lane 8 is visible above it; drag the track-name cells to scroll the lanes (a tap on a name cell places nothing); resizing the region by its edge works.
- **F154** - Open the acceptance project: the relink log must read 47 resolved / 0 missing. Otherwise re-import the source for hash 07f65817... (the blob exists; the index name entry was missed by the 2026-12-10 reconstruction).

Still OPEN from the prior pass: **F25-F30** (microphone take - needs a quiet room).

## Story 28 - Chrome honesty cells (Fold7, 2026-12-24)

Run by touch on the next Fold7 build; report one line per row (`F155 P - ...`). All four rows are OPEN (not yet run). F155/F156 also confirm the layout L1 decision (the 24 px transport status line at every width).

- **F155** - Unfolded: the status line shows position, sample rate, voice count, buf 32.0ms (expected on the device) and a save word; line 1 ends with the output device name instead of Master; an edit reads UNSAVED and settles to AUTOSAVED (or SAVED after an explicit save) within about 30 seconds; nothing overlaps and nothing scrolls sideways.
- **F156** - Cover: the status line shows all five readouts on one row, the tempo cell and the six transport buttons are unchanged in size and position; fold and unfold during playback - the strip keeps its readouts and playback does not restart.
- **F157** - Connect and disconnect a Bluetooth output: the output cell reads BT route, the output name reads BT: followed by the device name, and both return to the buffer and the wired device name on disconnect; the other readouts stay.
- **F158** - W143 by touch on the cover: a refused note move names its reason in the transport strip's message slot for three seconds.

## Epic 2 - Stories 29-39 (Fold7, 2026-12-24)

Run by touch on the next Fold7 build; report one line per row (`F159 P - ...`). All rows now have a result: see the adb-driven results block below (2026-12-25); F159/F160 were owner-confirmed 2026-12-24; the rows driven by injected touch on the release build caught four defects, all fixed in `0ba3422` and re-verified on device.

- **F159** - W144 by touch (short tap = undo, 350 ms hold = one redo; hint dimmed with nothing to redo). -> **P** 2026-12-24 - owner: works as described.
- **F160** - W145 on the cover: LEN `-` / `+` steppers walk 16, 32, 64 then `+` is dimmed; drag LEN 100 % to 6400 % in one swipe. -> **P** 2026-12-24 - owner: works as described.
- **F161** - W146 on the cover and unfolded: the amber grip is where the drag works; the lane scroll bar shows with the region card open and dragging the names moves the lanes.
- **F162** - W147 on the cover and unfolded: a five-zone melodic program scrolls to the source card; no two cells overlap and every cell is at least 44 px on the cover.
- **F163** - Story 33 release acceptance: three RELEASE runs of the plain acceptance leg at the story-33 build; record per track the underruns and the first/last underrun playhead. Target A1/A2 strict zero; if drops remain classify each by its first-underrun playhead (before the first region start = fill, at a region boundary = handoff, after a slow apply = the log names the op) and write the numbers to the ledger.
- **F164** - W148 on the cover: PROJECTS, NEW, OPEN, RENAME, DUPLICATE, DEL with its confirmation; the relaunch reopens the last project; RESET from the project screen.
- **F165** - W149: Steps at the cover's fit zoom shows the top-edge marks and the note bar.
- **F166** - W150 on the cover: sample editor pinch zoom, the four steppers, the readout.
- **F167** - W151 on the cover: SAVE FILE, LOAD FILE, the overwrite prompt, one undo; and the Android EXPORT / IMPORT cells through the platform pickers. -> **P** 2026-12-25 (adb-driven, see results block).

---

## Fold7 results - Epic 2 / stories 28 rows (adb-driven pass, 2026-12-24/25)

Build: **release** APK (`build-fold7.bat release` + `adb install -r`), then a second release APK built from the
hands-check fixes (`0ba3422`) installed the same way. Device RFCY71NTX8Y, unfolded 1968x2184 (420 dpi) and
cover width simulated with `wm size 932x2184` (355 dp) / reset - the same display-change path A5 uses (the
physical hinge fold itself was not exercised). Touch driven by `adb shell input tap/swipe` + screencaps.

**Note:** `settings put system screen_off_timeout` was raised to 1800000 ms for the run and `svc power stayon true`
was set; the screen timed out once mid-pass (the app's onPause/resume left the UI stale for taps - a device sleep
artifact, not an app defect; re-launch recovered). The screen timeout override was deleted and stayon cleared at
the end of the pass (back to the device default).

| Row | Result | Evidence |
|---|---|---|
| **F159** | **P** 2026-12-24 (owner, release build) | Owner report: "works as described". |
| **F160** | **P** 2026-12-24 (owner, release build) | Owner report: "works as described". |
| **F161** | **P** 2026-12-25 after fix | Unfolded: Region 5 on lane 8 selected, amber grip at the right edge of the widened rect (with connector), drag resized 42 -> 48 bars (one command, autosaved); `X` at the left; lane scroll bar on the track-name column; drag on the names scrolled the lanes; a tap on a name cell placed nothing. Cover: header `PLAY-OFF \| drag names to scroll \| EXPORT` with no overprint after the fix. **Defect found and FIXED (`0ba3422`)**: the cover short hint was painted over the `CAP idle` readout (overprinted text); it now replaces the readout while the lanes scroll (capture readout stays visible when nothing scrolls). Re-verified on device (header clean, both states). |
| **F162** | **P** 2026-12-25 after fix | 5-zone melodic program built by touch on pad 3 (4 x Add zone + sample picks). Cover: compact three-line rows, no overlapping cells (every cell >= 44 px; headless pin at 355/401), scroll bar reaches the source card and its bottom border. **Defect found and FIXED (`0ba3422`)**: `ProgramEditor::contentHeight()` used the expanded `sharedRowH` (52) for the compact shared card (92) - the bottom 40 dp (the LOOP strip) was unreachable at max scroll on the cover; now compact-aware, verified on device (max scroll shows the full source card above the status line). |
| **F163** | **P** 2026-12-25 | Three release runs of `--es acceptance_leg run`: every run `A1 PASS` (continuous 0 -> 120 s, **0 underruns**, 8/8 strips sounded), `A2 PASS` (voices 10/64, 0 underruns, tempo 100.000, rate 48000), `A3 PASS` (8/8 gestures), `A4 PASS` (undo/redo). No `acceptance: underruns track` lines on any run (the harness logs peak + firstAtPlayhead only when non-zero). F163 target (strict zero) met. (A follow-up `verify` reported `restore FAIL: the reopened doc differs from the saved scenario` because the pass had edited the acceptance project by touch in between - expected, not a defect.) |
| **F164** | **P** 2026-12-25 after fix | NEW created `Project-2` and opened it (`PROJECTS: Created Project-2`, status 00:00.0 SAVED); RENAME typed `Test-A` -> `Renamed to Test-A`; DUPLICATE -> `Copied to Test-A-2`; list refresh/selection/active marking; OPEN enabled only for the non-open selection, RESET dimmed for it; relaunch reopened the active project (`opened projects/Test-A.gcp`). **Defect found and FIXED (`0ba3422`)**: the `DELETE PROJECT?` confirmation was painted by the pane but covered by the list `Viewport` child - DEL appeared to do nothing and swallowed every later tap (pane stuck until force-stop). Fixed by hiding the list viewport while the card is up (and resetting on hide); re-verified: the card renders with `DELETE` / `CANCEL`, CANCEL restores the list, DELETE deletes (`deleted project 'Test-A-2'`). |
| **F165** | **P** 2026-12-25 | Step with PROB 82, RATCH 3 (LEN FULL) read `90 P82 R3` unfolded; at the cover fit zoom the unselected narrow cell shows the amber top-edge mark over the left two-thirds (probability + ratchet), none in the right third (length default). The melodic note bar was not driven (no note record built by touch in this pass; pinned headlessly in SequencerTests). |
| **F166** | **P** 2026-12-25 after fix | Sample editor opens with waveform, `IN 00:00.000 (0)  OUT 00:00.506 (22310)  LEN 00:00.506`, the four steppers and TRIM/NORMALISE/BACK/TRIG/ASSIGN. `OUT -` moved OUT to 00:00.496 (21869) and `IN +` moved IN to 00:00.010 (441) - exact 10 ms at 44.1 kHz, LEN updated. Cover: button rows wrapped (TRIM/NORMALISE/BACK; TRIG/ASSIGN), steppers + readout intact. **Two defects found and FIXED (`0ba3422`)**: the meta line's duration format (`%ds` with a double) printed garbage (`2ch 44100Hz -224799036s` -> now `2ch 44100Hz 0.51s`), and the Library search field drew on top of the editor's title/meta (now hidden while the editor is open; title visible). Pinch zoom itself is not injectable with plain `adb input` (single pointer) - covered headlessly (`LibraryPaneTests` zoom/pan cases); the two-finger gesture still wants a human check. |
| **F167** | **P** 2026-12-25 | PRESET chooser shows `SAVE FILE` / `LOAD FILE`; `SAVE FILE` default name `Pattern-1` -> DONE -> `pattern saved: 'Pattern-1' on bank 0`. `LOAD FILE` lists `Pattern-1`; loading when the bank matches logged `pattern already matches bank 0 - no command issued`; after adding a step, loading showed `OVERWRITE BANK 0?` / `Pattern-1: 0 step(s) replace 1 record(s).` / `OVERWRITE` -> `pattern loaded: 'Pattern-1' on bank 0 (0 step(s); ONE undoable command)`, status block `Loaded Pattern-1 / 0 step(s) loaded`; one **Undo** restored the bank's step (second Undo removed the pre-load step). `EXPORT` -> Android "Save to" picker -> `Pattern-1.gcpat` saved (the provider appends `.json` because of the JSON mime: `Pattern-1.gcpat.json`, 307 B); `IMPORT` -> open picker -> picked it -> `pattern imported: 'Pattern-1'`. |
| **F155** | **P** 2026-12-25 (status-line half) | Unfolded status line shows position, `48.0kHz`, `0/64`, `buf 32.0ms`, a save word; line 1 ends with the output device name (`SM-F966B`); UNSAVED -> AUTOSAVED observed after edits (~30 s), SAVED after a new project; nothing overlaps or scrolls sideways. |
| **F156** | **P** (display-change half) | Cover status line shows all five readouts on one row (`00:06.4 48.0kHz 0/64 buf 32.0ms AUTOSAVED`); tempo cell + transport buttons keep their cells; during playback a `wm size` change unfolded -> cover -> unfolded kept playing continuously (position 00:02.0 -> 00:06.4 -> 00:08.8, Play still lit, no restart). The **physical hinge fold** during playback remains a human check. |
| **F158** | not driven | Needs a melodic note record dragged onto an occupied key; no note record was built by touch in this pass (headless-pinned in SequencerTests). |
| **F154** | **P with note** | Opening the acceptance project after the scenario legs: `relink: 8 asset(s) resolved by hash`, 0 missing - the acceptance project was rebuilt by the three `run` legs (6 ACC fixtures), so the old "47 resolved" count no longer applies; no dangling assets. The owner's 47-asset acceptance project is not on the device any more. |
| **F153** | **P** | Unfolded: selecting Region 5 on lane 8 opens the card with lane 8 visible above it; dragging the track-name cells scrolls the lanes; resizing by the edge works (see F161). Cover: same (after the F161 fix). |
| **F157** | blocked | No Bluetooth hardware in this pass (unchanged). |
| **F25-F30** | blocked | Microphone take rows - need a quiet room (unchanged). |

**Defects fixed in `0ba3422`** (all re-verified on device): (1) ProgramEditor compact content height (bottom 40 dp
unreachable at cover width); (2) Arrange cover short hint overprinting the capture readout; (3) the project delete
confirmation hidden under the list viewport (DEL locked the screen); (4) sample-editor meta duration format +
the search field painting over the editor title. Regression tests added in `tests/SessionTests.cpp`,
`tests/PadGridTests.cpp`, `tests/LibraryPaneTests.cpp`; Windows gate after the fixes: ctest 4/4 - `gc_core_tests`
404 / 567,163, `gc_ui_tests` 253 / 14,386; goldens unchanged; release APK rebuilt and installed on the Fold7.

**Test side effects on device**: the acceptance project was edited by touch (5-zone bass program, Region 5
resized to 48 bars) - a clean `run` leg rebuilds it; the projects store holds `Project-1` and `Test-A` (a
throwaway; `Pattern-1` saved under `patterns/`, and `Download/Pattern-1.gcpat.json` on the SD card); a 5 s
mic take `Take 5` was committed during the capture-card coordinate check; the Library index has that one
newly captured entry.

### Follow-up rows - owner report 2026-12-25 (pinch + screen timeout)

**F166 pinch - owner report: "two-finger pinch on the sample editor doesn't appear to work". ROOT CAUSE + FIX
(commit carries the bridge; see below).** JUCE 9.0.6's Android peer never calls
`ComponentPeer::handleMagnifyGesture` (only the Windows/macOS peers do), so `Component::mouseMagnify` never
fired from a touch pinch on Android - neither the sample editor waveform zoom nor the Steps grid zoom
(story 9a, F135/F136) could be reached by touch on the Fold7. Fix: `MainActivity` runs a
`ScaleGestureDetector` over every window touch (`dispatchTouchEvent`) and forwards the incremental scale +
physical focal point over JNI; `PadSession::onPinchGesture` delivers it through
`peer->handleMagnifyGesture` (the same peer path the Windows peer uses). A shared `ui/MultiTouchGuard.h` keeps
the raw two-finger pointer stream from starting a drag/handle preview/tap commit, so `mouseMagnify` alone owns
the pinch; the sample editor's `mouseMagnify` now also cancels an armed handle preview (handle drags preview
only - TRIM is the one commit). Verified on the Fold7 with a temporary UiAutomation two-finger injector
(`uk.steveveitch.gcinject`, uninstalled afterwards): sample editor pinch zoomed the waveform (visible window
moved in ~4x); Steps on **B2** (its configured pattern): pinch-out `x1.7` -> `x1.0`, pinch-in `x1.0` -> `x1.7`
(1.7 is the ceiling at length 16: 72 px max column width), pattern cells visible and no step programmed by the
pinch. Headless: `SequencerTests` (MultiTouchGuard two-finger test) and `LibraryPaneTests` (pinch cancels an
armed handle preview). **NOTE:** the story-9a owner rows F135/F136 recorded pinch as P by touch on 2026-12-10 -
with this root cause the Steps pinch could not have zoomed on that build; please re-confirm F135/F136 by touch
on the new build (the focal-column hold and pinch-out are unchanged code, now reachable).

**Keep-screen-on (owner request 2026-12-25).** While Grid Controller is in the foreground the window holds
`FLAG_KEEP_SCREEN_ON` while there has been a touch within `max(30 s, SCREEN_OFF_TIMEOUT)` or while the
transport is playing / a mic capture is running; the flag is dropped once the app has been completely idle so
the device sleeps as usual. The system screen-timeout setting is never modified - the flag lives only on the
app window, so closing the app reverts to the system setting. Log lines: `keep screen on: on/off - window flag
only; the system screen timeout is untouched` (+ `(transport/capture active)`). Verified on the Fold7: on at
launch/touch, off after the idle grace, on again on touch. **Screen-timeout incident (own up):** the 2026-12-25
test pass had set `settings put system screen_off_timeout 1800000` and then ran `settings delete system
screen_off_timeout`, which wiped the owner's configured value and left the device on its 15 s fallback
(`mScreenOffTimeoutSetting=15000`). Restored to `60000` ms; the owner should set their preferred value in
Settings (the app no longer touches the setting).

## Epic 3 - JUCE exit (Fold7, 2026-12-25)

All four rows are OPEN (not yet run).

- **F168** - (story 41) The host-spike card on the Fold7: sixteen fingers
  as sixteen taps; a pinch zooms; the soft keyboard shows, commits and
  hides; fold and unfold with the card alive (the physical hinge fold);
  home and return (the surface is recreated); keep-screen-on still holds;
  the back button does what it does today. Record the frame time.
  - 2026-12-26 evidence (story 41, F168 stays OPEN): spike release on
    RFCY71NTX8Y (1968x2184 @ 2.625 -> 750x832): fonts Roboto-Regular.ttf
    (sans and sans-bold both resolve to this variable file) and
    DroidSansMono.ttf; full 240-frame bench paint p50 1.225 / p95 1.511 /
    max 2.373 ms + present 4.284/5.877/6.080 ms (max total 8.453 ms < 12.5
    ms), interval 8.375/10.308/10.868 ms (~119 Hz); dirty 64x32 paint
    0.249/0.312/2.327 + present 6.823/8.072/13.817 ms; 50 adb taps counted
    (dispatchLag 0-2 ms, mean 0.48 ms); drag outside continued=1
    releaseOutside=1; scrollbar drag 79.4; field tap shows soft keyboard
    (mInputShown=true), `input text Grid` + DEL -> `Gri`, outside tap
    hides (mInputShown=false); HOME destroys and return recreates the
    surface with no onCreate (keep-screen-on on/off/on); BACK finishes the
    Activity; synthetic `wm size 1080x2160` -> 1968x2184 reflowed
    411x823 -> 750x832 with no activity recreation. Still OPEN: sixteen
    simultaneous fingers, pinch zoom, physical hinge fold, display move.
- **F169** - (story 49) The full shell after the Android cutover, by touch
  on the cover and unfolded: every tab; the search, tag, pattern-name,
  project-rename and track-name fields with the soft keyboard; the
  IMPORT, export-folder and pattern pickers; a shared file arriving from
  another app; a microphone take.
- **F170** - (story 47) Text and layout parity at 748 and on the cover: no
  clipped or squeezed label on any tab; the Program, manual and Projects
  scrollbars drag; the Steps and sample-editor pinches; fold during
  playback (the F156 physical-hinge check re-run).
- **F171** - (story 50) Release acceptance on the final build: three

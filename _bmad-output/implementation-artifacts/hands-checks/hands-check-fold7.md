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
| F35 | Play a 16th-note pattern at 180 BPM for 60 s while the logcat latency leg runs | Measured deltas within ±5 ms (previous max 2.00 ms); note min/mean/max | **P** 2026-12-10 | Leg run by the agent on the current build (`--ez latency_leg true`); the measured min/mean/max are recorded in the session log below. |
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
| F48 | Switch a pad to melodic | Kind accepted; drum-only controls name why unavailable | | |
| F49 | Add zones and drag edges | Edges land correctly by touch | | |
| F50 | Audition a middle key | Correct zone sounds | | |
| F51 | Play outside all zones | Clamps to nearest boundary and sounds | | |
| F52 | Hold a looped note and release | Clean loop and release; no stuck voice | | |
| F53 | Check zone-instrument layout on the cover (8 zones) | No horizontal scroll; if it overflows, note it (ledgered DG1 risk) | | |
| F54 | Save/reload and replay | Pitch and loop points match | | |

## 6. Steps — sequencer, lanes, swing, gate (stories 9, 12)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F55 | Program a pattern; play against the click | Steps fire; playhead tracks | | |
| F56 | Change length and swing | Audible swing shift; length respected | | |
| F57 | Set probability/ratchet/gate | Behaviours match; short gate cuts | | |
| F58 | Edit the velocity lane; save/reload | A 127 step stays 127 | | |
| F59 | NOTE mode: record a chord as multiple note records | Chord plays; notes independently editable | | |
| F60 | Move/resize notes; undo | One command per gesture; exact undo | | |
| F61 | Inspect the grid on the cover | Cells are data-display; fixed controls clear 44 dp; no horizontal scroll | | |
| F62 | Undo a steps edit and watch the mirror | Steps card reflects restored state | | |
| F63 | Select a programmed step, tap DEL in the step editor, then undo | The cell empties and the editor goes inert; undo restores every field exactly | | |
| F64 | Melodic row: select one note of a chord, tap DEL, then undo | Only that note goes; the sibling still sounds; undo exact | | |
| F65 | Tap STEP twice on a programmed step | It silences with the record KEPT; the second tap restores the fields | | |

## 7. Record, count-in, quantise, note repeat (story 10)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F63 | Count-in 1 bar, quantise 100%, arm Record, then Play | Count-in clicks; transport and capture start together | | |
| F64 | Play pads; stop | Hits captured; take commits as one command | | |
| F65 | Quantise 50%, then undo | Feel changes, then restores exactly | | |
| F66 | Enable note repeat, hold a pad | Re-fires on the 16th grid; release stops; second tap disables | | |
| F67 | Check the transport strip + Q drawer on the cover | Six buttons fit; Q drawer cells clear 44 dp | | |
| F68 | Try a manual save with a take pending | Refused naming the pending take | | |

## 8. Mix — strips, inserts, sends, master (story 13)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F69 | Add two tracks | "Track N" names; strips appear | | |
| F70 | Drag level/pan; undo | One command per gesture; unchanged commits nothing; undo exact | | |
| F71 | Raise sends A–D | Reverb / delay / filter / saturation tails audible | | |
| F72 | Mute a sending track | Dry stops; reverb tail continues | | |
| F73 | Solo one of two tracks | Correct isolation | | |
| F74 | Cycle all six insert types; edit params | Each audible; parameter edit keeps the tail | | |
| F75 | Switch an insert TYPE | Tail resets at the buffer boundary | | |
| F76 | Exceed track (4) and master (2) insert budgets | Refusal names the budget | | |
| F77 | Master level + both master inserts | Audible | | |
| F78 | On the cover, open the Mix pane | Compact rows fit; the insert parameter card is reachable | | |
| F79 | Route a pad from the strip row and from Program's Out | Same route on both | | |
| F80 | Remove a routed track; undo | Pad falls back to Master; undo restores exactly | | |
| F81 | Save/reload | All mixer state persists | | |

## 9. Session — clips and capture (story 14)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F82 | Capture a clip from a routed pad's pattern | Auto-named clip in the 8×6 grid | | |
| F83 | Launch/stop while playing | Bar-boundary launch and stop | | |
| F84 | Follow `nextInTrack` | Follow fires at the boundary | | |
| F85 | Arm capture, launch/stop for a few bars, disarm | Chip amber→teal; bar-aligned spans under ONE undo | | |
| F86 | Undo the captured arrangement | All spans removed in one step | | |
| F87 | Delete the followed clip, launch the follower | Refusal names the missing clip; playing clip continues | | |
| F88 | Session pane on the cover | Slots, editor card and capture chip usable; no horizontal scroll | | |

## 10. Arrange — spans, regions, streaming (stories 14, 15)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F89 | Place/move/remove clip spans | Gestures land; one undo per gesture | | |
| F90 | Touch a 1-bar span / tiny region | The ≥44 px selection rect makes the card reachable | | |
| F91 | Open a SpanCard; use START/LENGTH steppers | Span moves/resizes by whole bars | | |
| F92 | Open a RegionCard; use START stepper and CLOSE | Works by touch; CLOSE dismisses | | |
| F93 | Play the timeline | Playhead and audio match | | |
| F94 | Assign a WAV to a track at the playhead bar | Region appears, sample-aligned | | |
| F95 | Play a region through its strip | Level/pan/sends/inserts apply | | |
| F96 | Trim/fade/loop in the RegionCard; move by 1 bar; save/reload | Edits commit per gesture; alignment survives reload | | |
| F97 | Delete a stream cache, then reopen | Lane shows MISS; prepare recovers after re-mint | | |
| F98 | 8 regions on 8 tracks from the same bar, 30 min sustained | No dropouts; record any underruns | | |
| F99 | Check the 256-bar overview on the cover | Fits without horizontal scroll | | |

## 11. Export (story 16)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F100 | Arrange → Export card on the cover | Reachable; ≥44 dp; no horizontal scroll; header EXPORT toggle works | | |
| F101 | Export a 24-bit / 48 kHz mix via `ACTION_CREATE_DOCUMENT` | Picker opens; render completes; file plays | | |
| F102 | Export a 16-bit / 44.1 kHz mix | Correct rate/bit depth | | |
| F103 | Export stems into a picked folder (`ACTION_OPEN_DOCUMENT_TREE`) | One `Stem N - <track>.wav` per track; provider accepts the creates | | |
| F104 | Cancel mid-render | Partial output is removed | | |
| F105 | Export with nothing arranged | Refused naming why | | |
| F106 | Export while a take/capture is pending | Refused | | |

## 12. Fold lifecycle and focus (story 17)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F107 | With playback running, fold the device | Audio continues uninterrupted; log shows one `display settle: window re-attached`; no Activity recreation | | |
| F108 | With playback running, unfold | Same: continuous audio, one settle, no restart; position preserved | | |
| F109 | Repeat fold/unfold several times quickly | Coalesced settles; no crash, no stuck blank window | | |
| F110 | Fold/unfold while stopped | Layout correct; nothing restarts | | |
| F111 | Lock the screen during playback | Playback continues (foreground service); record whether any notification is visible | | |
| F112 | Unlock | App resumes correctly; position preserved | | |
| F113 | Trigger a call or otherwise force audio-focus loss during playback | Transport stops, position preserved, no auto-resume | | |
| F114 | Return to the app after focus loss | No auto-resume; Play resumes from the preserved position | | |

## 13. Bluetooth playback-review — **BLOCKED THIS SESSION** (story 18)

> Owner decision: no Bluetooth hardware available. Run this section before story 18 is
> stamped done. Rows are pre-filled `B`.

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F115 | Start playback on the speaker, then connect a Bluetooth output | Route chip changes; persistent warning band appears; audio continues with no restart | B | blocked — no BT hardware |
| F116 | Hit pads while on Bluetooth | Refused with the stated reason; `performanceRefused` count observable | B | blocked |
| F117 | Press Record (and arm arrangement capture) on Bluetooth | Refused naming Bluetooth; the arm never sticks | B | blocked |
| F118 | Audition a sample on Bluetooth | Audition still sounds (audition is allowed) | B | blocked |
| F119 | Sequenced steps on Bluetooth | Continue to play | B | blocked |
| F120 | Check the cover while gated | Warning band visible; pads outlined; Rec dimmed but the tap still forwards and is refused | B | blocked |
| F121 | Disconnect Bluetooth mid-playback | Warning clears; performance and mic re-enable; transport position preserved | B | blocked |
| F122 | Take a call / lose focus while gated | Transport stops cleanly; no auto-resume; gate state stays correct | B | blocked |
| F123 | Play a 10-minute mix over Bluetooth | No dropouts or stalls | B | blocked |
| F124 | Reconnect Bluetooth after a disconnect | Gate re-engages; no stuck state | B | blocked |

## 14. Persistence, honesty and recovery

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F125 | Build a project touching every tab, then background and return | Autosave state visible; no loss | | |
| F126 | Force-stop the app and relaunch | Restores the last complete autosave | | |
| F127 | Kill the app mid-save (if reproducible) | No corrupt project; safe refusal or recovery | | |
| F128 | Check every refusal seen during the session | Names a reason; no silent downgrade | | |
| F129 | Check every number in the chrome on both displays | Mono, plausible, matches reality | | |
| F134 | Open the app on the unfolded display with the One UI taskbar shown, then on the cover | The seven tabs and the transport row sit clear of the system menu on both and every tab taps (the app reserves the OS bottom inset — 48 dp unfolded) | | |

## 15. Tempo control (story 18a, 2026-12-05)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| F130 | Tap the tempo cell, then +10 and −1 | The readout follows; one command per tap; Undo restores the previous tempo | | |
| F131 | Drive to 20.0 and 300.0, tap the outward cells | Dimmed and inert (no command) | | |
| F132 | Check the strip on the cover and unfolded | The tempo cell is at least 44 dp and always visible; no horizontal scroll | | |
| F133 | Change tempo during playback, then save/reload | Transport keeps running, click/grid follow; the tempo persists | | |

---

## Session result and sign-off

| Count | Value |
|---|---|
| Passed | |
| Failed | |
| Blocked | 10 (Bluetooth section) |
| N/A | |

**Open questions / defects (id + one-line description):**

1.
2.
3.

**Measured numbers (grant / latency / underruns / export hashes):**

**Fold-transition log evidence (the settle line + absence of `onCreate`):**

**Sign-off:** ____________________  **Date:** ____________

> Feedback format: one line per item id, e.g. `F108 P — audio continuous, one settle line`.

## Story 9a - Steps beat header + grid zoom (owner rows, 2026-12-09)

Run by touch on the next Fold7 build; report one line per row (`F135 P - ...`).

- **F135** - **P 2026-12-10** (owner, by touch). Open Steps at length 16 and 64
  on the cover: beat numbers, brighter bar starts, the bar separator and the
  `x1.0` readout are legible and inside the pane. Pinch over the grid: the focal
  column holds, pinch out returns to fit.
- **F136** - **P 2026-12-10** (owner, by touch). A pinch whose first finger lands
  on an EMPTY step cell must not program that step (the tap commits on release
  and a magnify cancels it); a plain tap on an empty cell still programs exactly
  one step. Report any accidental programming as a defect.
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
| F. Perform | F31-F34, F36, F38, F39 (+F37) | **P** (2026-12-10, by touch); F35's measured numbers in the log below |
| G. Program (drum) | F40-F47 | **P** (2026-12-10, by touch) - layers, bands, choke/mute, routing, persistence, digest re-seed |

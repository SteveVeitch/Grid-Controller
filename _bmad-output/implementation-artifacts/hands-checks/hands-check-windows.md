# Hands-Check - Windows 11 Rehearsal (Stories 1-20, incl. 9a / 16a / 18a)

> **Purpose:** rehearse every user-facing surface of stories 1-20 (including 9a, 16a,
> 18a and the post-v1 preset story 20) on the Windows test bed
> before the Fold7 session. The desktop deliberately mimics the Fold7 **unfolded** layout.
> Every row is one instruction. Record P/F/B/N and a note per row.

**Session header**

| Field | Value |
|---|---|
| Date | |
| Tester | |
| Head commit (`git log -1 --format=%h`) | |
| `build-windows.bat test` result | |
| Audio device / driver | |
| Bluetooth device (if used) | |
| Windows build | |

**Result codes:** `P` pass · `F` fail · `B` blocked (could not test) · `N` not applicable.
**Rule:** do not edit code during the run. Note the item id and observed behaviour; stop a
section only if the app becomes unusable.

---

## 0. Pre-flight (stories 1–5, 16)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W01 | From the repo root run `build-windows.bat test` | Build succeeds; ctest green; note case/assertion counts printed | P | 288 core / 222,463 assertions; 91 UI / 1,788 assertions; 2/2 targets green |
| W02 | Confirm the golden engine hash in the test output | `affb3e0eddf2a747` unchanged | P | printed by EngineTests: `deterministic scenario hash: affb3e0eddf2a747 (29184 samples)` |
| W03 | Run `grid-controller-windows.exe` with no arguments | Console smoke exits 0, prints no visible-reason lines | P | exit 0; exclusive 48 kHz, 3840-frame grant with the AD-13 warning; 0 device errors |
| W04 | Run `build-windows.bat ui` | Seven-tab UI opens at a sensible size | P | window opened, responding; **new project** created, but the shell seeds a demo pad 0 ("smoke kick renamed", 1 layer) + 2 undo entries — not empty |
| W05 | Look at the bottom tab bar | Exactly 7 tabs in order: Perform, Steps, Mix, Program, Session, Arrange, Library | P | 7 tabs, correct order |
| W06 | Look at the chrome | Sample rate, latency/buffer, voice count, output route, autosave state visible; numbers in mono | **F** | 48.0 kHz and 0/64 voices present; **output route absent** ("Master" is the program bus, not the OS device); **autosave state absent** |
| W07 | Resize the window to ≈748×804 and then ≈411×960, then back | Layout reflows; no horizontal scroll on the narrow shape; tabs stay | P | reflowed clean at both sizes, no horizontal scrollbar |
| W08 | Note the output-device line | If the grant is 3840 frames (or not 128–256), the visible warning names the numbers (expected on this test bed) | **F** | no output-latency/buffer chip and no AD-13 overage text in the UI; only `touch 0.0ms` (the CAP-4 input delta). Console prints the 3840-frame warning |

## 1. Library — import, tags, removal (stories 4, 16a)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W09 | Library tab → import a WAV through the file picker | Row appears with name/size/duration; recorded-origin chip says imported | P | 808 Kick row, 44.1 kHz / 1 s, imported chip |
| W10 | Audition the imported WAV | Preview plays; stop works | P | played and stopped. Earlier "clipped" timbre was the AuditionSource chunked-read bug (fixed); the 808 now auditions correctly |
| W11 | Import an MP3 and an AIFF | Both import; duration plausible; no crash | P / B | AIFF imports after the test file was regenerated valid (the first file was malformed big-endian). MP3 blocked — no file provided |
| W12 | Try a deliberately corrupt/truncated WAV | Refused with a stated reason; nothing half-imported | **F** | Refusal itself is correct (log: "decodes to no samples (claimed length 0)", no entry), but the error card is painted **behind the rows** — `LibraryPane` draws rows after the card (LibraryPane.cpp:694), so its text and CLOSE are hidden; only the card's bottom border shows |
| W13 | Import the same WAV again | Idempotent: no duplicate row (or duplicate is obvious and harmless) | P | re-imported 808 Kick; still 3 rows |
| W14 | Import a kit pack (`.xpa` file or loose kit folder) | Lands as named pad bank(s); bank name visible in Perform/Program | P* | Repaired copy lands **3 kits on banks 1–3**. Real findings: (a) the original pack's 909 kit references a missing `909-Rim-F9 Trinity 909 Rim` sample (also absent from the `.xpa`), (b) the composite import is all-or-nothing, so one dangling sample blocks every kit, (c) the error card is hidden by the paint-order bug, and (d) the `.xpa` here is an MPC *project* archive without `Expansion.xml`, so the `.xpa` path refuses |
| W15 | Edit a sample's tags, then filter by a tag chip | Tag persists; filter narrows the list | P | tag added via the TAG editor; filter works; row suffix rendered correctly |
| W16 | Remove one sample that is not in use | Row disappears | P | `test-tone` removed via TAG → REMOVE ENTRY |
| W17 | Remove a sample assigned to a pad | Refused or cascades as designed; the pad's state stays consistent | P | 909 Clap assigned to pad 1, then removed via TAG → REMOVE ENTRY; confirmation named the cascade and cleared pads 0 + 1 (both shared the asset) |

## 2. Microphone capture — record, trim, normalise, assign (story 11)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W18 | Capture card → arm/record ~5 s, then stop | Elapsed/dropped counters move; stop commits a take | | |
| W19 | Note the input mode line (exclusive vs shared) | If shared fallback, its reason/impact is stated (expected on many Windows devices) | | |
| W20 | Trim the take with the in/out handles, then normalise | Trim applies; normalise mints a new take; source intact | | |
| W21 | Assign the take to a pad, then play it | Sample plays; assignment survives save/reload | | |
| W22 | Assign the take to an audio track | A region appears on that track at the playhead bar (cache mints first) | | |
| W23 | Try normalise on silence / already-at-target | Refused naming why | | |

## 3. Perform — pads, assignment, tiers, mute (stories 6, 7, 8)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W24 | Hit pads | Samples play; no clicks at start/stop | P | after the hydrate/audition chunk fix: all pads sound correct across banks 0–3 |
| W25 | Assign a sample to a pad via Assign mode | Pad shows the assignment; save/reload keeps it | P | assigned from the Assign list; plays correctly. (Save/reload check deferred to W109) |
| W26 | Add a pad assignment then remove the asset | Assignment disappears cleanly (cascade) | | |
| W27 | Tap Soft / Medium / Hard, hitting a pad each time | Audible velocity difference; active tier is amber; re-tapping same tier does nothing | P | levels differ as expected; amber follows the active tier; same-tier re-tap is inert |
| W28 | Mute a pad while its sample is ringing | Sound cuts at the next buffer; unmute does not resurrect the cut voice | | retest with the 10 s tone (kit one-shots decay too fast) |
| W29 | Start transport, enable/disable metronome | Click audible; silent while stopped | P | clicks heard; silent when stopped |
| W30 | Stop and locate elsewhere, then play | Transport starts from the located position | | |
| W31 | Play a 16th-note pattern for ~30 s while watching latency (`build-windows.bat ui latency-leg` runs the automated 60 s leg; the plain launch is silent) | No dropouts; measured delta reported within ±5 ms where the UI shows it | | |
| W32 | Check the buffer/latency numbers shown | Record the grant and warning text verbatim for the buffer-grant decision | | |

## 4. Program — drum layers, bands, choke/mute, routing (stories 7, 13)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W33 | Open a pad in Program; add 3 layers with different samples | All layers sound together | P | three layers added and sounding |
| W34 | Change a layer's level, pan, tune, filter and envelope | Changes audible; preview follows the drag | P | all fields audible and numeric while dragging |
| W35 | Narrow the velocity bands and hit at different tiers | Layer selection changes with velocity as authored | | guidance clarified (band edges on the 1–127 strip) |
| W36 | Put two hat-like pads in one choke group | The second cuts the first | P | CHOKE is per layer (C1–C8); two long-tone pads both on C1: the second hit cut the first |
| W37 | Put two pads in one mute group and mute one | Group behaviour matches the design; unmute restores | P | MUTE membership (M1–M8) is per layer; with M1 on the sounding layer(s), the G1 activity chip silences the pad and releases on the second tap |
| W38 | Use the Out selector to route the pad to a track | Pad now sounds through that track's strip | | deferred — no tracks exist until Mix (W63) |
| W39 | Save/reload | Layers, bands, groups and routing all persist | | deferred to W109 |
| W40 | Undo a program edit | Grid badges/editor re-seed from the digest (no stale badge) | P | undo reverted the edit and the badges/editor followed |
| W41 | Switch a pad to melodic (NOTE mode) | Kind change accepted; drum-only controls explain why they are unavailable | **B** | **no UI control exists to create/convert a melodic program**; the editor only renders an already-melodic pad. Blocked unless a gesture is missing |
| W42 | Add 1–3 zones and drag the zone edges | Zones show; edges land where released | **B** | blocked — no melodic program reachable |
| W43 | Audition a middle key of a zone | Correct sample/pitch region sounds | **B** | blocked |
| W44 | Play a note outside every zone | It clamps to the nearest boundary and still sounds | **B** | blocked |
| W45 | Hold a looped note and release it | Clean loop, clean release, no click or stuck voice | **B** | blocked |
| W46 | Edit the shared filter/envelope card | Both audible on the instrument (shared by design) | **B** | blocked |
| W47 | Save/reload, then play the same notes | Zones, loop points and shared settings persist; pitch matches | **B** | blocked |

## 5. Program — melodic (story 12)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|

## 6. Steps — sequencer, lanes, swing, gate (stories 9, 12)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W48 | Program a 16-step pattern across 2 pads | Steps fire; playhead follows the click | | |
| W49 | Change pattern length and swing | Length respected; swing shifts the feel audibly | | |
| W50 | Set probability, ratchet and gate on individual steps | Ratchets repeat; short gates cut; 100% gate is natural decay | | |
| W51 | Edit the step velocity lane | Values persist across save/reload; a 127 lane step stays 127 | | |
| W52 | In NOTE mode, add a chord as several note records on one slot | Chord plays; each note is independently editable | | |
| W53 | Move/resize a note in the note editor | One command per gesture; undo restores exactly | | |
| W54 | On the narrow (cover-width) window, inspect the grid | Cells are data-display; fixed rows/controls still clear 44 px; no horizontal scroll | | |
| W55 | Select a programmed step, tap **DEL** in the step editor, then undo | The cell empties and the editor goes inert; undo restores velocity/probability/ratchet/gate/on exactly; redo removes it again | | |
| W55b | Melodic row: record a chord, select one note in the note strip, tap **DEL**, then undo | Only that note goes (the sibling still sounds); undo restores it exactly | | |
| W55c | Tap **STEP** on a programmed step, then tap it again | It silences with the record KEPT; the second tap restores the authored fields (deleting is DEL only) | | |

## 7. Record / count-in / quantise / note repeat (story 10)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W56 | Set count-in to 1 bar and quantise to 100%, arm Record | Record arms (amber) | | |
| W57 | Press Play and play 4–8 pads during the count-in and first bar | Count-in clicks; transport and capture start together; hits land on the grid | | |
| W58 | Stop, then quantise at 50% | Offsets move halfway to the line; feel changes | | |
| W59 | Undo the quantise | Exact pre-quantise offsets restored | | |
| W60 | Enable note repeat and hold a pad | Re-fires on the 16th grid; release stops it; second tap disables | | |
| W61 | While a take is pending commit, try a manual save | Refused, naming the pending take; autosave retries later | | |
| W62 | Change count-in/strength, save/reload | Values persist | | |

## 8. Mix — strips, inserts, sends, routing, master (story 13)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W63 | Mix tab → add two tracks | Named "Track N"; strips appear | | |
| W64 | Drag level and pan on a strip | Audible; one command per gesture; an unchanged drag commits nothing | | |
| W65 | Undo a level drag | Exact previous level | | |
| W66 | Raise sends A–D | A=reverb, B=delay, C=filter, D=saturation tails audible | | |
| W67 | Mute a track that is sending to reverb | Dry stops but the reverb tail continues | | |
| W68 | Solo one of two sounding tracks | Only the soloed track (plus returns) sounds | | |
| W69 | Cycle insert types through all six and set parameters | Each effect audible; parameter edits don't reset the tail | | |
| W70 | Switch an insert's TYPE | New effect starts clean (state reset at the buffer boundary) | | |
| W71 | Add inserts up to the track budget (4) and master budget (2), then one more | Refusal names the budget | | |
| W72 | Change master level; edit both master inserts | Both audible | | |
| W73 | Route a pad from the strip routing row, then check Program's Out | Both surfaces show the same route | | |
| W74 | Remove a track that has a routed pad | Pad re-routes to Master; undo restores track + route | | |
| W75 | Save/reload | Tracks, sends, inserts, master and routing all persist | | |

## 9. Session — clips and capture (story 14)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W76 | Session tab → capture a clip from a routed pad's pattern | Clip lands with an auto name; appears in the 8×6 grid | P | Held an empty slot after routing pad 0 to a new Track 1 → "Clip 1", 1b, in the grid. **Finding S1**: the clip editor's CLOSE is under the name field (top-right overlap) |
| W77 | Launch the clip while the transport plays | Launch and stop land at the next bar boundary | P | Log: `track 1 launched clip 1 at bar 2`, then `stopped at bar 8`. **Finding S2**: on Track 1 the queued and playing outlines are both 2 px `0xffffb454` (trackColours[0] == tierActive) — the wait cannot be read |
| W78 | Set follow to `nextInTrack`, then launch | The follow fires at the boundary | P | FOLLOW chip + the log: clip 1 at bar 27 → clip 2 at bar 28. **Finding S3**: `→N`/`Â·`/`LOADÂ·LIVE` mojibake in the Session UI |
| W79 | Arm capture, launch/stop clips for a few bars, disarm | Capture chip amber→teal; spans land bar-aligned under ONE undo | P | Chip teal "capturing"; log `the take committed as ONE undoable command (2 span(s) captured)`. **Finding S4**: a capture that runs past bar 256 refuses the whole take at commit (`bars 269..270 … inside 0..256`) — the take is lost |
| W80 | Undo the captured arrangement | All captured spans removed in one step | P | One Undo → both spans gone |
| W81 | Delete the followed clip, then launch the follower | Refusal names the missing target; the playing clip continues | P | Launch with the target present, delete the target before the fire → `the follow's target (clip id 2) was removed; the playing clip (id 1) continues`. (Delete-first resolves to "none" at launch by D3 — no refusal, playing continues) |
| W82 | Save/reload | Clips and spans persist | P | Killed + relaunched: clip 1 and both spans restored from autosave; alignment intact |

## 10. Arrange — spans, regions, streaming (stories 14, 15)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W83 | Arrange tab → place, move and remove a clip span | Gestures hit; one undo per gesture | P | Place at bar 20 (one command), drag-move to bar 28 (one command), each undone in one step; the SPAN card's REMOVE then removed the span. (An earlier "card does not respond" note was my own coordinate error — S5 closed.) |
| W84 | Resize a 1-bar span at the 1–3 px/bar scale | The ≥44 px hit rect makes it reachable; record if not | B | Uncertain: the drag widened the block, but a later card read-back said LENGTH 1; needs the owner's touch pass at this scale (4 px/bar) |
| W85 | Toggle play | Playhead reproduces the timeline | P | PLAY-ON + transport play: the playhead walked the spans and the log shows `launched clip 1 at bar 3` from the arrangement |
| W86 | Assign a WAV to a track from Library at the playhead bar | A region block appears on that lane | P | `Virus Reece_C(3)` → Track 1: `prewarm ... 'Region 1' is ready (291431 frames)`, cache 2,331,448 B (291,431 × 8), stale `.tmp` replaced; region 1, track 1, startBar 0, 4 bars, loop 0. **Two crashes on the way** (fixed 2026-12-10): the stream-cache mint's sliding-window refill condition drove the interpolator past its allocation, and the shell's `findLibraryRow` returned a pointer into `entries()`'s temporary (ASan heap-use-after-free). |
| W87 | Play; move a region by one bar; play again | Audio starts sample-exact; move stays sample-aligned | **P** | Drag moved START 16 → 17 (one command); the sample enters at that bar; alignment preserved. The owner's "jump at the end, then it keeps replaying" was the **Steps pattern** (64 steps = 4 bars, restarting on the same bar line), confirmed at W89 by muting the pads; the engine is silent outside the region (pinned to a 12-bar tail). The RegionCard's steppers being unpainted was the separate ledgered defect. |
| W88 | Open the region card: trim in/out, fades, loop length | Each edit is one command; unchanged commits nothing; undo exact | **P** | Six items verified on the fixed build (2026-12-10): tap on a grip commits nothing (3 px slop), trim drag tracks the pointer and commits once (the trace pinned `f=195,565` at release and the doc matched exactly), fade drags commit once, loop toggles once per tap, undo exact. Three defects found and fixed this pass: grips at 100 % were clipped out of view; a tap on a grip committed a trim/fade by the click-to-grip distance; and all four grip x-mappings cast the RATIO to int before scaling, so every grip snapped to a strip edge (a mid-range trim-out drew under the trim-in grip - the owner's "line disappeared"), with a mid-range mapping test added. |
| W89 | Save, close, relaunch | Alignment survives independently of the app clock | **P** | Autosave round-trip exact (`startBar 0`, 4 bars, `srcLen 184,572`, loop 0); card grips restored mid-waveform; playback still sample-aligned. The "sound keeps repeating past the region" the owner heard was the **Steps pattern** (64 steps = 4 bars, restarting at bars 5/9/13) - muting the B0 pads silenced it and the region's length was correct; the engine was re-checked with a 12-bar tail and is silent outside the region. |
| W90 | Delete a stream cache file from disk, then reopen the project | The lane shows MISS; the prepare affordance recovers it after a re-mint | **P** | Deleting the 48 kHz cache under a running session → chip MISS + silence. Two fixes: the prewarm's "already minted" memo never expired, so no revision could recover a deleted cache; and recovery needed a doc edit at all. The memo now verifies the cache file on disk, and the 10 Hz tick triggers a re-mint when the engine feed reports StreamState::missing (bounded to once per 5 s). Verified hands-free in the log: `missing` → `vanished from disk - re-minting` → `ready (291431 frames)`. |
| W91 | Play 8 regions on 8 tracks from the same bar for several minutes | No dropouts; note any underruns shown | **P*** | 7 lanes (1-7) with extended spans and LOOP ON ran **3 minutes clean**: continuous audio, no clicks, and no `DROP` readout on any lane. Lane 8 could not be extended - the editor card (384 px) overlays the bottom lane at 8 tracks, so its block cannot be clicked; ledgered as a layout defect (the card's painted LENGTH +/- is the only route for that lane). Two gaps closed this pass: the counted underruns are now drawn on every lane (`N DROP`, CAP-11 honesty - they were telemetry-only before), and a region can be resized from its lane edge (previously only clip spans could; the card's steppers were also unpainted). |

## 11. Export (story 16)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W92 | Arrange -> Export card -> mix, 24-bit, 48 kHz, choose a path | Render completes; file plays; progress shown | **P** | Mix rendered to 24-bit / 48 kHz through the platform save dialog with progress; the WAV plays in Windows and matches the live 7-region mix. |
| W93 | Export a 16-bit / 44.1 kHz mix | Renders; duration and rate as chosen | **P** | Rendered through the card; file Properties show 16-bit / 44 100 Hz / stereo and the duration matches the 48 kHz mix. |
| W94 | Export stems into a chosen folder | One file per track, named `Stem N - <track>.wav` | **P** | Folder picker accepted; one WAV per track with the `Stem N - <track>.wav` names, each playing its own lane's material. |
| W95 | Cancel a mix mid-render | Partial file is removed | **P** | Cancel during the render; no partial WAV left in the target folder. |
| W96 | Try export with nothing arranged | Refused, naming why | **P** | With all 8 regions removed, export refused naming that nothing is arranged; undo x8 restored the regions. |
| W97 | Arm a take and immediately try export | Refused while capture is pending | **P** | Recording (count-in -> capturing), export refused naming the pending capture; stop cleared it. |
| W98 | Compare the export against live playback (null test) | Exact sample identity (or ±1 LSB at worst) | **P** | Sample identity is pinned by the suite (`maxDiff == 0`); the owner's listening comparison found no audible difference between the exported mix and live playback. |

## 12. Lifecycle rehearsal — Windows equivalents (story 17)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W99 | Play, then minimise and restore the window | Audio continues; transport/playhead do not restart | **P** | Audio continuous; no restart. |
| W100 | Alt-tab away and back during playback | No transport reset; UI resumes correctly | **P** | Playhead continuous; UI resumed. |
| W101 | Lock the workstation (Win+L) with playback running, then unlock | Record actual behaviour (Windows has no AD-25 service; this is a baseline, not a requirement) | **P** | Recorded as baseline: behaviour acceptable on the test bed (no AD-25 service expected on Windows). |
| W102 | Resize the window during playback | Transport, playhead and selection survive the reflow | **P** | Reflow clean; transport and playhead continued. |
| W103 | Note: share-sheet receive is Android-only | Mark N/A on Windows | **N/A** | Android-only by design (story 17). |

## 13. Bluetooth playback-review rehearsal (story 18, optional)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W104 | Connect a Bluetooth output and select it | Route chip switches to Bluetooth; persistent "playback only / timing unreliable" warning band appears | | |
| W105 | Hit pads and press Record while on Bluetooth | Performance and record are refused naming Bluetooth; transport/audition continue | | |
| W106 | Disconnect Bluetooth and return to the previous output | Warning clears; performance/mic available again; transport position preserved | | |
| W107 | Note the classifier | Windows uses a default-endpoint-name heuristic (test-bed convenience); record what it said | | |

## 14. Persistence and honesty (all stories)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W108 | Build a project touching every tab, then close the app | Autosave state shown; clean close | | |
| W109 | Relaunch | Project restores (prefer autosave); no lost work | | |
| W110 | Force-quit mid-edit and relaunch | Restores the last complete autosave; no corrupt file | | |
| W111 | Check every refusal you saw | Each named a reason; no silent downgrade | **P** | Region overlap (after the W91 notice fix), "nothing arranged", "pending capture" and the MISS state all named reasons; nothing showed a bare "command refused". |
| W112 | Check every number in the chrome | Mono, plausible, and matches the device reality | **P*** | Tempo, 48.0kHz, 0/64 voices, touch ms, 00:00.000 and the card's frame total all read correctly and in mono. Known gaps unchanged (W06/W08): no OS output-route cell and no autosave-state indicator. |

## 15. Tempo control (story 18a, 2026-12-05)

| # | Do this | Expected result | Result | Notes |
|---|---|---|---|---|
| W113 | Tap the tempo cell, then +10 and −1 in the drawer | The readout follows each tap; the console logs one `SetTempoCommand` per tap; Undo restores the previous tempo exactly | P | 174.0 → 184.0 → 183.0; two Undos → 174.0. Log: one `SetTempoCommand` per tap, none for opening the drawer / the undo. Undo is one command per tap (a single Undo from 183 lands on 184, not 174 — the row's original wording implied a two-step restore; expectation corrected, not a defect). **Observation:** no redo control exists in the UI (6-button strip); ledgered in deferred-work.md. |
| W114 | Drive the tempo to 20.0 and to 300.0, then tap the outward cells | The outward cells are dimmed and issue nothing (no command log) | P | Clamped at 20.0 and 300.0; `-10`/`-1` dim at 20.0 and `+1`/`+10` dim at 300.0, all four inert — log counted exactly 61 tempo commands (2 from W113 + 59 taps); a dimmed pair firing would have read 65. |
| W115 | Shrink to ≈355 and ≈401 px | The tempo cell is visible and tappable (≥ 44 px); no horizontal scroll; the strip shows a mm:ss position beside it | P | Both widths checked (window set to exactly 401 and 355 outer px): cell visible and ≥ 44 px, mm:ss beside it, no h-scroll, all four drawer cells tappable. Taps at each width landed (`+1` → 191.0 at 401; `-1` → 181.0 then 180.0 at 355). Note: the window has no minimum width — it was found at 136 px and accepted narrower than the cover. |
| W116 | Change the tempo while the transport plays | The transport keeps running; the click and the grid follow the new tempo without a locate | P | Playing at ~4 s, +10 ×2 → 200.0: position kept counting, transport stayed playing, click audibly faster, playhead followed; no locate/restart. Undo ×2 back to 180.0. |
| W117 | Save, reload, reopen | The tempo persists | P | Set 137.0, waited for an autosave line, closed the window (WM_CLOSE), relaunched: `restoring the last autosave ... process-death restore complete`, tempo read 137.0. |

---

## Session result and sign-off

| Count | Value |
|---|---|
| Passed | |
| Failed | |
| Blocked | |
| N/A | |

**Open questions / defects (id + one-line description):**

1.
2.
3.

**Buffer-grant observation (verbatim warning text + reported frames):**

**Sign-off:** ____________________  **Date:** ____________

> Give feedback by replying with the item ids and `P/F/B/N` + a short note, e.g.
> `W27 P - sounded different; Hard noticeably louder` or `W70 F - tail cut on param edit too`.

---

# Session log — 2026-12-04 (partial: paused before Session)

**Build:** post-fix working tree (44.1 kHz decode, pack parser, autosave restore, import
card, send labels, tag suffix, empty refusal, track mute/solo RT application, melodic
kind chip, opt-in latency leg). 292 core / 263,797 assertions + 91 UI / 1,788 assertions
green; golden `affb3e0eddf2a747` unchanged.

## Results

| Section | Result |
|---|---|
| 0. Pre-flight | W01–W05, W07 P; **W06 F** (no OS output route or autosave state in the chrome); **W08 F** (no output latency/buffer or AD-13 overage in the UI; console only) |
| 1. Library | W09–W17 **P**; W11 AIFF P / MP3 **B** (no file); W12 **P after the card fix**; W14 **P*** on the repaired copy (original pack's 909 kit references a missing `909-Rim…` sample; `.xpa` is an MPC project archive, refused) |
| 2. Mic capture | **Not tested** (W18–W23) |
| 3. Perform | W24–W29 **P**; W30 deferred to Arrange; W31 **P** (715 hits, min 0.00 / mean 0.28 / max 2.35 ms); W32 **P** (3840-frame grant; UI gap = W08) |
| 4. Program — drum | W33–W37 **P**; W38 deferred (needs tracks); W39 → W109; W40 **P** |
| 5. Program — melodic | W41 **P** via the new DRUM/MELODIC kind chip; W42–W47 **pending** |
| 6. Steps | W48–W51, W54, W55 **P**; W52/W53 pending (now unblocked by the kind chip) |
| 7. Record | W56–W60 **P**; W61 **N/A** (no manual save control); W62 → W109 |
| 8. Mix | W63–W70, W72, W73, W74 **P**; W71 **N/A** (UI exposes only legal slots); W75 → W109 |
| 9. Session | **Not tested** (W76–W82) |
| 10–12. Arrange, regions, export | **Not tested** (W83–W98) |
| 12. Lifecycle (Windows) | **Not tested** (W99–W103) |
| 13. Bluetooth (Windows) | **Blocked** (no BT hardware; same as the Fold7 list) |
| 14. Persistence | **Not tested** (W108–W112) |

## Defects found and fixed this session

1. **44.1 kHz resample static**: `SamplePool::hydrate` and `AuditionSource` read every 4096-frame chunk into the buffer start (tail uninitialised). Fixed both; regression tests added.
2. **MPC `.xpm` parsing**: pads nest under `<Instruments>` in MPC 2.x; parser scanned only direct `<Program>` children. Fixed; regression test added.
3. **Trailing-space sample names**: the pack map kept the file's trailing space while the `.xpm` value is trimmed. Fixed (trim both sides); regression test added.
4. **Autosave-only restore**: the shell called `create` whenever the main `.gcp` was absent, bypassing `openOrRestore` (which restores a lone autosave). Fixed.
5. **Import card hidden**: the busy/error/summary card painted before the rows and was covered. Now painted after the rows.
6. **Mix send labels**: `juce::String(char)` promoted to int, showing 65–68. Now `charToString`.
7. **Tag suffix mojibake**: `%s` was passed a `juce::String`. Now string concatenation.
8. **Empty refusal**: a `commandRefused` with no detail rendered `refused:`. Now `command refused`.
9. **Track mute/solo did nothing**: the commands updated the flag table/telemetry but never called `applyTrackFlagsToDesired`, so the RT strips stayed unmuted. Fixed; regression test added.
10. **No melodic authoring path**: added a DRUM/MELODIC chip in the Program header (ONE undoable command; first layer → full-range zone, first zone → one layer).
11. **Re-seed churn**: the digest re-seed now only touches the mirror when the doc actually differs (idempotent). Root feed/doc phase churn remains open.
12. **Crash reports**: a `std::set_terminate` handler + crash file (`%TEMP%\gc-crash.txt`) and WER local dumps are installed; the last crashes left no managed record. Not reproduced after the idempotent re-seed fix.
13. **60 s of pads at every launch**: the story-6/19 latency leg started automatically 5 s after `--ui` came up and tapped pad 0 at 12 Hz for 60 s. It is now opt-in (`--ui --latency-leg`, or `build-windows.bat ui latency-leg`); a plain launch is silent (0/64 voices at idle).

## Open findings / limitations (see deferred-work.md)

- Chrome honesty: OS output route, output latency/buffer, AD-13 overage and autosave state are still absent from the UI (W06/W08).
- Digest key churn between the engine feed and the shell mirror (functional impact removed; performance/root cause open).
- Real MPC project `.xpa` archives (`.xpj` + `[ProjectData]`, no `Expansion.xml`) are refused; the loose folder is the supported path.
- A pack with one dangling sample refuses **all** kits (the composite is all-or-nothing) and the error was hidden (card fixed, policy open).
- Tag suffix rendering is fixed, but tagged rows still showed mojibake in one earlier screenshot; recheck after the fix.
- `W71` (insert over-budget refusal) is not reachable from the UI; core-tested only.

## Artifacts for the next session

- Test pack (loose, works): `…\F9 Trinity Kits Standalone V2.44\F9 Trinity Kits Standalone\F9 Trinity Kits`
- Repaired pack (adds the missing rim): `C:\Users\steve\Downloads\F9 Trinity Kits Repaired` (no `Cache.json`, so folder enumeration is used)
- Corrupt import fixture: `C:\Users\steve\Downloads\gc-handscheck\corrupt-truncated.wav`
- Valid AIFF: `…\gc-handscheck\test-tone.aiff`; long tone: `test-tone-long.wav`
- App data (autosave): `%APPDATA%\GridController\ui-grid.gcp-*.autosave`

## Resume point

**Windows W86 (regions).** Session and the first Arrange rows are done (W76–W85); then regions (W86–W91), export (W92–W98), the Windows lifecycle rehearsal (W99–W103), and persistence (W108–W112). The Fold7 session has not started (list ready; Bluetooth pre-marked blocked).

---

# Session log — 2026-12-05 (continued: Session + first Arrange rows)

**Build:** head `9741eb8` (tempo drawer, safe-area inset, `.xpa` fixes), `build-windows.bat test` green
(core + UI 2/2). Driven with synthetic clicks + screenshots; the engine log was captured
(`%TEMP%\gc-run*.log`), which is the authoritative evidence for the bar-boundary rows.

## Results

| Section | Result |
|---|---|
| 9. Session | W76–W82 **P** (see the per-row notes) |
| 10. Arrange | W83 **P*** (place/move/undo), W84 **B** (resize ambiguous at 4 px/bar), W85 **P** |

## Findings this pass — ALL FIXED 2026-12-05 (uncommitted at the time of writing)

- **S1 — clip editor CLOSE occluded. FIXED.** The name field now leaves the top-right 44 px to
  the close cell (unreduced 44 x 44 hit target; an inset paint cell draws the outline + X).
- **S2 — queued == playing on track 1. FIXED.** Queued paints a dashed 2 px amber edge; playing
  stays the solid 2 px track-colour edge (the dash survives track 1's identical colour).
- **S3 — Session mojibake. FIXED.** Display strings are ASCII across `ui/` and both shells
  (`§` remains in comments only; core refusal/log strings untouched).
- **S4 — capture past bar 256 loses the take. FIXED.** The take is trimmed at commit: spans
  starting past the end drop, overrunning ends clamp, the survivors commit as ONE undoable
  command; an all-dropped take commits nothing and says so.

Regression tests: `tests/SessionTests.cpp` (S1/S2), `tests/EngineSanitizerTests.cpp` (S4 pure),
`tests/EngineTests.cpp` (S4 engine take). Gate: 299 core / 264,197 + 105 UI / 2,814, golden
`affb3e0eddf2a747` unchanged. Owner re-run needed: W76/W77/W78/W79 on the new build.
- **S5 — CLOSED, not a defect (automation measurement error).** An instrumented build showed
  `spanCard.getBounds()` = `8,620,1156,144`; a pixel scan of the live window put the painted border
  at exactly 655..799, and a click at row 0 (REMOVE) fired and removed the span. My screenshot
  estimates were 38 px high (the capture is window-relative including the title bar). The card
  works; no code change. The temporary debug prints were removed. W83/W84 can be re-run by touch,
  but W83's remove leg is now verified.

## Notes / non-findings

- A mis-click on the Q drawer fired `QuantiseCommand`; its refusal (`strength 100 over 17
  record(s) would move no offset`) is the correct honest no-op.
- Deleting the follow target before the launch resolves to "none" at launch (D3) — no refusal,
  which is why S-row W81 was run as launch-then-delete to exercise the refuse branch.

## Story 9a - Steps beat header + grid zoom (owner rows, 2026-12-09)

Run on the next Windows build; report one line per row (`W118 P - ...`).

- **W118** - open Steps at length 16 and at length 64: the beat header shows the
  absolute beat numbers (1,2,3,4 ... 16), bar starts are brighter, a bar separator
  runs through grid and lane, and the zoom readout reads `x1.0`. Every label and
  column is inside the pane. **P 2026-12-10** - 16 steps: beats 1-4 (4 beats, not
  16 - the header counts beats, not steps); 64 steps via a ~190 px upward drag on
  the LEN cell (4 px per step): beats 1-16, bar starts 1/5/9/13 brighter,
  separators aligned through header/grid/lane, `x1.0`, nothing clipped.
  **Open usability note:** the LEN drag needs ~192 px of travel; ledgered in
  deferred-work.md for the Fold7 (edge-constrained drag).
- **W119** - pinch on a trackpad over the grid: the column under the pinch stays
  under the cursor; pinch out returns to `x1.0` with every column visible; the
  column width never exceeds 72 px. **B 2026-12-10** - no trackpad (desktop PC);
  JUCE delivers a trackpad pinch as `mouseMagnify`, which this machine cannot
  produce. Covered headlessly (tests/SequencerTests.cpp: focal-column anchoring,
  no zoom-out past fit, the 72 px ceiling, magnify ignored mid-drag) and by touch
  on the Fold7 (F135/F138). The Windows pinch delivery path stays untested.
- **W120** - zoom in, then drag the beat header: the window pans by whole columns
  and clamps at both ends; the undo cell does nothing (no history entry) and no
  step is programmed. **B 2026-12-10** - reachable only while zoomed, and zoom
  needs a pinch this desktop cannot produce. Covered headlessly (header-drag pan
  with no command, at-fit header inert, `firstCol` clamps) and by F137 by touch.
- **W121** - zoom in, press play: the playhead column stays visible as it walks
  (minimal scroll, wraps at the loop); stop, pan away, and the stopped transport
  does not move the window. **B 2026-12-10** - same pinch limitation. Covered
  headlessly (playhead follow-scroll only while playing and zoomed) and by F138.
- **Note** - a melodic row's NOTE strip still scrolls vertically while zoomed;
  the editor row stays reachable at the cover size (re-check W54; pinned as W130).

## Story 20 - Step pattern presets (CAP-16, owner rows, 2026-12-09)

Run on the next Windows build; report one line per row (`W122 P - ...`).

- **W122** - import a named kit bank, select it in Steps, tap PRESET: the card
  lists Drum & Bass (6), House (3), Hardstyle (4). Choose a subgenre on an empty
  pattern: the grid fills, the tempo changes to the native BPM, and the undo cell
  removes the whole preset in ONE step. **P 2026-12-10** - bank B1 (named 80s LD
  kit, zero steps): card listed 6/3/4; House applied -> grid filled (kick/snare
  rows, hats G40), LEN 16, SWING 52%, tempo 126.0; one Undo restored an empty
  grid at LEN 64 / SWING 50% / 137.0 BPM.
- **W123** - with the pattern already carrying steps in the selected bank, choose
  a preset: the overwrite confirmation appears in the danger colour; CANCEL
  changes nothing; OVERWRITE applies as one undo entry; re-applying the same
  preset on the now-matching bank reports "Already matches" and adds no undo
  entry. **F 2026-12-10** (step 5): the OVERWRITE prompt fired before the
  "already matches" check, so a matching bank still asked; and the prompt's
  count showed the preset's raw stepCount rather than the records it would
  write. **FIXED 2026-12-10** - the prompt is now gated by the shell's ONE
  identity rule (new listener `sequencerPresetAlreadyMatches`, backed by the
  same `PresetPlan` the apply path uses), so a no-op emits straight through and
  reports "Already matches"; the prompt states the BUILT count
  (`builtStepCount`) plus "N role(s) silent" on a partial kit. Owner re-run on
  the next build.
- **W124** - a partially named kit: the card's status names the matched count and
  the silent roles; the applied result repeats the silent list. **P 2026-12-10** -
  B1: status `6 of 7 roles mapped / Missing: Open Hat`; applying House - Chicago
  gave `Applied House - Chicago / 14 steps - silent: Open Hat` - the lists agree.
- **W125** - an unnamed/empty bank: choose a preset -> refused naming the missing
  roles; nothing is written; the pattern/tempo are unchanged. **P 2026-12-10** -
  B4: status `0 of 7 roles mapped` listing all seven; choosing Liquid logged
  `refused: bank 4 has no recognisable role names - missing: Kick, Snare, Closed
  Hat, Open Hat` (the roles that preset needs - more useful than all seven), no
  doc write, no undo entry (the count only fell when the Chicago apply was
  undone).
- **W126** - after applying, save and reload: the pattern, swing and tempo persist
  (no container version change); undo/redo still exact. **P 2026-12-10** -
  Halftime (11 records, 87 BPM) applied on B1; autosave showed format_version 11,
  tempo 87000, length 16, swing 50, 11 bank-1 records; after close/relaunch the
  pattern, LEN 16, SWING 50% and 87.0 BPM were restored and ONE Undo emptied the
  bank back to 137.0 / LEN 64 / 50% (the undo record survived the reload).
- **W127** - the card blocks the grid, lane, editor, settings, header pan and
  pinch while open; CLOSE returns to the normal Steps view; pinch still works
  after closing. **P 2026-12-10** - while open: an empty-cell tap, a lane drag,
  all six editor cells (VEL/PROB/RATCH/GATE/STEP/DEL), the LEN/SWING cells and a
  header drag were all inert; CLOSE restored the view and a step could be
  programmed and undone. Pinch leg is B (no trackpad) - pinned headlessly
  (magnify ignored while open) and by F142/F144.

- **W128** - re-assign the sample already on a pad (e.g. B3-0): an amber
  "Already assigned to B3-0 (Virus Reese)" notice appears in the transport
  strip for ~3 s, no red refusal, no undo entry. Assigning a different sample
  still commits normally.

## Story 9a - addendum rows (added 2026-12-10)

Two legs the first 9a pass left implicit on Windows; report them with the same
`W### P - ...` format.

- **W129** - with the grid at `x1.0`, pinch on the trackpad with the first contact
  over an EMPTY step cell: no step is programmed, no undo entry appears, and the
  column under the focal point holds. Then a plain click on an empty cell still
  programs exactly ONE step (it commits on release), and press-and-drag more than
  10 px off that cell programs nothing.
- **W130** - with the pane at ~355 px and ~401 px and zoomed in: the step editor
  row stays fully reachable (select a step, edit velocity/gate) with nothing
  clipped off-pane; a melodic row's NOTE strip still scrolls vertically; no
  horizontal scrollbar appears anywhere at either width.

---

# Session log — 2026-12-10 (owner-run, sections 15 and 9a/20 to follow)

**Build:** head `db373ca`; `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` green —
`gc_core_tests` 311 cases / 265,310 assertions, `gc_ui_tests` 127 / 4,728, golden `affb3e0eddf2a747`
unchanged. Audio exclusive 48 kHz / 3840-frame grant (AD-13 warning as expected), device
'Speakers (G560 Gaming Speaker)', route classified wired. Driven by the owner at the window;
the run log (`%TEMP%\gc-handscheck-run.log`) carries the command evidence.

## Results

| Section | Result |
|---|---|
| 15. Tempo control (18a) | W113–W117 **P** (see per-row notes) |

## Notes / non-findings

- **W113 expectation corrected:** Undo is one command per tap, so a single Undo after
  `+10/-1` lands on 184.0, not the starting value. The owner saw 184.0 and it is correct.
- **Redo has no UI surface** (6-button transport strip). Observed at W113; ledgered as an
  OPEN UX gap in `deferred-work.md` (owner call: a seventh cell or a long-press on Undo).
- No minimum window width: the shell accepted 136 px and 355 px without clamping.
## Transport rewind (2026-12-10) - the two new gestures

Run on the next Windows build; report one line per row (`W131 P - ...`).

- **W131** - while STOPPED, tap `Stop` again: the position jumps to `00:00.000`
  and the log shows `locate: bar 0 (one transport locate on the engine's bar
  grid, AD-4)`. Then press `Play`, let it run a few seconds and tap `Stop` ONCE:
  it stops and the position HOLDS (no rewind). No undo entry either way.
- **W132** - Arrange: tap the bar ruler at bar 32: the playhead goes to bar 32
  (position ~`00:13.9...` at 137 BPM) with one `locate: bar 32` log line, no undo
  entry, no span/region gesture fired. Tap the far right of the ruler: it clamps
  to bar 255, not past the timeline. Tap bar 0: back to the start.

---

## Story 21 - recorded note length (2026-12-13) - the new gestures

Run on the next Windows build; report one line per row (`W133 P - ...`).

- **W133** - Arm Record, play, tap a drum pad briefly (a staccato), stop. Replay:
  the recorded hit is SHORT (cut at the press length), not the sample's full tail.
  Do the same with a long hold (about half a bar): the recorded hit sounds for that
  hold and crosses into the next step. Undo once: the whole take goes.
- **W134** - Steps step editor: the fourth cell reads `LEN` (`LEN FULL` on a natural
  record). Drag it up inside one 16th: the value steps in single percents; keep going:
  it jumps in whole 16ths (`100%`, `200%`, ...). Tap it: it toggles back to
  `LEN FULL`; a second tap returns the last non-natural length. One command per
  gesture, no undo entry for an unchanged drag. The badge in the grid shows `L<value>`
  only when the length is not natural.
- **W135** - Hold a pad and press Stop before releasing: the recorded note replays at
  natural length (`LEN FULL`). Then hold a bass note across the bar line (a length of
  400 or more) and let the pattern loop: the note sounds to its recorded end; the
  next pass's notes are unaffected.

**Recorded 2026-12-14 (adb-less Windows automation on the desktop test bed, build after the step-editor note-identity fix; clicks/drags injected as WM_LBUTTONDOWN/UP/MOUSEMOVE and verified via the client log + `%APPDATA%\GridController\ui-grid.gcp-*.autosave`):**
- **W133** - **P (machine legs; replay-by-ear still owner)**. Arm Record, Play (1-bar count-in at 137 BPM), brief tap pad 0 then hold pad 4 ~950 ms, Stop: log `record: take committed as ONE undoable command (2 hit(s) captured)`; autosave v12 pattern carried pad 0 step 28 `length 86` and pad 4 step 34 `length 879`; one Undo removed BOTH records in one step (undo entries 59 -> 58).
- **W134** - **P (machine legs)**. Natural record read `LEN FULL` with no badge. Dragged LEN down from natural -> `56%` (`L56`); a diagonal drag inside one 16th (+4 px vertical, > slop travel) -> `58%` (single-percent); dragging up past the 16th -> `900%` (`L900`, whole 16ths). Tap toggled `LEN FULL` (badge gone) and a second tap returned `900%` (`L900`). An unchanged horizontal drag added no undo entry (autosave undo count 64 -> 66, exactly the two toggles). **Note:** natural is the top notch, so dragging UP from a natural record is a no-op; tests start by dragging down into the percent range, then up.
- **W135** - **P for the cross-bar hold / loop leg; the release-after-Stop sub-leg is NOT AUTOMATABLE on this desktop** (single mouse pointer; no touch digitizer; both Windows touch injection APIs return error 87). Cross-bar hold: pad 5 held ~700 ms -> recorded `length 648` (>= 400) at step 15, velocity 90, ONE undoable `commitTake` entry; the pattern (17 steps, 137 BPM) was played through two loop passes. The release-after-Stop sub-leg (a press held while Stop is pressed) was verified with genuine two-pointer injection on the FOLD7 (F150 row): the take committed `length 0` = natural / `LEN FULL`. Audible loop-end confirmation by ear remains owner.
- **Test-bed data repair (not a story-21 defect):** at test start `%APPDATA%\GridController\library-index.json` held only one smoke entry ("smoke kick renamed") while 62 blobs remained, so no pad names resolved. The index was rebuilt from the Fold7's known-good v3 index (46 hashes with blobs present + the smoke entry + one recovered unnamed blob named "Imported sample (recovered)"); old index saved as `library-index.json.bak-20261214`; relaunch log `relink: 47 asset(s) resolved by hash` and pad names display. Scratch-project side effects of the automated pass: pattern length 64 -> 17; records at bank 0 pad 1 step 1 (len 0), pad 8 step 1 (len 900); pad 5 step 15 (len 648); 67 undo entries.

---

# Session log - 2026-12-10 (owner-run, Windows list completed)

**Build:** head `e07ba34` at close; the session started at `db373ca` and fixed nine defects
along the way (see the HANDOFF bullet "Windows hands-check 2026-12-10"). Gate at close:
`gc_core_tests` 315 / 553,441, `gc_ui_tests` 131 / 4,758, golden `affb3e0eddf2a747`
unchanged, Windows smoke and Android `assembleDebug` green.

## Results this session

| Section | Result |
|---|---|
| 15. Tempo (18a) | W113-W117 **P** |
| Story 9a (Steps header/zoom) | W118 **P**; W119-W121 **B** (desktop PC, no trackpad; pinned headlessly and left to the Fold7 touch legs) |
| Story 20 (presets) | W122-W128 **P** except W123 step 5 (**F**: the OVERWRITE confirm fires before the "already matches" check; its counts show the preset's raw step count) - FIXED 2026-12-10 (the prompt is gated by the shell's identity rule and states the built count); re-run W123 on a new build |
| 10. Regions | W86-W91 **P** (W91 7 of 8 lanes: the card overlays the bottom lane at 8 tracks) |
| 11. Export | W92-W98 **P** |
| 12. Lifecycle | W99-W103 **P** / N-A |
| 14. Persistence | W108-W112 **P** (W110 proved the restored session still carries its undo history) |

## Notes / non-findings

- The "sound keeps repeating past the region" was the 4-bar **Steps pattern**; muting the
  B0 pads silenced it and the engine is verified silent 12 bars past a region.
- Undo is one command per tap: after eight region removals plus a tempo edit, the first
  Undo reverts the tempo. Working as designed.
- A stale binary bit once: the running app held the exe, `build-windows.bat` reported OK and
  the old image stayed on disk. **Close the client before building.**
- The temporary `GC_REFUSAL` trace used to chase the one-off `refused: 1` was removed; the
  refusal did not reproduce from a clean start.

## Story 23 - user manual (Windows, 2026-12-21)

Run on the next Windows build; report one line per row (`W136 P - ...`).
- **W136** - Library tab: the top band shows search, `?`, RESET, IMPORT with no overlap and no horizontal scroll at the default window and at 355/401 px width. Tap `?`: the manual opens on its contents list, covering the pane, transport strip and tab bar. Tap a chapter: it opens at the top; scroll with the wheel or drag; tap CONTENTS to return; tap CLOSE: the underlying tab is unchanged. While a pattern plays, opening the manual does not stop playback. With Bluetooth playback-only active, the warning band stays visible above the transport.

---

## Story 24 - Epic 1 close-out (Windows, 2026-12-24)

Run on the next Windows build; report one line per row (`W137 P - ...`). All three rows are OPEN (not yet run).

- **W137** - Eight tracks, Arrange: select a region on track 8. The RegionCard opens and lane 8 stays visible above the card (scrolled into view); drag its right edge to resize it - the length changes by one bar per drag.
- **W138** - With a card open and more lanes than fit: drag the track-name cells up or down to scroll the lanes (clamped, no horizontal scroll); the mouse wheel scrolls them too; a tap on a track-name cell places nothing (no clip lands at bar 0).
- **W139** - Steps NOTE lane: drag a note onto a key that already holds a note at that step. The move is refused (no command, no undo entry) and the selection stays on the original note. A move onto a free key still selects the new key.

Also still open from the story-24 scope: **W53** (move a note by mouse on the new build).

## Story 28 - Chrome honesty cells (Windows, 2026-12-24)

Run on the next Windows build (this change adds the 24 px status line to the transport strip); report one line per row (`W140 P - ...`). All four rows are OPEN (not yet run).

- **W140** - Transport strip at the default window (748 px class): the status line shows position, 48.0kHz, 0/64, buf 80.0ms (or the granted buffer) and a save word; line 1 ends with the output device name instead of Master; nothing overlaps and nothing scrolls horizontally.
- **W141** - Make one edit (tap a step): the save word reads UNSAVED; within about 30 seconds of letting the app idle it reads AUTOSAVED (or SAVED after an explicit save). A refusal reason is readable in the message slot (for example a region whose cache was deleted shows its stream state/refusal).
- **W142** - Resize the window to 355 and 401 px: the status line still shows all five readouts on one row, the tempo cell and the six buttons are unchanged in size and position, and no pane scrolls horizontally.
- **W143** - Steps NOTE lane: drag a note onto an occupied key. The move is refused, the selection stays, and the reason shows in the transport strip's message slot for three seconds (and clears on the next tap or a successful move).

## Epic 2 - Stories 29-39 (Windows, 2026-12-24)

Run on the next Windows build; report one line per row (`W144 P - ...`). All eight rows are OPEN (not yet run).

- **W144** - Undo / redo: make two edits, tap Undo twice, hold Undo: one step returns per hold; the hint is dimmed when there is nothing to redo.
- **W145** - Steps at 355 px: the LEN `-` / `+` steppers walk 16, 32, 64, then `+` is dimmed; drag the step LEN from 100 % to 6400 % in one swipe.
- **W146** - Arrange with eight tracks and a region selected: the amber grip is where the drag works; with the region card open the scroll bar shows and dragging the names moves the lanes.
- **W147** - Program: a five-zone melodic program scrolls to the source card; at 355 px no two cells overlap and every cell is at least 44 px.
- **W148** - Projects: PROJECTS, NEW, OPEN, RENAME, DUPLICATE, DEL with its confirmation; the relaunch reopens the last project; RESET from the project screen.
- **W149** - Steps at the cover's fit zoom: the top-edge marks and the note bar are visible.
- **W150** - Library editor: pinch zoom, the four steppers, the readout, at 355 and 748 px.
- **W151** - Steps: SAVE FILE, LOAD FILE, the overwrite prompt, one undo.

## Epic 3 - JUCE exit (Windows, 2026-12-25)

Run on the next Windows build; report one line per row (`W152 P - ...`). All four rows are OPEN (not yet run).

- **W152** - (story 41) The host-spike card on Windows: it draws, the mouse
  drives the drag out of its box and back, the keyboard enters text into
  the field, the window resizes; record the client size and frame time.
  - 2026-12-26 evidence (story 41, W152 stays OPEN): selftest 6/6 pass
    (in-process WndProc drag-outside, keyboard `Gri`, scrollbar, wheel,
    1000x700 compact=1 -> 1180x900 compact=0); client 1180x900 @ 100%
    (dpi 96, scale 1.000); release bench full paint 0.273/0.370/0.650 ms
    p50/p95/max + present 0.341/4.288/6.239 ms + interval
    0.648/4.687/6.513 ms; dirty paint 0.101/0.129/0.246 + present
    0.011/0.063/0.286 ms; fonts Verdana `verdana.ttf` / Verdana Bold
    `verdanab.ttf` / Lucida Console `lucon.TTF`. Still OPEN: real OS mouse
    and keyboard through the Windows input stack, and the scaled-DPI run
    (test bed at 100%).
- **W153** - (story 48) The full shell after the Windows cutover: every
  tab, the transport, a pad hit, a Step edit with undo and redo-by-hold,
  the sample import picker (files and a pack), the mix export picker, the
  stems folder picker, SAVE FILE / LOAD FILE / EXPORT / IMPORT, removing a
  track (the card's Cancel and Remove), the three vertical scrollbars with
  the wheel.
- **W154** - (story 47) Text and layout parity with the pre-cutover build at
  1180 x 900, 748, 401 and 355 px wide: no clipped or squeezed label on
  any tab; every control inside its rect and at least 44 px.
- **W155** - (story 50) A fresh clone builds from an empty build directory

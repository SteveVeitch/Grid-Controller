# Story 19 - success-signal acceptance run (Fold7)

**Purpose:** the SPEC success signal, end to end on the acceptance device: empty project to an
8-track two-minute arrangement (drums, bass, chords, recorded vocal chop), exported as 24-bit
WAV that nulls against the Windows test bed, with no dropout across the session. Also settles
the buffer-grant decision and closes the owner residuals the hands-check pass left open.

**Device:** Samsung Z Fold7 (`RFCY71NTX8Y`), Android 17 (SDK 37), One UI 90000,
build `F966BXXSECZK2`. **Build:** `build-fold7.bat install` (debug) at the head commit of the
run. **Tester:** Steve (owner) by touch; adb measurements by the agent.

---

## 0. Preconditions

| Check | How | Record |
|---|---|---|
| Build installed + launched | `build-fold7.bat install` | |
| Audio open line | logcat `audio stream opened:` | grant/capacity/burst |
| Assets + kits present | logcat `relink: N asset(s)` | N |
| Latency leg | `am start --ez latency_leg true`, 60 s | min/mean/max |
| Both on-device suites | `engine_tests`, `appfs_adapter_tests` | legs/failed |
| Goldens | engine `affb3e0eddf2a747`; export `0x87a86aeb5a008909` (24/48), `0x1e4528859f1d50fa` (24/44.1) | match Windows |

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

## 2. Behaviour under the full arrangement

| Row | Check | Expected |
|---|---|---|
| A1 | Play from bar 0 for TWO MINUTES continuously | No dropout, no click, no stall; the eight strips all sound; transport and playhead agree |
| A2 | Watch the chrome during the run | Voices never red; no `N DROP` on any lane; tempo/rate honest |
| A3 | Mix gestures mid-run | Level/pan/send/insert changes apply without a restart or a gap |
| A4 | Undo/redo discipline | One command per gesture; an undone mix change reverts exactly; the arrangement is untouched |
| A5 | Fold/unfold mid-run | One `display settle: window re-attached`, audio continuous, no `onCreate` |
| A6 | Lock/unlock mid-run | Playback continues (AD-25 service); position preserved |
| A7 | Save -> relaunch | Everything restores; alignment survives |

## 3. Measurements

| Measure | Method | Value |
|---|---|---|
| Touch-to-RT latency | the 60 s leg, three runs; report min/mean/max per run | |
| Dropout | A1's two-minute run + A2's counters | |
| Underruns | any `N DROP` readout during A1 | |
| Buffer grant (Fold7) | the audio-open line | |
| Buffer grant (Windows) | the same line on the test bed | |
| **Buffer-grant decision** | stated with both grants and the measured deltas | |

## 4. Export and the null test

1. Export the arrangement as **24-bit / 48 kHz** to a picked path (F101's flow).
2. Export the SAME project on Windows (test bed) at 24/48.
3. Compare: export-vs-live is exact by construction (`maxDiff == 0` pinned in the suite); the
   cross-device check is the whole-WAV FNV-1a against `0x87a86aeb5a008909` - if the projects
   differ from the golden scenario, compare the two WAVs' hashes against EACH OTHER and state
   which comparison was used.
4. Stems: export stems and confirm one `Stem N - <track>.wav` per track.
5. Record the hashes.

## 5. Residual closures carried into this run

| Residual | Rows |
|---|---|
| Microphone capture (CAP-3's success clause) | F25-F30: record, counters, input mode, truncation on background, trim/normalise mints, assign to pad (sample-accurate against the click), assign to track |
| Bluetooth sustained | F123: 10 minutes over the earbuds, no dropout |
| Cross-device container round trip (story 3 ledger) | Windows-saved project + index copied into the Fold7's app dir, opened there, relink report resolves |

## 6. Result and sign-off

| Item | Result |
|---|---|
| A1-A7 | |
| Latency (3 runs) | |
| Export hashes | |
| Null test | |
| Buffer-grant decision | |
| F25-F30 | |
| F123 sustained | |
| Story 3 cross-device round trip | |

**Open defects found during the run:** (one line each, id + observation)

**Sign-off:** ____________________  **Date:** ____________

---
id: SPEC-grid-controller
companions:
  - capability-scope.md
  - platform-targets.md
  - velocity-model.md
sources: []
---

> **Canonical contract.** This SPEC and the files in `companions:` are the complete, preservation-validated contract for what to build, test, and validate. Source documents listed in frontmatter are for traceability — consult them only if you need narrative rationale or prose color this contract intentionally omits.

# Grid Controller — Touch-Only Beatmaking Workstation

## Why

Producing music away from a studio currently means carrying a dedicated hardware instrument or a laptop. Neither is necessary: the phone in a pocket already carries enough compute to sample, sequence, arrange, mix, and export. This is a **vision to realize** for a single owner — a personal instrument that behaves like a standalone production workstation, bounded deliberately by what the Fold7 can do. It is built and validated on a Windows 11 desktop, then installed on the phone as an APK.

It is a standalone tool with no accounts and no store, which may be shared and distributed as source and/or binaries. Every dependency is permissively licensed. It is an independent implementation built from first principles. It deliberately avoids reproducing any commercial device's name, visual identity, control-surface design, or patented expressive-input techniques, and it bundles no third-party sample content.

## Capabilities

- **CAP-1**
  - **intent:** The owner can create, open, save, and autosave a project containing tracks, tempo, patterns, clips, arrangement, mixer state, and audio-asset references, resume exactly where they left off after the app is killed, keep and manage several named projects, and reset to a brand-new empty project at any time while keeping the sample library.
  - **success:** Killing the app mid-edit and relaunching restores the last autosave with no corrupt state; the same project opens on the other platform with identical track, clip, and mixer content, and audio assets relink without manual path editing; a confirmed reset (an explicit, non-undoable action) writes the fresh default project at once, clears the undo history, stops playback at bar 0 and clears engine-only state, and a relaunch opens the empty project while the sample library (samples, names, tags) is untouched; several named projects are listed and can be created, switched to (the outgoing project is autosaved first; a refused switch leaves the previous project open), renamed, duplicated and deleted (the open project cannot be deleted and a delete asks first); launch reopens the last used project, and the pre-existing single project migrates into the projects folder on first launch.
- **CAP-2**
  - **intent:** The owner can import WAV, AIFF, or MP3 audio from local storage, the OS share sheet, or a connected drive, audition it, tag it, and keep it in a searchable on-device library without altering the source file.
  - **success:** A 500-file library imports with metadata preserved; auditioning any sample starts within 200 ms of tap; imported files are byte-identical to source and fully usable offline.
- **CAP-3**
  - **intent:** The owner can record audio from the device's built-in microphone, trim it, normalise it, and assign the result to a pad or an audio track in one flow.
  - **success:** A 30-second take from the Fold7 microphone records without dropouts, trims to a loop, assigns to a pad, and plays back sample-accurately against the metronome.
- **CAP-4**
  - **intent:** The owner can play a 4×4 pad grid across 8 banks with independent multi-touch, always seeing whether each pad is assigned, playing, muted, or selected.
  - **success:** 16 simultaneous touches register as 16 distinct notes with no dropped or doubled triggers; continuous 16th notes at 180 BPM for 60 s produce no timing error beyond ±5 ms.
- **CAP-5**
  - **intent:** The owner can give a pattern deliberate dynamics without pressure-sensitive hardware, by choosing a soft, medium, or hard performance tier for incoming hits and then editing any step or note's velocity in a lane.
  - **success:** Three takes at soft, medium, and hard produce three measurably different captured velocities; a step edited to 127 in the lane is still 127 after save, reload, and export; changing the tier mid-pattern never alters notes already recorded.
- **CAP-6**
  - **intent:** The owner can build a drum kit where each pad holds up to four layered samples with per-layer level, pan, tuning, filter, envelope, velocity switching, choke groups, and mute groups.
  - **success:** A pad configured with velocity-switched layers plays the correct layer in each velocity band; a choke group cuts the previous voice within one audio buffer; every layer parameter round-trips through save and reload.
- **CAP-7**
  - **intent:** The owner can build a multisampled melodic instrument with key and velocity zones, per-zone tuning and loop points, and a shared filter and amp envelope, played polyphonically from the pad grid's note mode.
  - **success:** A three-zone instrument plays the correct sample across its mapped range with no audible seam at zone boundaries, sustains at the declared polyphony, and reloads with mappings intact.
- **CAP-8**
  - **intent:** The owner can program patterns on a 16-step grid per track with per-step velocity, probability, ratchet, and length (percent of one 16th, 0 = natural, capped at one maximum-length pass), plus swing and pattern length, and save one bank's pattern to a portable file and load it back into a bank.
  - **success:** Swing at 54% shifts odd 16ths by the expected amount measured against the click; a step at 50% probability triggers between 45% and 55% of the time across 1000 triggers; patterns shorter or longer than 16 steps loop correctly; a step's authored length survives save, reload, and export and is not clipped at the pattern-pass end; a saved pattern file holds one bank's step records with the pattern length and swing (not the tempo), pads map by pad number, a load replaces that bank's records and sets length and swing in one undoable command (a load that already matches the bank is reported and changes nothing), and undo restores the prior pattern exactly.
- **CAP-9**
  - **intent:** The owner can record pad performance in real time with count-in, metronome, note repeat, and adjustable quantise strength applied after the take, capturing each note's held length as well as its start.
  - **success:** A take recorded at 90 BPM and quantised at 50% moves each note halfway to the nearest grid line, and undo restores the original timing exactly; a held note commits its measured hold as its step length in the same one undoable command, a press with no release (after Stop or disarm) commits natural length, and previously saved projects keep their playback unchanged.
- **CAP-10**
  - **intent:** The owner can launch and stop clips per track in a session grid, set follow actions, and capture a live performance into a linear arrangement, and can navigate the transport back to any bar.
  - **success:** Launching clips across 8 tracks stays in sync within one audio buffer; a 3-minute live capture reproduces every launch and stop at the correct bar position on playback; Stop preserves the playhead, a Stop tap while already stopped returns to bar 0, and tapping the arrangement ruler locates to that bar — each with no document change and no undo entry.
- **CAP-11**
  - **intent:** The owner can record or import audio onto stereo tracks on a timeline, then trim, fade, move, and loop regions against the grid.
  - **success:** 8 stereo audio tracks of 2-minute regions play back with no dropouts on Fold7; a region moved by one bar remains sample-aligned to the grid after save and reload.
- **CAP-12**
  - **intent:** The owner can set level, pan, and sends per track, route to a master bus, and insert built-in effects on tracks and master.
  - **success:** Four inserts per track plus two master inserts run within the voice and latency budget; a send-to-return reverb tail survives muting its source track; mixer state round-trips exactly.
- **CAP-13**
  - **intent:** The owner can export the arrangement or individual stems as 16- or 24-bit WAV at 44.1 or 48 kHz to a chosen location.
  - **success:** An exported mix is sample-accurate to in-app playback, nulls against the other platform's export of the same project to within ±1 LSB at 24-bit, and opens in a third-party editor at the declared format.
- **CAP-14**
  - **intent:** The owner can use the full workflow on the Fold7 cover screen and gain a denser pad, sequencer, and mixer layout when unfolding, with playback uninterrupted across the transition.
  - **success:** Unfolding mid-playback causes no audio dropout and no lost transport state; every v1 capability is reachable on the 6.5" cover screen without horizontal scrolling.
- **CAP-15**
  - **intent:** The owner can play a project or exported mix over a connected Bluetooth device when private listening matters more than timing, with the app making clear that performance and recording are unavailable in that mode.
  - **success:** A 10-minute mix plays over Bluetooth with no dropout; a persistent unreliable-timing indicator is visible for the whole session; pad recording and microphone recording are disabled while Bluetooth is the active output; switching to speakers or USB-C restores both without restarting playback.
- **CAP-16**
  - **status:** POST-V1, SHIPPED (story 20, done 2026-12-10). It shipped after v1 and remains outside the v1 success signal; it does not alter any CAP-1 through CAP-15 text.
  - **intent:** The owner can start a pattern in one tap by applying a genre or subgenre step preset to the selected bank in the Steps pane, writing a deterministic one-bar skeleton, the genre's time feel, and its native tempo as a single undoable command.
  - **presets:** Drum & Bass - Liquid, Jungle, Neurofunk, Roller, Techstep, Halftime; House - Deep, Tech, Chicago; Hardstyle - Euphoric, Rawstyle, Hardcore, Gabba (13 total).
  - **behaviour:** A preset targets the selected bank only, replacing all of that bank's pattern records (drum and note-keyed alike, so the bank's per-step LEN and offsets become exactly the preset), and maps its roles (kick, snare, clap, closed hat, open hat, perc, bass) to pads from the assigned sample names, case-insensitive with specific aliases before generic; the bank name identifies the kit, not the roles. Other banks, clips, programs, mixer state and audio regions are untouched. Unmatched roles are silent and named, and a bank whose samples match no role is refused naming the missing roles. A preset may set the pattern length and the native tempo in the same command, with no container version bump because pattern, swing, and tempo are existing doc state. It uses accent/ghost velocity pairs, House swing at 52-56, Drum & Bass ghost snares, a mapped Bass role for the Hardstyle offbeat bass, and probability 100 with ratchet 1 except the Hardstyle snare roll. Applying a preset over an existing pattern requires a danger-token overwrite confirmation only when the preset would change the selected bank's length, swing, tempo or records; a preset that already matches the bank's state is reported as already matching, with no prompt, no command and no history entry.
  - **success:** Applying any of the 13 presets to a bank whose assigned sample names resolve its roles writes one undoable command, and undo restores the prior pattern, swing, and tempo exactly; a bank with no role match is refused naming the missing roles; unmatched roles stay silent and are named; a second application of the same preset is reported as already matching with no prompt, no command and no history entry, and an application that would change the bank requires the overwrite confirmation.

## Constraints

- The Fold7 sets the capability ceiling. Windows 11 is a development and test bed held to the same ceiling — no higher voice count, sample rate, or feature tier.
- Standalone and touch-only by design: the app never connects to, enumerates, or depends on external controllers, MIDI hardware, or sync sources. Internal clock only — a permanent exclusion, not a v1 deferral.
- The Fold7 has no S Pen support, so velocity and expression must be authored or inferred from touch geometry — never assumed from pen pressure.
- The real-time audio thread must not allocate, lock, or block; all cross-thread communication is lock-free.
- Audio I/O requests 128-256 frame buffers; the app keeps requesting 256 frames and never silently clamps a device grant, reporting the grant with its numbers. The shipped grants are accepted: 3840 frames (80 ms, Windows test bed) and 1536 frames (32 ms, Fold7) in exclusive mode; a buffer boundary is 32 ms / 80 ms of transport and document command latency by design. The enforced, measured timing clause is the ±5 ms touch-to-real-time input envelope (CAP-4); round-trip output latency is not measured, and the former 10 ms / 20 ms round-trip targets and 15 ms / 25 ms worst cases are retired as acceptance numbers.
- Bluetooth output is playback-only and excluded from the latency budget; while it is the active output, live performance input and microphone recording are disabled with a visible reason.
- Internal DSP is 32-bit float. Project sample rates are 44.1 and 48 kHz only; 96 kHz is out of scope.
- Voice budget is 64 stereo voices at 48 kHz on both test bed and device, measured with a default kit and two inserts per track.
- Fold7 must sustain 30 minutes of continuous playback at 50% of its voice budget with no dropout, so long-running background analysis cannot be assumed.
- One shared DSP and sequencer core serves both the test bed and the device; platform-specific code is limited to audio I/O, file access, lifecycle, and UI shell.
- The project container is structurally identical between test bed and device, with no platform-proprietary fields and no absolute paths.
- Core beatmaking works fully offline: no account, network call, or cloud service is required to create, save, and export.
- Fold7 storage is app-scoped with SAF for import; there is no card slot and no 3.5 mm jack.
- Android must survive audio focus loss, phone calls, notifications, screen-off, and fold/unfold without losing transport state.
- Independent implementation only: no third-party product names, trademarks, trade dress, control-surface designs, or bundled sample content, and no use of patented expressive-pad input techniques.
- Touch targets are ≥ 44 dp, and the pad grid stays playable with 16 simultaneous touches on an 8" screen; a dense hardware-style button array is not a design target.
- Every dependency must permit free sharing: MIT, BSD, zlib, Apache-2.0 or public domain only. AGPL/GPL dependencies are not allowed; the former AGPL UI toolkit was removed and the project licence is MIT.

## Non-goals

- CV/gate, analogue audio I/O, DIN MIDI, drive bays, internal battery management, and built-in studio monitors.
- USB audio-interface mode, external audio interfaces, or USB audio input; sampling uses the built-in microphone and file import only.
- VST3, AU, or third-party plugin hosting and scanning.
- Stem separation and AI source separation.
- DAW project interchange in any proprietary session format.
- Any MIDI I/O, external controller connection, MIDI clock sync, network sync protocols, and MPE — permanently, not only in v1.
- 96 kHz sessions, surround, video sync, and 32-bit float export.
- Cloud sync, collaboration, accounts, and a content marketplace.
- Simultaneous split output (speakers plus a Bluetooth cue), Bluetooth for live performance or recording monitoring, and Bluetooth LE Audio or Auracast.
- macOS, iOS, Linux, and Android devices other than the Fold7 as supported targets.
- Windows 11 as a supported product target: it serves as the development and test bed; the shared source and its builds may be shared, but it is not a target.

## Success signal

- The owner builds the app on Windows 11, installs the APK on the Fold7, and on the phone alone takes a project from empty to an 8-track, two-minute arrangement — drums, bass, chords, and a recorded vocal chop — then exports a 24-bit WAV that nulls to within ±1 LSB against the same project exported on the test bed, with no audio dropout across the session.

## Assumptions

- "Grid Controller" is a provisional name taken from the workspace directory; no branding decision has been made.
- Single owner, personal use; sharing is allowed (source and/or binaries). No accounts, no store.
- Windows 11 x64 is a development and test environment only; the deliverable is an Android APK for the Fold7. ARM64 native is not required.
- The target device is the 12 GB / 512 GB Fold7; 16 GB-only features are not assumed.
- The Fold7 is the only Android device that must pass acceptance; other Android hardware is best-effort.
- 48 kHz is the default project rate, with 44.1 kHz supported for imported content.
- "Beatmaking core" means exactly the capabilities listed above; anything absent is deferred.

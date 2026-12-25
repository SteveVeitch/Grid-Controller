# Capability Scope

The Fold7 sets the ceiling. Every limit below is what the phone can hold with headroom, and the Windows 11 test bed is held to the same limits so that what passes there predicts what runs on the device.

**Status key:** **In** — built to the stated target. **In, limited** — built, but bounded by Fold7 compute or by the absence of pressure-sensitive input. **Substituted** — achieved through a different interaction model. **Deferred** — intended, not in v1. **Out** — not achievable or not wanted on these platforms.

| Area | v1 target | Status |
|---|---|---|
| Audio engine | 32-bit float DSP, 44.1 / 48 kHz, 128–256 frame buffer request (app requests 256; device grants 3840 Windows / 1536 Fold7 accepted; ±5 ms touch-to-RT input measured, round-trip unmeasured) | In |
| Polyphony | 64 stereo voices at 48 kHz, 32 per program | In, limited |
| Drum program | 4 layers per pad, 8 banks × 16 pads, choke and mute groups | In |
| Melodic instrument | Multisample key and velocity zones, loop points, shared filter and amp envelope | In |
| Pad surface | 4×4 touch grid, 8 banks, 16-point multitouch | Substituted |
| Velocity | Three performance tiers at capture, plus a per-step and per-note lane editor | Substituted |
| Contact-area velocity heuristic | Unproven sensor behaviour; measure on device before designing | Deferred |
| Accelerometer tap-impulse velocity | Experimental; false-trigger and latency risk | Deferred |
| Repeated-tap velocity cycling | Experimental capture shortcut | Deferred |
| Step sequencer | 16 steps with velocity, probability, ratchet, step length, swing, variable pattern length | In |
| Real-time record | Count-in, metronome, note repeat, quantise with adjustable strength, recorded held lengths, undo | In |
| Clip launching | Per-track clip launch, follow actions, live capture to arrangement | In |
| Arrangement | Linear song view built from captured and placed clips; bar-ruler locate and stop-to-bar-0 rewind | In |
| Audio tracks | 8 stereo, trim, fade, loop, grid-aligned | In, limited |
| Mixer | Level, pan, 4 sends, 4 inserts per track, 2 master inserts | In |
| Built-in effects | Filter, EQ, compressor, delay, reverb, saturation | In |
| Sampling | Built-in microphone, file import, trim, normalise | In |
| Export | 16/24-bit WAV at 44.1 / 48 kHz, mix and stems | In |
| Dual-screen layout | Full workflow on 6.5" cover, denser layout on 8.0" inner, uninterrupted across fold | In |
| Undo / redo | Multi-level, across edit and mixer operations | In |
| Project recovery | Autosave plus crash recovery | In |
| Projects | Several named projects: create, switch (outgoing autosaved), rename, duplicate, delete; launch reopens the last | In |
| Project reset | Confirmed start-from-scratch reset: fresh empty project, history cleared, sample library kept | In |
| FFT time-stretch | Repitch only | Deferred |
| Stem separation | None | Deferred |
| Plugin hosting | None — built-in instruments and effects only | Deferred |
| DAW project interchange | WAV and stem export only | Deferred |
| Pattern starting points (CAP-16) | One-tap genre/subgenre step presets: 13 one-bar skeletons by family and subgenre | In (shipped post-v1) |
| Pattern file | One bank's step records, pattern length and swing saved and loaded as a portable JSON file (.gcpat); no tempo; pads by pad number | In (shipped post-v1) |
| External controllers, MIDI I/O, sync | None; internal clock only, permanently | Out |
| Multi-channel audio interface role | None | Out |
| CV/gate, DIN MIDI, analogue I/O | None | Out |
| 96 kHz, surround, video sync | None | Out |
| Cloud, accounts, marketplace | None — offline only | Out |
| Bluetooth output | Playback review only: sole output, timing warning, performance and mic recording disabled | In, limited |
| Split output (speakers plus Bluetooth cue) | None | Out |
| Distribution to other users | Permitted: source and/or binaries may be shared; no store, no accounts | In |

## Post-v1 (shipped)

**CAP-16 - Pattern starting points.** Shipped post-v1 in story 20 (done 2026-12-10; owner legs F139-F145 all P). One-tap step presets for the Steps pane: 13 deterministic one-bar skeletons across Drum & Bass (Liquid, Jungle, Neurofunk, Roller, Techstep, Halftime), House (Deep, Tech, Chicago), and Hardstyle (Euphoric, Rawstyle, Hardcore, Gabba). A preset writes the skeleton, the genre time feel, and the native tempo into the selected bank as one undoable command, replacing all of that bank's pattern records (drum and note-keyed alike), mapping roles from the assigned sample names and naming every unmatched role. The overwrite confirmation is asked only when the preset would change the bank; an already-matching preset is reported with no prompt, no command and no history entry. CAP-16 shipped in story 20 and stays outside the v1 success signal. Exclusions: no tempo or genre library beyond these 13 presets, no auto-arrangement, no melodic-zone presets, and no third-party sample or pattern content.

**Pattern file (story 38-39, shipped post-v1).** A saved pattern is one bank's step records plus the pattern length and swing, stored as a portable UTF-8 JSON file (`.gcpat`, 256 KiB cap) that holds no tempo and maps steps by pad number. Loading it replaces the selected bank's records (drum and note-keyed alike) and sets length and swing in one undoable command, refused whole over the 512-record budget; the overwrite confirmation follows the preset rule (no prompt when the bank already matches). Files live in an app-scoped patterns folder and can be exported and imported through the platform pickers. CAP-16's exclusions are unchanged.

## What the ceiling costs

Three limits shape the whole design and are not negotiable without changing devices.

**Polyphony.** 64 stereo voices with two inserts per track is the realistic sustained figure on the Fold7 once thermal headroom is reserved. Windows could carry more; it is held to the same limit so that test results predict device behaviour.

**Velocity.** The Fold7 has no S Pen support, and capacitive pressure readings are unreliable. Velocity therefore moves from *captured* to *authored* — the largest single departure from a hardware instrument, and the reason CAP-5 exists as its own capability. Resolved as a three-tier selector at capture plus a lane editor afterwards; see `velocity-model.md`.

**Tactile response.** Glass has no travel and no strike position. The grid reproduces the layout and the bank model, not the feel. Touch latency and multi-touch count are the properties that survive, which is why CAP-4 is graded on dropped triggers and timing error rather than feel.

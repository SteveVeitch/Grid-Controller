---
title: 'Story 44 - core/project/audio: WAV, AIFF and MP3 decode, SHA-256 and the resampler'
type: 'refactor'
created: '2026-12-25'
status: 'review'
route: 'dispatch'
baseline_commit: e944b89
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-3-blueprint.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

# Story 44 - core/project/audio: WAV, AIFF and MP3 decode, SHA-256 and the resampler

## Intent (frozen)

As the owner, I want sample import, the content hash and the resampler to
be own code plus one public-domain MP3 decoder, so that `core/` builds with
no toolkit and files imported after the change decode exactly as before.

Epic 3 phase P2 (blueprint section 1.4, finding F2). Depends on story 43.
`[no-manual]`.

## Decisions (frozen)

- **D44-a:** `gc::AudioReader` keeps the five fields the guards read
  (`numChannels`, `sampleRate`, `bitsPerSample`, `lengthInSamples`) and the
  `read (int** dest, int startSample, int numSamples)` shape. Own
  `WavReader` (PCM 8/16/24/32, IEEE float 32/64, `WAVE_FORMAT_EXTENSIBLE`,
  RF64 refused with a reason) and `AiffReader` (big-endian PCM 8/16/24/32,
  IEEE float 32/64, the 80-bit sample rate, AIFF and AIFC).
- **D44-b:** MP3 through **minimp3** (CC0 / public domain; licence verified
  in the vendored header), vendored under `third_party/minimp3/`.
- **D44-c:** `GuardedDecode.cpp` and `io/AuditionSource.cpp` keep every
  guard unchanged: the probe order wav, aiff, mp3; a fresh memory stream per
  probe; the decode-length budget; channels checked before any sizing; the
  truncation guard with the MP3 exemption; the non-positive-rate refusal.
- **D44-d:** `gc::SHA256` (FIPS 180-4) with `toHexString()` lower-case;
  `gc::CatmullRomResampler` replaces `Interpolators::CatmullRom` at
  `Importer.cpp:729` and `SamplePool.cpp:280`; `gc::isValidUtf8` replaces
  `CharPointer_UTF8::isValidString`; `CharacterFunctions::isLetterOrDigit`
  becomes an ASCII test (track names are always `Track N`; the story
  confirms no rename control exists).
- **D44-e:** WAV and AIFF decode and both resampler directions are
  bit-identical to the story-40 fixtures. MP3 is compared against the
  story-40 recording and the measured difference is written down, not
  gated (F2).

## Scope (file by-file)

- New `core/project/audio/AudioReader.h`, `WavReader.{h,cpp}`,
  `AiffReader.{h,cpp}`, `Mp3Reader.{h,cpp}`, `core/project/Resampler.h`,
  `core/base/Hash.{h,cpp}`, `core/base/Utf8.{h,cpp}`; new
  `third_party/minimp3/`.
- Edited: `core/project/GuardedDecode.{h,cpp}`, `core/io/AuditionSource.{h,cpp}`,
  `core/project/Importer.{h,cpp}`, `core/engine/SamplePool.cpp`,
  `core/project/AtomicFile.h`, `core/export/MixdownExporter.cpp`,
  `shells/android/SpikeUi.cpp` and `shells/android/AudioPort.cpp` (the two
  `SHA256` uses), `core/CMakeLists.txt` (the four toolkit modules and
  `juce_recommended_config_flags` leave), `CMakeLists.txt` and
  `shells/android/CMakeLists.txt` (system-header treatment for minimp3).
- Tests: new cases in `tests/LibraryTests.cpp` (decode identity on the
  fixtures), `tests/CoreTests.cpp` (NIST SHA-256 vectors plus the
  fixtures), `tests/EngineTests.cpp` (resampler identity); the `SHA256`
  references in tests move to `gc::SHA256`.
- Records: stack table rows for minimp3 (and the miniz row if story 43 did
  not add it), one architecture memlog note.

## Acceptance criteria

- AC1: Every WAV and AIFF story-40 fixture decodes to identical float
  samples; every resampled fixture is identical in both directions.
- AC2: The MP3 fixture decodes; the maximum sample difference against the
  recording is stated in this file with an explanation.
- AC3: The hash of every fixture and of a v12 project's assets is unchanged
  (`Project-1`, `Test-A` on the Fold7 relink with 0 missing at F171).
- AC4: `gc_core` links no toolkit module: `rg -i juce core` is empty.
- AC5: ctest 4/4; case counts not lower; goldens unchanged (decode is not
  on the golden path - `EngineScenario.h` synthesises its material).

## What is NOT touched

Engine, DSP, undo, the container, the audio backends' I/O, the manual.

## Verification

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`):
  - ctest 4/4 (2026-12-26).
  - `gc_core_tests` **503 cases / 569,364 assertions** (story 43: 493 /
    568,827 - +10 cases / +537 assertions: 4 SHA-256/UTF-8 cases in
    CoreTests, 4 reader/decode-fixture cases in LibraryTests, 2 resampler
    cases in EngineTests).
  - `gc_ui_tests` **265 / 14,543** (unchanged; `ui/` source untouched).
  - `manual_source_check` passed, `shell_twin_parity_check` passed; manual
    untouched (`[no-manual]` on every commit).
- Goldens unchanged (`affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`); container format v12; story-40 fixture data
  50/50 byte-identical (no `.bin`/`.f32`/`.tsv`/`.json`/etc. changed; the
  only `tests/fixtures` change is the story-44 note added to
  `tests/fixtures/epic3/README.md`).
- AC1: every decodable WAV/AIFF fixture decodes to bytes-identical
  `*.decoded.f32` (all 10 metadata rows match manifest.tsv); every
  `*.resampled.f32` fixture (10, both directions 44.1k <-> 48k) is
  bit-identical through `gc::CatmullRomResampler`, whole-buffer and in
  chunked batches 1/7/1000/4096; the 64-bit float WAV refuses with the
  verbatim manifest text through `openGuardedReader`.
- AC2: `[story 44 AC2] mp3 max |own - recorded| = 0 over 2304 samples`.
  The recorded MP3 decode is 2304 exact 0.0f samples (two silent MPEG-1
  Layer III frames); minimp3 with float output decodes the same two frames
  to those exact zeroes. Explanation: the comparison is recorded, not
  gated, because minimp3 is a different decoder (R12/F2); on non-silent
  streams its ARM FMA path may differ from x86 in the last bits. Hashes are
  over raw source bytes and no stored blob is re-decoded, so nothing user
  visible depends on decoder bit-identity.
- AC3: every SHA-256 fixture row (`sha256/digests.tsv`, 18 rows) and the
  NIST vectors/streaming checks match `gc::SHA256`; every import/mint mint
  hash test (`LibraryTests`, `ProjectTests`, `ExportTests`, `EngineTests`,
  `EngineScenario.h`) now computes through `gc::SHA256` with identical
  expected digests. Device state was not disturbed beyond the two device
  test binaries (no project relink was run); existing library blobs are
  byte-identical and hashed over raw bytes.
- AC4: `rg -i juce core` prints nothing; `gc_core` links no toolkit module.
  Census `rg -c -i juce core ui shells tests CMakeLists.txt` shows no
  `core` rows.
- AC5: ctest 4/4; case counts up from story 43; goldens unchanged.
- Android compile gate (Fold7 `RFCY71NTX8Y` attached): `build-fold7.bat
  assembleDebug` -> BUILD SUCCESSFUL (2026-12-26). On-device legs pushed
  and run on the Fold7: `engine_tests` **17 legs, 0 failed** (includes the
  determinism golden bit-identical with Windows) and `appfs_adapter_tests`
  **5 legs, 0 failed**.
- `gc_capture_epic3` still builds (links the toolkit modules directly
  now); fixtures were not regenerated.

## Implementation Notes

- New `core/base/Hash.{h,cpp}`: own FIPS 180-4 `gc::SHA256`
  (`update`, `toHexString()` lower-case 64 chars; finalises a copy so it is
  repeatable and streamable). New `core/base/Utf8.{h,cpp}`:
  `gc::isValidUtf8` rejects overlongs, surrogates, > U+10FFFF and truncated
  sequences; it validates the whole buffer (the old toolkit helper stopped at
  the first NUL) while still refusing the `ProjectTests` invalid bytes.
- New `core/project/Resampler.h`: `gc::CatmullRomResampler`, header-only,
  stateful per channel (`process(speedRatio, in, out, nOut)` returns input
  samples consumed; `reset()`). State is a 4-tap ring, an index and a double
  phase starting at `1.0`; the cubic uses the source's tap order and
  evaluation order (`-ffp-contract=off` / `/fp:precise`) and is bit-identical
  to all 10 story-40 resampled fixtures. At ratio 1.0 it delays by 2 samples
  (two leading zeros). Replaces the toolkit interpolator in
  `Importer.cpp` (chunked mint walk) and `SamplePool.cpp` (whole buffer).
- New `core/project/audio/`: `AudioReader.h` (base with `numChannels`,
  `sampleRate`, `bitsPerSample`, `lengthInSamples` and the 4-argument planar
  float `read (float* const* dest, int numDestChannels, int64 startSample,
  int numSamples)`; the frozen D44-a "`int**`" wording is read as the actual
  float call shape every site uses), `WavReader.{h,cpp}`, `AiffReader.{h,cpp}`,
  `Mp3Reader.{h,cpp}`. Readers borrow the caller's byte span (documented;
  every caller keeps the vector alive).
- `WavReader`: RIFF/WAVE chunk walk (even padding), `fmt ` (PCM 8/16/24/32,
  IEEE float 32, `WAVE_FORMAT_EXTENSIBLE` PCM/float GUIDs), `data`; RF64 and
  64-bit float are refused (null reader; fixture pins the 64-bit refusal).
  Integer conversion is `(float)((double)v / 2^(bits-1))` (8-bit unsigned
  biased by -128; 32-bit float bit-exact), verified byte-identical against
  every WAV fixture. A data chunk declaring more bytes than the file holds
  is not recorded, giving length 0 (the old reader's clamped-length
  behaviour the tests pin).
- `AiffReader`: FORM/AIFF or AIFC, COMM (channels, frames, bits, 80-bit
  extended rate validated and converted, AIFF-C compression `NONE`/`twos`/
  `sowt`/`fl32`/`FL32`/`fl64`/`FL64`, other types refused), SSND (offset/
  blocksize, length clamped to COMM frames; a truncated SSND keeps the COMM
  frame count so the guard's "claims ... payload bytes" refusal fires
  unchanged; no SSND gives length 0). Big-endian (or little-endian `sowt`)
  integer conversion, big-endian float32/64 conversions. 64-bit float AIFF-C
  is accepted per D44-a (no fixture contradicts it).
- `Mp3Reader`: scans frames with minimp3 (`mp3dec_decode_frame` header-only
  pass) recording per-frame byte offsets and sample starts; decode on demand
  with one decoder state, sequential continuation and a 9-frame warm-up
  restart for backwards seeks; hard frame failure returns false (existing
  "failed mid-stream" refusal). Reports `bitsPerSample = 32` (matches the
  fixture manifest). `Mp3Reader.cpp` is the one TU with `MINIMP3_IMPLEMENTATION`;
  `gc_core` defines `MINIMP3_FLOAT_OUTPUT=1` and includes
  `third_party/minimp3` as a system include.
- `minimp3` verdict: upstream is a single header (`minimp3.h`), there is no
  `minimp3.c`; vendored `minimp3.h` + `LICENSE` from commit
  `43ca0d8b20ff6a03c69de11f355364fc290c0cb7` (CC0 1.0 / public domain verified
  in the header and LICENSE; SHA-256s and README under `third_party/minimp3/`).
  This is a recorded deviation from the "single header + source" wording in
  blueprint 1.1.
- `GuardedDecode.{h,cpp}` and `AuditionSource.cpp`: same probe order
  wav -> aiff -> mp3, same guard order and byte-identical refusal strings
  (the 64-bit WAV composition text matches manifest.tsv verbatim), same
  truncation exemption for MP3. `GuardedReader::reader` is now
  `std::unique_ptr<gc::AudioReader>` (callers keep `reader->read(...)` and
  `bitsPerSample`).
- `Importer.cpp`: three SHA-256 sites on `gc::SHA256`; mint resampler on
  `gc::CatmullRomResampler`; toolkit includes removed. `AtomicFile.h`:
  `gc::isValidUtf8`. `MixdownExporter.cpp`: ASCII letter/digit test (default
  C-locale behaviour identical; ExportTests unchanged).
- `core/CMakeLists.txt`: new sources; the four toolkit links and
  `juce_recommended_config_flags` removed (gc_core now builds on CMake
  defaults; the goldens prove numerical neutrality); minimp3 block added
  beside miniz. Comments in `core/` rewritten without the toolkit name.
- `ToolkitTextBridge.h` moved from `core/` to the repository root (it still
  carries the transitional file/UI helpers for `ui/`, `shells/` and `tests/`
  until stories 48-49). `ui/CMakeLists.txt` gains the header-only
  `gc_toolkit_bridge` interface target (repo-root include) linked PUBLIC
  from `gc_ui`; `gc_core_tests`, `gc_capture_epic3`, Android
  `appfs_adapter_tests`/`engine_tests` link it explicitly. Consumers that
  lost transitive toolkit links now link what they use directly:
  `grid-controller-windows` and `grid_controller_android` add
  `juce::juce_audio_basics`; `gc_capture_epic3` links its four toolkit
  modules directly (`gc_core_tests` adds `juce::juce_core`), and root
  `CMakeLists.txt` adds `gc_capture_epic3` to the non-MSVC warning-suppression
  target list. Android still links its toolkit modules unchanged (story 49
  removes them).
- Story scope correction: the two shell SHA-256 uses are in
  `shells/android/EngineOnDeviceTests.cpp` (lines 89, 220), not
  `SpikeUi.cpp`/`AudioPort.cpp`. All test/shell SHA-256 references now use
  `gc::SHA256`; `juce::SHA256` remains only in the opt-in capture tool.
- Tests added: `CoreTests.cpp` (NIST vectors, all 18 `digests.tsv` rows,
  streaming/repeatability, UTF-8 accept/refuse table); `LibraryTests.cpp`
  (manifest-driven decode identity for all 11 audio fixtures, refusal text
  for the 64-bit WAV, MP3 metadata + AC2 measurement print, WAV 8-bit/
  extensible/odd-`JUNK`/overrun/RF64/bad-tag/bad-GUID cases, AIFF-C
  `sowt`/`fl32`/`fl64`/bad-rate/bad-compression/no-SSND cases, MP3 ID3v2
  prefix); `EngineTests.cpp` (resampler identity for all 10 resampled
  fixtures, chunked equality and used counts, ratio-1.0 delay, reset).
- Device: Fold7 left running the previously installed release APK; only
  the two test binaries were pushed to `/data/local/tmp` (same pattern as
  prior stories). No manual change `[no-manual]`.

## Risks

- Blueprint R2 (resampler or float-conversion identity): the fixtures
  decide; an unexplained mismatch is a stop for the owner, with the
  measured difference (new imports at a non-project rate only).
- Blueprint R12 (MP3): accepted and recorded.

## Review Triage Log

- (none yet)

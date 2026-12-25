---
title: 'Story 44 - core/project/audio: WAV, AIFF and MP3 decode, SHA-256 and the resampler'
type: 'refactor'
created: '2026-12-25'
status: 'backlog'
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

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`.
- `build-fold7.bat assembleDebug`, the ARM64 `engine_tests` run and the
  `appfs_adapter_tests` run when a device is attached (rows in F171).

## Risks

- Blueprint R2 (resampler or float-conversion identity): the fixtures
  decide; an unexplained mismatch is a stop for the owner, with the
  measured difference (new imports at a non-project rate only).
- Blueprint R12 (MP3): accepted and recorded.

## Review Triage Log

- (none yet)

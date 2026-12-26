# Run: Story 44 - core/project/audio decode, SHA-256 and resampler — 2026-12-26

## Summary
Implemented story 44 of Epic 3 end-to-end: own WAV/AIFF/MP3 readers (MP3 through
vendored minimp3, CC0), own FIPS 180-4 `gc::SHA256`, strict `gc::isValidUtf8` and
the own 4-tap `gc::CatmullRomResampler`. `gc_core` now links no toolkit module
(`rg -i juce core` is empty) and all story-40 decode/resample/SHA-256 fixtures
reproduce bit-identically (MP3 max difference 0 over 2304 samples). Gate is green
on Windows and Android; on-device ARM64 `engine_tests` (17/0) and
`appfs_adapter_tests` (5/0) pass. Story is in `review` (three-lens gate still owed).

## Agents

### 🔧 build primary session
**Tools used:** read, format, edit, shell, subagent (4×), skill (write-run-logs)
**Files created:** `third_party/minimp3/{minimp3.h,LICENSE,README.md}`,
`core/base/Hash.{h,cpp}`, `core/base/Utf8.{h,cpp}`, `core/project/Resampler.h`,
`core/project/audio/{AudioReader.h,WavReader.h,WavReader.cpp,AiffReader.h,AiffReader.cpp,Mp3Reader.h,Mp3Reader.cpp}`
**Files changed:** `ToolkitTextBridge.h` (moved from `core/` to repo root),
`core/CMakeLists.txt`, `CMakeLists.txt`, `ui/CMakeLists.txt`,
`shells/windows/CMakeLists.txt`, `shells/android/CMakeLists.txt`,
`tests/CMakeLists.txt`, `core/project/GuardedDecode.{h,cpp}`,
`core/io/AuditionSource.cpp`, `core/project/Importer.{h,cpp}`,
`core/project/AtomicFile.h`, `core/export/MixdownExporter.cpp`,
`core/io/InputLatency.h`, `core/engine/SamplePool.{h,cpp}`,
`shells/android/EngineOnDeviceTests.cpp`, `tests/CoreTests.cpp`,
`tests/LibraryTests.cpp`, `tests/EngineTests.cpp`, `tests/EngineScenario.h`,
`tests/ExportTests.cpp`, `tests/fixtures/epic3/README.md`, story file,
sprint-status, stack table, architecture memlog, deferred-work, HANDOFF.
**Commands run:** `build-windows.bat test` (×4 incl. after fixes), `build-fold7.bat assembleDebug`
(×2), `gc_core_tests`/`gc_ui_tests` direct runs, `adb push` + device legs,
`uv run _bmad/scripts/memlog.py append`, git commits.

#### Actions
- PLAN subagent produced a file-by-file blueprint with behavioural specs for
  WAV/AIFF conversion, Catmull-Rom math, minimp3 loop, SHA-256/UTF-8 and CMake.
- Verified WAV/AIFF float-conversion formulas against fixtures with a scratch
  Python check before writing C++.
- Commit 1: vendored minimp3 header-only (commit `43ca0d8b...`, CC0) with
  LICENSE, README and SHA-256s; stack table row updated.
- Commit 2: `gc::SHA256` + `gc::isValidUtf8` and CoreTests cases.
- Commit 3: own `AudioReader`/`WavReader`/`AiffReader`/`Mp3Reader` +
  `CatmullRomResampler`; manifest-driven decode/resample fixture tests and
  synthetic reader edge cases.
- Commit 4: core switch-over (`GuardedDecode`, `AuditionSource`, `Importer`,
  `SamplePool`, `AtomicFile`, `MixdownExporter`), `ToolkitTextBridge.h` moved
  to repo root with `gc_toolkit_bridge` interface include, consumer CMake
  links updated, SHA-256 migration in tests/shell; `gc_core` toolkit-free.
- Fixed NDK clang error (`[[nodiscard]]` on a void helper in `Hash.h`).
- Ran Android compile gate and pushed/ran ARM64 `engine_tests` +
  `appfs_adapter_tests` on Fold7 `RFCY71NTX8Y`.
- Commit 5: story Implementation Notes/Verification, stack row, memlog,
  deferred-work, sprint-status, fixtures README note, HANDOFF.

#### Narrative
Built the own replacements from the story-40 fixtures and the behavioural specs,
keeping every existing guard/refusal string and fixture byte-identical. The only
non-obvious deviations (WAV 64-bit float refusal vs AIFF `fl64`, RF64 generic
refusal, minimp3 header-only, bridge relocation) are recorded in the story file
and `deferred-work.md`. The Android build caught one clang-only warning that was
fixed and re-verified.

### 📋 plan (subagent, `opencode-go/glm-5.4#high`)
**Tools used:** read, glob, grep, shell (inspect JUCE pinned tree for behaviour only)
**Files changed:** none (plan returned as text)

#### Actions
- Read story 44, Epic 3 blueprint, HANDOFF and current code.
- Emulated the resampler and WAV/AIFF conversion against the fixtures to pin
  exact algorithms and formulas.
- Produced the exact file-by-file blueprint, test plan, commit sequencing,
  stop conditions and interpretations (float `read` shape, WAV 64-bit refusal,
  minimp3 header-only, actual shell SHA-256 sites, bridge relocation).

#### Narrative
Planned the complete story while verifying the numerical formulas against the
committed fixtures bit-for-bit, avoiding implementation guesswork.

### 🧪 bmad-test (subagent, `opencode-go/hy4-flash`)
**Tools used:** read, grep, shell
**Files changed:** none (verification only; no new tests needed)

#### Actions
- Audited the 10 new story-44 test cases against AC1-AC5.
- Re-ran `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` and direct
  binary counts; confirmed ctest 4/4, core 503/569,364, UI 265/14,543, goldens,
  `manual_source_check`, `shell_twin_parity_check`, `rg -i juce core` empty.
- Flagged that `tests/fixtures/epic3/README.md` is the only fixture-tree diff
  (doc note, not data), which was corrected in the story Verification wording.

#### Narrative
Confirmed the test additions are genuine and no assertion was weakened; the MP3
difference print is deliberately non-gating per D44-e/R12.

### ✅ bmad-qa (subagent, `opencode-go/glm-5.3-flash`)
**Tools used:** read, grep, shell, git
**Files changed:** `_bmad-output/HANDOFF.md` (QA record)

#### Actions
- Verified AC1-AC5 against `git diff 9c9c6cd..HEAD`, re-ran the Windows gate,
  checked manual untouched and `[no-manual]` on all commits.
- Confirmed fixture data unchanged and minimp3 SHA-256/licence match.
- Appended the Story 44 QA record to HANDOFF and committed `2a5bae1`.

#### Narrative
All five ACs PASS; no blocking defect. Noted AC3's device relink (F171) belongs
to story 50 and is disclosed in the story; the three-lens review gate remains
owed before any `done` stamp.

## Test Results
✅ ctest 4/4 passed (`gc_core_tests`, `gc_ui_tests`, `manual_source_check`, `shell_twin_parity_check`)
- `gc_core_tests`: 503 cases / 569,364 assertions passed (0 failed)
- `gc_ui_tests`: 265 cases / 14,543 assertions passed (0 failed)
- AC2 print: `mp3 max |own - recorded| = 0 over 2304 samples`
- Goldens: `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa` unchanged
- Android: `build-fold7.bat assembleDebug` green; on-device `engine_tests` 17/0, `appfs_adapter_tests` 5/0

## Commits
- `4c13e84` vendor(epic3): story 44 - minimp3 (CC0) under third_party/minimp3 [no-manual]
- `802d4ee` feat(epic3): story 44 - gc::SHA256 and gc::isValidUtf8 [no-manual]
- `58d5915` refactor(epic3): story 44 - own WAV/AIFF/MP3 readers and CatmullRomResampler [no-manual]
- `28a86d5` refactor(epic3): story 44 - core on own decode/hash/resampler; gc_core links no toolkit [no-manual]
- `178c162` docs(epic3): record story 44 implementation, verification and stack row [no-manual]
- `2a5bae1` docs(epic3): story 44 QA record and HANDOFF [no-manual]

## Notes
- Story 44 is `review`; the mandatory three-lens review gate has not run (Triage Log "(none yet)"), so no `done` stamp.
- AC3's device project relink row F171 is a story-50 release-acceptance step; only the two test binaries were pushed to the Fold7 this session.
- Next story: 45 (`ui/fw` canvas/text with stb_truetype).

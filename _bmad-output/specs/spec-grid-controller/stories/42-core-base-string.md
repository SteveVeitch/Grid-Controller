---
title: 'Story 42 - core/base: String and the value types'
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

# Story 42 - core/base: String and the value types

## Intent (frozen)

As the owner, I want the core's basic types - the string, the arrays, the
audio block, time and the math helpers - to be own code, so that nothing
in the project depends on the toolkit for them.

Epic 3 phase P2 (blueprint section 1.4). Depends on story 40. `[no-manual]`.

## Decisions (frozen)

- **D42-a:** new `core/base/`: `String.{h,cpp}`, `Array.h`, `StringArray.{h,cpp}`,
  `Path.{h,cpp}`, `Time.{h,cpp}`, `AudioBuffer.h`, `Math.{h,cpp}`
  (`clamp`, `minOf`, `maxOf`, `ignoreUnused`, `MathConstants<T>`).
- **D42-b:** migration is scripted, one substitution per commit, each
  committed alone and checked with `rg` before the hand edits:
  `juce::int64` -> `std::int64_t` (and the other fixed-width aliases),
  `juce::ignoreUnused` -> `gc::ignoreUnused`, `juce::jlimit` -> `gc::clamp`,
  `juce::jmin` -> `gc::minOf`, `juce::jmax` -> `gc::maxOf`,
  `juce::MathConstants` -> `gc::MathConstants`, `juce::Time` -> `gc::Time`,
  `juce::AudioBuffer` -> `gc::AudioBuffer`, `juce::Array` -> `gc::Array`,
  `juce::StringArray` -> `gc::StringArray`, `juce::File` -> `gc::Path`,
  `juce::String` -> `gc::String`, `juce_wchar` -> `char32_t`.
- **D42-c:** `gc::String` text for numbers equals the old toolkit's text on
  the story-40 vectors; that is the proof, not a reading of the old source.
- **D42-d:** the toolkit stays linked after this story for the types stories
  43-44 replace (`var`, `JSON`, XML, zip, the audio readers, `SHA256`).

## Scope (file by file)

- New `core/base/` files above; `core/CMakeLists.txt` lists them.
- New `tests/BaseTests.cpp` (the story-40 text vectors, string method
  cases, `Array`/`StringArray`/`Path`/`Time`/`AudioBuffer` cases);
  `tests/CMakeLists.txt` adds it to `gc_core_tests`.
- Scripted change, every file in `core/`, `ui/` (not the generated
  `ManualContent.cpp`), `shells/windows/`, `shells/android/`, `tests/`.
- Hand edits: `#include <juce_core/juce_core.h>` in core headers becomes
  `#include "base/String.h"` and friends; `shells/windows/PlainFsAdapter.*`
  keeps its I/O on the old `File` API only where story 48 replaces it (the
  path helpers use `gc::Path`); the two `FileOutputStream` sites in
  `shells/windows/main.cpp` and the test files stay until story 43.

## Acceptance criteria

- AC1: Every story-40 text vector formats identically through `gc::String`.
- AC2: `gc_core_tests` passes with at least the story-40 case count plus
  the new `BaseTests` cases; `gc_ui_tests` 265 cases unchanged; ctest 4/4.
- AC3: Goldens unchanged; container v12 files still load and save.
- AC4: `rg 'juce::(String|int64|ignoreUnused|jlimit|jmin|jmax|MathConstants|Time|AudioBuffer|Array|StringArray)\b' core ui shells tests` is empty.

## What is NOT touched

Engine logic, DSP, undo, the container schema, the audio backends beyond
the token change, the manual, any user-visible behaviour.

## Verification

- `build-windows.bat test` (CMAKE_BUILD_PARALLEL_LEVEL=2, 2026-12-26):
  ctest 4/4; `gc_core_tests` 478 cases / 568,361 assertions (baseline
  407 cases / 567,199 assertions + 71 BaseTests cases / 1,162 assertions);
  `gc_ui_tests` 265 cases / 14,543 assertions; `manual_source_check` passed;
  `shell_twin_parity_check` passed (ratchet 1,794). Goldens unchanged
  (`affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa`);
  container v12 round trips pass.
- Fixture regeneration (`build\tests\gc_capture_epic3.exe <empty>` twice):
  all 50 data files (48 story-40 + new `text/hashing.tsv`, `text/paths.tsv`)
  match `tests/fixtures/epic3/` byte-for-byte (0 mismatches); two runs
  byte-identical.
- Android compile gate (Fold7 RFCY71NTX8Y attached): `build-fold7.bat
  assembleDebug` -> BUILD SUCCESSFUL (2026-12-26). No on-device leg is
  required by this story (story 48/49 own the shell host cutover).
- Per-tree `juce` census (`rg -c -i juce <tree> -g '*.h' -g '*.cpp'`):
  core 31 files / 426 match lines / 454 `juce::` token refs; ui 26 files /
  1,305 lines / 1,425 refs; shells 27 files / 254 lines / 219 refs; tests 20
  files / 628 lines / 694 refs; CMakeLists 56 lines (module/link wiring).
  Core residual: var 261, DynamicObject 66, JSON 11, XmlElement 5,
  AudioFormatReader 6, XmlDocument 3, SHA256 3, AudioFormat 4,
  Wav/Aiff/MP3 formats, Interpolators 2, zip/streams, CharPointer_UTF8 1,
  CharacterFunctions 2, Array 53 (`<juce::var>`) - all story-43/44 types.
- AC4: the command reports only the planned transitional exceptions:
  `juce::Array` 96 lines (94 `<juce::var>` + 2 `<juce::File>` in
  `PlainFsAdapter.cpp`/`AppFsAdapter.cpp`, story 43/48/49 types),
  `core/ToolkitTextBridge.h` (string/time/file boundary helpers),
  `PlainFsAdapter.cpp:33` (the kept latent `juce::String
  (juce::CharPointer_UTF32 ...)` cast). All other
  `String/int64/ignoreUnused/jlimit/jmin/jmax/MathConstants/Time/
  AudioBuffer/StringArray` tokens are gone.

## Implementation Notes

- New `core/base/`: `String.{h,cpp}`, `Array.h`, `StringArray.{h,cpp}`,
  `Path.{h,cpp}`, `Time.{h,cpp}`, `AudioBuffer.h`, `Math.{h,cpp}`, wired in
  `core/CMakeLists.txt`; `tests/BaseTests.cpp` (71 cases) wired into
  `gc_core_tests` with `GC_EPIC3_FIXTURES_DIR`. `String` is UTF-8 with
  code-point indexing; number text pinned by the story-40 vectors;
  `hashCode64`/`hashCode` pinned by the new `text/hashing.tsv`; `Path`
  rules pinned by `text/paths.tsv` on Windows and compile-guarded POSIX
  cases; `Time` uses `std::chrono`; `AudioBuffer` is planar with owned and
  non-owning view forms; `replace`/`replaceCharacter` return new strings
  (toolkit semantics).
- Scripted commits (each a separate `rg`-verified `[no-manual]` commit):
  S1 fixed-width integers -> `std::*_t`; S2 `ignoreUnused`; S3-S5
  `jlimit/jmin/jmax` -> `gc::clamp/minOf/maxOf`; S6 `MathConstants`;
  S7 `Time`; S8 `AudioBuffer`; S9 `Array<int>`; S10 `StringArray`;
  S11 path-only `File` -> `gc::Path` in core + the five `ShellOrchestration`
  lines (`createDirectory` lines stayed on `juce::File`); S12 `juce_wchar` ->
  `char32_t`; S13 `juce::String` -> `gc::String` (the documented red
  window), then boundary commits per tree.
- Transitional boundary bridge: `core/ToolkitTextBridge.h` (`toolkitText`,
  `fromToolkitText`, `toolkitFile`, `toolkitFullPath`, `ToolkitString`,
  `ToolkitTime`) for the still-toolkit types (var/JSON/XML/SHA256/streams
  until 44; File/FileChooser/TextEditor/Graphics until 47-49). It therefore
  stays until the last toolkit-typed consumer is migrated (story 49), not
  only story 44.
- Migration findings: `String::toWideCharPointer` needs a per-object mutable
  wide buffer (a shared thread-local broke `MoveFileExW(from, to)` and
  atomic saves); `AudioBuffer` uses `gc::minOf` against Windows min/max
  macros; LP64 Android needed `(long long)` casts at `juce::var` boundaries
  (juce::int64 is `long long`, `std::int64_t` is `long` on LP64) and a
  typed `CharacterFunctions::isLetterOrDigit` call in
  `MixdownExporter.cpp`; string overloads added as compile demanded
  (`wchar_t*`, UTF-16 `toWideCharPointer`, `StringArray::fromTokens/fromLines`,
  `Array::clearQuick`, `StringArray` equality).
- `PlainFsAdapter.*` keeps its I/O on the toolkit `File` API until story 48
  (the file has no path-only helpers to move to `gc::Path`; its streams are
  untouched per story scope). The latent `CharPointer_UTF32` cast at
  `PlainFsAdapter.cpp:33` is kept bit-identical and ledgered in
  `deferred-work.md`.
- Tests: harness call sites that seeded `services.appData = "appdata"` now
  seed the absolute path the old toolkit `File` produced (the logical/memory
  file systems key on exact path strings, while `gc::Path` stays a pure
  relative lexical joiner per plan); no test expectation was relaxed.
- Manual untouched; every commit carries `[no-manual]`.

## Risks

- Blueprint R8 (a scripted change hides a real edit): each substitution is
  its own commit; boundary edits reviewed per file; goldens and fixtures
  prove the truth.
- Transitional bridge lifetime: `ToolkitTextBridge.h` must stay until the
  last toolkit-typed consumer is retired (story 49), not deleted at 44.

## Review Triage Log

- (none yet)

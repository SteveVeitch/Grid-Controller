---
title: 'Story 42 - core/base: String and the value types'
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

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`.
- The per-tree census line in this block after the change.

## Risks

- Blueprint R8 (a scripted change hides a real edit): each substitution is
  its own commit; `gc::Path` is a string joiner and must not gain I/O.

## Review Triage Log

- (none yet)

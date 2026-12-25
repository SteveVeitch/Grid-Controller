---
title: 'Story 43 - core/base: var, JSON, XML and zip'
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

# Story 43 - core/base: var, JSON, XML and zip

## Intent (frozen)

As the owner, I want the project document's data model and its file
formats - JSON, the kit-pack XML and the `.xpa` zip - handled by own code
and one small zip library, so existing projects load unchanged and nothing
in the core depends on the toolkit.

Epic 3 phase P2 (blueprint section 1.4). Depends on story 42. `[no-manual]`.

## Decisions (frozen)

- **D43-a:** `gc::var` is a tagged union (void, bool, int64, `String`,
  `Array<var>`, `DynamicObject*` shared) with the members the census found:
  `getDynamicObject`, `getArray`, `isInt`, `isInt64`, `isArray`, `isString`,
  `isVoid`, `toString`, `operator[]`, `clone`. `gc::DynamicObject` keeps
  insertion-ordered properties: `getProperty`, `setProperty`, `hasProperty`,
  `removeProperty`, `getProperties`, `clear`.
- **D43-b:** `gc::Json::parse` refuses (returns a void `var`), never
  repairs. `gc::Json::toString (var, bool oneLine)` writes integers,
  strings, arrays and objects; its bytes equal the old writer's on the
  story-40 corpus (one-line and indented). Non-integral numbers do not
  occur in project files; if one is ever written the writer refuses rather
  than guessing a format.
- **D43-c:** `gc::XmlDocument::parse` -> `gc::XmlElement` with a depth cap
  and the existing import byte caps; entities limited to the five built-in
  names; no DTD processing.
- **D43-d:** zip through **miniz** (MIT; licence verified in the vendored
  header), vendored under `third_party/miniz/`, used by `gc::ZipReader`
  (`core/project/Zip.{h,cpp}`) and `gc::ZipWriter` (the pack smoke and
  the tests). Entry extraction stays bounded by `kMaxImportBytes`.
- **D43-e:** the two `JSON` sites in `shells/windows/main.cpp` (the v10
  migration leg of the pack smoke) and the `ZipFile::Builder` site move to
  the new classes in this story; the four `JSON` sites in tests likewise.

## Scope (file by file)

- New `core/base/Variant.{h,cpp}`, `core/base/Json.{h,cpp}`; new
  `core/project/Xml.{h,cpp}`, `core/project/Zip.{h,cpp}`; new
  `third_party/miniz/` (`miniz.h`, `miniz.c`, `miniz_common.h`, licence).
- `core/CMakeLists.txt`, `CMakeLists.txt`, `shells/android/CMakeLists.txt`:
  the new sources and the system-header treatment for miniz.
- Scripted change: `juce::var` -> `gc::var`, `juce::DynamicObject` ->
  `gc::DynamicObject`, `juce::JSON::` -> `gc::Json::`, `juce::XmlElement`
  -> `gc::XmlElement`, `juce::XmlDocument` -> `gc::XmlDocument`.
- Hand edits: `core/project/PackImporter.cpp` (zip entry reads, the XML
  child walk, `MemoryInputStream`/`MemoryOutputStream` ->
  `gc::MemoryReader`/`gc::MemoryWriter`), `core/project/Container.cpp`,
  `core/project/ProjectDoc.h`, `core/project/LibraryIndex.cpp`,
  `core/project/ProjectController.cpp`, `core/project/PatternFile.cpp`
  (includes and `toString` argument shapes), `shells/windows/main.cpp:927-944,
  1077-1086`, `tests/PackImporterTests.cpp`, `tests/ProjectTests.cpp`,
  `tests/LibraryTests.cpp`, `tests/PatternFileTests.cpp`.
- New cases in `tests/BaseTests.cpp` (JSON bytes on the corpus, parse
  refusals, XML caps) and `tests/PackImporterTests.cpp` (zip via miniz).

## Acceptance criteria

- AC1: For every story-40 JSON fixture the new writer's bytes equal the
  recorded bytes.
- AC2: A v12 project file and a v1 `.gcpat` written before this story load
  unchanged; the round-trip tests in `ProjectTests` and `PatternFileTests`
  pass without edit.
- AC3: Every kit-pack test passes (loose layout and `.xpa`, the corrupt
  archive refusal naming its stage).
- AC4: ctest 4/4; case counts not lower than story 42's; goldens unchanged.
- AC5: The miniz licence is recorded in the ARCHITECTURE-SPINE stack table
  and the vendored licence text is intact.

## What is NOT touched

Engine, DSP, undo, the container version, the manual, user-visible behaviour.

## Verification

- `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2`; the census
  line; `build-fold7.bat assembleDebug` when a device is attached.

## Risks

- Blueprint R1 (a JSON shape not in the corpus): the corpus is grown from
  the real test-bed files (`%APPDATA%\GridController\`) copied into the
  fixture set before this story starts.

## Review Triage Log

- (none yet)

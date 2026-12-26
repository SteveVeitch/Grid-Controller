---
title: 'Story 43 - core/base: var, JSON, XML and zip'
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

- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4
  - `gc_core_tests` **493 cases / 568,827 assertions** (story 42: 478 /
    568,361 - +15 cases / +466 assertions: 12 new BaseTests var/JSON/XML
    cases and 3 new PackImporterTests zip cases)
  - `gc_ui_tests` **265 / 14,543** (unchanged; `ui/` untouched)
  - `manual_source_check` passed, `shell_twin_parity_check` passed (no
    `ui/`/twin drift) - manual untouched.
- Goldens unchanged (`affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`); container format v12; story-40 fixtures 50/50
  still byte-identical (the JSON corpus is now read and re-serialised by
  `gc::Json` byte for byte, including the container + undo-history pair and
  the after-undo container).
- AC1: the fixture tree writer case + scalar rows + container fixtures
  reproduce the recorded bytes in both modes (tests in BaseTests.cpp).
- AC2: ProjectTests / PatternFileTests round trips pass unchanged (the one
  edited ProjectTests row is the non-integer layer check: a JSON float cannot
  exist in `gc::var`, so the row now sets a string; the JSON parser refusal
  test covers `{"level":3.5}`-style numbers).
- AC3: all kit-pack tests pass - loose layout and `.xpa`, the corrupt
  archive refusal naming its stage, plus the new deflated `.xpa` analyse +
  commit case built with `gc::ZipWriter`; the story-40 zip fixture reads back
  with the recorded metadata/content and writer/reader round trips, bounded
  and damaged reads refuse.
- AC4: ctest 4/4; case counts above story 42's; goldens unchanged.
- AC5: miniz 3.1.2 (MIT) vendored under `third_party/miniz/` (`miniz.c`,
  `miniz.h`, `LICENSE` verified MIT, README with tag commit and SHA-256);
  the ARCHITECTURE-SPINE stack table row records version/commit/vendored.
- Android compile gate (Fold7 `RFCY71NTX8Y` attached): `build-fold7.bat
  assembleDebug` -> BUILD SUCCESSFUL (2026-12-26). No on-device leg is
  required by this story.
- Core JUCE census after this story: `gc::var`/`DynamicObject`/`Json`/XML/
  `Zip` tokens are gone from core/tests/shells (outside the opt-in
  `tests/tools/CaptureTool.cpp`); remaining core toolkit refs are story-44/
  48-49 types (`ToolkitTextBridge.h`, SHA256, audio readers/formats,
  Interpolators, CharPointer_UTF8, CharacterFunctions) and the two
  GuardedDecode/AuditionSource `MemoryInputStream` uses.

## Implementation Notes

- New `core/base/Variant.{h,cpp}`: `gc::var` (void, bool, one int64 tag,
  String, `Array<var>`, shared `DynamicObject`) and `gc::DynamicObject`
  (insertion-ordered `Property` vector: getProperty/setProperty/
  hasProperty/removeProperty/clear/getProperties/clone/equals). One integer
  tag (both `isInt`/`isInt64` true); exactly one arithmetic conversion
  (`operator int64`) so `(int)`/`(long long)` casts are unambiguous on LP64.
  No double constructor (the String constructor is a deduced-`gc::String`
  template so `double` cannot convert through `String(double)`; pinned by
  `static_assert (! std::is_constructible_v<gc::var, double>)`). Copies are
  shallow, `clone()` deep; `operator==` is deep for arrays/objects.
- New `core/base/Json.{h,cpp}`: writer reproduces the toolkit bytes (CRLF
  always, two-space indent, `": "` spacing both modes, `, ` one-line,
  `\u00xx` lowercase for < 0x20, raw DEL and UTF-8, stops at NUL); parser is
  an own recursive-descent reader that refuses (returns void var / reports an
  error) rather than repairs: non-integer numbers, leading zeros, int64
  overflow, trailing content, trailing commas, single quotes, empty or
  duplicate keys, unknown escapes, escaped NUL, lone surrogates, raw control
  characters inside strings, whitespace beyond space/tab/LF/CR, nesting above
  256 containers, and any top-level value other than an object or array.
- New `core/project/Xml.{h,cpp}`: own bounded parser - header/PI/comments
  skipped, DOCTYPE skipped without processing, attributes single/double
  quoted with entity decoding, five built-in entities case-insensitive,
  numeric references (<= 8 hex / <= 12 decimal digits, valid scalar only),
  CDATA, comments/PIs skipped inside text runs, CR/CRLF normalised to LF in
  text, whitespace-only text dropped, text with non-whitespace keeps its
  whitespace, nesting cap 256 (root = depth 0), mismatched close tags
  refused, content after root ignored. `getAllSubText`, `getChildByName`,
  `getChildIterator` (including text nodes), `getIntAttribute` default 0.
  No `toString()` (capture-tool only).
- New `core/project/Zip.{h,cpp}` over miniz 3.1.2: `ZipReader` (borrowed
  bytes, central-directory order via `MZ_ZIP_FLAG_DO_NOT_SORT_CENTRAL_DIRECTORY`,
  `ReadStatus { ok, notFound, openFailed, corrupt, tooLarge }`, bounded
  `readEntry` via the extract iterator and CRC/size check - a damaged entry
  is never `ok`) and `ZipWriter` (`mz_zip_writer_add_mem_ex_v2`,
  `compressionLevel 0` stored / 1..10 deflated, fixed DOS-safe 1980-01-01
  timestamp). miniz's localtime/mktime conversions are wrapped so the
  declared `fileTimeMs` is time-zone independent (DOS wall fields read as
  UTC; fixture 315532800000 ms).
- Deviations recorded while implementing (blueprint section 1.4 vs tag):
  - miniz 3.1.2 upstream ships a split tree; the vendored files are the
    upstream amalgamation produced by its own `-DAMALGAMATE_SOURCES=ON`
    recipe (`miniz.c` + `miniz.h` + `LICENSE`, no `miniz_common.h` file on
    disk). Blueprint 1.1 says "single header + source"; pinned tag 3.1.2,
    commit `77d0dce8627735138c51770d1799a1ef48f2117d`.
  - `gc::MemoryReader`/`gc::MemoryWriter` were not added: the only remaining
    `juce::MemoryInputStream` sites feed `juce::AudioFormatReader` (story
    44); the bounded entry read lives in `ZipReader::readEntry`. Ledgered in
    `deferred-work.md`.
  - One ProjectTests row (`level` non-integer check) sets a String instead of
    a double (no double tag); the JSON parser refusal covers non-integral
    numbers. Ledgered in `deferred-work.md`.
  - XML parser additions beyond the fixtures: numeric character references,
    case-insensitive built-in entities, CDATA/comments, nesting cap and
    close-tag name checking. No BOM skip was added (not in D43-c; real
    `.xpm` files are plain UTF-8/ASCII).
- Hand edits: `core/project/PackImporter.cpp` (ZipReader reads + bounded
  status mapping onto the existing refusal strings - no new user-facing text),
  `ProjectController.cpp` (registry writer on a raw DynamicObject),
  `shells/windows/main.cpp` (pack smoke `.xpa` written with `gc::ZipWriter`
  via `readWholeFile`; v10 migration on `gc::Json`), `ProjectDoc.h`
  (`varToInt` reads the one int64 tag via `toInt64()`), tests
  (`PackImporterTests` zip writer helper + 3 new cases, `PatternFileTests`
  wrapper cleanups, the edited `ProjectTests` row). `ui/` untouched.
- Scripted tokens replaced tree-wide (core/tests/Windows shell, excluding
  `tests/tools/CaptureTool.cpp`): `juce::Array<juce::var>` ->
  `gc::Array<gc::var>`, `juce::var` -> `gc::var`, `juce::DynamicObject` ->
  `gc::DynamicObject`, `juce::JSON::` -> `gc::Json::`, `juce::XmlElement`/
  `juce::XmlDocument` -> `gc::XmlElement`/`gc::XmlDocument`; then the
  toolkit text wrappers at var/JSON/XML boundaries were deleted and the
  headers switched from `juce_core` to `base/Variant.h`/`base/Json.h`/
  `project/{Xml,Zip}.h`. `QuiescenceGate.h` uses `<cassert>` instead of the
  toolkit `jassert`.
- `core/CMakeLists.txt`: new sources plus `third_party/miniz/miniz.c` in
  `gc_core`, `MINIZ_NO_STDIO`/`MINIZ_NO_ZLIB_COMPATIBLE_NAMES`, miniz dir as
  a system include and per-source warnings off for `miniz.c` on MSVC and
  clang. Root and Android CMakeLists needed no functional change (language C
  is already enabled and the properties follow the subdirectory).
- Refusal text: the existing user-facing strings are byte-identical (including
  the em-dash separators in the wav-import refusal reasons; restored in
  `2f4625e` after QA caught two lost dashes). One refusal-only tightening:
  any damaged/corrupt zip entry now refuses with the existing text "the
  archive entry could not be opened" instead of importing partial bytes -
  the story-43 reader never reports `ok` for a damaged entry (D43-d).
- Manual untouched; `[no-manual]` (no user-facing behaviour changed).

## Risks

- Blueprint R1 (a JSON shape not in the corpus): the corpus is grown from
  the real test-bed files (`%APPDATA%\GridController\`) copied into the
  fixture set before this story starts.

## Review Triage Log

- (none yet)

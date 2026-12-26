# Run: Story 43 - core/base: var, JSON, XML and zip — 2026-12-26

## Summary
Story 43 (Epic 3 P2, `[no-manual]`) implemented end to end: own `gc::var`/`gc::DynamicObject`/`gc::Json` in `core/base`, own bounded XML parser in `core/project/Xml.{h,cpp}`, `gc::ZipReader`/`gc::ZipWriter` over miniz 3.1.2 (MIT) in `core/project/Zip.{h,cpp}`, miniz vendored under `third_party/miniz/`, CMake wiring, tool-wide migration off the toolkit var/JSON/XML/zip/Array<var> tokens, and new var/JSON/XML/zip tests. Gate is green (ctest 4/4, gc_core_tests 493 cases / 568,827 assertions, gc_ui_tests 265 / 14,543, fixtures 50/50, goldens unchanged, `build-fold7.bat assembleDebug` green). Story is in `review`; the three-lens review gate has not been run.

## Agents

### 📋 plan (opencode-go/glm-5.4, plan subagent)
**Tools used:** read/grep/shell (exploration), JUCE 9.0.6 source read for exact behaviour derivation, miniz tag inspection
**Files changed:** none (blueprint only)

#### Actions
- Read the story file, Epic 3 blueprint, HANDOFF and story 42 precedent.
- Derived exact toolkit behaviour from `build/_deps/juce-src` and the story-40 fixtures: JSON writer bytes (CRLF always, 2-space indent, `": "`, `, `, escapes, DEL/UTF-8 raw), JSON parser rules (top-level object/array, 256 nesting cap), XML parser rules (entities, CDATA, comments, whitespace-only text drop, CR normalisation, 256 nesting), zip entry order + bounded reads, and the miniz API surface.
- Produced a file-by-file blueprint with deviations flagged: miniz 3.1.2 tag is a split tree so the upstream amalgamation is vendored; no `gc::MemoryReader/MemoryWriter` needed (remaining `MemoryInputStream` uses are story 44 audio readers); one ProjectTests row sets a double (no double tag in `gc::var`); pinned tag 3.1.2 (commit `77d0dce8627735138c51770d1799a1ef48f2117d`).

### 🔧 build (main orchestrator, opencode-go/deepseek-v4.1-flash)
**Tools used:** write/edit (new + migrated core/tests/shell sources), shell (python scripted token migration, cmake/ctest builds, adb check, git commits)
**Files changed:** `core/base/Variant.{h,cpp}`, `core/base/Json.{h,cpp}`, `core/project/Xml.{h,cpp}`, `core/project/Zip.{h,cpp}`, `third_party/miniz/{miniz.c,miniz.h,LICENSE,README.md}`, `core/CMakeLists.txt`, `core/ToolkitTextBridge.h`, `core/project/{Container.{h,cpp},LibraryIndex.cpp,PackImporter.cpp,PatternFile.cpp,ProjectController.cpp,ProjectDoc.h}`, `core/undo/*` (var/JSON type move, includes, `<cassert>` in QuiescenceGate), `shells/windows/main.cpp`, `tests/{BaseTests.cpp,LibraryTests.cpp,PackImporterTests.cpp,PatternFileTests.cpp,ProjectTests.cpp,StepLengthTests.cpp,StepPresetTests.cpp,fixtures/epic3/README.md}`, records in `_bmad-output/`.

#### Actions
- Vendored miniz 3.1.2 as the upstream amalgamation (`miniz.c` + `miniz.h` + `LICENSE` + README with commit/SHA-256), MIT text verified intact; added to `gc_core` with `MINIZ_NO_STDIO`/`MINIZ_NO_ZLIB_COMPATIBLE_NAMES`, system include + per-source warnings off.
- Implemented `gc::var`/`gc::DynamicObject` (void/bool/one int64 tag/String/`Array<var>`/shared object; one arithmetic conversion; no double constructor via deduced-`gc::String` template), `gc::Json` (byte-identical writer to the story-40 corpus; refusing parser), `gc::XmlDocument`/`gc::XmlElement` (bounded parser, 256 depth cap, mismatched close tags refused), `gc::ZipReader`/`gc::ZipWriter` (central-directory order, bounded extraction, never `ok` for damaged entries, fixed 1980-01-01 DOS timestamp with time-zone-independent `fileTimeMs` decode = 315532800000).
- Migrated all in-scope code/test/shell sites with a scripted token pass (`juce::Array<juce::var>`, `juce::var`, `juce::DynamicObject`, `juce::JSON::`, `juce::XmlElement`, `juce::XmlDocument`, excluding `tests/tools/CaptureTool.cpp`), stripped toolkitText/fromToolkitText at var/JSON/XML boundaries, switched headers off `juce_core` to `base/Variant.h`/`base/Json.h`/`project/{Xml,Zip}.h`.
- Hand edits: PackImporter zip reads mapped onto existing refusal strings; ProjectController registry writer on a raw DynamicObject; Windows pack smoke `.xpa` via `gc::ZipWriter` + `readWholeFile`; ProjectDoc `varToInt` reads `toInt64()` (fixed a seed truncation bug found by the round-trip tests); ProjectTests non-integer row sets a String; PackImporterTests `.xpa` builders and new zip helper/tests; PatternFileTests wrapper cleanups.
- Added 12 BaseTests cases (var/DynamicObject semantics, JSON writer corpus byte-identity incl. container fixtures, JSON parser accepts/refusals, XML fixture dump identity, XML entities/CDATA/whitespace/CR, XML refusals + nesting cap) and 3 PackImporterTests cases (story-40 zip fixture readback, writer/reader round trip + bounded/damaged refusal, deflated `.xpa` commit).
- Updated ARCHITECTURE-SPINE miniz row, architecture memlog, deferred-work, sprint-status (`review`), story 43 file (Verification + Implementation Notes), fixture README note; committed code (`8dd0da0`) and records (`bcb151a`), both `[no-manual]`.
- Gate: `build-windows.bat test` ctest 4/4, `gc_core_tests` 493/568,827, `gc_ui_tests` 265/14,543, `manual_source_check` + `shell_twin_parity_check` passed; `build-fold7.bat assembleDebug` BUILD SUCCESSFUL; goldens unchanged; fixtures 50/50.

### 🧪 bmad-qa
**Tools used:** (delegated) diff/AC verification over `785e7f2..HEAD`, manual rule check, HANDOFF.md update
**Files changed:** `_bmad-output/HANDOFF.md`

#### Actions
- Verified AC1-AC5 against the story-43 commits, confirmed manual untouched is correct (no user-facing change), and updated HANDOFF.md to story 43 `review` with the next step story 44.

#### Narrative
QA passed AC1-AC5, confirmed the manual rule held, and updated HANDOFF.md to story 43 `review` with next step story 44. It caught two wav-import refusal strings whose em-dash separator had changed to `-`; restored in `2f4625e` so the user-facing refusal text is byte-identical. The corrupt-entry refusal tightening (existing string, never partial bytes) is recorded in the story file.

## Test Results
- ctest: 4/4 passed
  - `gc_core_tests`: 493 cases / 568,827 assertions (+15 cases / +466 assertions over story 42)
  - `gc_ui_tests`: 265 cases / 14,543 assertions (unchanged)
  - `manual_source_check`: passed
  - `shell_twin_parity_check`: passed
- Story-40 fixtures: 50/50 byte-identical; goldens `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa` unchanged
- Android compile gate: `build-fold7.bat assembleDebug` BUILD SUCCESSFUL (device attached, no install/on-device run)

## Commits
- `8dd0da0` refactor(epic3): story 43 - gc::var/Json and own XML/zip over miniz [no-manual]
- `bcb151a` docs(epic3): record story 43 implementation, stack row, memlog, deferred-work and status [no-manual]
- `2f4625e` fix(epic3): story 43 - restore the em-dash separators in the wav-import refusal strings [no-manual]
- (pending) docs(epic3): commit HANDOFF/story-43 QA fix record

## Notes
- Story 43 is `review`, not `done`: the three-lens review gate (blind / edge-case / verification-gap) has not been run yet.
- Deviations recorded in the story file: miniz vendored as the upstream amalgamation (no `miniz_common.h` file on disk at 3.1.2); no `gc::MemoryReader/Writer` (remaining `MemoryInputStream` uses are story 44 audio readers; bounded archive read lives in `ZipReader::readEntry`); ProjectTests non-integer row sets a String instead of a double; JSON parser refuses duplicate keys/empty keys/close-tag mismatch by default (documented in Implementation Notes).
- Toolchain gotcha: `build-windows.bat` needs the VS dev env (handled by the batch); `CMAKE_BUILD_PARALLEL_LEVEL=2` honoured.

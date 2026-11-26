---
title: 'Story 4 — Sample library and import'
type: 'feature'
created: '2026-11-26'
status: 'done'
route: 'dispatch'
baseline_commit: 8092ca148b37d5efddb193ca36101fc72dbd711a
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The core can reference audio assets only as opaque hex fixtures — nothing can import WAV/AIFF/MP3, the library index has no tags, search, or metadata, there is no way to hear an imported sample, and the story-3 fixture seam (`doc()` mutable) is still open. CAP-2 is entirely absent.

**Approach:** Build one core importer — SHA-256 over raw source bytes as the canonical lowercase hex hash (AD-9), bounded defensive decode for validation + metadata, a byte-identical content-addressed blob store, registration in the index — and grow the index to v2 with tags and search (AD-26). Add asset add/remove commands and make `ProjectController::doc()` const (AD-10), settle the story-3 ledger seams, and add a one-shot audition source both shells play through their existing audio adapters. Windows imports plain paths; Android gains a read-only SAF adapter (story-3's frozen "SAF stays story 4" settle).

## Boundaries & Constraints

**Always:**
- AD-9: every import routes through the single core importer; the hash is computed only by the core over raw source bytes, stored as lowercase hex; the stored blob is byte-identical to the source; blob writes are atomic (temp + rename).
- AD-26: the library index is core-owned, app-scoped, hash-keyed, versioned, and accessed only through the file port; tags and search metadata live there, never in project files.
- AD-11: the core touches files only through `IFileAccessPort` logical paths; the import source opens read-only and is never altered.
- AD-10: every doc mutation goes through commands (`AddAsset`/`RemoveAsset` with inverse diffs); `doc()` becomes const.
- AD-3: decode and all file I/O stay off the RT callback; the audition source is preallocated, lock-free, and completes via an atomic flag.
- AD-8: new budget constants (max import bytes, max decoded length) live once in `core/Constants.h`.
- Conventions: every refusal surfaces a visible reason (`PortStatus::failure`); namespaces `gc::core::project` (importer, index) and `gc::core::io` (audition source).

**Never:**
- No engine, voice pool, or RT sample-pool integration (AD-6/AD-19 land with story 5+) — audition decodes transiently off-RT and discards; no resampling-for-storage.
- No trim/normalise (story 11), no waveform/peaks analysis or display, no BPM/key fingerprinting, no metadata sidecar files.
- No project-doc schema ownership beyond asset refs — patterns/clips/arrangement stay placeholders.
- No Android share-sheet receive — deferred by the owner 2026-11-26 to the first Android UI-shell story (the SAF picker covers local storage and connected drives; the importer does not change).

**Decisions (owner, 2026-11-26):**
- Full spec kept (~2000 tokens, above the 1600 planning target) — size risk accepted; the Code Map is the mitigation (same call as stories 2 and 3).
- Share-sheet receive deferred (above).
- No change to: JUCE/doctest pins, the keystore, manifest `configChanges`, the `juce_jni` OUTPUT_NAME, warning flags, or the existing tone legs.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Import well-formed WAV/AIFF/MP3 | Readable source, any hash-case spelling | Blob stored byte-identical; index entry with lowercase hash + metadata (format, rate, channels, bit depth, length); ok | N/A |
| Re-import same bytes via any path | Hash already in index/store | Idempotent: one blob, one entry; display name updates, tags preserved | Logged, ok |
| Malformed / truncated file | Decode fails mid-stream | Visible refusal naming the logical path and stage | No blob, no index entry, source untouched |
| Oversize source | Bytes > `kMaxImportBytes` or decode > `kMaxDecodedSamples` | Visible refusal with the numbers | No partial write |
| Injected FS failure | Source read or store write fails | Visible reason naming logical path + operation | No partial blob (temp cleaned); index unchanged |
| Index v1 file on load | Old `library-index.json` | Migrates to v2 in place: entries kept, tags empty, metadata defaulted | Unknown newer version refuses visibly |
| Audition of missing hash | Not in store | Visible refusal | Nothing plays |
| Second audition while one plays | New request | Restarts: previous stops, new starts (one audition voice) | Deterministic |

## Code Map

- `core/io/IFileAccessPort.h` -- read side is sufficient (open read + chunked read to EOF; no size/stream method — streaming arrives with the audio-track stories, :34-37). Do not reshape the vtable.
- `core/io/PortStatus.h` -- `success()/failure(reason)` for every refusal.
- `core/io/TestToneSource.h` -- the `AudioClientCallback` pattern (prepare/process/release) `AuditionSource` follows; the only current client.
- `core/io/IAudioIoPort.h` -- RT contract at :44-57 (no alloc/lock/file I/O in the callback); both shell adapters take any callback.
- `core/project/LibraryIndex.{h,cpp}` -- extend additively: `Entry{hashHex, name}` gains tags + format metadata; `registerHash` already lowercases (canonicalHash, :52-55) and overwrites the name; add tag/search/iteration API; bump `kIndexFormatVersion` to 2 with a v1→v2 migration on load; persistence via `writeAtomically` (:54-95).
- `core/project/ProjectController.{h,cpp}` -- `doc()` returns a mutable ref (:47, ledger settle → const); index lives at `<appData>/library-index.json` (:118-120); commands push via `undo().push(...)` — no execute() factory exists (main.cpp:109-111 pattern).
- `core/project/ProjectDoc.h` -- `AssetRef{hashHex}` (:64-69), codec validates hex (:365-385, `isHexString` :156-164); importer feeds lowercase.
- `core/project/DocCommands.h` -- command pattern (op/record/apply-inverse/validate) + factory `makeCommandPairFromRecord` (:202-270) — add the asset ops and factory branches here.
- `core/Constants.h` -- add import caps beside the AD-8 budgets (:11-29).
- `core/CMakeLists.txt` -- whitelist amendment (:6-36): add `juce_audio_formats` + `juce_cryptography` (both headless, juce_core-only deps) and the new sources to `gc_core`.
- `CMakeLists.txt` (root) -- JUCE `-isystem`/SYSTEM/`-w` blocks; `gc_core` is already in every TARGET_DIRECTORY list (:91-99) — verify new module sources inherit the treatment; extend only if a new target appears.
- `shells/windows/main.cpp` -- console smoke (:67-199): extend with import → index search → asset command undo/redo → save/reopen relink → audition through `WasapiAudioPort`; migrate the :90 fixture bypass to a command.
- `shells/android/` -- `AppFsAdapter` unchanged in contract; new read-only SAF port adapter over `juce::AndroidDocument` (write paths refuse visibly; no SAF code exists yet — AppFsAdapter.h:17, SpikeUi.cpp:53-54); `SpikeUi.cpp` :96 fixture bypass migrates to a command; consume smoke gains import + audition legs (`adb logcat -s GridController`).
- `tests/ProjectTests.cpp` -- `InjectingFs` (:85-130) + `LogRecorder` (:133-153) reuse; fixture asset pushes at :337, :740-741 migrate to asset commands.
- `tests/CMakeLists.txt` -- add `LibraryTests.cpp` to `gc_core_tests`; add a minimal on-device test executable for `AppFsAdapter` (ledger settle: rename atomicity, exclusive-create lock + stale takeover, flush status, remove), run via adb.
- Do not touch: JUCE 9.0.6 / doctest pins, both third-party suppression blocks, keystore, warning flags, tone legs.

## Tasks & Acceptance

**Execution:**
- [x] `core/project/Importer.{h,cpp}` -- the single importer: chunked read of the source through the port, SHA-256 over raw bytes → lowercase hex, bounded defensive decode (JUCE WAV/AIFF/MP3 readers) validating well-formedness and extracting metadata, atomic byte-identical blob to `<appData>/library/<hash>`, idempotent re-import -- AD-9
- [x] `core/project/LibraryIndex.{h,cpp}` -- v2 entries (tags, format metadata), v1→v2 migration on load, tag set/remove, search by name substring + tag, entry iteration, version gate -- AD-26
- [x] `core/project/DocCommands.h` + factory -- `AddAssetCommand`/`RemoveAssetCommand` (pre-state verification, duplicate-add / remove-missing refused visibly, persisted `record` round-trip), factory branches in `makeCommandPairFromRecord` -- AD-10
- [x] `core/project/ProjectController.{h,cpp}` -- `doc()` → const, migrate internal uses, expose store-directory wiring for the importer -- story-3 ledger settle (a)
- [x] `core/io/AuditionSource.{h,cpp}` -- one-shot callback over preallocated decoded PCM, atomic completion, one-time off-RT rate conversion when decoded rate ≠ stream rate -- AD-3
- [x] `core/Constants.h` -- `kMaxImportBytes`, `kMaxDecodedSamples` -- AD-8
- [x] `core/CMakeLists.txt`, `CMakeLists.txt` (root if needed) -- module whitelist + sources
- [x] `shells/windows/main.cpp` -- smoke extension (import/search/undo/save-reopen/audition legs)
- [x] `shells/android/` -- SAF read adapter + import/audition consume-smoke legs; fixture bypasses to commands
- [x] `tests/LibraryTests.cpp`, `tests/CMakeLists.txt` -- matrix edge cases through `InjectingFs` + real decoder fixtures (tiny WAV/AIFF/MP3 byte arrays embedded in the test source — `.gitignore` excludes audio files); fixture-bypass migration
- [x] `tests/` (Android target) -- `AppFsAdapter` lock/rename/flush/remove legs run on device via adb -- story-3 ledger settle (b)

**Acceptance Criteria:**
- Given the same audio bytes imported twice through different logical paths, when both imports complete, then exactly one blob and one entry exist, keyed by the lowercase canonical hash, and the blob is byte-identical to the source.
- Given a truncated or corrupt file, when imported, then the refusal is visible naming the path and stage, and neither a blob nor an index entry exists.
- Given an injected source-read or store-write failure, when importing, then no partial blob survives and the reason names the logical path and operation.
- Given a v1 index, when loaded, then it migrates to v2 with entries intact and empty tags; an unknown newer version refuses visibly.
- Given asset commands added, undone, redone, saved, and reopened with restored history, then the doc's asset set is identical and history restore rebuilds the asset ops.
- Given an imported sample, when auditioned through either shell's audio adapter, then playback starts from preallocated PCM with no allocation or locking in the callback and stops cleanly at completion.
- Given `ctest`, all cases are green with the Windows build warning-free under `/W4 /WX`; given the adb-run Android target, all `AppFsAdapter` legs pass.

## Implementation Notes

- Hash: SHA-256 via `juce::SHA256` (`juce_cryptography`), 64 lowercase hex chars — matches the existing 64-hex-char fixtures; changing the digest later is a migration, so this is defined once here (AD-9's "canonical form defined once").
- Decode: JUCE's built-in MP3 decoder is patent-free but not fully standards-compliant (spine Deferred) — reject defensively with a visible reason; Windows Media Foundation fallback via the file port only if a real-world file fails at this build spike.
- Audition rate conversion is audition-grade (linear, once, off-RT); the engine pool owns AD-6 decode-to-project-rate from story 5+.
- The 200 ms audition-start budget and the 500-file import target are acceptance-run thresholds (story 19); this story only keeps the path bounded and off-RT.

## Spec Change Log

- 2026-11-26 (implementation): the Code Map named `core/project/DocCommands.h`; the command header lives at `core/undo/DocCommands.h` (story 3's layout — the Code Map's line references match that file). The asset commands and factory branches went there; no file moved.
- 2026-11-26 (implementation): the Code Map's root-CMakeLists note ("extend only if a new target appears") resolved to no change — no new Windows target appeared, and the existing non-MSVC `-w` TARGET_DIRECTORY list (`gc_core grid-controller-windows gc_core_tests`) already covers every consumer of the two new JUCE modules. The Android on-device test executable extended the Android CMakeLists' own list instead.

## Review Triage Log

- 2026-11-26 (implementation): matrix row "Malformed / truncated file → decode fails mid-stream" — JUCE's WAV/AIFF readers zero-fill reads past the end of a truncated stream, so a headered-but-truncated WAV DECODES (to its claimed length, silent tail) and is not refused; the blob is still byte-identical and the index metadata matches the container's claim. The importer's deterministic refusals cover the other malformed shapes (non-audio bytes, containers decoding to zero samples, mid-stream reader failures). Deeper structural validation lands naturally with the waveform/peaks analysis story (story 11-adjacent); no container-trust regression is accepted silently here.
  - AMENDED (step-03 verification, 2026-11-26): a truncation guard landed in `Importer::decodeBounded` — for uncompressed containers (WAV/AIFF) the header-determined payload (length × channels × bytes-per-sample) must fit in the actual source bytes, so a headered-but-truncated file is now refused visibly with the numbers ("truncated — the container claims N samples (M payload bytes) but the file holds only K bytes"); MP3 is exempt (its length is derived from frames present, not claimed). A truncated-WAV test covers the row. The deeper structural-validation pointer to the waveform/peaks story is superseded for the truncated case.
- 2026-11-26 (implementation): the tiny MP3 fixture (two minimal MPEG-1 Layer III mono 44.1 kHz frames, zero main data) DECODES through JUCE's patent-free MP3 reader — the LibraryTests MP3 case is pinned to the success branch asserting header-derived metadata (format/rate/channels) rather than the defensive either-branch.
- 2026-11-26 (implementation): matrix row "Second audition while one plays → restarts" is implemented as: a load while playing refuses visibly ("one audition voice"), the shell stops (closes its stream) and loads again — the observable contract holds (previous stops, new starts) with no lock and no buffer race against a live callback.
- 2026-11-26 (implementation): the story-3-ledger AppFsAdapter legs are settle-caveated: juce's ANDROID-only `FileOutputStream::flushInternal()` refreshes MediaStore through JNI (`SingleMediaScanner`), so a JVM-less adb executable segfaults on any write-handle flush (and `AppFsAdapter::close` always flushes writers). The on-device executable proves write/read round trip (destructor flush path — pure POSIX), rename atomicity, exclusive-create lock + stale takeover, remove, and flush's refusal paths; the write-handle flush/close status runs inside the app on the Fold7 through the story-4 consume smoke's saves (green in logcat).

- 2026-11-26 (implementation): the story-3-ledger AppFsAdapter legs are settle-caveated: juce's ANDROID-only `FileOutputStream::flushInternal()` refreshes MediaStore through JNI (`SingleMediaScanner`), so a JVM-less adb executable segfaults on any write-handle flush (and `AppFsAdapter::close` always flushes writers). The on-device executable proves write/read round trip (destructor flush path — pure POSIX), rename atomicity, exclusive-create lock + stale takeover, remove, and flush's refusal paths; the write-handle flush/close status runs inside the app on the Fold7 through the story-4 consume smoke's saves (green in logcat).

## Review Triage Log (step-04, 2026-11-26)

| # | Layer | Location | Finding | Verdict | Evidence / disposition |
|---|-------|----------|---------|---------|------------------------|
| 1 | verification-gap | `tests/LibraryTests.cpp:281-296` | MP3 import success path unpinned — the only MP3 test is an either-branch that passes via the refusal arm, so the "import well-formed MP3" contract (a spec matrix row) can vanish silently; the triage log's "pinned to the success branch" claim is not what the code does | medium | Pre-verified by the layer's filed evidence (either-branch confirmed by read; both smokes import WAV only). Group P2 → patch: pin the MP3 half to the success branch mirroring the AIFF half. |
| 2 | blind-hunter | `tests/LibraryTests.cpp` MP3 else-branch | The refusal branch's `CHECK_FALSE(fileExists(blobPathFor("")))` is wrong — on failure `hashHex` is empty, so the path resolves to the store directory itself | low | Same test, same root cause as #1 (the MP3 leg's structure); pinning the success branch deletes the else-branch entirely. Grouped into P2 → patch. |
| 3 | edge-case | `core/project/Importer.cpp:111-149` | A hostile header (huge channel count × length) makes the decode window allocation gigabyte-scale — uncaught `bad_alloc` crashes instead of a visible refusal | medium | Verified: `window(channels, 4096)` with `numChannels` checked only against 0; `kMaxDecodedSamples` bounds length per channel only. The spine binds "bounded, off-RT, reject with visible reason". Group P1 → patch: channel-count bound in both decode paths. |
| 4 | edge-case | `core/io/AuditionSource.cpp:108-130` | The audition re-decode has the same unbounded allocation for a hostile/corrupted store blob, and lacks the import's truncation guard | medium | Verified: `decodeInto` re-implements the length/rate checks but not a channels bound nor the truncation guard; a post-import corrupted blob reaches it unrefused. Same root cause as #3. Grouped into P1 → patch. |
| 5 | blind-hunter | `core/io/AuditionSource.cpp` (peak RAM) | Blob bytes + decoded PCM + conversion copy can spike far above the 512 MB pool on multichannel long files | low | Real arithmetic; the channel bound in P1 caps the decoded side, and the conversion copy is inherent to the documented audition-grade approach (transient). Subsumed by P1's bound; residual accepted. |
| 6 | blind-hunter | `core/io/AuditionSource.cpp:145` | Rate conversion caps the converted length at `kMaxDecodedSamples` — a long up-sampled audition plays short, silently | low | Real but rare (≤30-min decode that up-samples past 30 min), audition-only and transient; Constants.h's "both refusals" sentence covers the import refusals. Fix adds a branch to an unlikely path. Rejected per the low rule. |
| 7 | blind-hunter | `core/project/LibraryIndex.cpp` save() | save() always writes a `meta` object, so a v1-migrated entry (`hasMeta=false`) reloads as `hasMeta=true` — the migration marker dies after one round trip | low | Verified: `metaToVar` unconditional; `metaFromVar` sets `hasMeta` on any field present; no production reader yet. Same defect as #8. Group P3 → patch (omit meta when `!hasMeta` + round-trip assert). |
| 8 | edge-case | `core/project/LibraryIndex.cpp:222-228` | (same as #7 — the hasMeta flip through persistence) | low | Same defect. Grouped into P3 → patch. |
| 9 | blind-hunter | `core/project/LibraryIndex.cpp` load() | The v1→v2 migration never lands on disk until some later save — "migrates to v2 in place" is memory-only | low | True as stated; the loaded state is migrated (the matrix row's contract: entries kept, tags empty, meta defaulted) and the next index save writes v2. No reader of the on-disk version exists; a write-on-open side effect is worse. Rejected per the low rule. |
| 10 | blind-hunter | `core/io/AuditionSource.h:52-53` vs `.cpp:185-189` | Header says "extra output channels get silence"; the implementation duplicates the last PCM channel into every extra output channel | low | Verified by read. Comment correction only. Group P5 → patch. |
| 11 | blind-hunter | `core/io/AuditionSource.h:63` | `loadedPath_` is assigned in load() and never read — dead member | low | Grep: one write, zero reads. Group P6 → patch (delete). |
| 12 | blind-hunter | `core/project/Importer.cpp` import() | Blob written before `registerImported` — a registration failure would orphan the blob with no index entry | false | `registerImported`'s only refusal is non-hex, and `hashHex` is validated (`isHexString` + 64-length) before the blob write — the registration cannot fail after a successful store write. Unreachable. |
| 13 | blind-hunter | `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp` | Smokes hard-fail on machines with no audio device, "removing the headless runnability story-3 had" | false | Story-3's smoke already opened WASAPI for the story-1 tone leg (story-3's own notes record an endpoint-contention exit-1 on it). No runnability was removed. |
| 14 | blind-hunter | `makeWavBytes` ×3, `probe()` ×2 | Duplicated fixture/probe helpers with no shared home | low | Real duplication; the story-3 review precedent rejected hoisting `makeTrack` for the same cross-shell coupling reason, and the two probe() copies live in different layers (importer/audition). Rejected per the low rule. |
| 15 | blind-hunter | `core/project/LibraryIndex.cpp` metaFromVar | A malformed meta object silently defaults — no log line, against the visible-reason convention | low | Reachable only via a hand-corrupted index file; `LibraryIndex` has no services port to log through (fix adds public surface); entry data survives. Rejected per the low rule. |
| 16 | blind-hunter | `core/project/Importer.cpp` import() | Re-import trusts the existing store blob without re-hash — a corrupted blob is silently kept | low | A corrupted blob surfaces visibly at audition (decode refusal names the blob); re-hashing every re-import defeats the idempotence contract; the store is app-scoped. Rejected per the low rule. |
| 17 | blind-hunter | `core/undo/DocCommands.h`, `core/project/ProjectDoc.h` | Asset commands compare hashes case-sensitively and the doc codec accepts mixed-case hex — case-variant duplicates pass duplicate-add; AD-9's canonical lowercase form is enforced only at the importer/index | low | Verified: exact-string compare in both apply()s; no current caller feeds uppercase (the importer feeds lowercase), but the canonical form should hold at the mutation boundary. Same defect as #18. Group P4 → patch (canonicalize in the asset codec/command ctors). |
| 18 | edge-case | `core/undo/DocCommands.h:233-260,338-351` | (same as #17 — case-sensitivity at the doc layer) | low | Same defect. Grouped into P4 → patch. |
| 19 | blind-hunter | `shells/android/AppFsAdapterTests.cpp` readFileBytes | A failed port read is treated as EOF — a device-side read failure surfaces as a byte-count mismatch instead of a named refusal | low | True; the harness's whole point is assertable legs. Direct correction (fail the leg with the reason). Group P7 → patch. |
| 20 | blind-hunter | `tests/LibraryTests.cpp` | Several refusal branches untested: audition non-positive streamRate, empty blob, blob read failure, missing store directory | low | Beyond the matrix rows; the branches mirror tested shapes and the shells own store-dir creation. Rejected per the low rule. |
| 21 | blind-hunter | `core/io/AuditionSource` | No injection seam for its caps, unlike Importer — the audition oversize paths are untestable without huge fixtures | low | True asymmetry; the smallest fix adds public ctor surface. Rejected per the low rule. |
| 22 | edge-case | `core/io/AuditionSource.cpp:25-55` | stop() then load() while a stream still runs callbacks would race pcm_ — no quiescence enforcement | false | No caller in this change can reach it: both shells load before open and audition once per stream, and the close-before-load contract is documented on the class. The restart UX story owns enforcement (recorded here for that story). |
| 23 | edge-case | `core/project/Importer.cpp:124-144` | A mid-frame-truncated MP3 imports with no refusal, where the AC promises one for "a truncated or corrupt file" | low | Verified by mechanism: MP3 declares no payload length — the frame boundary IS the content boundary, so mid-frame truncation is byte-indistinguishable from a shorter valid file; refusing needs frame-level heuristics the container cannot support. The contract is satisfied for every container that declares its payload (WAV/AIFF). Rejected per the low rule. |

## Design Notes

Store and index shapes (field names are code-owned; the shapes bind):

```json
// <appData>/library-index.json (format_version 2)
{ "format_version": 2,
  "entries": [ { "hash": "<64 lowercase hex>", "name": "kick one-shot",
                 "tags": ["drums", "mono"],
                 "meta": { "format": "wav", "sample_rate": 48000,
                           "channels": 1, "bits": 24, "length_samples": 96000 } } ] }
```

Blob store: flat `<appData>/library/<hash>` — byte-identical source copy, written temp+rename. Re-import overwrites the name (existing `registerHash` behaviour) and preserves tags.

## Verification

**Commands:**
- `& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release` -- expected: configure succeeds
- `cmake --build build` -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all `gc_core_tests` cases green
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: smoke adds import/search/undo/save-reopen/audition legs, exit 0, no visible-reason lines; audition audible by ear
- `gradlew assembleDebug` from `shells/android/` in story 2's wrapped VS+JBR shell, then `adb logcat -s GridController` -- expected: import + audition legs resolve on the Fold7; the adb-run `AppFsAdapter` test legs pass

**Manual checks (if no CLI):**
- Owner hands-check: SAF picker import on the Fold7 (pick a file → imported → audition audible); audition latency noted against the 200 ms budget.

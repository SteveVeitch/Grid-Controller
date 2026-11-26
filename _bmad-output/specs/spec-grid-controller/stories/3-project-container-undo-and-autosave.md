---
title: 'Story 3 — Project container, undo and autosave'
type: 'feature'
created: '2026-11-26'
status: 'done'
route: 'dispatch'
baseline_commit: 2e34a1e326ac93dda0103d71c9d6f7124caf5c7c
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The core can play a test tone but holds no project state: there is no document model, no undo, and no persistence — nothing an owner does can survive a relaunch, and no later story (engine, library, sequencer) has a state substrate to mutate.

**Approach:** Build `gc::core::project` (a versioned UTF-8 JSON container with atomic save, quiescence-gated autosave with process-death restore, and content-hash asset relink through a minimal app-scoped library index) and `gc::core::undo` (a multi-level stack of commands whose inverses are stored — never a replay log), plus the file-port primitives atomicity needs; verify on the Windows test bed.

## Boundaries & Constraints

**Always:**
- AD-9: one core serializer; a single versioned container with a `format_version` field; no absolute paths, no platform-proprietary fields; audio assets referenced only by hex content hash, resolved through the app-scoped, hash-keyed library index (AD-26); save and autosave are atomic (temp file + flush-with-status + rename).
- AD-10: every project mutation is a core command pushed to a multi-level undo stack that stores inverse diffs; the doc is the single source of truth; serialization always writes post-command state.
- AD-17: save/autosave begin only at command-quiescent points and capture the doc + undo boundary atomically — any restored autosave is a complete, undo-consistent state.
- AD-11: the core touches files only through `IFileAccessPort`; a project file is opened under an exclusive lock; a second instance refuses with a visible reason and may open read-only.
- Conventions: namespaces `gc::core::project` / `gc::core::undo`; persisted musical time is integer samples at project rate (`int64`); velocity fields are integer 1–127; every refusal surfaces a visible reason string (reuse the `PortStatus::failure` pattern).

**Never:**
- No engine, transport, DSP, or audio-path state in the doc — engine state is a separate home per AD-24, and no engine exists yet.
- No schema ownership of pad/sequencer/clip/arrangement content — later stories own their sections; the container defines where they live, nothing more.
- No import/decode/hash-computation pipeline (story 4): hashes are opaque hex here; tests register fixture entries into the index.
- No SAF adapter (story 4), no gesture/preview command channel (first UI story), no UI beyond the console/log smoke.

**Decisions (owner, 2026-11-26):**
- Full spec kept (~2,250 tokens, above the 1600 planning target) — size risk accepted; the Code Map is the mitigation (same call as story 2).
- Android consume smoke is in scope: a minimal app-scoped FS adapter plus a fixed-path open/autosave smoke runs on the Fold7 this story (SAF stays story 4).
- The container persists the bounded inverse-diff undo history — a crash-restore keeps undo working.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Save over existing | Target file present | Temp written, flushed with status checked, renamed over target — atomic replace | Flush/rename failure → visible reason, original intact, temp cleaned |
| Kill mid-save | Process death during autosave | Relaunch finds the old complete file; a partial temp is ignored and removed | Stale-temp cleanup logged |
| Unknown `format_version` | Newer-format file | Open refused with a visible reason naming found vs supported | Never silent |
| Second instance | Exclusive lock held | Write-open refused with a visible reason; read-only open succeeds | Never corrupt |
| Missing asset on reopen | Hash absent from the index | Open succeeds; the relink report lists the hash as missing | Visible, never path-edited |
| Save request mid-command | Quiescence gate held | Request deferred at the gate and applied at the next quiescent point | Logged with reason |
| Undo/redo at stack ends | Empty undo or redo side | No-op with a reason; stack intact | N/A |

</frozen-after-approval>

## Code Map

- `core/io/IFileAccessPort.h` -- extend additively: `flush(FileHandle)` with real status, `exists`, entry-type query, `rename`, `remove`, and an exclusive-create open for the lock protocol — the deferred-work ledger names story 3 for flush + entry typing. Do not reshape the existing vtable.
- `shells/windows/PlainFsAdapter.{h,cpp}` -- implement the extensions; the current write path is delete-then-create (no atomicity) and `close()` always reports success (silent flush loss, L128–142); `readWrite` is a visible-refusal stub.
- `core/io/PortStatus.h` -- reuse `success()/failure(reason)` for every refusal.
- `core/Constants.h` -- home for the new core constants (undo depth bound, autosave interval) beside the AD-8 budgets.
- `core/CMakeLists.txt` -- add the new `project/` + `undo/` sources to `gc_core`; the JUCE-module set stays headless (`juce_core` already provides JSON).
- `CMakeLists.txt` (root) L83–100 -- the non-MSVC `-w` block's `TARGET_DIRECTORY` list names every target compiling JUCE sources; append a target only if one is added (core, shells, tests are already listed).
- `shells/windows/main.cpp` -- console wiring pattern (services → ports → run loop); `PlainFsAdapter` is not yet instantiated there — the smoke wires it.
- `shells/android/` -- `PlatformServices.{h,cpp}` (logcat, `appDataDirectory()`); `SpikeUi.cpp` is throwaway. An Android consume smoke would add an app-scoped FS adapter beside them (SAF stays story 4).
- `tests/CoreTests.cpp`, `tests/CMakeLists.txt` -- doctest pattern; compiling the shell's `PlainFsAdapter` TU into `gc_core_tests` is established precedent — reuse it for the atomic-save tests.
- Do not touch: JUCE 9.0.6 / doctest pins, both third-party suppression blocks, the keystore, manifest `configChanges`, the `juce_jni` OUTPUT_NAME, warning flags, core's headless JUCE-module whitelist.

## Tasks & Acceptance

**Execution:**
- [x] `core/io/IFileAccessPort.h`, `shells/windows/PlainFsAdapter.{h,cpp}` -- additive port surface (flush-with-status, exists, entry type, rename, remove, exclusive-create) with adapter implementations -- AD-11 + atomicity primitives; settles the story-1 flush/entry-type ledger item
- [x] `core/project/ProjectDoc.h` -- versioned doc model v1: `formatVersion`, sample rate, tempo, tracks (id, name, level, pan, sends, insert slots), asset references (hex hashes), placeholders for patterns/clips/arrangement -- schema details code-owned (spine Deferred)
- [x] `core/project/LibraryIndex.{h,cpp}` -- minimal app-scoped, hash-keyed, versioned index (register + lookup); tags/search stay story 4 -- AD-26
- [x] `core/project/Container.{h,cpp}` -- load (version gate), atomic save, relink resolver producing a resolved-or-missing report -- AD-9
- [x] `core/undo/` -- command interface + bounded multi-level `UndoStack` with inverse diffs, apply/undo/redo over the doc, and the quiescence token -- AD-10/AD-17
- [x] `core/project/ProjectController.{h,cpp}` -- create/open/save/autosave orchestration: exclusive-lock protocol, quiescence-gated autosave, restore path -- AD-17/AD-11
- [x] `shells/windows/main.cpp` -- console smoke: create → edit via commands → undo/redo → save → reopen → autosave restore -- proves the substrate end to end on the test bed
- [x] `tests/CoreTests.cpp`, `tests/CMakeLists.txt` -- matrix edge cases plus doc round-trip, undo equivalence (n commands ↔ inverse-diff restore), atomic-save failure injection, relink report -- the story's verification core (realized as a new `tests/ProjectTests.cpp` in the same `gc_core_tests` target; CoreTests.cpp unchanged)
- [x] `shells/android/` -- app-scoped FS adapter + fixed-path open/autosave consume smoke -- cross-platform reopen proven on device this story (SAF stays story 4)

**Acceptance Criteria:**
- Given a doc mutated only through commands, when it is saved, reopened, and compared, then content is identical and the undo stack restores to the same boundary.
- Given autosave enabled, when the process is killed mid-edit and relaunched, then the last autosave restores as a complete, undo-consistent state with no corrupt file.
- Given the same container and index bytes, when opened through a fresh port instance and through the Android adapter on the Fold7, then content is structurally identical and assets relink by hash with no absolute paths in the doc.
- Given an injected flush or rename failure, when a save runs, then the original file is intact and the reason names the logical path and operation.
- Given an unknown `format_version`, a held lock, or a missing hash, then each refusal is visible with a reason and nothing degrades silently.
- Given `ctest`, then all cases are green and the Windows build stays warning-free under `/W4 /WX`.

## Implementation Notes

- Atomicity detail: `PlainFsAdapter::rename` uses `MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)` directly — JUCE's `moveFileTo` is delete-then-move and would break AD-9's atomic replace. The Android adapter uses POSIX `rename` (atomic same-fs) + `flock` for the lock; Windows uses `CREATE_NEW` + sharing violation as the live-holder signal.
- `close()` now reports a failed final flush on both adapters (the story-1 silent-flush-loss defect); the destructor flush remains silent by contract, with close() as the reported path.
- Autosave restore policy: the autosave exists only while it is newer than the last explicit save (an explicit save deletes it), so `openOrRestore` prefers it whenever present; a corrupt autosave falls back to the project file with a visible log.
- Autosave timing is exercised via an injected clock (`tick(nowSeconds)`); the 30 s real-time interval itself was never awaited on device.
- Asset fixture references in tests and the Android smoke are registered by direct doc mutation — no asset command exists until the library stories; command discipline for assets arrives with them.
- The lock protocol has a tiny documented close→remove race (single-user v1); stale-lock takeover covers the crash case.
- Device verification (2026-11-26, Fold7 `RFCY71NTX8Y`, debug APK): `gradlew assembleDebug` green under the NDK first-party `-Werror`; `adb logcat -s GridController` shows the consume smoke resolving — fresh-port reopen with identical content, `relink: 1 asset(s) resolved by hash`, autosave restored as a complete, undo-consistent state, no errors.
- Windows verification: `/W4 /WX` clean build; `gc_core_tests` 23 cases / 523 assertions green; console smoke exit 0 with no visible-reason lines.
- Review round (2026-11-26): 36 findings triaged — 21 patch groups applied (restore policy now prefers the autosave whenever present, with a corrupt-autosave fallback to the project file; revision-based dirty tracking; command/record/load validation symmetry; close-failure injection seam; lock re-entrancy, autosave-slot collision, hash canonicalisation, UTF-8 and `.tmp` guards), 3 defers (Android adapter automated coverage, `doc()` mutability at story 4, real autosave timer at the first UI shell), 2 rejected; no loopback. Post-patch verification: 34 cases / 587 assertions green, Windows smoke exit 0 (one transient exit-1 was endpoint contention on the story-1 tone leg — the visible-refusal path fired correctly), `assembleDebug` green, on-device smoke re-run resolving with the patched code.

## Spec Change Log

## Review Triage Log

| # | Layer | Location | Finding | Verdict | Evidence / disposition |
|---|-------|----------|---------|---------|------------------------|
| 1 | blind-hunter | spec Implementation Notes vs `deferred-work.md` | Assertion count "523" vs "526" for the same test run — one is stale | low | Verified by re-run: 23 cases / 523 assertions. The ledger entry (this story's own append) carries 526. Group P20 → patch (correct the number). |
| 2 | blind-hunter | `ProjectController.cpp` openOrRestore / `ProjectController.h` comment | "A corrupt autosave falls back to the project file" is promised but unimplemented — with the project file absent, a corrupt autosave is a hard refusal | medium | Verified: no fallback path exists. Same root cause as #9/#32/#34/#36 (restore policy). Group P1 → patch. |
| 3 | blind-hunter | `ProjectController` dirty tracking | `totalCommands_` moves only on push: after `undo()` the doc diverges from disk while `hasUnsavedChanges()` is false; tick skips the autosave | medium | Verified: undo/redo never touch `totalCommands_`. Group with #27 (EC-7). Group P2 → patch. |
| 4 | blind-hunter | `ProjectController::autosavePathFor` | Autosave keyed on file name only — two same-named projects in different dirs collide on one autosave slot | low | Verified. Group with #23 (EC-3). Group P6 → patch. |
| 5 | blind-hunter | `DocCommands.h` apply()s | Commands skip the load codec's validation (tempo > 0, level 0..1000, pan −100..100) — a command can save a container the loader refuses | medium | Verified: no range checks in apply(). Group with #25/#26 (asymmetric validation contracts). Group P3 → patch. |
| 6 | blind-hunter | `ProjectDoc::operator==` | `juce::var` equality on placeholder sections is pointer identity for objects — round-trip equality silently weakens once later stories store real objects | low | Verified. Group P19 → patch (deep-compare placeholders by serialized JSON text). |
| 7 | blind-hunter | `ProjectDoc.h` Track comment | "Ids assigned once by the core, never recycled" overstates — ids are caller-minted literals; only duplicate-id rejection exists | low | Verified. Group P18 → patch (correct the comment; the allocator arrives with the track-owning story). |
| 8 | blind-hunter | `ProjectController::create/open` | Opening while a project is already open overwrites `lockHandle_`/`lockPath_` — previous lock leaked, open doc destroyed | low | Verified. Group with #24 (EC-4). Group P5 → patch. |
| 9 | blind-hunter | `ProjectController::saveTo` + header | Crash between the explicit write and autosave removal leaves a stale autosave `open()` never cleans; header's prefer-autosave contradicts the project-file-first code | medium | Verified. Same root cause as #2/#32/#34/#36 (restore policy). Group P1 → patch. |
| 10 | blind-hunter | `Container.cpp` / `LibraryIndex` / `ProjectTests.cpp` | `readAllUtf8` implemented three times — duplicated chunked-read + load-guard loop | low | Verified. Group P7 → patch (consolidate beside `AtomicFile.h`). |
| 11 | blind-hunter | `Container::load` / `UndoStack::restoreHistory` | 64 MB load guard untested (limit not injectable); unknown-op history refusal unexercised | low | Verified. Group P8 → patch (injectable limit + one unknown-op test). |
| 12 | blind-hunter | `AppFsAdapter` | Zero unit-test coverage — POSIX lock/takeover and rename atomicity verified only by the on-device smoke | low | Verified: `gc_core_tests` links only PlainFsAdapter. Group with #35 (VG-3). Defer. |
| 13 | blind-hunter | `AppFsAdapter::rename` | No directory fsync — power loss (not process death) is not durable; Windows arm uses WRITE_THROUGH | low | The data flush IS checked; a lost rename reverts to the old complete file — the safe outcome, never torn. Negligible on a battery-powered personal device. Rejected per the low rule. |
| 14 | blind-hunter | `AppFsAdapter.cpp` | `std::numeric_limits` used without `<limits>` — compiles only transitively | low | Verified. Group P15 → patch (add the include). |
| 15 | blind-hunter | `ProjectDoc::docToVar` | Save trusts the doc's public `formatVersion` — a mutated field saves a container this build's loader refuses | low | Verified. Group P16 → patch (force `kCurrentFormatVersion`). |
| 16 | blind-hunter | `QuiescenceGate` deferred latch | Single string latch: a second `deferRequest` overwrites the first; tick dispatches on the label | low | Verified. Group with #29 (EC-9). Group P9 → patch (flag pair + clear on close). |
| 17 | blind-hunter | `ProjectController::doc()` | Mutable doc accessor makes AD-10 unenforceable; smokes bypass the stack through it | low | Real but a deliberate, documented fixture seam (no asset command exists until the library stories). Defer (settle at story 4: asset commands land, `doc()` goes const). |
| 18 | blind-hunter | placeholder serialization | Sketch shows `{}`; the codec writes void vars → `"patterns":null` | low | Verified. Group P17 → patch (initialize empty-object vars). |
| 19 | blind-hunter | shells | No real timer wires `tick()` — the 30 s interval exists only via injected clocks | low | True; the shell smokes are throwaway by the frozen Never list. Defer (wire the real timer in the first UI-shell story). |
| 20 | blind-hunter | cosmetics | Missing trailing newlines; double anonymous namespace in SpikeUi; `makeTrack` ×3; `win32Error` prints a numeric code without message text | low | Partial: newlines + namespace merge + FormatMessage text (the spine's visible-reason convention) → Group P21 patch. `makeTrack` hoisting rejected (cross-shell coupling for a 5-line helper). |
| 21 | edge-case | `AtomicFile.h:27` | A project named `*.tmp` collides with the temp path — write-open deletes that sibling before the rename destroys it | low | Verified. Group P10 → patch (refuse saving a path ending in the temp suffix). |
| 22 | edge-case | `ProjectController::loadFrom` | `openReadonly` runs `removeStaleTemp` without the lock — a read-only instance can delete the live holder's in-flight temp | low | Verified: consequence is a visible failed save on the holder (atomicity holds). Group P11 → patch (skip stale-temp cleanup when no lock is held). |
| 23 | edge-case | `autosavePathFor` | Same-name autosave collision (duplicate of #4) | low | Carried into Group P6 → patch. |
| 24 | edge-case | `create/open` re-entry (duplicate of #8) | Lock leak on double-open | low | Carried into Group P5 → patch. |
| 25 | edge-case | `ProjectDoc.h` trackFromVar | Insert slot accepts any integer — no range check like sends have | low | Verified. Group with #5/#26. Group P3 → patch. |
| 26 | edge-case | `makeCommandPairFromRecord` | Restored setTempo/setTrackMixer records accept values the doc codec refuses — redo after restore can write an unloadable doc | medium | Verified. Group P3 → patch (validate records too). |
| 27 | edge-case | `hasUnsavedChanges` | Undo/redo change the doc without a dirty signal (duplicate of #3, suggests a depth-sum comparison) | medium | Verified, but the suggested sum is invariant under undo — the fix must be a revision counter (`totalCommands_ − redoDepth()`). Group P2 → patch. |
| 28 | edge-case | `tick` | A backward clock jump stalls the autosave until the clock re-passes the old stamp | low | Verified. Group P12 → patch (resync on `now < last`). |
| 29 | edge-case | `close` | A deferred explicit save survives close() and fires against the next open's tick | low | Verified. Group with #16. Group P9 → patch. |
| 30 | edge-case | `LibraryIndex` register/lookup | Hashes differing only in case register as distinct — same content relinks missing | low | Verified. Group P13 → patch (lowercase canonical form, documented for story 4). |
| 31 | edge-case | `readAllUtf8` | Invalid UTF-8 substituted silently (U+FFFD) instead of refused | low | Verified — a substituted file that still parses as JSON loads with corrupted names. Group P14 → patch (`isValidString` guard). |
| 32 | edge-case | `openOrRestore:211-212` (claim, high confidence) | Code prefers the project file whenever it exists; documented policy prefers the autosave whenever present | medium | Verified TRUE. Same root cause as #2/#9/#34/#36. Group P1 → patch (code must match the documented policy and the frozen AC: "the last autosave restores"). |
| 33 | verification-gap | `PlainFsAdapter::close` / `AppFsAdapter::close` | The close-flush settlement is unverifiable: `InjectingFs` cannot fail a close, the "temp close failed" arm is untested — reverting close() to story-1's body ships green | medium | Pre-verified. Group P4 → patch (close-failure injection + assertions). |
| 34 | verification-gap | `openOrRestore` | Never tested with both the project file and a newer autosave present — the case where the restore-source choice matters | medium | Pre-verified. Group P1 → patch (add the both-exist test pinning the source). |
| 35 | verification-gap | `AppFsAdapter` | The Android adapter's port contract is protected only by a smoke whose failures fail nothing | low | Pre-verified; disposition defer. No Android test target exists; the on-device smoke was the owner-scoped Android verification for this story. Defer. |
| 36 | verification-gap | `openOrRestore` other-findings | Code contradicts its documented contract; the corrupt-autosave fallback claim does not hold | medium | Same root cause as #2/#9/#32/#34. Group P1 → patch. |

Routing summary: no intent_gap, no bad_spec — no loopback; `review_loop_iteration` stays 0. Patch groups P1–P21 → the implementation subagent. Defer: #12/#35 (Android adapter automated coverage), #17 (`doc()` mutability → const at story 4), #19 (real autosave timer at the first UI shell). Rejected: #13 (dir fsync — safe failure mode, negligible), #20 partial (makeTrack hoisting).

## Design Notes

Doc sketch (field names are code-owned; this fixes only the shape):

```json
{ "format_version": 1, "sample_rate": 48000, "tempo": 120000,
  "tracks": [ { "id": 1, "name": "...", "level": 100, "pan": 0, "sends": [], "inserts": [] } ],
  "assets": [ { "hash": "<hex>" } ],
  "patterns": {}, "clips": {}, "arrangement": {} }
```

Autosave policy (planning decision, owner-renegotiable): interval constant in `Constants.h` (30 s default); the timer's request is evaluated by the quiescence gate; autosave writes the same atomic container format under the app-scoped directory; every autosave, open, and refusal logs through `IPlatformServicesPort::log`. Explicit save writes the project's own logical path.

## Verification

**Commands:**
- `& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release` -- expected: configure succeeds
- `cmake --build build` -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all `gc_core_tests` cases green
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: the console smoke prints create/edit/undo/save/reopen/autosave-restore with no visible-reason lines
- `gradlew assembleDebug` from `shells/android/` in story 2's wrapped VS+JBR shell, then `adb logcat -s GridController` -- expected: APK builds and the on-device open/autosave smoke resolves

**Manual checks (if no CLI):**
- None beyond the smoke output if all commands pass. The owner's device check is a Windows-saved project + index copied into the app-scoped dir, opened on the Fold7 with the relink report resolving.

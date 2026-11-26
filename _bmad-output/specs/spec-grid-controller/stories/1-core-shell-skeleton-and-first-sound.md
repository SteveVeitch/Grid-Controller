---
title: 'Story 1 — Core/shell skeleton and first sound'
type: 'feature'
created: '2026-11-26'
status: 'done'
route: 'dispatch'
baseline_commit: 207684ced8b6c6a802b5e97f65ea8d93c23ca213
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** The repo has no application code. Story 1 must prove the build topology (one CMake core consumed by shells, AD-14) and the exclusive-mode Windows audio path end to end, before any user-facing capability is built.

**Approach:** Create the `gc_core` static-library target and the Windows test-bed exe. The core defines the hexagonal port interfaces (audio I/O, file access, platform services), the fixed thread-inventory contract, the budget constants, and a deterministic test-tone source; the Windows shell implements the audio-I/O and file-access ports with WASAPI-exclusive playback of the tone. No user features.

## Boundaries & Constraints

**Always:**
- AD-14: one CMake core; the Windows shell consumes the same core sources — no forked core logic.
- AD-3: audio callback does no allocation, locking, file I/O, or blocking wait. Thread inventory is fixed: one UI thread, one engine thread, one RT callback, bounded analysis workers (story 1 instantiates only UI thread + RT callback; the engine thread arrives with story 5).
- AD-8: budget constants (48 kHz default rate, 128–256 frame buffers, 64 voices, 8 tracks, 4+2 inserts, 512 MB pool) are defined once in the core, identical for both targets.
- AD-7: strict IEEE build — no fast-math; controlled FMA contraction.
- Naming: namespaces `gc::core::*` with one namespace per module (`io`, `engine`, …); every refusal surfaces a visible reason string.
- Exclusive-mode denial falls back to WASAPI shared with a visible latency warning (platform-targets Windows obligation).

**Never:**
- No user features: no UI, no project model, no engine, no samples, no sequencing.
- No platform path APIs or WASAPI headers inside `core/` — platform code lives only in `shells/windows/`.
- No Android shell work (story 2), no ASIO, no sample-rate above 48 kHz, no 96 kHz.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Exclusive open succeeds | Free WASAPI device | 440 Hz tone plays; console reports mode, rate 48 kHz, buffer frames (128–256) | N/A |
| Exclusive denied | Device held by another app | Stream opens in shared mode; printed warning names the reason and latency impact | Visible, never silent |
| Device change mid-tone | Default device unplugged | Stream reopens, tone phase/sample counter continues, no crash | Log line on reopen |
| Port-level file failure | `IFileAccessPort` open of missing path | Error status with reason string returned through the port; no exception crosses the core boundary | Visible reason |

</frozen-after-approval>

## Code Map

No application code exists yet — this story creates the initial tree (spine Structural Seed):

- `CMakeLists.txt` -- root: JUCE 9.0.6 via FetchContent (pinned tag), strict-IEEE flags, adds `core/`, `shells/windows/`, `tests/`
- `core/CMakeLists.txt` -- `gc_core` static lib: headless JUCE modules only (`juce_core`, `juce_audio_basics`), no `juce_audio_devices`
- `core/io/` -- port interfaces `IAudioIoPort.h`, `IFileAccessPort.h`, `IPlatformServicesPort.h`; `ThreadRoles.h` (AD-3 inventory contract); `TestToneSource.{h,cpp}` (core-side deterministic tone, implements the audio port's client callback)
- `core/Constants.h` -- AD-8 budget constants, defined once
- `shells/windows/` -- `main.cpp` (JUCE console exe, UI thread), WASAPI audio adapter (exclusive-first, shared fallback), `PlainFsAdapter` (implements `IFileAccessPort`: open/read/write/enumerate per AD-11)
- `tests/` -- doctest (FetchContent) runner: tone determinism, FS-port round-trip

Do not modify: `_bmad-output/` planning artifacts (SPEC.md is derived from its memlog — never hand-edit), `_bmad/`, `.agents/`.

## Tasks & Acceptance

**Execution:**
- [x] `CMakeLists.txt`, `core/CMakeLists.txt` -- root + core targets, JUCE 9.0.6 FetchContent, `/W4 /WX`, `/fp:precise`, C++20 -- AD-14 + AD-7
- [x] `core/Constants.h` -- budget constants once -- AD-8
- [x] `core/io/` -- three port interfaces, `ThreadRoles.h`, `TestToneSource` -- hexagonal ports + AD-3 inventory
- [x] `shells/windows/` -- WASAPI adapter (exclusive-first, visible shared fallback, device-change reopen), `PlainFsAdapter`, console `main.cpp` -- AD-1 platform code isolated here
- [x] `tests/` -- doctest runner: tone bit-determinism, FS-port round-trip + missing-file reason -- proves core testability without platform deps

**Acceptance Criteria:**
- Given a clean configure, when building, then `gc_core` and the Windows exe build warning-free with MSVC C++20 strict-IEEE settings.
- Given a free output device, when the exe runs, then the 440 Hz tone is audible through WASAPI exclusive mode at 48 kHz with buffer within 128–256 frames, and the console reports mode/rate/buffer.
- Given exclusive mode is unavailable, when the exe runs, then it plays via shared mode with a visible warning naming the reason.
- Given `ctest` runs, then the tone source is bit-identical across runs and the FS-port round-trip and error-reason tests pass.
- Given the callback path in the shell adapter, then inspection shows no allocation, lock, file I/O, or blocking wait (AD-3).

## Implementation Notes

- Orchestrator correction (2026-11-26, step-03 audit): `kMaxSendsPerTrack = 2` misread the budget. Sources (platform-targets compute table, AD-5): inserts are 4 per track + 2 master, send buses are 4. Constants are now `kMaxInsertsPerTrack = 4`, `kMaxMasterInserts = 2`, `kMaxSendBuses = 4`; budget test updated to assert all three.

- Toolchain (verified 2026-11-26): VS 18 Community at `C:\Program Files\Microsoft Visual Studio\18\Community` (newer than the spine's VS 2022 minimum), bundled CMake 4.3.1 + Ninja — `cmake` is NOT on PATH; invoke via the bundled path or a VS dev shell.
- JUCE acquisition is FetchContent (no local JUCE exists); first configure needs network.
- Tone toggling/termination: exe runs a fixed 10 s then exits 0; no GUI in this story (console proof of topology; the shared `ui/` tree arrives with later stories).
- SPSC queue / snapshot primitives are deliberately deferred to story 5 (engine core); story 1 pins only the inventory contract.

## Spec Change Log

## Review Triage Log

| # | Layer | Location | Finding | Verdict | Evidence / disposition |
|---|-------|----------|---------|---------|------------------------|
| 1 | verification-gap | story Verification + `tests/CoreTests.cpp:103` | Reopen contract not covered by any test; the cited "unit test" never compiles or runs the adapter | verified → defer | Pre-verified: test target compiles only CoreTests + PlainFsAdapter; a counter reset would keep ctest green. Adapter path needs a live device or mock harness; core half is pinned. Deferred. |
| 2 | verification-gap | `WasapiAudioPort.cpp:773` | `planes[8]` overflow when shared fallback adopts >8 channels | medium | Confirmed: adopted `nChannels` is unbounded (closest-match :528, mix :557), `scratch_` sized to it :249, `renderChunk` loops over `planes[8]`. Group A → patch. |
| 3 | verification-gap | `PlainFsAdapter.cpp:71,104` | Oversize-refusal reason casts byte count to `(int)` — wraps negative above INT_MAX | low | Confirmed: branch only runs above INT_MAX. Group B → patch. |
| 4 | blind-hunter | `WasapiAudioPort.cpp` renderChunk | `float* planes[8]` fixed array; adopted channel count unbounded → stack overrun | medium | Same defect as #2. Group A → patch. |
| 5 | blind-hunter | `WasapiAudioPort.cpp` open/teardown | `currentInfo()` reports a dead stream after failed open (info_ only zeroed in close()) | low | Confirmed: `teardownStream()` keeps `info_`; doc promises zeros while closed. Group C → patch. |
| 6 | blind-hunter | `main.cpp:85` | Poll results discarded `(void)` — device-loss stream death stops tone with no reason printed | low | Confirmed: failure reason returned but never logged; close() log lacks the why. Group D → patch. |
| 7 | blind-hunter | `PlainFsAdapter.cpp:71,104` | `(int)` cast wraps the byte count in oversize refusal reasons | low | Same defect as #3. Group B → patch. |
| 8 | blind-hunter | `CMakeLists.txt:33` | Non-MSVC applies `-Werror` globally — JUCE/doctest headers unprotected for NDK builds | maybe-false | Needs story-2 NDK configure to settle; build breakage if true (medium). Deferred, unverified. |
| 9 | blind-hunter | `WasapiAudioPort.cpp` open/poll | No try/catch on audio port — OOM throws cross the boundary | low | bad_alloc only under OOM (process-doomed); fix adds guard complexity → rejected per low rule. |
| 10 | blind-hunter | `tests/CoreTests.cpp` | Phase wrap (n % 48000) never exercised — all spots < 48000 | low | Confirmed: max position 25599. Group G → patch. |
| 11 | blind-hunter | `tests/CoreTests.cpp` | 440 Hz / 0.2 constants never directly pinned — golden test uses constants on both sides | low | Confirmed: a typo'd constant passes. Group H → patch. |
| 12 | blind-hunter | `TestToneSource.cpp:14` | `prepare(0.5)` → wrap==0 → `n % 0` UB | low | Confirmed: guard is `> 0.0`. Group F → patch. |
| 13 | blind-hunter | `PlainFsAdapter` | `readWrite` refusal documented but untested | low | Confirmed: no test covers the refusal. Group L → patch. |
| 14 | blind-hunter | `IFileAccessPort` | No flush/exists/entry-type surface; close() can't report failed flush | low | True but port growth belongs to consuming stories (3/4/15); not this story's deliverable. Deferred (group O). |
| 15 | blind-hunter | `WasapiAudioPort.h:60` | `RtSession::exclusive` written, never read | low | Confirmed via search: set at cpp:271, read nowhere. Group I → patch. |
| 16 | blind-hunter | `TestToneSource.cpp` | `getWritePointer(ch)` inside the per-sample inner loop | low | Confirmed. Group J → patch. |
| 17 | blind-hunter | `WasapiAudioPort.cpp` makeExtensible | Stereo channel mask emitted for 3–8 channel formats | low | Confirmed: mask is stereo for any ≥2. Group A → patch (same fix site as #2). |
| 18 | blind-hunter | `WasapiAudioPort.cpp` probe loop | Open-time probes render audible chopped bursts (~6×120 ms); counter inflation overstated in final log | low | Confirmed: probes render the real tone through the client. Group M → patch. |
| 19 | blind-hunter | `WasapiAudioPort.cpp` pollDeviceChange | ok with empty reason on no-change/retry-window contradicts doc | low | Confirmed: doc says "ok with a reason string describing what happened". Group K → patch. |
| 20 | blind-hunter | `PlainFsAdapter.cpp:34` | Duplicate write-open silently deletes the file under the earlier handle | false | Windows cannot delete a file with an open stream handle (no FILE_SHARE_DELETE); `deleteFile()` fails and line 36 returns a visible "could not replace" failure. |
| 21 | blind-hunter | spec Verification | Bare `cmake --build` commands contradict the "not on PATH" note | low | Fix is a spec edit → rejected by rule; Implementation Notes already name the dev-shell/bundled-path workaround. |
| 22 | blind-hunter | `.gitignore`/tests | build/ not ignored; fixed temp name collides under `ctest -J` | false | Repo .gitignore already excludes `build/` (pre-existing, line 38); one test binary, single-threaded cases, per-user TEMP — collision contrived. |
| 23 | blind-hunter | diff artifact | Em-dashes render as mojibake in the patch | false | pwsh Out-File encoding of the review artifact, not part of the change; sources verified UTF-8. |
| 24 | edge-case | `TestToneSource.cpp:10` | rate in (0,1) → modulo-by-zero in RT thread | low | Same defect as #12. Group F → patch. |
| 25 | edge-case | `TestToneSource.cpp:11` | Amplitude unguarded — NaN/inf passes; PCM16 cast of NaN undefined | low | Confirmed: stored unguarded. Group F → patch. |
| 26 | edge-case | `WasapiAudioPort.cpp:528,557` | Shared fallback adopts >8 channels → `planes[8]` overflow | medium | Same defect as #2. Group A → patch. |
| 27 | edge-case | `WasapiAudioPort.cpp` open/teardown | Stale `info_` after failed reopen — zeros contract violated | low | Same defect as #5. Group C → patch. |
| 28 | edge-case | `WasapiAudioPort.cpp:827` | Device invalidated while default endpoint id unchanged → pump hot-spins, never reopens | maybe-false | All observed unplug paths change the id or fail the query; a same-id invalidation is unproven — medium if true. Deferred, unverified: settle with an error-threshold reopen design or story-2 device tests. |
| 29 | edge-case | `WasapiAudioPort.cpp` close | close() leaves `client_` set → pollDeviceChange reopens a closed stream | low | Confirmed: `client_` not cleared; a poll 1 s later reopens. Group E → patch. |
| 30 | edge-case | `WasapiAudioPort.cpp` rate adoption | Off-rate device → tone pitch shifts (no client re-prepare) | low | Real only when a device forces a non-48k rate; AD-12 assigns device-rate conversion to the output backend (engine stories); story 1 warns visibly. Deferred (group P). |
| 31 | edge-case | `PlainFsAdapter.cpp:128` | close() reports success while a failed final flush loses buffered bytes | low | Same root as #14 (missing flush surface). Deferred (group O). |
| 32 | edge-case | `PlainFsAdapter.cpp:71,104` | Oversize byte count prints a wrapped negative value | low | Same defect as #3. Group B → patch. |
| 33 | edge-case | story AC2 | "Buffer within 128–256" unmeetable on the G560's 10 ms exclusive quantum (grants 3840) | verified → defer | My runs confirm: 3840-frame grant with the loud AD-13 warning — code does what AD-13 demands; the budget-vs-device decision is the owner's. Deferred. |

Routing summary: Group A (#2/#4/#17/#26, medium) → patch · Group B (#3/#7/#32, low) → patch · Group C (#5/#27, low) → patch · Group D (#6, low) → patch · Group E (#29, low) → patch · Group F (#12/#24/#25, low) → patch · Group G (#10, low) → patch · Group H (#11, low) → patch · Group I (#15, low) → patch · Group J (#16, low) → patch · Group K (#19, low) → patch · Group L (#13, low) → patch · Group M (#18, low) → patch · Defer: #1 (reopen coverage), #8 (NDK -Werror), #14/#31 (FS flush surface), #28 (same-id invalidation), #30 (off-rate), #33 (device quantum vs AC2). Rejected: #9, #20, #21, #22, #23. No intent_gap, no bad_spec — no loopback; `review_loop_iteration` stays 0.

## Verification

**Commands:**
- `& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release` -- expected: configure succeeds, JUCE 9.0.6 fetched
- `cmake --build build` -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all core tests pass
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: audible tone, console reports `mode=exclusive|shared`, rate, buffer

**Manual checks (if no CLI):**
- Audible tone and audible clean fallback warning (headphones/speakers).
- Read the adapter's callback path to confirm AD-3 compliance.
- Device-change reopen end to end (unplug/replug or switch default device mid-tone): stream reopens, tone phase and sample counter continue, log line appears. The tone-continuation contract is unit-tested ("tone phase and sample counter continue across a stream reopen"); the physical unplug itself needs hardware and is the owner's check.

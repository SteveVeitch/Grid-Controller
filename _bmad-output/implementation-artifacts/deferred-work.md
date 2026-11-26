# Deferred Work

<!-- Append-only ledger. Each entry: source_spec, summary, evidence. -->

- source_spec: `_bmad-output/specs/spec-grid-controller/stories/1-core-shell-skeleton-and-first-sound.md`
  summary: The device-change reopen contract (continuous sample counter / tone phase through `WasapiAudioPort`) is not covered by any test that runs the adapter.
  evidence: `gc_core_tests` compiles only CoreTests.cpp + PlainFsAdapter.cpp; no test references `WasapiAudioPort`/`continuousSamplePosition`/`renderedSamplePosition`, so a counter reset in open()/close() would keep ctest green. Settle with a mockable audio-port harness in a later story or the owner's physical unplug check.
- source_spec: `_bmad-output/specs/spec-grid-controller/stories/1-core-shell-skeleton-and-first-sound.md`
  summary: Non-MSVC builds apply `-Wall -Wextra -Werror` globally with no `-isystem` treatment of JUCE/doctest headers — the story-2 NDK build may trip on third-party warnings.
  evidence: maybe-false, medium if true (build breakage). Settle at the first Android configure (story 2): if NDK clang emits third-party warnings, add `-isystem`/SYSTEM includes for fetched deps in the root CMakeLists.
- source_spec: `_bmad-output/specs/spec-grid-controller/stories/1-core-shell-skeleton-and-first-sound.md`
  summary: `IFileAccessPort` lacks flush/exists/entry-type surface — `close()` relies on destructor flushing and always reports success, so a failed final flush (disk full) loses buffered bytes silently.
  evidence: Real but the port is deliberately minimal in story 1 (open/read/write/enumerate per the Code Map); consuming stories 3 (serializer/atomic saves), 4 (import), and 15 (streaming) extend the port and must add flush reporting and entry typing when they do.
- source_spec: `_bmad-output/specs/spec-grid-controller/stories/1-core-shell-skeleton-and-first-sound.md`
  summary: Device invalidated while the default endpoint id stays unchanged → RT pump spins on failing GetCurrentPadding and the stream never reopens.
  evidence: maybe-false, medium if true (silent dead audio + hot spin). Every observed unplug path either changes the endpoint id or fails the query; settle with an error-threshold reopen design or story-2 on-device tests.
- source_spec: `_bmad-output/specs/spec-grid-controller/stories/1-core-shell-skeleton-and-first-sound.md`
  summary: A device that forces a non-48 kHz shared rate shifts the tone's pitch — the client callback is never re-prepared for the granted rate.
  evidence: Low: AD-12 assigns device-rate conversion to the output backend (engine stories); story 1 already warns visibly ("device runs at X Hz, not the 48000 Hz default"). Re-prepare/conversion lands with the engine-rate work.
- source_spec: `_bmad-output/specs/spec-grid-controller/stories/1-core-shell-skeleton-and-first-sound.md`
  summary: AC2's "buffer within 128–256 frames" is unmeetable on the test device — the G560's 10 ms exclusive consumption quantum grants 3840 frames.
  evidence: Verified by runs (exclusive, 48 kHz, 3840-frame buffer, loud AD-13 warning with numbers, 0 device errors). The code does what AD-13 demands (report, never silently degrade); settling needs the owner's decision — a finer-quantum output device for the test bed, or accepting the documented overage.

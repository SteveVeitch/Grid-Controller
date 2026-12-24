---
title: 'Story 27 - Shared shell orchestration in ui/'
type: 'refactor'
created: '2026-12-24'
status: 'done'
route: 'dispatch'
baseline_commit: 51e5ee9
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-1-retro-2026-12-21.md'
  - '{project-root}/_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md'
  - '{project-root}/_bmad-output/README.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

# Story 27 - Shared shell orchestration in ui/

## Intent (frozen)

As the owner, I want the identical shell-orchestration twins in
`shells/windows/main.cpp` (UiSession) and `shells/android/SpikeUi.cpp`
(PadSession) moved into the shared `ui/` tree so that the A4-class drift defect
(F9: `bankNamesMirror` re-seeded on Windows only) can no longer be introduced by
editing one shell, and the shell-twin parity ratchet can come down.

Raised from the Epic 1 retrospective of 2026-12-21 (A10, F8/F9). Blueprint:
`_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md`
section 2 (story 27) and section 0.6 (measured baseline: 168 shared pairs, 137
identical, 2,365 Windows lines). Behaviour-identical: no user-facing change, no
manual change, no container change; every commit `[no-manual]`.

## Decisions (frozen)

- **D1 New shared files.** `ui/ShellOrchestration.h` / `.cpp` (namespace
  `gc::ui::shell`); `ui/` includes core and ui headers only - never a shell
  header. Both shells `using namespace gc::ui::shell;`.
- **D2 One slice per commit, gate green after each.** 27-A support helpers ->
  27-B ShellMirrors + mirror services -> 27-C preset planning -> 27-D verdict
  judges -> 27-E ImportFeedGate + reset feed -> 27-F pane feeds. Each commit
  lowers `RATCHET_MAX_IDENTICAL_LINES`, adds the moved names to
  `EXTRACTED_TO_UI`, and adjusts `MIN_SHARED_PAIRS` only when the measured
  pair count falls below it.
- **D3 27-G (the tick body) is stop-gated.** Not attempted: after A-F the two
  tick bodies still differ by platform glue (Android's
  `updatePlaybackForegroundState`, the pointer-vs-value audioPort/outputRoute
  guards) and extracting them needs a ~25-member context struct with callbacks
  for the view pushes and services; high risk on the central runtime loop with
  no shell-tick test harness. Recorded as a residual twin in the ledger.
- **D4 ShellMirrors is a struct member named `mirrors`** in each session class
  (the 12 mirror fields; the shells' usages renamed mechanically).
- **D5 `makeResetFeed` takes its two ALL-CAPS title strings from the shells.**
  Moving `"PROJECT RESET:"` / `"RESET REFUSED:"` into `ui/` would trip the
  manual generator's undocumented-label scan (it scans `ui/` only; the strings
  lived in `shells/`); the strings are byte-identical and stay at the shell call
  sites. No manual change.

## Scope

- `ui/ShellOrchestration.{h,cpp}`; `ui/CMakeLists.txt`.
- `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp` (the twins replaced by
  calls; `mirrors.*` renames).
- `scripts/shell_twin_parity.py` (ratchet 2365 -> 1873, `EXTRACTED_TO_UI`,
  `MIN_SHARED_PAIRS` 160 -> 150, one stale entry removed).
- `tests/ShellOrchestrationTests.cpp` (21 cases) + `tests/CMakeLists.txt`
  (adds the test TU and `PlainFsAdapter.cpp` for the controller fixture).

## Acceptance criteria

- AC1: All six slices committed; `python scripts/shell_twin_parity.py` OK
  (150 shared pairs, 120 identical = 1,873 Windows lines, 30 documented
  differences); `--self-test` PASS.
- AC2: Windows gate green (ctest 4/4) after every slice; golden
  `affb3e0eddf2a747` and both export goldens unchanged (no core/engine change);
  Android `build-fold7.bat` (assembleDebug) green.
- AC3: Every moved log/refusal string is byte-identical (verified by a literal
  multiset diff of the shells' diff: only the moved literals leave the shells
  and they appear verbatim in `ui/ShellOrchestration.cpp`).
- AC4: 21 new headless cases in `gc_ui_tests`, including the F9 regression
  ("the bank-name mirror re-seeds on the feed re-sync").

## Implementation Notes

Commits: `b0e7952` (27-A), `66ae393` (27-B), `60e8a10` (27-C), `a2d3608` (27-D),
`f333491` (27-E), `8d89c9c` (27-F). Tests landed in the slice commits.

| Slice | Extracted | Ratchet | Pairs / floor |
|---|---|---|---|
| 27-A | `findStep`, `findNoteRecord`, `eraseNoteRecord`, `eraseStep`, `refusalTextFor` | 2300 | 163 / 160 |
| 27-B | `ShellMirrors`, `resyncMirrorsFromFeed`, `reseedStaleProgramMirrors`, `serviceTempoMirror` | 2193 | 160 / 160 |
| 27-C | `SampleNameLookup`, `IndexSampleNameLookup<IndexT>`, `PresetPlan`, `presetRoleMappingForBank`, `planPreset` | 2129 | 158 / 158 |
| 27-D | `PresetApplyPending`, `PresetVerdict`, `judgePresetVerdict`, `ResetVerdictPending`, `ResetVerdict`, `judgeResetVerdict` | 2115 | 158 / 158 |
| 27-E | `ImportFeedGate` (`queue`/`mutate`/`take`/`clear`), `makeResetFeed`, `pushImportFeedToPane`, `pushPendingImportFeed` | 2072 | 155 / 155 |
| 27-F | `gridProgramVector`, `editorSummary`, `pushPatternToViews`, `pushLibraryFeeds`, `completeArrangeFeed` | 1873 | 150 / 150 |

Deviations from the blueprint (all behaviour-identical): the two mirror
functions take a non-const `ProjectController*` (the gate read is non-const) and
the services port (logging); `reseedStaleProgramMirrors` returns `bool changed`;
`ImportFeedGate` carries `mutate(fn)` for the locked partial-progress updates;
`makeResetFeed` takes the two title strings (D5); `pushLibraryFeeds` /
`completeArrangeFeed` take explicit arguments instead of a context struct;
`resyncMirrorsFromFeed` does not call `pushProgramsToViews()` - the shells call
it immediately after, in the original order.

Residual twins (ledgered): the tick body (27-G, stop-gated), the listener
forwarding wrappers (each shell's implementation of the Listener interfaces),
and the remaining identical pairs (1,873 lines / 120 pairs: `pushProgramsToViews`,
`pushArrangeFeed`, `tickCapture`, the verdict service wrappers, ...).

## Verification

- `python scripts/shell_twin_parity.py`: OK (150 shared pairs, 120 identical =
  1,873 windows lines, 30 documented differences); `--self-test` PASS.
- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 -
  `gc_core_tests` **371 cases / 564,644 assertions**, `gc_ui_tests` **190 /
  7,397** (21 new in `tests/ShellOrchestrationTests.cpp`),
  `manual_source_check` passed, `shell_twin_parity_check` passed.
- Goldens unchanged (no core or engine file touched by story 27).
- Android compile gate: `build-fold7.bat` (assembleDebug) green.
- Verification gaps: the shell call sites are compile-verified only (no device
  run); `pushLibraryFeeds`/`pushPatternToViews`/`editorSummary` need a `MainView`
  and are not directly tested; `pushImportFeedToPane`/`pushPendingImportFeed` are
  pinned with a null `MainView*` (the pane setter path is not exercised
  headlessly). Owner legs: install and exercise the app by touch.

## Review Triage Log

- 2026-12-24 three-lens review (heads `b0e7952`..`8d89c9c`), diff reviewed:
  - **REV-1 (INFO, verified):** string-literal multiset diff of the shells'
    diff shows only the moved literals leave the shells and they appear verbatim
    in `ui/ShellOrchestration.cpp`; the only added literal is the include path.
  - **REV-2 (LOW, accepted):** `ui/ShellOrchestration.h` includes
    `ui/MainView.h` (needed by the pane-feed signatures); the ui/ tree including
    its own headers is allowed (AD-1), though it makes the header heavier.
  - **REV-3 (LOW, documented):** 27-G (tick body) not attempted - residual twin
    with the reason above; the parity allow-list entry carries it.
  - **REV-4 (LOW, gap noted):** the shell call-site wiring has no headless
    harness (the standing shell-harness class); tests cover the extracted
    functions.
  - Gate line: ctest 4/4 green, core 371/564,644, UI 190/7,397, goldens
    unchanged, Android compile green.

- 2026-12-24 QA (verification pass, head e165421; no code changed): PASS. ui/ShellOrchestration.{h,cpp} present; tests/ShellOrchestrationTests.cpp has 21 TEST_CASE entries (claim met). Parity ratchet re-measured 1854 (<= 1873 claimed pre-28.2). Behaviour-identical: refusal literals preserved (see story 26 QA). Residual 27-G tick body remains ledgered, as claimed. Findings: (LOW, fixed) frontmatter read 'in-progress' - set to done. Shell call sites are compile-verified only (declared verification gap, unchanged). Gate figures are the ones recorded at HEAD e165421 (HANDOFF + sprint-status): gc_core_tests 371 / 564,644, gc_ui_tests 194 / 7,508, ctest 4/4 (manual_source_check and shell_twin_parity_check passed). This QA pass did NOT re-run ctest; it re-ran shell_twin_parity.py (+ --self-test) and generate_manual.py, both green.

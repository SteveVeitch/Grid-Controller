# Run: Structural hardening stories 25-28 (retro A10-A14) — 2026-12-24

## Summary
Implemented the five remaining Epic 1 retrospective action items as four stories:
story 25 (A12 three-lens review gate + A13 shell-twin parity check), story 26 (A11
god-file split of `DocCommands.h` and `Engine::applyCommand`), story 27 (A10 shared
shell orchestration into `ui/ShellOrchestration.*`) and story 28 (A14 chrome honesty
cells - the one user-facing story, with the manual master updated in the same
commits). Stories 25-27 are `done`; story 28 is `review` with owner legs W140-W143 /
F155-F158 open. Everything is committed locally and not pushed.

## Agents

### 🔧 build (primary orchestrator)
**Tools used:** shell (many), edit, write, read, grep, subagent (plan ×3, general ×1, bmad-qa ×1)
**Files changed (highlights):** `scripts/shell_twin_parity.py`, `core/MathOps.h`,
`core/project/PatternStepOrder.h`, `core/undo/DocCommands*.h` (10 new),
`core/undo/DocCommandFactory.{h,cpp}`, `core/engine/EngineApply.cpp`,
`core/engine/EngineInternal.h`, `core/engine/Engine.{h,cpp}`, `core/Constants.h`,
`core/project/ProjectController.{h,cpp}`, `ui/MainView.{h,cpp}`, `ui/Sequencer.{h,cpp}`,
`ui/ShellOrchestration.{h,cpp}`, `shells/windows/main.cpp`, `shells/android/SpikeUi.cpp`,
`docs/manual/GridController-User-Manual.md`, `_bmad-output/specs/spec-grid-controller/ui-framework.md`,
`tests/{CoreTests,ProjectTests,PadGridTests,SequencerTests,ShellOrchestrationTests}.cpp`, `tests/CMakeLists.txt`.
**Commands run:** `git log/status`, `python scripts/shell_twin_parity.py [--verbose|--self-test]`,
`build-windows.bat test` (CMAKE_BUILD_PARALLEL_LEVEL=2), `build-fold7.bat` (assembleDebug, no device),
`uv run _bmad/scripts/memlog.py append`, `python scripts/generate_manual.py`.

#### Actions
- Confirmed repo state (clean at bcb1034, hooks active, no Fold7 attached) and delegated the plan.
- Story 25: wrote `scripts/shell_twin_parity.py` (fail-closed textual twin checker: drift,
  ratchet, re-fork guard, `--self-test`), wired ctest `shell_twin_parity_check`; restored the
  review-gate and session-log rules in `_bmad-output/README.md` and ui-framework section 5 item 14; memlog 135.
- Story 26: one helper/constant home each (`MathOps.h`, `PatternStepOrder.h`, Constants), split
  `DocCommands.h` into ten domain headers verbatim, converted the 1,628-line record factory to a
  31-row op table (`DocCommandFactory.{h,cpp}`), split `Engine::applyCommand` into 29 handlers with a
  scope-aware break walker (12 loop breaks preserved after a blind conversion was caught by the gate),
  replaced raw hex colours with `PadUiColours` tokens. Zero behaviour change, goldens unchanged.
- Story 28.1: added `ProjectController::saveState` (atomic revision + lastWriteWasAutosave) and two tests.
- Story 28.0: `MainView::chromeCells()` seam + V1 measurement (notice slot 0 px at 748 px).
- Story 28.2: 24 px status line (layout L1), output route name replacing `Master`, message slot
  regains width, `shell::serviceOutputRoute` + `fillStreamCells`; manual chapters 1, 2, 10, 11, 12,
  15; ui-framework 3/4/5 item 15; memlog 136-137; parity ratchet 1873 -> 1854.
- Story 28.3: `Sequencer::noteMoveRefusal`, `TransportState::paneRefusalText`,
  `shell::servicePaneRefusal` (30-tick latch), manual chapter 4 sentence.
- Bookkeeping for all stories (story files, stories.yaml, sprint-status, epic-1, deferred-work
  appends, hands-check rows W140-W143 / F155-F158, HANDOFF, architecture memlog 59-60).
- After QA: fixed two LOW manual wording findings and one ui-framework word, re-ran the gate.

#### Narrative
The session followed the orchestrator workflow (plan -> implement -> test -> QA). The main
engineering risk was the pure-move refactors of story 26 and 27: every commit was gated (Windows
ctest 4/4 plus the Android assembleDebug compile check) and the goldens stayed identical. Story 28
was the only user-facing change; its manual updates shipped in the same commits and
`manual_source_check` passed. The final gate is green at HEAD (`gc_core_tests` 371 / 564,644,
`gc_ui_tests` 194 / 7,508, ctest 4/4).

### 📋 plan (subagent)
**Tools used:** read, grep, shell, write (into its plan directory; blueprint copied into the repo by build)
**Files changed:** `_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md` (1,012 lines)
**Commands run:** read-only scans of the repo; a throwaway twin-similarity scanner.

#### Actions
- Produced the four-story split (25 = A12+A13, 26 = A11, 27 = A10, 28 = A14), the file-by-file
  blueprint, the A14 manual impact table, the test plan and the risk/stop-condition list.
- Measured the twin baseline (168 shared pairs, 137 identical, 2,365 lines), the `DocCommands`
  layout, the colour-token map and the strip geometry (finding V1).

#### Narrative
The blueprint anchored every claim to file:line and recorded corrections to the retro's sizes
(e.g. `kMinPan`/`kMaxPan` already existed in Constants.h; the factory is 1,628 lines / 31 ops).

### 🌐 general (subagent, story 27)
**Tools used:** read, edit, write, shell (build/test/git), grep
**Files changed:** `ui/ShellOrchestration.{h,cpp}`, `ui/CMakeLists.txt`, `shells/windows/main.cpp`,
`shells/android/SpikeUi.cpp`, `scripts/shell_twin_parity.py`, `tests/ShellOrchestrationTests.cpp`, `tests/CMakeLists.txt`
**Commands run:** `build-windows.bat test` per slice, `build-fold7.bat` per slice, `python scripts/shell_twin_parity.py`, git commits.

#### Actions
- Six slices (27-A..27-F) extracting support helpers, ShellMirrors + mirror services, preset
  planning, verdict judges, ImportFeedGate + reset feed and pane feeds; 21 new test cases; ratchet
  2365 -> 1873; `EXTRACTED_TO_UI` updated per slice; 27-G tick body left as a documented residual.
- Reported nine behaviour-identical deviations (e.g. non-const controller pointer, `makeResetFeed`
  title strings kept at the shell call sites for the manual label scan).

#### Narrative
Every slice committed with both gates green; the acceptance-checked literal diff later confirmed
no string changed.

### 🔍 bmad-qa (subagent, QA pass)
**Tools used:** read, grep, shell (git diff/show, parity + manual generator runs), edit, write
**Files changed:** story 25-28 Review Triage Logs, story frontmatter statuses, `HANDOFF.md` (QA verdict line)
**Commands run:** `git diff bcb1034..HEAD`, `git show bcb1034:core/undo/DocCommands.h`, `python scripts/shell_twin_parity.py [--self-test]`, `python scripts/generate_manual.py`.

#### Actions
- Verified acceptance criteria per story; checked 567/567 refusal-string literals survived the
  split; confirmed container version 12 and that deferred-work.md was tail-appended only.
- Verdicts: 25 PASS, 26 PASS, 27 PASS, 28 PASS WITH FINDINGS (F-1/F-2 LOW manual wording, F-3 INFO
  ui-framework "output meter"); committed `dedb95b`.

#### Narrative
No code defects found in the session's changes; the three documentation nits were fixed by the
orchestrator afterwards.

## Test Results
✅ `build-windows.bat test` (CMAKE_BUILD_PARALLEL_LEVEL=2) at HEAD: ctest 4/4 passed —
`gc_core_tests` 371 cases / 564,644 assertions; `gc_ui_tests` 194 cases / 7,508 assertions;
`manual_source_check` passed; `shell_twin_parity_check` passed (149 shared pairs, 119 identical =
1,854 windows lines, 30 documented differences). Golden `affb3e0eddf2a747` and both export goldens
unchanged. `python scripts/shell_twin_parity.py --self-test` PASS. `build-fold7.bat` (assembleDebug,
no device) green after every Android-touching commit.

## Commits
- 04a83b4 test(shell): add shell-twin parity check (story 25, retro A13)
- 6c09f10 docs(process): restore the three-lens review gate and session-log rule (story 25, retro A12)
- 2c49f39 refactor(core): one home for command ranges, divFloor and the step order (story 26.1)
- 21d354a refactor(core): split DocCommands.h by domain (story 26.2)
- c03e6b3 refactor(core): table-driven persisted-history factory (story 26.3)
- 6fad530 refactor(engine): per-command-kind apply handlers (story 26.4)
- 3834d0f refactor(ui): replace raw hex colours with the section 2 tokens (story 26.5)
- 04b89db docs(story-26): bookkeeping
- 9087b69 feat(core): read-only save state for the chrome (story 28.1)
- 51e5ee9 docs(plan): story 25-28 structural hardening blueprint
- b0e7952, 66ae393, 60e8a10, a2d3608, f333491, 8d89c9c refactor(shell): story 27-A..27-F
- 5a60670 docs(story-27): bookkeeping
- b1e41fa test(ui): expose the transport strip's data-cell rects (story 28.0)
- e36b962 feat(ui): output route, device buffer and save state in the transport strip (story 28.2)
- cc9207e fix(ui): name the refused note move in the message slot (story 28.3)
- e165421 docs(story-28): bookkeeping
- dedb95b docs(qa): story 25-28 QA verdicts
- 3fa96f2 docs(manual): QA wording fixes for the chrome cells

## Notes
- Owner legs OPEN: W140-W143 (Windows), F155-F158 (Fold7, incl. layout L1 confirmation on the
  cover); previous open legs W53, W137-W139, F153-F154, F25-F30 and owner calls Q-a/Q-b/Q-c,
  A9 confirmation, 2.2 layout confirmation unchanged.
- Residual twins ledgered: 27-G tick body, listener wrappers, 120 identical pairs (1,854 lines).
- Not pushed (local commits only); the pre-push guard will pass because the manual changed and
  `[no-manual]` tags are on the non-manual commits.

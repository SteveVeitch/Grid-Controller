---
title: 'Story 25 - Process gates: three-lens review and shell-twin parity'
type: 'process'
created: '2026-12-24'
status: 'done'
route: 'dispatch'
baseline_commit: bcb1034
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-1-retro-2026-12-21.md'
  - '{project-root}/_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md'
  - '{project-root}/_bmad-output/README.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
---

# Story 25 - Process gates: three-lens review and shell-twin parity

## Intent (frozen)

As the owner, I want the Epic 1 retrospective's two process gates (A12 the
three-lens review gate for every story, A13 the shell-twin parity check and the
per-story session log) restored as repeatable gates, so that the A4-class shell
drift defect cannot recur and the review thinning measured by F20 does not
repeat as the remaining hardening stories land.

Raised from the Epic 1 retrospective of 2026-12-21 (action items A12 and A13).
Blueprint: `_bmad-output/implementation-artifacts/story-25-structural-hardening-blueprint.md`
sections 1 and 2 (story 25). No code under `core/`, `ui/` or `shells/` changes;
no container change; no user-facing change.

## Decisions (frozen)

- **D1 Two commits.** 25.1 adds `scripts/shell_twin_parity.py` + ctest
  `shell_twin_parity_check`; 25.2 adds the review-gate and session-log rules in
  `_bmad-output/README.md` Rules, `ui-framework.md` section 5 item 14 and a
  memlog direction entry. Both commits carry `[no-manual]` (process/script
  only: nothing in `ui/`, `core/` or `shells/` changes).
- **D2 The parity check polices what remains after A10.** It fails on any
  same-signature method pair whose normalised bodies differ unless the pair is
  in `INTENTIONAL_DIFFERENCES` with a reason; it ratchets the remaining
  identical-pair line count down (`RATCHET_MAX_IDENTICAL_LINES`) and it refuses
  re-forking anything in `EXTRACTED_TO_UI`. It scans the two session classes'
  method bodies textually (comments and literals masked), fail-closed: exit 2
  when the session classes or the expected pair count are not found.
- **D3 The review gate applies to this session's stories.** Stories 25-28 each
  end with a real triage log; story 24's placeholder log is filled by a review
  of the story-24 diff rather than deleted. A retrospective pass over stories
  16-22 is a ledgered backlog note, not this story's work.
- **D4 Q-c is not answered.** ui-framework section 5's existing `[ ]` boxes
  stay as they are; item 14 is appended unchecked like the rest.

## Scope

- `scripts/shell_twin_parity.py` (new) + `--self-test`; `tests/CMakeLists.txt`
  ctest entry `shell_twin_parity_check`.
- `_bmad-output/README.md` Rules: review gate + session log + shell-twin rule.
- `_bmad-output/specs/spec-grid-controller/ui-framework.md` section 5 item 14.
- `.memlog.md` direction entry; `deferred-work.md` append (stories 16-22
  review backlog note; the parity check's stated limits).

## Acceptance criteria

- AC1: `ctest` runs `shell_twin_parity_check` and it passes at the story-25
  baseline; `python scripts/shell_twin_parity.py --self-test` reports pass.
- AC2: The check fails on a synthetic drifted twin and exits 2 on a missing
  session class (the `--self-test` covers both).
- AC3: The rule text is in `_bmad-output/README.md` Rules and
  `ui-framework.md` section 5 item 14; the memlog direction entry is appended.
- AC4: Windows gate green (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`), golden `affb3e0eddf2a747` and both export
  goldens unchanged; ctest 4/4.

## Implementation Notes

### 25.1 Shell-twin parity check (commit `test(shell): add shell-twin parity check [no-manual]`)

- `scripts/shell_twin_parity.py` (new, Python 3 stdlib): comments stripped,
  literals respected and COMPARED (a changed log/refusal string is drift - the
  A4 class), class bodies brace-matched, nested classes tracked under a
  `Nested::` key prefix (`TickTimer::timerCallback/0` is paired correctly, the
  throwaway scan collapse is fixed). Method key = `[Nested::]name/arity`.
- Policy at the top of the script: `INTENTIONAL_DIFFERENCES` (31 measured
  pairs, each with a reason), `RATCHET_MAX_IDENTICAL_LINES = 2365`,
  `EXTRACTED_TO_UI = []`, `MIN_SHARED_PAIRS = 160`.
- Baseline at `bcb1034`: 168 shared pairs, 137 identical (2,365 Windows lines),
  31 documented differences. Every drifted pair was read: platform I/O glue
  (pickers/SAF/adapters/export arity), pointer-vs-value members, lifecycle
  harness (tick, latency leg), or cosmetic (local name, namespace
  qualification, declaration style). No A4-class silent drift. Three pairs
  flagged by the planner as suspicious were read in full and are equivalent:
  `sessionSlotTapped` (`mainView` is a value on Android), `programEditorParamCommit`
  (`selectedPadId` is clamped 0..63, so the bounds check is equivalent),
  `arrangeRegionRemove` (Android's eager `pushArrangeFeed` is benign).
- Exit 2 (fail-closed) when the classes or the pair floor are missing; the
  `--self-test` covers identical / drifting / allow-listed / ratchet / too-few /
  missing-class.
- `tests/CMakeLists.txt`: ctest `shell_twin_parity_check`.

### 25.2 Review gate and session-log rule (commit `docs(process): restore the three-lens review gate [no-manual]`)

- `_bmad-output/README.md` Rules: review gate, session log, shell twins.
- `ui-framework.md` section 5 item 14.
- Memlog 135 (direction).
- `deferred-work.md` appended: the parity check's stated limits; the stories
  16-22 retrospective-review backlog note.

## Verification

- `python scripts/shell_twin_parity.py --self-test`: PASS.
- `python scripts/shell_twin_parity.py`: OK (168 shared pairs, 137 identical =
  2,365 windows lines, 31 documented differences).
- `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 -
  `gc_core_tests` 365 cases / 563,154 assertions, `gc_ui_tests` 168 / 7,027,
  `manual_source_check` passed, `shell_twin_parity_check` passed. Golden
  `affb3e0eddf2a747` + export goldens unchanged (no core change).
- Android: no shell code changed; no `build-fold7.bat` run needed for this
  story.

## Review Triage Log

- 2026-12-24 three-lens review (head `bcb1034` + the two story commits), diff
  reviewed:
  - **REV-1 (LOW) - accepted/ledgered:** the scan is textual; a twin renamed on
    one side only is invisible to rule 1 (rule 2 still counts its lines).
    Stated in the script docstring and the ledger entry.
  - **REV-2 (LOW) - fixed (docstring corrected):** overloads sharing name and
    arity would collide on one key and only the first definition would be
    compared; the docstring now states this limit. Measured: no duplicated
    key exists in either session class today (177 Windows / 209 Android unique
    keys).
  - **REV-3 (INFO):** `MIN_SHARED_PAIRS` 160 leaves headroom below 168; a
    parser regression that loses a whole nested class still fails closed.
  - **REV-4 (INFO):** the self-test path prints the fail-closed stderr lines
    while stdout is captured; the PASS/FAIL verdict is on stdout.
  - Gate line: ctest 4/4 green, goldens unchanged.

- 2026-12-24 QA (verification pass, head e165421; no code changed): PASS. ACs 1-4 traced to 04a83b4/6c09f10: scripts/shell_twin_parity.py exists, ctest shell_twin_parity_check present, README Rules + ui-framework section 5 item 14 + memlog 135 (spec memlog line 140) present. Re-run: parity OK (149 shared pairs, 119 identical = 1854 windows lines, 30 documented differences); --self-test PASS. Findings: (LOW, fixed) frontmatter read status 'in-progress' while sprint-status says done - set to done. (INFO) the parity ratchet is 1854 here, the 27 record says 1873 pre-28.2 - consistent, not a defect. Gate figures are the ones recorded at HEAD e165421 (HANDOFF + sprint-status): gc_core_tests 371 / 564,644, gc_ui_tests 194 / 7,508, ctest 4/4 (manual_source_check and shell_twin_parity_check passed). This QA pass did NOT re-run ctest; it re-ran shell_twin_parity.py (+ --self-test) and generate_manual.py, both green.

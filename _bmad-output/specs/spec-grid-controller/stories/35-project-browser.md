---
title: 'Story 35 - Project browser (UI and shells)'
type: 'feature'
created: '2026-12-24'
status: 'review'
route: 'dispatch'
baseline_commit: 5111574
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-2-blueprint.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/docs/manual/README.md'
  - '{project-root}/docs/manual/GridController-User-Manual.md'
---

# Story 35 - Project browser (UI and shells)

## Intent (frozen)

As the owner, I want a project screen in the Library pane that lists my
projects and lets me create, open, rename, duplicate, delete or reset one, so
that the several-project store is usable by touch on the cover.

Epic 2 workstream W2 (depends on story 34). Blueprint:
`epic-2-blueprint.md` section 2 story 35. Container stays v12.

## Decisions (frozen)

- **D35-a:** the Library band's `RESET` cell becomes `PROJECTS` (same rect,
  one tap); `RESET` lives inside the project screen (select the open project,
  tap `RESET`; the story-22 confirmation and `libraryResetConfirmed` path are
  reused unchanged). The alternative (keep RESET in the band and open the
  screen by holding it) is recorded as owner call **Q-d**; the rest of the
  story does not change.
- **D35-b:** the project screen is a full-pane overlay owned by `MainView` (the
  ManualPane precedent; not an eighth tab; stops above the Bluetooth warning
  band; 44 dp dismiss; issues no command itself).
- **D35-c:** one row per project; a tap selects; a five-cell action row `OPEN`,
  `RENAME`, `DUPLICATE`, `DEL`, `RESET` (`OPEN` dimmed for the open project;
  `RESET` dimmed for any other).
- **D35-d:** `RENAME` shows a text field with `DONE` / `CANCEL`; `DUPLICATE`
  names the copy `<name>-2`, `-3`, ... .
- **D35-e:** `DEL` asks first in a danger-token card that is not adjacent to
  the `DEL` cell, naming the file and what it removes and keeps.
- **D35-f:** a refused operation shows `PROJECT REFUSED:` with the reason; an
  open, create, rename or duplicate shows `PROJECTS:` with one line.

## Scope

- `ui/ProjectPane.{h,cpp}` (new): list viewport, action row, rename row, delete
  card, `Listener`.
- `ui/MainView.{h,cpp}`: `projectPane`, `openProjects`/`closeProjects`,
  listener forwards, mouse guard.
- `ui/LibraryPane.{h,cpp}`: `projectsCell()` replaces `resetCell()`; the
  `PROJECTS` label; `libraryProjectsRequested()`; `showResetConfirm()`.
- `ui/ShellOrchestration.{h,cpp}`: `refreshProjectList`, `makeProjectFeed`,
  `quiesceForProjectSwap`, shared verdict/judge helpers.
- Both shells: six listener forwards, launch migration then
  `activeProjectName()` (or create default), quiesce preamble.
- Manual: `# 2`, `# 9`, `# 13`, `# 14`, `# 15`; ui-framework section 3
  LibraryPane, section 4 delete rule, section 5 item 11; memlog 147.
- Non-goals: a folder browser; project export through the picker.

## Acceptance criteria

- AC1: The project overlay covers pane, strip and tabs, stops above the warning
  band, blocks what is under it, and every cell is at least 44 px at 355 and
  748 px.
- AC2: `OPEN` is inert for the open project and `RESET` for any other;
  `RENAME`/`DUPLICATE` are enabled only for the open project (dimmed
  otherwise).
- AC3: The band cell reads `PROJECTS` at the old `RESET` rect and opens the
  project screen; the reset confirmation still opens from the project screen.
- AC4: `refreshProjectList` pushes names and the active project;
  `makeProjectFeed` carries its title; delete asks first.
- AC5: Manual and ui-framework updated; parity and manual checks green.

## Implementation Notes

- **Commits:** `7011cc6` feat(ui): project browser overlay (with the manual);
  `b66b659` feat(shells): project operations (with the manual).
- **Deviations from the blueprint:**
  - `RENAME` and `DUPLICATE` are enabled only for the open project (dimmed for
    any other selection): story 34's rename/duplicate operations are
    open-project only, so the UI mirrors that.
  - `ResetVerdictPending` gained `projectName` / `projectCreated` fields and
    the shared `applyResetVerdict` / project shell helpers.
  - Existing `LibraryPaneTests` / `PadGridTests` were updated for
    `projectsCell()` / `showResetConfirm()`.
  - Parity ratchet 1,848 -> 1,847 (new shared helpers extracted).
- Strings as implemented: `PROJECTS`, `NEW`, `OPEN`, `RENAME`, `DUPLICATE`,
  `DEL`, `RESET`, `DONE`, `CANCEL`, `DELETE PROJECT?`, `DELETE`, `CLOSE`,
  `PROJECTS:`, `PROJECT REFUSED:`.
- Owner call recorded: **Q-d** (RESET placement).

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; no device run.
- Verification gap: the shell glue (migration at launch, project operations
  forwarding, quiesce preamble) is compile-gated only (the device pass below exercises it by touch).
- Owner leg **F164** (Fold7, cover): **P** 2026-12-25 (adb-driven touch on the release build) - NEW, RENAME,
  DUPLICATE, OPEN/RESET availability, launch migration (`migrated ... 'Project-1'`) and relaunch reopening the
  active project all verified. **Defect found on device and FIXED (`0ba3422`)**: the `DELETE PROJECT?` card was
  painted behind the list `Viewport` child - DEL appeared to do nothing and the invisible modal swallowed every
  later tap until a force-stop. The list viewport is now hidden while the card is up (and reset on hide);
  re-verified: the card renders, CANCEL restores the list, DELETE deletes (`deleted project 'Test-A-2'`).
  Regression: PadGridTests "story 35: the delete confirmation hides the list viewport...".
- Owner leg **W148** (Windows): OPEN.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff:
  - **REV-1 (HIGH) - fixed before the gate (0ba3422):** the delete confirmation card was painted under the
    list Viewport child (DEL looked dead; taps swallowed). The list viewport is hidden while the card is up
    and reset on hide; tests added.
  - **REV-2 (MEDIUM) - fixed:** DEL was enabled for the open project although deleteProject always refuses
    it (dishonest destructive affordance). actionEnabled(3) is now false for the open project; tests updated
    to select another project first.
  - **REV-3 (MEDIUM) - fixed:** the project refusal detail was truncated to 18 chars through the 64-byte
    Refusal detail slot; the slot is now 192 chars so the PROJECT REFUSED card carries the full reason.
  - **REV-4 (MEDIUM) - fixed:** rename/duplicate/delete had no pending-swap guard (concurrent with an engine
    switch). They now take the pending watcher and refuse with a visible card while a project operation is
    still awaiting its verdict.
  - **REV-5 (LOW) - fixed:** ProjectPane compared names case-sensitively while names are unique ignoring
    case (active highlight/selection could disagree); comparisons are now equalsIgnoreCase.
  - **REV-6 (LOW) - fixed:** the manual's ? cell reference (already fixed in 2e4b892) and the DEL wording
    are updated (DEL dimmed for the open project).
  - **REV-7 (LOW) - ledgered:** project shell session selections (selected clip/region cards) are not
    cleared on a project open (the feeds re-seed, a stale numeric id can preselect a new project's item);
    create/open still quiesce export/import before preconditions in the open path; refreshProjectList logs
    nothing on a list failure. Each ledgered.
  - **REV-8 (LOW) - ledgered (verification gaps):** the shell project operations and ProjectPane's
    listMouseDown viewport event route have no headless cases.
- Owner device legs: F164 PASSED 2026-12-25; W148 OPEN (re-check the DEL change and the longer refusal card).
  Status review.
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

---
title: 'Story 34 - Project store: several named projects (core + engine)'
type: 'feature'
created: '2026-12-24'
status: 'review'
route: 'dispatch'
baseline_commit: 5111574
review_loop_iteration: 0
context:
  - '{project-root}/_bmad-output/implementation-artifacts/epic-2-blueprint.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
---

# Story 34 - Project store: several named projects (core + engine)

## Intent (frozen)

As the owner, I want several named projects stored side by side, one switchable
from the others, so that the app can hold and reopen more than one piece of
music while keeping every existing project safe.

Epic 2 workstream W2 (core + engine only; `[no-manual]`). Gap: today each shell
opens one fixed path and the autosave sits in the app-data root; CAP-1 says
"create, open, save, and autosave a project" but the app could not hold two.
Blueprint: `epic-2-blueprint.md` section 2 story 34. Container stays v12.

## Decisions (frozen)

- **D34-a storage:** `<appData>/projects/<name>.gcp` and its autosave beside
  it; registry `<appData>/projects.json` (format 1, active and recent names).
  Logical paths through `IFileAccessPort`; the shell creates the directory.
- **D34-b name:** a project's name is its file stem (letters, digits, `-`, `_`,
  1..32 chars, unique ignoring case). No doc field, no container bump.
- **D34-c autosave:** a sibling of the project file, hash of the full path in
  the name.
- **D34-d switch:** the outgoing project is saved as an AUTOSAVE, never as a
  project write (the save state stays honest).
- **D34-e delete:** the open project cannot be deleted; the refusal names it.
- **D34-f:** a new project is written at once.
- **D34-g switch command:** one engine command `CommandKind::projectOpen`,
  after the reset's A2 order (controller first; clear engine state only on
  success; bump `resetGeneration`; a refusal leaves everything untouched).
- **D34-h migration:** idempotent, fails soft - renames the legacy project and
  its autosave into `projects/Project-1.gcp` and its sibling autosave and
  points the registry at it; a failed rename continues on the legacy path and
  logs the reason. The Android acceptance project stays where it is.

## Scope

- `core/Constants.h`: project-store constants.
- `core/project/ProjectController.{h,cpp}`: path helpers, name validation,
  next default name, `listProjects`, `projectName`, registry
  (`activeProjectName`), `migrateLegacyProject`, `createNamed`, `switchTo`,
  `renameOpenProject`, `duplicateOpenProject`, `deleteProject`.
- `core/engine/EngineCommands.h`, `Engine.{h,cpp}`, `EngineApply.cpp`:
  `projectOpen`, `openProject`, `clearStateForProjectSwap`.
- Tests in `tests/ProjectTests.cpp` and `tests/EngineTests.cpp`.
- Non-goals: a doc name field; project import/export through the picker; undo
  for project operations; folders.

## Acceptance criteria

- AC1: Project names validate (letters, digits, `-`, `_`, 1..32, unique
  ignoring case); the next default name skips used ones (`Project-1`, ...);
  `listProjects` returns only `.gcp` files sorted case-insensitively.
- AC2: The autosave is a sibling of its project; migration moves the legacy
  project and autosave once and is a no-op the second time; a failed migration
  rename leaves both files and reports the reason; `createNamed` writes the
  file at once and refuses an existing name.
- AC3: `switchTo` autosaves the outgoing project, releases its lock and opens
  the target; a switch to a corrupt project re-opens the previous one and names
  the reason; the registry's active project follows the switch.
- AC4: A project switch clears engine state like a reset and bumps
  `resetGeneration`; a refused switch leaves a pending take and the armed
  capture intact.
- AC5: Rename round-trips (save state unchanged, old names gone, lock moved);
  duplicate equals the source byte for byte; delete refuses the open project
  and removes a closed one; a failed rename removal leaves both files and
  reports the reason.
- AC6: Goldens unchanged; container stays v12.

## Implementation Notes

- **Commits:** `26510d0` feat(core): projects directory, registry and migration
  [no-manual]; `69ceae7` feat(engine): switch projects through one engine
  command [no-manual]; `c8106c0` feat(core): rename, duplicate and delete a
  stored project [no-manual].
- **Deviations from the blueprint:**
  - `ProjectController::switchToPath(logicalPath)` (the shell resolves the
    logical path) and a private `closeLocked()`.
  - `EngineCommand::projectPath` is a `juce::String`.
  - No existing tests were changed.
- Spec: memlog 144 capability + `bmad-spec` re-derive (SPEC.md CAP-1 extended;
  capability-scope.md Projects row); self-validate events recorded.

## Verification

- Gate at final Epic 2 HEAD `7b45dbd` (`build-windows.bat test`,
  `CMAKE_BUILD_PARALLEL_LEVEL=2`): ctest 4/4 - `gc_core_tests` **404 cases /
  567,163 assertions**, `gc_ui_tests` **249 cases / 14,349 assertions**,
  `manual_source_check` passed, `shell_twin_parity_check` passed (164 shared
  pairs, 132 identical = 1,794 Windows lines, 32 documented differences).
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`. Android `assembleDebug` green; the device behaviour is
  exercised through story 35's legs W148 / F164.
- Three-lens review gate NOT yet run; story not stamped done.

## Review Triage Log

- 2026-12-25 three-lens review gate (blind, edge-case, verification-gap) over the Epic 2 diff:
  - **REV-1 (HIGH) - fixed:** a refused legacy migration fell through to createNamed(Project-1) in the
    freshly created projects folder, stranding the legacy project and making later migration skip it (the
    list was non-empty). The shared projectLaunchOpen now continues on the legacy path when migration
    refuses (D34-h), and migration is idempotent by the legacy files, not by the list. Test added.
  - **REV-2 (HIGH) - fixed:** renameOpenProject moved an older autosave beside the new project file; the
    next open preferred the stale autosave and lost edits made after the last autosave. Rename now writes the
    current state to the new file, removes the old autosave after commit (never moves it), and a cleanup
    failure is a warning, not a refusal after the rename applied. Tests updated + post-autosave edit case.
  - **REV-3 (MEDIUM) - fixed:** a damaged/empty registry with existing projects created a fresh Project-N,
    and an active name pointing at a missing/corrupt project refused launch. projectLaunchOpen falls back
    through the stored projects (and opens the legacy path on migration refusal); loadRegistry validates
    active/recent names so a path-like active string is ignored. Tests added.
  - **REV-4 (MEDIUM) - fixed:** createNamed wrote the registry active entry before the engine verdict, so a
    refused switch left an empty project as launch-active. Shell create passes makeRegistryActive=false; the
    engine switch records the name on success; applyResetVerdict rolls back a refused created project.
  - **REV-5 (MEDIUM) - fixed:** switchToPathLocked autosaved the outgoing project without the AD-17 gate;
    the switch now refuses while a capture hold or a command is mid-application. rename/duplicate also check
    quiescence before serialising (a data race on doc/undo during an engine command remains - ledgered).
  - **REV-6 (MEDIUM) - fixed:** deleteProject removed the project file first, so a failed autosave removal
    left an orphan autosave that blocked the name from createNamed. Removal order is now lock, autosave,
    project file.
  - **REV-7 (LOW) - ledgered:** the engine-thread doc mutation is not under serializationMutex_, so rename/
    duplicate still race a doc command inside the gate check; routing them through an engine command is a
    follow-up. Reserved Windows device names (CON, NUL, ...) are not rejected by isValidProjectName. A
    corrupt-target switch still autosaves the outgoing project before falling back; double failure leaves the
    controller closed. Each ledgered.
  - **REV-8 (LOW) - ledgered:** shell glue tests remain thin (projectShellCreate/Open/Rename/Duplicate/Delete
    bodies; projectLaunchOpen now has tests). ProjectPane list viewport event routing is not exercised.
- Device legs are story 35's: F164 PASSED 2026-12-25; W148 OPEN. Status review.
- Gate re-run after the fixes (Windows, 2026-12-25, build-windows.bat test, CMAKE_BUILD_PARALLEL_LEVEL=2): ctest 4/4 - gc_core_tests 407 cases / 567,199 assertions, gc_ui_tests 265 cases / 14,543 assertions, manual_source_check passed, shell_twin_parity_check passed (164 pairs, 132 identical = 1,794 lines, 32 documented differences); goldens affb3e0eddf2a747 / 0x87a86aeb5a008909 / 0x1e4528859f1d50fa unchanged; Android assembleDebug green.

# Run: Sharing unlock, Epic 3 JUCE-exit plan, and story 40 (fixtures) — 2026-12-25

## Summary
Unlocked sharing for the project (handoff + spec re-derive), recorded the
decision to remove JUCE completely, produced the Epic 3 blueprint via the
`plan` subagent (own host layer + own software canvas + `stb_truetype`, 11
stories 40-50), and implemented/committed story 40 - the pre-cutover behaviour
fixtures recorded while the toolkit is still linked.

## Agents

### 🔧 build (primary, orchestrator)
**Tools used:** read (4×), edit (20×), shell (25×), subagent (1×), skill (2×)
**Files changed:** `_bmad-output/HANDOFF.md`, `_bmad-output/README.md`,
`_bmad-output/specs/spec-grid-controller/SPEC.md`,
`_bmad-output/specs/spec-grid-controller/capability-scope.md`,
`_bmad-output/specs/spec-grid-controller/ui-framework.md`,
`_bmad-output/specs/spec-grid-controller/.memlog.md`,
`_bmad-output/specs/spec-grid-controller/stories.yaml`,
`_bmad-output/specs/spec-grid-controller/stories/40..50-*.md` (11 new),
`_bmad-output/implementation-artifacts/sprint-status.yaml`,
`_bmad-output/implementation-artifacts/epic-3-blueprint.md`,
`_bmad-output/planning-artifacts/epics/epic-3.md`,
`_bmad-output/planning-artifacts/epics/epic-2.md`,
`_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/.memlog.md`,
`_bmad-output/implementation-artifacts/hands-checks/hands-check-windows.md`,
`_bmad-output/implementation-artifacts/hands-checks/hands-check-fold7.md`,
`tests/CMakeLists.txt`, `tests/tools/CaptureTool.cpp`,
`tests/fixtures/epic3/**` (48 files + README + .gitattributes)
**Commands run:** `uv run _bmad/scripts/memlog.py append ...` (spec 155-160,
arch 62), `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`),
`build\tests\gc_capture_epic3.exe tests\fixtures\epic3` (×2 for the
reproducibility check), `gc_core_tests.exe`, `gc_ui_tests.exe`,
`git add`/`git commit`

#### Actions
- Measured the JUCE surface (files, lines, `juce::` types per tree) and
  stated the licence finding: JUCE 9 Starter is free (revenue < $20k) and
  permits closed-source sharing, so no rewrite is needed for licence reasons.
- Owner chose to exit JUCE anyway and unlock sharing.
- Handoff: sharing unlocked (Project brief, new locked decision - permissive
  licences only / JUCE removal / Epic 3 stories 40+), status + next-step +
  dependency-rule rows updated.
- Spec: appended spec memlog 155 (sharing unlocked, supersedes direction 52),
  re-derived `SPEC.md` + `capability-scope.md` (Why, Constraints, Non-goals,
  Assumptions, distribution row), logged self-validate passes 156-157.
- Delegated Epic 3 planning to `plan` (glm-5.4#high); reviewed and landed the
  blueprint, `epic-3.md`, 11 story files, `stories.yaml` entries,
  `sprint-status.yaml` entries (`epic-3: backlog`), hands-check rows
  W152-W155 / F168-F171, README/epic-2 links, arch memlog 62 and the
  `ui-framework.md` ProgramEditor wording (spec memlog 158, self-validate
  159-160).
- Story 40: built `gc_capture_epic3` (not a ctest) and captured all D40-b
  fixture sets into `tests/fixtures/epic3/`; verified two runs byte-identical;
  recorded the 64-bit float WAV refusal; filled the story's Implementation
  Notes, Verification and Review Triage Log; flipped story 40 and epic-3 in
  `sprint-status.yaml`.

#### Narrative
The session's pivot was a licence question that turned into an architecture
decision: the benchmark showed JUCE 9 Starter would legalise sharing for free,
but the owner preferred a full exit. The `plan` subagent rejected SDL3 (no
system-font API, Android threading would re-plumb the twelve existing JNI
bridges, tick timestamps) in favour of an own Win32/Activity host, an own
software canvas, and single-header third-party text (`stb_truetype`), zip
(`miniz`) and MP3 (`minimp3`) - all permissive. Story 40 then captured the
ground truth (text formatting, JSON bytes incl. a v12 container with undo
history, SHA-256, zip write/read, XML parses, audio decode + resample PCM)
before any replacement lands; a finding was that the toolkit refuses 64-bit
float WAV, which is recorded as a refusal rather than a decode.

### 📋 plan (glm-5.4#high) — Epic 3 JUCE-exit blueprint
**Tools used:** file reads/searches across `core/`, `ui/`, `shells/`, `tests/`,
CMake/UI-framework/docs; wrote the blueprint and records to
`C:\Users\steve\.opencode\plan\` (Plan mode; landed by the primary agent).
**Files changed (staged → landed):** 11 story files 40-50, `epic-3.md`,
`epic-3-blueprint.md`, `registry-additions.md`, `MANIFEST.md`
**Commands run:** none in the repo (memlog commands supplied for the primary agent)

#### Actions
- Produced the measured census (higher than the brief's: e.g. core has XML,
  zip, MP3 and Catmull-Rom uses the brief missed; UI tests paint to images;
  Android MainActivity is already JUCE-application-independent).
- Chose the stack and rejected SDL3 with reasons.
- Designed the `ui/fw/` compat layer surface (`gc::Colour`, `Rect`, `Point`,
  `Justification`, `Font`, `Graphics`, `Image`, `Component`, `MouseEvent`,
  `Timer`, `TextEditor`, `Viewport`, `Root` + five-method `Backend`).
- Produced stories 40-50 with file-by-file scope, gates, risks R1-R13 and
  owner calls Q-h..Q-k (incl. the GPL v3 `LICENSE` → permissive replacement).

#### Narrative
The planner used the clean-room rule (no JUCE source copied; fixtures and
behavioural specs are the authority) and spotted two things the brief had
missed: the manual's remove-track confirmation contradiction and the repo's
GNU GPL v3 `LICENSE` file.

## Test Results
- `build-windows.bat test` (Windows, `CMAKE_BUILD_PARALLEL_LEVEL=2`): ✅ 4/4
  - `gc_core_tests` ✅ 407 cases / 567,199 assertions (unchanged)
  - `gc_ui_tests` ✅ 265 cases / 14,543 assertions (unchanged)
  - `manual_source_check` ✅ passed (manual untouched)
  - `shell_twin_parity_check` ✅ passed
- Fixture capture reproducibility: 48/48 files byte-identical across two runs.
- Goldens unchanged: `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa`.

## Commits
- `62d9603` docs(epic-3): land JUCE-exit blueprint, stories 40-50, sharing-unlocked handoff and spec re-derive [no-manual]
- `99b800d` test(epic3): story 40 - pre-cutover behaviour fixtures (gc_capture_epic3 + tests/fixtures/epic3) [no-manual]

## Notes
- Story 40 is `review` (not `done`): review triage log filled; no owner legs.
- 64-bit float WAV is refused by the current guarded decode and recorded as a
  verbatim refusal (story 44 must reproduce it).
- Owner calls open for Epic 3: Q-h (track-removal confirmation vs manual line
  254), Q-i (LICENSE GPL v3 → permissive choice, default MIT in story 50),
  Q-j (Windows text face), Q-k (touch text editing).
- Next story: 41 (host spike) - its device leg F168 gates story 47.

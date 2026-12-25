# `_bmad-output` — navigation map

Everything BMAD produces for Grid Controller lives here. This file is the entry
point; each folder has a short `README.md` too.

## Read in this order (new session)

1. [`HANDOFF.md`](HANDOFF.md) — settled decisions, locked facts, owner residuals. **Read first.**
2. [`specs/spec-grid-controller/SPEC.md`](specs/spec-grid-controller/SPEC.md) - the contract (15 v1 capabilities plus post-v1 CAP-16, shipped in story 20, constraints, success signal).
3. [`planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md`](planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md) — the binding ADs.
4. [`planning-artifacts/epics/epic-1.md`](planning-artifacts/epics/epic-1.md) - Epic 1 (stories 1-28); [`planning-artifacts/epics/epic-2.md`](planning-artifacts/epics/epic-2.md) - Epic 2 (stories 29-39); [`planning-artifacts/epics/epic-3.md`](planning-artifacts/epics/epic-3.md) - Epic 3 (stories 40-50, JUCE exit).
5. [`implementation-artifacts/sprint-status.yaml`](implementation-artifacts/sprint-status.yaml) — live story status.
6. The story file you are working on, under [`specs/spec-grid-controller/stories/`](specs/spec-grid-controller/stories/).

## Folder map

| Path | What it holds | Authority |
|---|---|---|
| [`HANDOFF.md`](HANDOFF.md) | Cross-session brief: locked decisions, build facts, per-story ledger | Update whenever a locked decision changes |
| [`specs/spec-grid-controller/`](specs/spec-grid-controller/) | `SPEC.md`, `capability-scope.md`, `platform-targets.md`, `ui-framework.md`, `velocity-model.md`, `.memlog.md`, `stories.yaml`, `stories/` | `SPEC.md` is **derived** from `.memlog.md` — never hand-edit it |
| [`planning-artifacts/architecture/`](planning-artifacts/architecture/) | Architecture spine + `.memlog.md` + reviewer-gate outputs | AD-1…AD-27 bind all code |
| [`planning-artifacts/epics/`](planning-artifacts/epics/) | Epic 1 (stories 1-28) and Epic 2 (stories 29-39) breakdowns | Human-facing epic views; status mirrors sprint tracking |
| [`implementation-artifacts/`](implementation-artifacts/) | `sprint-status.yaml`, `deferred-work.md`, `epic-1-context.md` | Status tracking + append-only deferred ledger |
| [`ux/target-ui/`](ux/target-ui/) | Browser-viewable target-state mockup + screenshots | Reference only; `ui-framework.md` is the contract |
| [`routines/logs/`](routines/logs/) | Session/run logs | Historical |

## Story layout (Epic 1, Epic 2 and Epic 3)

- **Epic definitions:** [`planning-artifacts/epics/epic-1.md`](planning-artifacts/epics/epic-1.md) (stories 1-28), [`planning-artifacts/epics/epic-2.md`](planning-artifacts/epics/epic-2.md) (stories 29-39) and [`planning-artifacts/epics/epic-3.md`](planning-artifacts/epics/epic-3.md) (stories 40-50, the JUCE exit; blueprint `implementation-artifacts/epic-3-blueprint.md`)
- **Machine registry:** [`specs/spec-grid-controller/stories.yaml`](specs/spec-grid-controller/stories.yaml)
- **Story files:** [`specs/spec-grid-controller/stories/`](specs/spec-grid-controller/stories/) — one file per story, named `<id>-<slug>.md`
- **Live status:** [`implementation-artifacts/sprint-status.yaml`](implementation-artifacts/sprint-status.yaml)

Story ids are project-wide and stable (`1`…`39`, plus `9a`, `16a` and `18a`
inserted where they were raised), **not** epic-relative. Stories 1-28 are in
Epic 1; stories 29-39 are in Epic 2.

## Rules

- **Spec changes:** append to `specs/spec-grid-controller/.memlog.md`, then
  re-derive `SPEC.md` with the `bmad-spec` skill. Never hand-edit `SPEC.md`.
- **UI changes:** `specs/spec-grid-controller/ui-framework.md` is binding. Extend
  the shared `ui/` tree; never fork UI per shell (AD-1).
- **Deferred work:** append to [`implementation-artifacts/deferred-work.md`](implementation-artifacts/deferred-work.md)
  at the end. Never splice mid-file; never rewrite old entries.
- **Story status:** update `sprint-status.yaml` when a story changes state.
- **Review gate:** before any story is stamped `done` - including small, UI-only and post-v1 stories - run the three-lens review over the story's diff (blind, edge-case, verification-gap; the `bmad-review` lenses) and write its triage log into the story file's `## Review Triage Log` in the story-21 format (date, head, one bullet per finding with severity and disposition, then the gate re-run line). A story whose log reads "(none yet)" or "placeholder" is not `done` (process decision 2026-12-24, story 25, retro A12).
- **Session log:** end every story's dev session with the `write-run-logs` skill so `_bmad-output/routines/logs/` holds one log per story (process decision 2026-12-24, story 25, retro A13).
- **Shell twins:** new shell-adjacent logic goes into `ui/` by default; when a shell must change, its twin function must change with it. `scripts/shell_twin_parity.py` (ctest `shell_twin_parity_check`) fails on any same-signature pair whose bodies drifted without a reasoned allow-list entry, ratchets the remaining duplicated lines down, and records what has been extracted to `ui/` (story 25, retro A13).
- **User-facing changes:** update the user manual master `docs/manual/GridController-User-Manual.md` in the SAME commit - every control, label, gesture, default, range, limit, confirmation, refusal, workflow or version the change touches. The generator fails on any ALL-CAPS `ui/` control label the manual does not document and `manual_source_check` guards generated drift; rules in `docs/manual/README.md`.

## Status at a glance (2026-12-25)

- **Epic 3 - JUCE exit (planned 2026-12-25, backlog):** stories 40-50 remove
  JUCE completely (`epic-3.md`, blueprint `implementation-artifacts/epic-3-blueprint.md`):
  own Win32 host + own software canvas + `stb_truetype`, own `core/base/`
  (String, var/JSON, XML, zip via miniz, WAV/AIFF + MP3 via minimp3, SHA-256,
  resampler). Sharing is unlocked (SPEC re-derived, memlog 155-157); every
  dependency permissive (MIT/BSD/zlib/Apache-2.0/PD). Owner legs W152-W155 /
  F168-F171 OPEN; owner calls Q-h..Q-k open.

- **Done:** every story — 1-20 plus 9a, 16a, 18a and the post-v1 stories 21
  (recorded note length, container v12, stamped done 2026-12-14), 22 (reset
  project, owner-confirmed on Windows + Fold7 2026-12-15) and 23 (user manual,
  release v1.0.1, 2026-12-21). Also fixed 2026-12-15: the preset reset rule (a
  preset clears the whole selected bank, drum + note-keyed records). v1 is
  complete and accepted: story 19 was owner-stamped done 2026-12-13 (automated
  leg A3/A4/A5/A7 PASS, A6 PARTIAL keyguard, A1/A2 accepted as a small
  startup/transition underrun residue — see the run sheet
  [`routines/logs/story19-acceptance-run-20261210.md`](routines/logs/story19-acceptance-run-20261210.md)).
  The Epic 1 retrospective is complete (`epic-1-retro-2026-12-21.md`, verdict
  `accepted-with-open-items`); its fix-now items A1-A7 are done and A8/A9 are
  recorded in story 24.
- **In progress:** story 24 (Epic 1 close-out — A8 spec reconciliation via the
  memlog and a re-derive, the A9 verification-gap record proposed for owner
  confirmation, ledger quick wins; owner legs W53, W137-W139, F153-F154 open).
- **Epic 2 (implemented, status `review`, 2026-12-24):** stories 29-39
  (redo by holding Undo; length steppers and beat-quantised LEN axis; Arrange
  grip/scroll bar; Program editor viewport and compact rows; streamer fill
  stability; several named projects + project browser; Steps display polish;
  sample editor zoom/steppers; pattern file core + UI). Gate at `7b45dbd`:
  core 404/567,163, UI 249/14,349, ctest 4/4, parity 1,794 (164 pairs / 132
  identical / 32 documented), Android assembleDebug green, goldens unchanged,
  container v12. Three-lens review gate NOT run; owner legs W144-W151 /
  F159-F167 OPEN.
- **Open:** nothing gating v1. Optional follow-ups, the post-v1 backlog and the
  A9 gaps (waivers proposed for owner confirmation; microphone take OPEN) live
  at the end of [`implementation-artifacts/deferred-work.md`](implementation-artifacts/deferred-work.md)
  (full-zero streamer task, autosave/save indicator, chrome OS-route surfacing,
  mockup refresh, A9 record, a few reasoned test gaps).

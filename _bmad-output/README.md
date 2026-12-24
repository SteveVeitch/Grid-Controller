# `_bmad-output` — navigation map

Everything BMAD produces for Grid Controller lives here. This file is the entry
point; each folder has a short `README.md` too.

## Read in this order (new session)

1. [`HANDOFF.md`](HANDOFF.md) — settled decisions, locked facts, owner residuals. **Read first.**
2. [`specs/spec-grid-controller/SPEC.md`](specs/spec-grid-controller/SPEC.md) — the contract (15 v1 capabilities plus post-v1 CAP-16, constraints, success signal).
3. [`planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md`](planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md) — the binding ADs.
4. [`planning-artifacts/epics/epic-1.md`](planning-artifacts/epics/epic-1.md) — Epic 1, containing every story.
5. [`implementation-artifacts/sprint-status.yaml`](implementation-artifacts/sprint-status.yaml) — live story status.
6. The story file you are working on, under [`specs/spec-grid-controller/stories/`](specs/spec-grid-controller/stories/).

## Folder map

| Path | What it holds | Authority |
|---|---|---|
| [`HANDOFF.md`](HANDOFF.md) | Cross-session brief: locked decisions, build facts, per-story ledger | Update whenever a locked decision changes |
| [`specs/spec-grid-controller/`](specs/spec-grid-controller/) | `SPEC.md`, `capability-scope.md`, `platform-targets.md`, `ui-framework.md`, `velocity-model.md`, `.memlog.md`, `stories.yaml`, `stories/` | `SPEC.md` is **derived** from `.memlog.md` — never hand-edit it |
| [`planning-artifacts/architecture/`](planning-artifacts/architecture/) | Architecture spine + `.memlog.md` + reviewer-gate outputs | AD-1…AD-27 bind all code |
| [`planning-artifacts/epics/`](planning-artifacts/epics/) | Epic 1 breakdown (all stories) | Human-facing epic view; status mirrors sprint tracking |
| [`implementation-artifacts/`](implementation-artifacts/) | `sprint-status.yaml`, `deferred-work.md`, `epic-1-context.md` | Status tracking + append-only deferred ledger |
| [`ux/target-ui/`](ux/target-ui/) | Browser-viewable target-state mockup + screenshots | Reference only; `ui-framework.md` is the contract |
| [`routines/logs/`](routines/logs/) | Session/run logs | Historical |

## Story layout (Epic 1)

- **Epic definition:** [`planning-artifacts/epics/epic-1.md`](planning-artifacts/epics/epic-1.md)
- **Machine registry:** [`specs/spec-grid-controller/stories.yaml`](specs/spec-grid-controller/stories.yaml)
- **Story files:** [`specs/spec-grid-controller/stories/`](specs/spec-grid-controller/stories/) — one file per story, named `<id>-<slug>.md`
- **Live status:** [`implementation-artifacts/sprint-status.yaml`](implementation-artifacts/sprint-status.yaml)

Story ids are project-wide and stable (`1`…`20`, plus `9a`, `16a` and `18a`
inserted where they were raised), **not** epic-relative. All stories are in
Epic 1.

## Rules

- **Spec changes:** append to `specs/spec-grid-controller/.memlog.md`, then
  re-derive `SPEC.md` with the `bmad-spec` skill. Never hand-edit `SPEC.md`.
- **UI changes:** `specs/spec-grid-controller/ui-framework.md` is binding. Extend
  the shared `ui/` tree; never fork UI per shell (AD-1).
- **Deferred work:** append to [`implementation-artifacts/deferred-work.md`](implementation-artifacts/deferred-work.md)
  at the end. Never splice mid-file; never rewrite old entries.
- **Story status:** update `sprint-status.yaml` when a story changes state.
- **User-facing changes:** update the user manual master `docs/manual/GridController-User-Manual.md` in the SAME commit - every control, label, gesture, default, range, limit, confirmation, refusal, workflow or version the change touches. The generator fails on any ALL-CAPS `ui/` control label the manual does not document and `manual_source_check` guards generated drift; rules in `docs/manual/README.md`.

## Status at a glance (2026-12-15)

- **Done:** every story — 1–20 plus 9a, 16a, 18a and the post-v1 stories 21
  (recorded note length, container v12, stamped done 2026-12-14) and 22 (reset
  project, owner-confirmed on Windows + Fold7 2026-12-15). Also fixed 2026-12-15:
  the preset reset rule (a preset clears the whole selected bank, drum +
  note-keyed records). v1 is complete and accepted: story 19 was owner-stamped
  done 2026-12-13 (automated leg A3/A4/A5/A7 PASS, A6 PARTIAL keyguard, A1/A2
  accepted as a small startup/transition underrun residue — see the run sheet
  [`routines/logs/story19-acceptance-run-20261210.md`](routines/logs/story19-acceptance-run-20261210.md)).
- **Open:** nothing gating. Optional follow-ups and the post-v1 backlog live at
  the end of [`implementation-artifacts/deferred-work.md`](implementation-artifacts/deferred-work.md)
  (full-zero streamer task, autosave/save indicator, chrome OS-route surfacing,
  a few reasoned test gaps).

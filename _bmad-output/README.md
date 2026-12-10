# `_bmad-output` — navigation map

Everything BMAD produces for Grid Controller lives here. This file is the entry
point; each folder has a short `README.md` too.

## Read in this order (new session)

1. [`HANDOFF.md`](HANDOFF.md) — settled decisions, locked facts, owner residuals. **Read first.**
2. [`specs/spec-grid-controller/SPEC.md`](specs/spec-grid-controller/SPEC.md) — the contract (15 capabilities, constraints, success signal).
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

## Status at a glance (2026-12-10)

- **Done:** stories 1–15 and 16a
- **In review** (implemented and green; awaiting owner device/hands-check legs):
  stories 9a (Steps beat header/zoom), 16 (export), 17 (fold lifecycle), 18
  (Bluetooth playback review), 18a (tempo control), 20 (CAP-16 step presets,
  post-v1)
- **Ready for dev:** story 19 (success-signal acceptance run), gated behind the
  device legs above

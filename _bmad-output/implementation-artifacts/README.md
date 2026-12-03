# Implementation artifacts

| File | Purpose |
|---|---|
| [`sprint-status.yaml`](sprint-status.yaml) | Live tracking for Epic 1 and every story (done / review / backlog / ready-for-dev) |
| [`epic-1-context.md`](epic-1-context.md) | Compiled, developer-ready context for Epic 1 (goal, story list, constraints, ADs, UX rules) |
| [`deferred-work.md`](deferred-work.md) | **Append-only** ledger of deferred items (source spec, summary, evidence) |

## Updating

- **Story status:** edit `sprint-status.yaml` (or let `bmad-build` sync it). Keys
  are `1-<canonical-story-id>-<slug>`.
- **Deferred work:** append a new entry at the **end** of `deferred-work.md`. Never
  edit or reorder existing entries.
- **Epic context:** regenerate `epic-1-context.md` with
  `bmad-build/compile-epic-context` if the epic or planning docs change.

Story files themselves live in
[`../specs/spec-grid-controller/stories/`](../specs/spec-grid-controller/stories/).

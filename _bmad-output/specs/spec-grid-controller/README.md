# Spec — Grid Controller

The spec folder for the single product spec. **`SPEC.md` is derived from
`.memlog.md`** — never hand-edit it.

| File | What it holds |
|---|---|
| [`SPEC.md`](SPEC.md) | The contract: 15 v1 capabilities (CAP-1…CAP-15) plus post-v1 CAP-16, constraints, non-goals, success signal. |
| [`capability-scope.md`](capability-scope.md) | What is in / in-limited / substituted / deferred / out. |
| [`platform-targets.md`](platform-targets.md) | Device baseline, latency and compute budgets, fold-form factor, lifecycle, Bluetooth limits. |
| [`velocity-model.md`](velocity-model.md) | How dynamics are authored without pressure-sensitive hardware. |
| [`ui-framework.md`](ui-framework.md) | **Binding UI contract** — navigation, seven tabs, tokens, components, honesty rules. |
| [`stories.yaml`](stories.yaml) | Machine-readable story registry (canonical ids/slugs). |
| [`stories/`](stories/) | One story file per story: `<id>-<slug>.md` (frozen intent + implementation notes). |
| [`.memlog.md`](.memlog.md) | Append-only decision log; `SPEC.md` is derived from it. |

## Changing the spec

1. Append a decision to `.memlog.md`:
   ```bash
   uv run _bmad/scripts/memlog.py append \
     --workspace "_bmad-output/specs/spec-grid-controller" \
     --type <decision|constraint|capability|assumption|question|direction|note|event> \
     --text "..."
   ```
2. Re-derive `SPEC.md` with the `bmad-spec` skill.
3. Commit and push.

The human-facing epic view is
[`../../planning-artifacts/epics/epic-1.md`](../../planning-artifacts/epics/epic-1.md).

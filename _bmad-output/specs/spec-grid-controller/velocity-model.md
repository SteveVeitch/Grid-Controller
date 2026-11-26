# Velocity Model

The Fold7 has no pressure-sensitive stylus and no reliable force sensing, so velocity is **authored, not sensed**. Two mechanisms, in order of authority.

## 1. Performance tier (capture)

| Tier | Default value |
|---|---|
| Soft | 50 |
| Medium | 90 |
| Hard | 120 |

- Scale is 1–127, integer. Medium is the default for a new project.
- The selector is reachable from the performance view without leaving it, and applies to hits captured **after** the change.
- A live take records the current tier's value on every hit, so a take is flat but deliberate — never random.
- Recording over an existing step replaces its velocity with the current tier's value.

## 2. Velocity lane (edit)

- Every step and every recorded note exposes an editable velocity in 1–127, adjusted by vertical drag on a bar.
- The lane is available in both the step sequencer and the note editor; both write the same underlying value.
- Lane values are authoritative. They survive save, reload, export, and later recording on other tracks.
- Undo treats a lane edit and a tier change as separate operations.

## Interaction with velocity-switched layers

Layers in a drum program map to velocity bands (CAP-6). If every note on a pad falls inside a single band, the other layers never sound — the kit is silently half-dead. The pad editor therefore shows which band the pad's current notes occupy, so the condition is visible rather than audible-only.

## Deferred experiments

None of these are v1 scope. Each is recorded so it is not re-litigated from scratch.

- **Contact-area heuristic.** Map `getSize()` / `getTouchMajor()` / `getPressure()` to velocity. Feels natural when it works, but Android frequently reports constant pressure, contact size varies with finger angle and skin moisture, and the Fold7's inner panel may behave differently from the cover glass. Requires a measurement pass on the actual device before any design work.
- **Accelerometer tap impulse.** Use the accelerometer to detect the physical impulse of a tap as a force proxy. Novel, but risks false triggers from ordinary touch and adds latency.
- **Repeated-tap cycling.** Tapping a step repeatedly cycles soft → medium → hard → off, in the manner of classic drum machines. Cheap and fast; may be worth adopting later as a capture shortcut.

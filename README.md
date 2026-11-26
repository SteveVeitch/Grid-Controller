# Grid Controller

A personal, standalone, touch-only beatmaking app for the Samsung Galaxy Z Fold7 (12 GB / 512 GB), built and validated on Windows 11 before the APK is installed on the device.

## Status

Specification complete. No application code yet.

New session? Start with [`_bmad-output/HANDOFF.md`](_bmad-output/HANDOFF.md).

## The contract

- [`_bmad-output/specs/spec-grid-controller/SPEC.md`](_bmad-output/specs/spec-grid-controller/SPEC.md) — 14 capabilities, constraints, non-goals, success signal
- [`capability-scope.md`](_bmad-output/specs/spec-grid-controller/capability-scope.md) — what is in, limited, deferred, or out
- [`platform-targets.md`](_bmad-output/specs/spec-grid-controller/platform-targets.md) — device baseline, latency and compute budgets, fold-form-factor rules
- [`velocity-model.md`](_bmad-output/specs/spec-grid-controller/velocity-model.md) — how dynamics are authored without pressure-sensitive hardware
- [`.memlog.md`](_bmad-output/specs/spec-grid-controller/.memlog.md) — append-only decision log; `SPEC.md` is derived from it

## In one line

Touch-only, offline, permanently standalone, 64 stereo voices at 48 kHz, no external controllers, no MIDI I/O. Bluetooth is playback-review only.

## Tooling

Project scaffolding is BMAD. `.agents/` holds generated skill renders and is not committed — regenerate it with the BMAD installer after cloning. OpenCode configuration lives in `.opencode/`.

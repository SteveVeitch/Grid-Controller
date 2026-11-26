# Handoff Brief

Read this first when starting a new session on this project. It exists so a fresh session does not have to re-derive settled decisions.

**Update this file whenever a locked decision changes.** A stale handoff is worse than none.

## Project

"Grid Controller" — a personal, standalone, touch-only music production app for a Samsung Galaxy Z Fold7 (12 GB / 512 GB), built and validated on Windows 11 (x64) and installed as an APK. Personal use only: no distribution, no accounts, no store.

- **Repo:** https://github.com/SteveVeitch/Grid-Controller (private)
- **Working copy:** `C:\Users\steve\Documents\Grid Controller`
- **Branch:** `main` · **Shell:** pwsh · **BMAD installed**
- Spec complete as of commit `a3677e0` (CAP-15); check `git log -1` for the current head.

## Spec — read these first

`_bmad-output/specs/spec-grid-controller/`

| File | Contents |
|---|---|
| `SPEC.md` | 15 capabilities (CAP-1..CAP-15), constraints, non-goals, success signal. Zero open questions. |
| `capability-scope.md` | In / in-limited / substituted / deferred / out |
| `platform-targets.md` | Device baseline, latency and compute budgets, fold form factor, lifecycle, Bluetooth limits |
| `velocity-model.md` | How dynamics are authored |
| `.memlog.md` | Append-only decision log |

## Critical rule

`SPEC.md` is **derived** from `.memlog.md`. Never hand-edit `SPEC.md`. Append to the memlog, then re-derive with the `bmad-spec` skill.

## Locked decisions — do not reopen

- **Touch-only and permanently standalone.** No external controllers, no MIDI I/O, no MIDI clock, no MPE, no sync protocols. Permanently, not just v1.
- **The Fold7 sets the capability ceiling.** Windows 11 is a test bed held to the same limits, not a second product.
- **Budgets:** 64 stereo voices at 48 kHz, 4 inserts per track + 2 master, 8 stereo audio tracks, 512 MB sample pool.
- **Sampling sources:** built-in microphone and file import only. No USB audio input, no external audio interfaces.
- **Velocity is authored, not sensed.** Three capture tiers (Soft 50 / Medium 90 / Hard 120) plus a per-step and per-note velocity lane. Contact-area sensing, accelerometer tap detection and repeated-tap cycling are deferred experiments.
- **Bluetooth is playback-review only (CAP-15).** Sole output, persistent timing warning, performance and mic recording disabled while active. Split output and Bluetooth for performance or recording monitoring are permanent non-goals.
- **No third-party product or brand names** anywhere in the spec artifacts, and no reference to any commercial instrument. Independent implementation: no trade dress, no patented input techniques.

## Conventions

Spec changes follow this order:

1. Append to the log:

   ```
   uv run _bmad/scripts/memlog.py append \
     --workspace "_bmad-output/specs/spec-grid-controller" \
     --type <decision|constraint|capability|assumption|question|direction|note|event> \
     --text "..."
   ```

2. Re-derive `SPEC.md` with the `bmad-spec` skill.
3. Commit and push.

`.gitignore` excludes `.agents/` (generated skill renders), `.opencode/node_modules`, `.bmad-loop/runs`, `_bmad/config.user.*`, and audio files.

## Next step — ask which

- **(a) Architecture pass (recommended).** Shared real-time audio core (JUCE C++ versus alternatives), platform shell split, project container format, and the Windows-test-bed-to-APK workflow. This determines whether CAP-15 output switching, CAP-1 project portability and CAP-14 fold lifecycle are easy or painful.
- **(b) `stories.yaml`.** Break the 15 capabilities into independently shippable slices.

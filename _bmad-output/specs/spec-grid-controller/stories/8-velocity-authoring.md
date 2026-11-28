---
title: 'Story 8 — Velocity authoring (capture tiers)'
type: 'feature'
created: '2026-11-28'
status: 'done'
route: 'dispatch'
review_loop_iteration: 0
baseline_commit: b6eca7dfcd6316262c9d91cbda7dca11ede876df
context:
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/velocity-model.md'
---

<frozen-after-approval reason="human-owned intent — do not modify unless human renegotiates">

## Intent

**Problem:** Velocity is authored, not sensed (the Fold7 has no pressure input), yet every live pad hit carries the hardcoded default 90 — the owner cannot play deliberate dynamics and no chosen capture velocity persists. CAP-5's capture-tier leg is blocked.

**Approach:** Persist the capture tier as project state — one integer velocity in the locked set {50, 90, 120}, Medium 90 default — as container format v4 with a v3→v4 migration. Add the undoable `SetCaptureTier` command (a `SetTempoCommand` clone). Render the framework's TierRow as a three-segment strip inside the pad grid, amber on the active segment. Both shells pass their doc-mirror tier as `triggerSample`'s velocity; the engine needs no change — velocity already flows to the `velocityGain` fold. This story delivers CAP-5's capture-tier leg; the velocity lane is story 9/12 scope by owner decision (2026-11-28).

## Boundaries & Constraints

**Always:**
- Tier constants are locked (Soft 50 / Medium 90 / Hard 120; Medium the default for a new project; velocity integer 1–127) and live once in `core/Constants.h` (AD-8) — the one rule for both the loader and the command. `gc::core::*` / `gc::ui` namespaces, integer persisted parameters, every refusal surfaces a visible reason.
- AD-10/AD-22: a tier selection is exactly one undoable command — pre-state verify, exact inverse, explicit target end-state, sequence number — through the established channel; it never moves project state beyond the tier field.
- AD-24: the capture tier is PROJECT state; the shells keep a doc mirror seeded before `engine.start()` and updated only from accepted commands (the story-7 mirror pattern); no engine-side component consumes it.
- AD-9: container `format_version` becomes 4; load accepts `1 ≤ version ≤ 4`; a v3 project (no tier key) loads with the Medium default; a newer version refuses visibly; saves stamp 4.
- UI framework §2/§3/§5: the tier strip is the inventory's TierRow — segments labelled Soft 50 / Medium 90 / Hard 120, amber accent on the active one, ≥ 44 dp touch targets, tokens only, painted inside `PadGrid` following its mode/bank-row pattern (no shell fork, no new component class); reachable from the performance view without leaving it (velocity-model.md).

**Never:**
- No velocity lane, per-step or per-note — owner decision (2026-11-28): the step lane is story 9's Sequencer scope, the note lane story 12's note editor; CAP-5's "lane value survives save/reload/export" verifies cumulatively (save/reload at story 9, export structurally at story 16 via AD-16's one render path). The Steps placeholder keeps naming story 9.
- No engine/RT change: no snapshot, telemetry, VoicePool or Engine.cpp change; the `triggerSample` surface (signature, 1..127 clamp, padId semantics) is unchanged; the golden hash `affb3e0eddf2a747` and the plain-path identity parameters are untouched.
- The ProgramEditor's band-midpoint audition keeps its own velocity; no editor behaviour becomes tier-dependent.
- No recorded takes, quantise or note repeat (story 10); no melodic note mode (story 12); no sequencer (story 9).
- No change to the loader's duplicate/asset-less refusals, the suppression blocks, JUCE/doctest pins, keystore/app id, or the latency-leg discipline; no fake controls, no silent degradation.

## I/O & Edge-Case Matrix

| Scenario | Input / State | Expected Output / Behavior | Error Handling |
|----------|--------------|---------------------------|----------------|
| Select a tier | Tap Soft/Medium/Hard in the strip | One `SetCaptureTier` command; active segment amber; subsequent hits carry 50/90/120 at ingress | Refusal surfaces in the transport readout |
| Tier change mid-playback | Change tier with hits in flight | Captured hits keep their stamped velocity; later captures carry the new tier | — |
| Undo / redo a tier change | Undo stack | Exact prior tier restored; redo re-applies; no other field moves | — |
| Save/reload v4 | Tier 120, save, reload | `capture_velocity` round-trips exactly | Malformed key refused visibly |
| Open a v3 project | No tier key present | Loads with Medium 90; next save stamps 4 | — |
| Open a newer project | format_version 5 | Refused visibly naming found vs supported | Unchanged |
| Out-of-set tier value | File has 87, or a command proposes 87 | Refused, naming the locked tiers {50, 90, 120} | Loader and command share the constants |
| v4 missing/non-integer key | Key absent, or `"90"` as string | Refused — strict required-field rule, no silent default inside v4 | `requireInt`-style refusal |
| Multi-touch flurry | 16 hits spanning a tier change | Each hit's velocity read at its capture; no dropped or doubled triggers | — |

</frozen-after-approval>

## Code Map

- `core/Constants.h:44,52-67,69-176` -- story-sectioned constants; `kMaxVelocity` 127 (:44); `kDefaultVelocity` 90 (:59) is retired (its comment defers tier capture to story 8): add the story-8 tier section, replace its capture-site uses.
- `core/project/ProjectDoc.h:48,140-174,154-173,690-726,728-902` -- `kCurrentFormatVersion` 3→4; `ProjectDoc` gains `captureVelocity` (int, tier set, default Medium); `docToVar` stamps `capture_velocity`; `docFromVar` requires it inside v4 (strict `requireInt`, :737-741) and the v3 path supplies the default (mirroring the v1/v2 migration style :826-864); equality (:154-173) already ignores `formatVersion`.
- `core/project/Container.cpp:66-81` -- version gate accepts 1..4; newer refused naming found vs supported.
- `core/undo/DocCommands.h:14-24,35-75,765-782` -- clone `SetTempoCommand` as `SetCaptureTierCommand` (before/after, pre-state verify, tier-set check, exact inverse); factory branch `"setCaptureTier"`; validation reads the loader's constants (the :14-24 rule).
- `ui/PadGrid.{h,cpp}` -- tier strip in the painted-row stack (layout :26-47, paint :89-102 — the mode/bank row pattern): three segments, amber active, ≥ 44 dp cells; `setCaptureTier(v)` feed + `padGridTierChosen(v)` on `PadGrid::Listener` (:55-72).
- `shells/windows/main.cpp:771-779,566/618/644,884-890,983-1008,1083-1093,1097-1132` -- seed the tier mirror pre-start (`seedProgramsFromDoc` pattern :1083-1093, before `engine.start()` :778-779); the capture path (:884-890) passes the mirror tier as `triggerSample`'s velocity; the tier listener issues `executeDocCommand` and on success stores back + feeds views (`commitProgram` pattern :1097-1132); band audition keeps its own velocity (:983-1008); smoke legs (:566/618/644) pass the mirror tier.
- `shells/android/SpikeUi.cpp:695-700,~793-806,892-902,906-933,1240` -- the same legs in `PadSession`.
- `tests/ProjectTests.cpp:248-416` -- v4 round-trip; v3→v4 migration (absent key → Medium, re-save stamps 4); out-of-set and non-integer refusals; command apply/undo/redo, factory branch, persisted-history rebuild.
- `tests/EngineTests.cpp:521-559` -- extend the velocity→gain case to the three tier values (proportional gains through the fold, `VoicePool.cpp:80-88`); the golden scenario (`tests/EngineScenario.h:252`, literal 90/100 triggers) stays untouched.
- `tests/PadGridTests.cpp` -- headless tier-strip cases in `gc_ui_tests`: the feed renders the active segment; a tap fires the listener with the tier value; cells clear 44 dp.
- Do not touch: `Engine.h:134-135` (ingress surface), `VoicePool.cpp:27-30` (identity params), suppression/pin blocks (root `CMakeLists.txt:25-101`, android `:19,34-36,105-114`), keystore/app id, the loader's duplicate/asset-less refusals, the Steps placeholder (`ui/MainView.cpp:41-44` — its "arrives with story 9" text stays true), the latency-leg discipline.

## Tasks & Acceptance

**Execution:**
- [x] `core/Constants.h` -- story-8 tier constants; retire `kDefaultVelocity` -- AD-8
- [x] `core/project/ProjectDoc.h` + `core/project/Container.cpp` -- `captureVelocity` field, format v4, v3→v4 migration, strict refusals -- AD-9
- [x] `core/undo/DocCommands.h` -- `SetCaptureTierCommand` + factory branch, loader-shared validation -- AD-10
- [x] `ui/PadGrid.{h,cpp}` -- tier strip (feed + listener), tokens, 44 dp -- UI framework §2/§3/§5
- [x] `shells/windows/main.cpp` + `shells/android/SpikeUi.cpp` -- tier mirror seed/update, capture velocity from the mirror, tier commands, smoke legs -- AD-24/AD-23
- [x] `tests/ProjectTests.cpp`, `tests/EngineTests.cpp`, `tests/PadGridTests.cpp` -- the proof for every matrix row -- verification

**Acceptance Criteria:**
- Given a new project or a v3 project, when it loads, then the capture tier is Medium 90.
- Given the owner taps Soft then Hard in the tier strip, when pad hits follow, then they enter ingress at 50 then 120 — audibly quieter then louder through the `velocityGain` fold — and each selection is one undoable command whose undo restores the prior tier exactly.
- Given any tier change, when the command applies, then no project state other than the tier field moves (changing the tier never alters anything recorded).
- Given save and reload, when the tier round-trips, then it is exact and the file stamps format_version 4.
- Given a tier value outside {50, 90, 120} from file or command, when it is loaded or applied, then the refusal names the locked tiers.
- Given the tier strip, when inspected, then every segment clears 44 dp, the active one renders the amber accent, and it is reachable in Perform on the 6.5" cover screen without horizontal scroll.
- Given `ctest`, when the suite runs, then all cases are green with `/W4 /WX` clean, the golden hash unchanged, and both shells' smokes exit 0.

## Implementation Notes

**2026-11-28 — implementation run (story 8 complete, all tasks executed).**
Core: story-8 tier constants in `core/Constants.h` (`kCaptureTierSoftVelocity 50` / `kCaptureTierMediumVelocity 90` / `kCaptureTierHardVelocity 120`, `kDefaultCaptureVelocity = Medium`; story-6's `kDefaultVelocity` retired — every use replaced, value 90 unchanged in behaviour); container format v4 in `core/project/ProjectDoc.h` (`captureVelocity` field + equality, `isValidCaptureVelocity` as the ONE tier-set validator, `docToVar` stamps `capture_velocity`, `docFromVar` requires the key as an integer inside v4 and migrates v1–v3 to Medium 90 — out-of-set values refuse naming the locked tiers); `SetCaptureTierCommand` (SetTempoCommand clone) + `"setCaptureTier"` factory branch in `core/undo/DocCommands.h`. UI: the TierRow painted inside `PadGrid` (mode/bank-row pattern; three segments, amber on the active one via the new `PadUiColours::tierActive` Accent token, fixed 44 px band; `setCaptureTier` feed + `padGridTierChosen` listener). Shells: tier doc-mirror seeded pre-`engine.start()`, updated only from accepted commands, `triggerSample` velocity + editor marker from the mirror, Windows smoke pad legs at the mirror tier. No engine/RT change (`Engine.h`, `VoicePool.cpp` untouched); golden `affb3e0eddf2a747` unchanged. Tests: v3→v4 migration, v4 round-trip for all three tiers, strict v4 refusals (missing/non-integer/out-of-set), command apply/undo/redo + no-other-field-moves + refusals, factory branch + malformed records, persisted-history rebuild, three-tier velocityGain fold, headless tier-strip cases (feed guard, tap value, 44 dp, amber render).

**2026-11-28 — follow-up hardening (three items, same boundaries).**
1. Matrix-audit gap closed: new engine case "voice pool: two in-flight hits at different tier velocities each render at its own velocityGain" — a Soft-50 hit triggers and, WITHOUT rendering to completion, a Hard-120 hit triggers; one render resolves both and the summed first frame is bit-exact `pcm·(50/127) + pcm·(120/127)` (the test entry carries a known non-zero data frame, so the sum means something; the existing three-tier sequential checks untouched). Pins the "Tier change mid-playback" and "Multi-touch flurry" rows' per-event velocity coexistence.
2. Identity-tap skip: `PadGrid::mouseDown`'s tier handling now returns WITHOUT firing the listener when the tapped segment's value equals the fed `captureTierVelocity` — a re-tap of the active tier is not a selection, so no no-op `SetCaptureTierCommand` can reach the undo stack (story-7 unchanged-commit discipline). Pinned headless ("a re-tap of the ALREADY-ACTIVE segment fires nothing - a different segment still fires"); the two existing tap tests now feed the active tier off the segment under test before tapping.
3. Label truth fix: the TierRow labels are built from the constants (`juce::String ("Soft ") + juce::String (kCaptureTierSoftVelocity)` etc.) instead of literals — a constants change cannot make a label lie (AD-8); the paint comment now states this accurately.

**Follow-up verification (all green):** `cmake --build build` zero warnings under `/W4 /WX`; `ctest` — `gc_core_tests` 117/117 cases, 2707 assertions, `gc_ui_tests` 23/23 cases, 178 assertions; golden scenario passes (`affb3e0eddf2a747` unchanged); Windows smoke exit 0, no `[ERROR` lines; `gradlew assembleDebug` BUILD SUCCESSFUL (Android Studio JBR as `JAVA_HOME`). Still owner hands-checks: audible tier difference + cover-screen reachability on the Fold7, `--ui` select → save/reload persistence.

**2026-11-28 — micro-fix: de-vacuumed the budget test's velocity→gain checks.** The "voice pool triggers at the budget…" case's `SamplePool::Entry` was value-initialized zeros, so its story-5 gain check and the story-8 three-tier loop held trivially (0 == gain × 0). The storage is now filled with a known non-zero frame (1.0f, the coexistence test's shape), making them real pins: the three-tier loop asserts the true gains 50/127, 90/127, 120/127, and the story-5 check — whose first frame sums all 64 in-flight budget voices — asserts the expected value mirrored in the render's accumulation order (voice slots in sequence), bit-exact, proving every voice carries the gain. Voice counts, refcounts, budget refusal and releases are data-independent and untouched; re-verified: build zero warnings `/W4 /WX`, `gc_core_tests` 117/117 + 2707 assertions, `gc_ui_tests` 23/23 + 178 assertions, golden case passes explicitly, Windows smoke exit 0.

## Review Triage Log

**Step-04 review loop 1 (2026-11-28):** three layers — blind hunter 16, edge-case hunter 5, verification-gap 1 (pre-verified). Verdicts rendered after verification at every cited site; no intent_gap or bad_spec entries — no loopback. Two patch groups applied; two defers recorded.

**Patch group (one dispatch, applied via the implementation agent):**

- PG1 — blind #5: `core/project/ProjectDoc.h`'s isValidCaptureVelocity comment says "No second validator anywhere" while `ui/PadGrid.h` carries `isTierVelocity` — **low** — verified: the UI display guard is a second membership expression reading the same locked constants; the one-rule claim is true of the core (loader/command/factory) but the comment's absolutism overstates it, and a future tier-set change must touch both enumerations — patch (comment rescoped to the core boundary; the display guard reads the same constants by design).
- PG2 — blind #12: the locked tier constants carry no static_assert — **low** — verified: `core/Constants.h` asserts kPadCount's mask width but nothing fails the build if a tier value is duplicated or escapes 1–127 (the exact AD-8 drift) — patch (distinctness + range asserts added, matching the file's assert culture).

**Defer group (ledger):**

- DG1 — verification-gap #1 (pre-verified): the shell tier-mirror glue (pre-start seed, store-back after an accepted command, capture-path adoption) has no executable verification — **medium** — verified as filed: no test instantiates the shell UI classes (`padGridTierChosen`/`captureTier`/`UiSession`/`PadSession` have zero test references; `tests/CMakeLists.txt` pulls only `PlainFsAdapter` from `shells/`); the smoke's `.ok`-only pad legs cannot observe velocity (not in telemetry); the demonstration (reordered store-back or omitted seed) passes every automated gate while hits capture at a stale tier and the strip lies — defer (filed disposition): settling it needs a shell UI harness or a velocity-observable on-device leg; the spec's owner hands-checks carry the check now.
- DG2 — blind #13: the trailing "the budget refusal left all voices intact" comment in the EngineTests budget case — **low, pre-existing** (a context line the diff did not touch; the trailing trigger succeeded on the emptied pool before story 8 too) — defer (ledger note; one-line comment correction whenever that file is next open).

**Rejected rows:**

- Blind #1 (frontmatter status stale at `in-progress`) — **false** — the status field is workflow-owned and moved draft → ready-for-dev → in-progress → in-review (current) with the run; the implementer correctly left it to the orchestrator.
- Blind #2 (empty Spec Change Log / Review Triage Log headers) — **false** — both sections fill at their workflow triggers (bad_spec loopbacks; this review, now written); the lane-scope decision's home of record is `deferred-work.md` by the story-7 precedent, echoed in the frozen block.
- Blind #3 (stale Results numbers: 116/116 and "four tier cases" vs the final 117/117 and five) — **low** — verified: the first-run block predates the two hardening passes and was never reconciled — rejected as a triage patch (the fix edits the spec file; the story-7 Blind #19 precedent) and handled as workflow hygiene: the Results block now carries the final numbers with a reconciliation line.
- Blind #4 (the tier mirror is not re-fed on undo/redo routes) — **false** — no route today moves the doc's tier outside `padGridTierChosen`: the app classes wire no undo/redo gesture (the smoke substrate never issues tier commands), and crash-restore replays history before `engine.start()`, after which the mirror seeds from the restored doc; a future second mutation surface is the story-6 ledger's standing settle condition.
- Blind #6 (`SetCaptureTierCommand::apply` accepts identity; the guard lives only at the UI edge) — **false** — the command matches its spec-named template: `SetTempoCommand` also accepts identity; the identity refusal belongs to the structural program/assignment commands whose identity records carry asset-corruption risk (the documented reason at DocCommands.h:642-651); the component's re-tap skip covers the only reachable route and no non-PadGrid caller exists.
- Blind #7 + edge-case #5 (44 px ≠ 44 dp; "no density/scale mechanism exists in either shell") — **false** — JUCE component coordinates are density-scaled logical units (the story-2 spike recorded 411×960 logical on the 1080-physical cover screen at scale 2.62), so the 44-unit band IS ≈44 dp at device density; the residual on-device feel is the listed owner hands-check.
- Blind #8 (the ≥44 mirror assertions are vacuous) — **false** — the verification-gap layer traced the pin from both directions: a component-only band change breaks the mirrored tap tests; a lockstep mirror change breaks the ≥44 assertions — the constraint holds and the mirror is the file's established test design.
- Blind #9 (silent feed guards; no transport-readout surfacing in the diff) — **false** — the feed guard drops out-of-set values no shell can produce (only accepted command values are fed — the established guarded-feed pattern) and the null-engine return is pre-setup defensive; the user-facing refusal surfaces through the existing command-channel log plus the commandRefused telemetry the transport readout already renders.
- Blind #10 (the smoke never exercises a non-default tier) — **low** — rejected: the tier values' consequence is pinned in the units (three-tier gains, coexistence sum, command set) and a smoke tier leg observes nothing new — velocity is not in telemetry and the smoke asserts `.ok`/masks only.
- Blind #11 (mid-playback/multi-touch rows pinned at VoicePool level, not through the ingress port) — **low** — rejected: the ingress port is a validated pass-through for velocity (its clamp/refusal pinned at :894-899); composing it with the pool-level coexistence pin would duplicate, not strengthen.
- Blind #14 (the out-of-set loader refusal never names `capture_velocity`) — **false** — the matrix requires naming the locked tiers, which the refusal does; the missing/non-integer path names the key; the tests assert exactly what the code emits — the Results block's slash phrasing compressed this and is now reconciled.
- Blind #15 (the deferral drops story 16's export leg) — **false** — the entry records the export leg as structurally guaranteed by AD-16's one render path (the lane value is part of the resolved event the render consumes); story 16's null test exercises the render path regardless — no unflagged obligation exists.
- Blind #16 (the ledger evidence is thinner than the story-7 entry) — **low** — rejected: the ledger is append-only (entries may not be modified); the full options-and-rationale of record lives in the frozen block's decision line.
- Edge-case #1 (a short enough layout collapses the pad cells below the three fixed rows) — **low** — verified: no `setResizeLimits` exists, so the Windows window CAN shrink below the ~112 px threshold — but the collapse class is pre-existing (the story-6/7 rows collapsed below ~62 px; story 8 shifts the threshold, adding no new failure mode) and a sub-150-px beatmaking window is not an everyday state; the fix adds resize-limit guards to both shells — rejected per the low rule.
- Edge-case #2 (a v1–v3 file carrying `capture_velocity` is silently discarded unvalidated) — **false** — unknown-key tolerance is the container's pre-existing documented posture; a v3 file's stray tier key is outside that version's contract and reading it as Medium is the documented migration; refusing stray keys would break the story-3 tolerance.
- Edge-case #3 (save stamps a drifted out-of-set tier; every later load refuses) — **false** — both doc writers validate the tier (the loader's requireInt + isValidCaptureVelocity; the command's apply) and the undo stack restores only recorded, validated pre-states, so the drift trigger is unreachable in this code (the story-7 triage #22 reasoning); a hand-edited file refusing visibly at load is the container's corruption posture.
- Edge-case #4 (an apply-time refusal permanently diverges the mirror) — **false** — the trigger is unreachable: the engine thread is the single doc mutator, the tier has exactly one command source whose `before` always equals the just-fed mirror, and SPSC order guarantees each apply's pre-state matches (rapid taps queue in order); the story-6 ledger's standing settle condition covers any future second surface.

## Spec Change Log

## Review Triage Log

## Verification

**Commands:**
- `& "C:\Program Files\Microsoft Visual Studio\18\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -G Ninja -B build -S . -DCMAKE_BUILD_TYPE=Release` -- expected: configure succeeds
- `cmake --build build` -- expected: zero warnings under `/W4 /WX`
- `ctest --test-dir build --output-on-failure` -- expected: all cases green incl. the new tier cases; golden `affb3e0eddf2a747` unchanged
- `.\build\shells\windows\grid-controller-windows.exe` -- expected: smoke exit 0, no visible-reason lines
- `.\build\shells\windows\grid-controller-windows.exe --ui` -- expected: the tier strip in Perform; select Soft/Medium/Hard, hear the difference, save/reload, the tier persists
- story 2's wrapped VS+JBR shell: `gradlew assembleDebug` from `shells/android/`, install on the Fold7 -- expected: the tier strip works on the cover screen; hits audible at each tier (owner hands-check)

**Results (2026-11-28, implementation run):**
- Configure: succeeds (VS 18 dev shell required for the standard-library INCLUDE/LIB paths — plain shells cannot compile; this is the pre-existing environment, unchanged).
- `cmake --build build`: green, zero warnings under `/W4 /WX` (any warning would have failed the build).
- `ctest`: `gc_core_tests` **117/117 cases (2707 assertions)**, `gc_ui_tests` **23/23 cases (178 assertions)** — all green. (Reconciled 2026-11-28: this block's original 116/2700 + "four headless tier-strip cases" figures were the FIRST implementation run; the follow-up hardening added the coexistence case and the re-tap case — the follow-up and de-vacuuming notes below carry the running counts.) "the deterministic scenario matches the cross-platform golden hash" passes — golden `affb3e0eddf2a747` unchanged; `Engine.h`/`VoicePool.cpp` untouched.
- New cases: v3→v4 migration (absent key → Medium 90, re-save stamps 4), v4 round-trip for all three tiers, out-of-set (87) and missing/non-integer key refusals naming `capture_velocity`/the locked tiers, tier command apply/undo/redo + no-other-field-moves + out-of-set/drifted pre-state refusals, factory branch + malformed-record refusals, persisted-history rebuild + replay; the three tier values through the velocityGain fold; the four headless tier-strip cases (feed guard, tap → listener value, 44 dp band, amber-on-active render).
- Windows smoke: exit 0, no `[ERROR` lines (only the pre-existing AD-13 3840-frame device-grant warning), all 20 smoke legs logged; the pad legs trigger at the doc-mirror tier.
- `--ui` launch check (headful, auto-stopped): stream opens, "ui: seven-tab shell up - ... pick the capture tier in the strip below the banks (Soft 50 / Medium 90 / Hard 120) ..."; the pre-existing on-disk project loaded through the v3→v4 migration without any error line; latency leg measured 0–1 ms per hit.
- Android: `gradlew assembleDebug` from `shells/android/` — BUILD SUCCESSFUL (JAVA_HOME pointed at Android Studio's JBR); the NDK build compiles the changed core, `SpikeUi.cpp` and `EngineOnDeviceTests.cpp` (constant renamed to `kDefaultCaptureVelocity`, same value 90).
- Left for the owner's hands-check (per the story): audible tier difference on the Fold7, cover-screen reachability/scroll inspection, and the tier-select → save/reload → persistence check in `--ui`.

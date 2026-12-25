---
status: approved
stepsCompleted: [1, 2, 3, 4]
inputDocuments:
  - '{project-root}/_bmad-output/HANDOFF.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/SPEC.md'
  - '{project-root}/_bmad-output/specs/spec-grid-controller/ui-framework.md'
  - '{project-root}/_bmad-output/planning-artifacts/architecture/architecture-grid-controller-2026-11-26/ARCHITECTURE-SPINE.md'
  - '{project-root}/_bmad-output/implementation-artifacts/epic-3-blueprint.md'
---

# Grid Controller - Epic 3: JUCE exit (Stories 40-50)

## Overview

The owner unlocked sharing on 2026-12-25: the app may be shared, source
and/or binaries, with no copyleft obligation on project code. The UI and
core toolkit the project was built on is licensed AGPLv3 / commercial, so
**Epic 3 removes it completely** and replaces it with own code plus four
small permissively licensed components. Eleven stories, ids 40-50, in four
phases. The planning blueprint is
[`epic-3-blueprint.md`](../../implementation-artifacts/epic-3-blueprint.md).

| Phase | Stories | What it proves |
|---|---|---|
| **P1 - Fixtures and spike** | 40 Pre-cutover behaviour fixtures, 41 Host spike | What must be reproduced is recorded while the old toolkit is still linked; a window, a canvas, touch, pinch and text entry work on both platforms |
| **P2 - Core** | 42 String and value types, 43 var / JSON / XML / zip, 44 audio decode, SHA-256, resampler | `core/` builds and tests with no toolkit at all; goldens unchanged |
| **P3 - UI framework and migration** | 45 Canvas and text, 46 Component tree, input, widgets, 47 `ui/` migration | The 27 shared panes run on the own framework; the 265 UI tests pass |
| **P4 - Shells and cutover** | 48 Windows shell, 49 Android shell, 50 Cutover | Neither shell links the toolkit; it is deleted; the records, stack table and licence say so |

The machine-readable story registry is
[`stories.yaml`](../../specs/spec-grid-controller/stories.yaml). Live status
is tracked in
[`sprint-status.yaml`](../../implementation-artifacts/sprint-status.yaml).

> **Binding rule for every story.** User-facing behaviour is identical: no
> story adds, removes, renames or adjusts a control, label, gesture,
> default, range, limit, confirmation or refusal. The manual master
> `docs/manual/GridController-User-Manual.md` is not edited. The one
> appearance change is the remove-track confirmation becoming an in-app
> card (stories 48/49), with unchanged wording.

> **Story identity.** Story ids are project-wide and stable (`40`...`50`
> in Epic 3). They are *not* epic-relative.

## Requirements Inventory

### Functional / capability requirements

No capability is added or changed. CAP-1..CAP-16 keep their behaviour; the
epic is verified by the existing suites and the existing hands-check
surfaces:

| Capability | Stories | What must not change |
|---|---|---|
| CAP-1 project container, autosave, relink | 42, 43, 44 | v12 files load and save byte-for-byte; the content hash is the same digest |
| CAP-2 sample library, import (WAV, AIFF, MP3, kit packs, `.xpa`) | 43, 44, 48, 49 | every import path, the defensive bounds, the library index |
| CAP-3 microphone sampling | 48, 49 | the capture card and the recorded take |
| CAP-4 pad grid, sixteen-touch timing | 41, 47, 48, 49 | one event stream per finger; the dispatch-time stamp (AD-4) |
| CAP-5, CAP-8, CAP-9, CAP-16 Steps and velocity | 47 | every gesture, including the pinch zoom and pan |
| CAP-10 clips, CAP-11 audio tracks, CAP-13 export | 47, 48, 49 | launch, capture, regions, the Export card and its pickers |
| CAP-12 mixer and inserts | 47, 48, 49 | the remove-track confirmation and its wording |
| CAP-14 fold lifecycle, cover reach | 41, 47, 49 | playback and selection survive the fold; every control reachable at cover width |
| CAP-15 Bluetooth playback review | 47, 49 | the persistent warning and the disabled capture |

### Non-functional requirements

- **Licence:** every dependency is MIT / BSD / zlib / Apache-2.0 / public
  domain and is listed in the ARCHITECTURE-SPINE stack table and
  `THIRD-PARTY-NOTICES.md`. AGPL/GPL is inadmissible.
- **Determinism:** goldens `affb3e0eddf2a747`, `0x87a86aeb5a008909`,
  `0x1e4528859f1d50fa` unchanged at every story; container v12; AD-7 build
  flags unchanged.
- **One UI tree (AD-1):** the panes stay in `ui/`, the framework is
  `ui/fw/`, and the per-shell window code is a five-method backend.
- **Gate:** `build-windows.bat test` (`CMAKE_BUILD_PARALLEL_LEVEL=2`):
  ctest 4/4, core >= 407 cases, UI >= 265 cases, manual and parity checks
  green. Android compile gate `build-fold7.bat assembleDebug` when a device
  is attached.
- **Process:** `[no-manual]` on every commit; three-lens review before any
  done stamp; session log per story.

## Stories

## Story 3.40: Pre-cutover behaviour fixtures

**Status:** backlog - **File:** [40-precutover-fixtures.md](../../specs/spec-grid-controller/stories/40-precutover-fixtures.md)

**Scope.** With the old toolkit still linked, record the outputs the
replacements must reproduce: text-formatting vectors, JSON bytes, SHA-256
digests, zip and XML parses, and decoded plus resampled PCM for WAV, AIFF
and MP3 fixtures. Windows only; no behaviour change.

## Story 3.41: Host spike - windows, canvas, touch, pinch and text entry

**Status:** backlog - **File:** [41-host-spike.md](../../specs/spec-grid-controller/stories/41-host-spike.md)

**Scope.** A throwaway test card drawn through `ui/fw/Root` and one backend
per shell: a Win32 window and the Fold7 Activity with a `SurfaceView`.
Measures frame pacing; proves multi-touch, the pinch bridge, the soft
keyboard, the fold, keep-screen-on and the Windows coordinate space. Its
device leg gates story 47.

**Owner legs:** W152, F168 (OPEN).

## Story 3.42: `core/base` - String and the value types

**Status:** backlog - **File:** [42-core-base-string.md](../../specs/spec-grid-controller/stories/42-core-base-string.md)

**Scope.** `gc::String`, `gc::Array`, `gc::StringArray`, `gc::Path`,
`gc::Time`, `gc::AudioBuffer`, the math helpers; a tree-wide scripted
token change across core, ui, shells and tests. Proven against the story-40
text vectors.

## Story 3.43: `core/base` - var, JSON, XML and zip

**Status:** backlog - **File:** [43-core-var-json-xml-zip.md](../../specs/spec-grid-controller/stories/43-core-var-json-xml-zip.md)

**Scope.** `gc::var`, `gc::DynamicObject`, `gc::Json` (a writer that is
byte-identical on the fixture corpus), an own bounded XML parser, and a
zip reader and writer over miniz.

## Story 3.44: `core/project/audio` - decode, SHA-256 and the resampler

**Status:** backlog - **File:** [44-core-audio-decode-hash-resampler.md](../../specs/spec-grid-controller/stories/44-core-audio-decode-hash-resampler.md)

**Scope.** Own WAV and AIFF readers and minimp3 behind the unchanged
`GuardedDecode` guards, an own SHA-256, an own Catmull-Rom resampler.
`gc_core` stops linking the toolkit.

## Story 3.45: `ui/fw` part 1 - canvas and text

**Status:** backlog - **File:** [45-ui-fw-canvas-text.md](../../specs/spec-grid-controller/stories/45-ui-fw-canvas-text.md)

**Scope.** `Colour`, `Rect`, `Point`, `Justification`, `Font`, `Graphics`,
`Image`, the glyph cache, stb_truetype, and system font loading. Built and
unit-tested beside the old toolkit; not yet used by the panes.

## Story 3.46: `ui/fw` part 2 - component tree, input and widgets

**Status:** backlog - **File:** [46-ui-fw-component-input-widgets.md](../../specs/spec-grid-controller/stories/46-ui-fw-component-input-widgets.md)

**Scope.** `Component`, `MouseEvent`, `Timer`, `TextEditor`, `Viewport`,
the shared `Root` and the five-method `Backend`. Delivery rules pinned by
unit tests.

## Story 3.47: `ui/` migration

**Status:** backlog - **File:** [47-ui-migration.md](../../specs/spec-grid-controller/stories/47-ui-migration.md)

**Scope.** The 27 pane files move to `ui/fw` types; the pixel tests run on
`gc::Image`; `AssignPane` becomes a painted list. Same controls, labels
and gestures; text is drawn by the new rasteriser.

**Owner legs:** W154, F170 (OPEN).

## Story 3.48: Windows shell host, pickers and the confirm card

**Status:** backlog - **File:** [48-windows-shell-host.md](../../specs/spec-grid-controller/stories/48-windows-shell-host.md)

**Scope.** Win32 host and message loop, COM file dialogs, keyboard, timers,
`PlainFsAdapter` on `std::filesystem`, and the shared remove-track
confirmation card. The Windows build links no toolkit.

**Owner legs:** W153 (OPEN).

## Story 3.49: Android shell host and SAF bridge

**Status:** backlog - **File:** [49-android-shell-host.md](../../specs/spec-grid-controller/stories/49-android-shell-host.md)

**Scope.** `GcSurfaceView`, the soft-keyboard connection, frame and poll
bridges, the SAF bridge that replaces the toolkit's document classes, the
library and manifest changes. The Android build links no toolkit.

**Owner legs:** F169, F170 (OPEN).

## Story 3.50: Cutover

**Status:** backlog - **File:** [50-cutover.md](../../specs/spec-grid-controller/stories/50-cutover.md)

**Scope.** Delete the toolkit fetch, modules, defines and scripts; fix
README, the stack table, the AD wording and the ui-framework wording;
replace the GPL `LICENSE` (owner call Q-i); add
`THIRD-PARTY-NOTICES.md`; add a `no_juce_check` test.

**Owner legs:** W155, F171 (OPEN).

## Status at a glance

- **Backlog (planned, not started):** 40, 41, 42, 43, 44, 45, 46, 47, 48,
  49, 50.
- **Owner legs OPEN:** W152-W155, F168-F171.
- **Owner calls open:** Q-h (track-removal confirmation versus manual
  line 254), Q-i (the licence replacing GPL v3), Q-j (Windows text face),
  Q-k (touch caret gestures).

The authoritative live status is
[`sprint-status.yaml`](../../implementation-artifacts/sprint-status.yaml).

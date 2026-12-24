# UI Framework — binding for all UI-bearing stories

> **Canonical visual and navigation contract.** Companion to `SPEC.md` alongside `platform-targets.md` and
> `velocity-model.md`. Every story that renders, extends, or reorganises a screen must conform to this document and
> must not invent alternative navigation, palette, or component patterns. Reference implementation (illustrative
> target state): `_bmad-output/ux/target-ui/` — open `index.html` in a browser.
>
> Established 2026-11-27 by owner review of the target-state mockup. Changes here follow the same procedure as the
> spec: append to `.memlog.md`, then re-derive.

## 1. One navigation model, three densities

All devices use **pane switching** — never scroll-to-reveal navigation, never a left rail, never horizontal scroll.

| Device | Tab bar | Behaviour |
|---|---|---|
| Windows 11 (test bed) | Bottom tab bar, below the transport | Tab switches the full-width pane; selection is exclusive; scroll position resets per pane switch |
| Fold7 unfolded (8.0") | Bottom tab bar, fixed, never scrolls away | Tab switches a full-width pane. The **Perform** pane alone keeps pads + sequencer + program simultaneously visible (CAP-14) |
| Fold7 folded (6.5") | Bottom tab bar, fixed | Tab replaces the single-column pane; no horizontal scroll anywhere (CAP-14) |

**The seven tabs, in this order, identical on every device:**

1. **Perform** — pad grid (CAP-4). On unfolded + Windows it also shows the program inspector and a compact mixer row; on folded it shows the pad grid with a program peek.
2. **Steps** — 16-step sequencer + velocity lane (CAP-5, CAP-8); a beat header (absolute beat numbers, bar starts emphasised, zoom readout — data display) and opt-in pinch-to-zoom with pan inside the grid's own bounds (UI-framework decision 2026-12-09).
3. **Mix** — 8 track strips + master (CAP-12).
4. **Program** — the selected pad's program editor (CAP-6, CAP-7).
5. **Session** — clip launch grid (CAP-10).
6. **Arrange** — timeline + regions, **with the Export card** (CAP-11, CAP-13).
7. **Library** — searchable, tagged sample library (CAP-2).

Rules:

- Tab order and labels are fixed. No device adds, renames, or reorders tabs.
- **Export is not a tab.** It lives as a card inside Arrange on every device (mixdown/stems, 16/24-bit, 44.1/48 kHz).
- The transport is always visible and never moves: on Windows and unfolded it sits above the pane; on folded it sits below the project header. Transport state (playhead, position, playing) is global and survives pane and fold changes.
- Every v1 capability is reachable from the seven tabs on the 6.5" cover screen with no horizontal scroll (CAP-14 success).

## 2. Design tokens (single source for both shells)

| Token | Value | Notes |
|---|---|---|
| Surface base | `#0b1016` graphite; panels `#121a23` gradient to `#10161d` | Dark-only UI, no light theme in v1 |
| Panel line | `#232e3a` (borders `1px`) | Consistent 6–11 px corner radii |
| Accent (selection / actions) | Amber `#ffb454`, soft bg `rgba(255,180,84,.12)` | Selected pad, active tab, capture tier, export |
| Playing (real-time) | Teal `#4dd4c6` | Reserved exclusively for RT telemetry |
| Danger / refusal | `#ff6f61` | Budget refusals, Bluetooth warning, muted hatching, destructive delete (the Steps step editor's DEL cell — UI-framework decision 2026-12-05) and the destructive project reset (the Library pane's RESET cell and its confirm cell — UI-framework decision 2026-12-15) |
| Track colours | Kick `#ffb454` · Snare `#ff8f6b` · Hats `#ffd27a` · Perc `#9be5b4` · Bass `#6aa9ff` · Chords `#b48cff` · Vox `#ff9ecb` · FX `#7fe0d8` | Shared by sequencer, session grid, arrange, mixer strips |
| Type | System sans; sizes 8.5–13 px in mocks; uppercase letter-spaced micro-labels | Mock sizes scale per device; use dp-relative sizes in the app |
| Touch targets | ≥ 44 dp (constraint, SPEC) | Tab bars, mixer rows, mode buttons must all clear it at device density |
| Mono data | Position, latency, file metadata in monospace | Never render engine numbers in the display face |

No third-party product names, icons, or trade dress anywhere (constraint). The mockup palette is the owner-approved starting point; changing a token is a UI-framework decision, not a story-level choice.

## 3. Component inventory (extend, don't fork)

Both shells render from the shared `ui/` tree (AD-1). Each component below exists once; device differences are parameters, not copies.

- **PadGrid** — 4×4, 8 banks; four flags only: assigned (project), playing (RT telemetry), muted (engine), selected (UI-transient, last touched). Four states derive from four owners — the paint code invents nothing.
- **BankRow / ModeRow (Play, Mute, Assign, Note) / TierRow** — capture tiers Soft 50 / Medium 90 / Hard 120 (velocity-model.md). Changing tier never alters recorded notes.
- **AssignPane** — sample picker overlay on the pad grid; assignment is one undoable command.
- **ProgramEditor** — up to 4 layer rows (level/pan/tuning/filter/env + envelope sketch), velocity-band strip with marker, key-zone strip (note mode), choke/mute groups, source card with waveform + loop points.
- **Sequencer** — 16-step grid per track, per-step velocity/probability/ratchet badges, velocity lane, step editor (velocity/probability/ratchet/LEN), pattern settings (swing, length, count-in, quantise); a beat header (absolute beat numbers per beat group, bar starts emphasised, bar separator, zoom readout — data display at 24 px) and opt-in pinch-to-zoom with horizontal pan (pinch, header drag, wheel / Shift+wheel; default zoom fits all columns — UI-framework decision 2026-12-09); an empty-slot tap commits on release so a pinch never programs a step. A fifth record-row cell `PRESET` opens a modal two-level genre/subgenre chooser (family rows -> subgenre chips -> danger-token overwrite confirm, with the unmatched-role summary; every cell >= 44 dp; tokens only; UI-framework decision 2026-12-09, CAP-16).
- **Mixer** — compact rows below 1160 px width (the 748 px unfolded Fold7 and the cover) and expanded strips above it (`Mixer::Geometry::expandedMinWidth`, story 17, memlog 106); level, pan, 4 sends A–D, inserts, M/S. A Sends summary card accompanies the compact and expanded Mix panes.
- **Transport** - play/stop/record/Q (count-in, quantise strength, note repeat)/metronome; position, tempo, 4/4; latency chip, sample rate, voice count, the output route name. Tempo is an editable cell (tap opens the tempo row: -10 / -1 / +1 / +10 BPM, one undoable command per tap, the control reaching 20-300 BPM - UI-framework decision 2026-12-05). Stop preserves the playhead (AD-4), so the strip carries two rewind gestures - a Stop tap on an already-stopped transport locates to bar 0, and a tap on the Arrange bar ruler locates to that bar (both one engine locate, no doc change, no undo entry - UI-framework decision 2026-12-10). Bluetooth state replaces the latency chip with a persistent warning and disables capture (CAP-15) - visibly, on every device. The strip opens with a 24 px status line at every width (layout L1, UI-framework decision 2026-12-24, story 28): position (mm:ss.t), sample rate, voice count (active/64), the output cell (`BT route` in playback-only mode, otherwise `buf` plus one granted device buffer in ms) and the save state (`SAVED` / `AUTOSAVED` / `UNSAVED` / `READ ONLY`). On wide screens line 1's right cell names the classified output route (the device, or `BT: <name>`, or `output unknown`) replacing the old hardcoded `Master`; line 2 keeps touch latency, REC phase and the message slot, which gained the width the voice count gave up. The compact strip paints the status line only. The status line is data display, not a control.
- **SessionGrid** — 8 track rows × clip slots; playing/queued outlines; follow-action chips; capture-to-arrangement.
- **ArrangeTimeline** — bar ruler, 8 track lanes with regions, playhead; trim/fade/move/loop; region, span and Export cards. While a region, span or Export card is open, the lanes end above the card and scroll vertically inside that viewport; the track-name column is the scroll handle (a drag, or the wheel on Windows), opening a region or span card scrolls its track into view, and placing a clip is a tap on the lane body, never on the name cell (UI-framework decision 2026-12-24, story 24).
- **LibraryPane** — search field, tag chips, rows (name, duration/rate, tags, audition) with recorded-source marking; import sources: share sheet, connected drive, offline. A `RESET` cell sits left of `IMPORT` in the 52 px top band (danger token, >= 44 dp, no new row, no horizontal scroll): tapping it opens an in-pane confirmation naming what the reset clears (pads, patterns, tracks, clips, arrangement, regions, mixer settings, undo history — cannot be undone) and what it keeps (the sample library: samples, names and tags); CANCEL or a tap outside the cells is inert and only an explicit RESET reaches the shell (UI-framework decision 2026-12-15, story 22). A `?` cell sits left of `RESET` in the same 52 px top band (idle token, 48 x 44; the search band narrows by a further 56 px) and opens the user manual: a full-pane overlay owned by `MainView` (contents list, vertical-only scroll with a 44 px scrollbar, a 44 dp `CLOSE` cell and a `CONTENTS` cell, tokens only, ASCII only). It is not an eighth tab; it covers the pane, the transport and the tab bar while open, never the playback-only warning band, and touches no engine, doc or undo state (UI-framework decision 2026-12-21, story 23).

## 4. Honesty rules (visible, never silent)

- Latency, sample rate, voice count and output route live in the chrome on every device.
- The chrome's output cells are the classified route and its device name, the granted device buffer (`buf X.Xms` = `bufferFrames / sampleRate`, one buffer, never labelled or implied as a round-trip latency) and the save state (`SAVED` / `AUTOSAVED` / `UNSAVED` / `READ ONLY`, published by `ProjectController::saveState` — UI-framework decision 2026-12-24, story 28).
- Budget refusals (voices, inserts, pool) name their reason — never a silent downgrade. A refused Steps note move names its reason in the transport strip's message line for three seconds (story 28.3).
- Bluetooth output: persistent timing warning, performance + mic capture visibly disabled, restored on route switch without losing playback.
- Autosave state is visible in the transport strip's status line (story 28; the app has no title chrome).
- A destructive project action names what it clears and what it keeps before anything is issued (the RESET PROJECT confirmation, UI-framework decision 2026-12-15).

## 5. Compliance checklist for any UI story

Before marking a UI story done, verify:

1. [ ] Navigation only via the seven fixed tabs on every device (no new panes without a UI-framework decision).
2. [ ] Palette/typography from §2; no new colours except by token decision.
3. [ ] New controls ≥ 44 dp at device density; no horizontal scroll on the 6.5" screen at the default zoom (an owner-opted zoom may pan the Steps grid inside its own bounds — UI-framework decision 2026-12-09 — but a page or pane never scrolls horizontally).
4. [ ] Pad states derive only from the four owners; playing accent not reused for anything else.
5. [ ] New numbers (latency, budgets, counts) are visible in the chrome and rendered in mono.
6. [ ] Fold transition keeps transport/playhead/selection; nothing restarts.
7. [ ] Component extended in the shared `ui/` tree — no shell-specific fork (AD-1).
8. [ ] Mockup updated or a follow-up UX note added when a story changes structure (not yet in `target-ui/index.html`: the Steps beat header and zoom, the PRESET chooser, the LEN cell, RESET, the `?` cell and manual overlay, and the transport strip's status line — UX follow-up, tracked in deferred-work.md).
9. [ ] On Android, the OS's reserved bottom area (navigation bar / One UI taskbar) is excluded: the tab bar and transport strip lay out above `MainView::setSafeAreaBottom` (UI-framework decision 2026-12-05 — the app never draws under the system menu, and never tries to sit above it).
10. [ ] A data-display band that also carries a gesture (the Steps beat header's pan, 24 px) is a declared exception to the 44 dp control rule: the gesture is a secondary affordance and pinch-out returns to fit (UI-framework decision 2026-12-09).
11. [ ] A destructive action confirms in an overlay: the confirm cell uses the danger token, cancel is inert, the confirm cell is never adjacent to the invoking cell, and the dialog names what is cleared and what is kept (UI-framework decision 2026-12-15, story 22 - the Library pane's RESET PROJECT control; the mockup does not show it yet - UX follow-up).
12. [ ] A full-pane overlay has a 44 dp dismiss cell, covers the tab bar while open, never covers a persistent warning, and issues no command (UI-framework decision 2026-12-21, story 23 - the user manual overlay; the mockup does not show the `?` cell or the overlay yet - UX follow-up).
13. [ ] While a region, span or Export card is open, the lanes end above the card and scroll vertically inside that viewport. The track-name column is the scroll handle (a drag, or the wheel on Windows). Opening a region or span card scrolls its track into view. Placing a clip is a tap on the lane body, never on the name cell (UI-framework decision 2026-12-24, story 24).
14. [ ] The story's Review Triage Log records a three-lens review (blind, edge-case, verification-gap) run on the story's diff before the done stamp, whatever the story's size (process decision 2026-12-24, story 25 - retro A12).
15. [ ] A chrome readout shows a measured or granted number and names what it is; an unmeasured quantity is stated as unmeasured, never estimated (UI-framework decision 2026-12-24, story 28 - the buffer cell is one granted device buffer, round-trip latency is unmeasured).

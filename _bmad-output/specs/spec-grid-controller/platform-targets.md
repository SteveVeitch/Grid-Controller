# Platform Targets

One deliverable, one test bed, one project format. The Fold7 sets the ceiling; Windows 11 is where the app is built and validated before the APK is installed on the device. Every number here is an acceptance threshold, not an aspiration.

## Verified device baseline

| | Windows 11 (test bed) | Samsung Galaxy Z Fold7 (target) |
|---|---|---|
| OS | Windows 11 (x64 required) | Android 17, One UI 9.0 (shipping baseline was Android 16 / One UI 8; the device has been updated) |
| CPU | Any x64 with SSE4.2 | Snapdragon 8 Elite for Galaxy, 8-core |
| RAM | 8 GB minimum | 12 GB |
| Storage | Any; user-chosen project location | 512 GB, app-scoped, no card slot |
| Main display | Any | 8.0" 2184×1968, 120 Hz |
| Secondary display | None | 6.5" 2520×1080, 120 Hz cover |
| Audio output | Any WASAPI/ASIO device | USB-C, device speakers, Bluetooth (playback only), no 3.5 mm jack |
| Audio input | System default capture device (test only) | Built-in microphones |
| Stylus / pressure | N/A | **No S Pen support** |
| Thermal headroom | Sustained | Throttles under sustained load |

## Audio path and latency budget

| | Windows 11 (test bed) | Fold7 (target) |
|---|---|---|
| API | WASAPI exclusive or ASIO | AAudio low-latency (Oboe) |
| Buffer | 128–256 frames | 128–256 frames |
| Round-trip target | ≤ 10 ms | ≤ 20 ms |
| Worst case allowed | 15 ms | 25 ms |
| Fallback | WASAPI shared (flagged, not silent) | AAudio legacy path (flagged, not silent) |

Latency is measured round-trip at 48 kHz with the default kit and two inserts per track. A configuration that misses the worst case is reported to the owner rather than degraded silently — timing must never be quietly unreliable.

### Bluetooth (excluded from the budget)

Bluetooth output is permitted for playback review only, never for performance or recording monitoring.

| Path | Typical latency |
|---|---|
| SBC / AAC (A2DP default) | 150–250 ms |
| aptX Low Latency | ~40 ms, but not offered on Galaxy devices |
| LE Audio / LC3 | 20–30 ms claim, 50–100 ms realistic end-to-end |

Every case is 2–10× the round-trip budget, which is why CAP-15 disables performance input and microphone recording while Bluetooth is the active output. Delaying the speakers to match Bluetooth latency is not an acceptable workaround — it would put pad response roughly 200 ms behind the touch.

Simultaneous split output (speakers plus a Bluetooth cue) is not achievable from an ordinary Android app: multi-device routing is a system-API feature (`setPreferredDeviceForStrategy`), and Samsung's Separate App Sound is a user setting that routes whole apps, not streams from one app.

## Compute budgets

| Resource | Windows 11 (test bed) | Fold7 (target) |
|---|---|---|
| Stereo voices, sustained | 64 | 64 |
| Per-program polyphony | 32 | 32 |
| Stereo audio tracks | 8 | 8 |
| Inserts per track / master | 4 / 2 | 4 / 2 |
| Send buses | 4 | 4 |
| Sample pool in RAM | 512 MB | 512 MB |
| Project load, 8-track session | ≤ 5 s | ≤ 5 s |
| Cold start to playable | ≤ 6 s | ≤ 6 s |
| Sustained playback before glitch | 30 min | 30 min at 50% voice budget |

The Fold7 numbers assume the device is not charging and not thermally saturated. Both test bed and device must degrade by refusing to add voices or inserts at the limit, with a visible reason — never by dropping audio silently.

## Form factor mapping (Fold7)

| State | Display | Layout contract |
|---|---|---|
| Folded | 6.5", 21:9 | Single-column workflow. Pad grid at 4×4 minimum 44 dp targets; step sequencer and mixer as switchable panes. Every capability reachable without horizontal scroll. |
| Unfolded | 8.0", near-square | Pad grid plus step sequencer plus one editor pane visible simultaneously; mixer as a full-width pane. |
| Transition | Mid-session | Transport, playhead, and audio continue uninterrupted. Layout reflows without losing selection, scroll position, or an in-progress edit. |

## Lifecycle obligations (Android)

- Targeting API 37 (Android 17): the large-screen resizability opt-out is removed, so both fold states must be handled natively (CAP-14).
- Audio focus loss pauses playback and preserves position; regain does not auto-resume without user action.
- Incoming call, alarm, or notification follows the same path as focus loss.
- Screen-off with the app foregrounded continues playback if the user enabled it; otherwise it pauses and saves.
- Edge-to-edge windows cannot draw above system UI, so the app reserves the reported bottom inset (the OS navigation bar / unfolded taskbar, 48 dp unfolded) and lays every strip, tab, and pane above it.
- Fold/unfold is a configuration change, not a restart — no engine teardown.
- Process death restores from the last autosave (CAP-1).
- Storage access uses SAF; no assumption of a browsable filesystem or removable media.

## Lifecycle obligations (Windows test bed)

- Audio device change (unplug, default-device switch, sample-rate change) re-opens the stream without losing transport position.
- Exclusive-mode denial falls back to shared mode with a visible latency warning.
- Sleep/resume and session lock preserve state; no engine teardown across them.
- Multiple instances of the app must not corrupt the same project file; a second instance opens read-only or warns.

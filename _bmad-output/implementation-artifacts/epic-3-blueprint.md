# Epic 3 - JUCE exit: implementation blueprint

- Date: 2026-12-25. Planning pass over `main` at `e944b89` (two uncommitted
  doc edits in the tree: `HANDOFF.md`, spec `.memlog.md` - the sharing-unlocked
  records; not part of this blueprint).
- Owner decision (2026-12-25): the app may be shared (source and/or binaries)
  with no copyleft obligation on project code. JUCE (AGPLv3 / commercial EULA)
  is removed completely; every dependency must be MIT / BSD / zlib / Apache-2.0
  / public domain.
- Status of this document: a plan. No code, test, manual, story file, registry
  or ledger in the repo was edited while it was written. The staged records
  that go with it are in `epic-3-records/` (see its `MANIFEST.md`).
- Out of scope: the pre-existing owner backlog (Epic 2 done stamps, owner legs
  W144-W151 / F156-F167, Q-a..Q-g, the A9 waivers), any audio-backend change
  (WASAPI and AAudio stay as they are), any engine or container change.

---

## 0. Corrections to the brief, verified facts and computed findings

### 0.1 Corrections (these change what a story has to do)

Counts below are my own census at `e944b89` (regex over `juce::<Type>` and
`JUCE_<MACRO>` tokens, generated `ManualContent.*` excluded). They are higher
than the brief's numbers because the brief under-counted; the shape is the same.

| Tree | Files | `juce::` refs | Make-up |
|---|---|---|---|
| `core/` | 75 | 3,337 | String 2,511, var 261, int64 225, ignoreUnused 80, DynamicObject 66, Array 53, AudioBuffer 25, StringArray 22, File 19, JSON 11, XmlElement 5 + XmlDocument 3, AudioFormatReader 6, AudioFormat 4, WavAudioFormat 2, AiffAudioFormat 2, **MP3AudioFormat 2**, **ZipFile 2**, **Interpolators 2**, **MemoryInputStream 4 / MemoryOutputStream 2**, **MathConstants 2**, Time 4, SHA256 3, jlimit 9, jmax 3, jmin 2 |
| `ui/` | 27 | 2,463 | String 645, Colour 462, Rectangle 328, Justification 223, jlimit 136, Font 133, jmax 125, MouseEvent 68, FontOptions 49, TextEditor 38, Graphics 36, jmin 33, Point 31, StringArray 28, Component 26, File 8, MouseWheelDetails 7, Viewport 6, Line 4, ListBox 2, GlyphArrangement 2, Time 2, Timer 2, ListBoxModel 2, TextButton 1; `JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR` x14 |
| `shells/windows/` | 9 | 642 | String 427, File 48, FileBrowserComponent 14 + FileChooser 12, Timer 8, MessageManager 6, FileOutputStream 2, FileInputStream 1, ZipFile 1, JSON 2, AlertWindow 1, DocumentWindow 1, Desktop 1, SystemStats 1, Time 14 |
| `shells/android/` | 21 C++ | 964 | String 619, File 29, Thread 25, **AndroidDocument 24 + AndroidDocumentIterator 7**, Time 19, Timer 14, MessageManager 11, **getEnv 10**, **URL 10**, JUCEApplication 3, Desktop 2, SHA256 2, AudioBuffer 5 |
| `tests/` | 20 | 1,868 | String 805, ignoreUnused 189, Point 159, var 147, File 117, DynamicObject 102, Rectangle 35, Array 34, AudioBuffer 29, **Image 20 / Graphics 8**, ModifierKeys 17, JSON 14, SHA256 14, Desktop 6 |

1. **The core does more than the brief lists.** Besides String/var/JSON it
   uses an XML parser (`XmlDocument`/`XmlElement`, the kit-pack program
   files, `PackImporter.cpp`), a zip reader (`ZipFile`, `.xpa` archives), an
   MP3 decoder (`MP3AudioFormat` in `GuardedDecode.cpp` and
   `AuditionSource.cpp`), a Catmull-Rom resampler
   (`Interpolators::CatmullRom` in `Importer.cpp:729` and
   `SamplePool.cpp:280`), `MathConstants`, a UTF-8 validator
   (`CharPointer_UTF8::isValidString`, `AtomicFile.h:147`) and a character
   class test (`CharacterFunctions::isLetterOrDigit`, `MixdownExporter.cpp:105`).
2. **`juce::AudioBuffer<float>` is the audio block type of the core's port
   interface** (`IAudioIoPort::processAudio`, `AuditionSource`, `Engine.h`,
   `MixerGraph.h`, `MixdownExporter.h`). The audio backends are JUCE-free in
   their I/O but not in their types: the WASAPI/AAudio files carry 5-50
   `juce::String`/`jlimit`/`Time`/`AudioBuffer` references each. Removing
   them is a token replacement in those files, not a backend change.
3. **UI tests render to pixels.** `juce::Image` + `juce::Graphics` with
   `getPixelAt` assertions: `PadGridTests.cpp:384, 418, 1587, 3293`,
   `SequencerTests.cpp:2730`, `SessionTests.cpp:1012, 1487, 1637`. The
   replacement needs an offscreen canvas with the same `paint(Graphics&)`
   entry. Tests also build `juce::MouseEvent` from
   `Desktop::getMainMouseSource()` (9 sites) and measure text with
   `GlyphArrangement::getStringWidthInt` (2 sites).
4. **The UI drawing surface is small and flat.** Every paint call in `ui/`
   uses one of: `setColour` 411, `drawText` 187, `setFont` 180, `fillRect`
   173, `drawFittedText` 36, `drawRect` 35, `fillAll` 18, `reduceClipRegion`
   9, `saveState`/`restoreState` 9/9, `drawDashedLine` 4, `drawVerticalLine`
   3, `drawLine` 2, `getCurrentFont` 1. No rounded rectangle, ellipse, path,
   image, gradient or clip-path is drawn. Overrides declared: `paint` 16,
   `mouseDown` 15, `resized` 13, `mouseUp` 11, `mouseDrag` 10,
   `visibilityChanged` 5, `mouseWheelMove` 4, `mouseMagnify` 2,
   `timerCallback` 2, `mouseDoubleClick` 1. No `mouseMove`/enter/exit, no
   key handling, no clipboard, no accessibility.
5. **The Android Java bridge is already ours.** `MainActivity` extends
   `android.app.Activity`, not a JUCE class, and talks to C++ through twelve
   `native` methods (`onDisplayChanged`, `onPinchGesture`,
   `onSafeAreaInsetsChanged`, `onAudioFocusLost`, `onSharedReceived`,
   `onSafPicked`, `onSafExportPicked`, `onSafPatternPicked`,
   `setLatencyLegEnabled`, `setStartupSmokesEnabled`,
   `setAcceptanceLegMode` ...). JUCE supplies only: the Application class
   (`com.rmsl.juce.JuceApp`), the library load (`Java.java` ->
   `libjuce_jni.so`), the component peer that attaches its own view to the
   Activity, and the JNI helpers (`getEnv`, `AndroidDocument`).
6. **One user-visible element depends on JUCE: the remove-track
   confirmation.** Both shells call `AlertWindow::showAsync` with the title
   `Remove track`, the buttons `Remove` / `Cancel` and a message naming the
   pads routed to the track (`shells/windows/main.cpp:5426-5444`,
   `shells/android/SpikeUi.cpp:1888-1906`). Windows draws it with JUCE's own
   dialog; Android shows a system alert through JUCE.
7. **The manual contradicts that confirmation today.**
   `GridController-User-Manual.md:254` says of removing a track "a
   confirmation is not asked; undo restores it ...". The shipped code does
   ask. Epic 3 keeps the behaviour (the ask stays) and leaves the manual
   untouched; the mismatch is an owner call (Q-h, section 4.3).
8. **The repository `LICENSE` is GNU GPL v3.** It must change with the
   cutover or the "no copyleft obligation" decision is not true of the
   source. Owner call Q-i (4.3); default in story 50: MIT.
9. **Two scripts name JUCE.** `scripts/shell_twin_parity.py:96` has an
   allow-list entry whose text mentions `juce::String(...)`;
   `build-fold7.bat:6` has a comment about `juceaide`. `README.md` lines 16,
   97, 99 and 208 name JUCE; line 208 still calls the project "personal,
   non-distributed".
10. **`ARCHITECTURE-SPINE.md` names JUCE in eight places**: the stack table
    row and "WASAPI exclusive via JUCE", AD-1 ("The shared JUCE component
    tree"), AD-12 ("Windows reactivation gaps in stock JUCE"), AD-14
    ("personal use, no store"), the build row ("JUCE floor"), the structural
    seed ("shared JUCE component tree") and the deferred note on the MP3
    decoder. `ui-framework.md` section 3 names `juce::Viewport` once.
11. **JSON numbers are all integers.** No `double`/`float` enters a `var`
    anywhere in `core/` (no `isDouble`/`toDouble`, no `var (double)`), so the
    JSON writer only has to format integers, strings, arrays and objects in
    insertion order. The container is written with
    `JSON::toString (root, true)` (one line); the pattern file and the
    projects registry with `false` (indented). No test asserts the written
    bytes of a container directly, so byte identity is a choice (1.3), not a
    requirement proven by an existing test.
12. **The goldens do not run through decode.** `EngineScenario.h` builds its
    material from synthesised samples; the engine golden and both export
    goldens never enter `GuardedDecode` or the resampler. A new decoder
    cannot move them. What it can change is the PCM of files imported
    after the cutover (0.2, F2).

### 0.2 Computed findings (verify first in the named story)

**F1 - Text appearance will change; layout will not.** Every control rect in
`ui/` is computed in code from the component width (the `Geometry::compute`
functions, pinned by the 265 UI tests). What a different text stack changes
is glyph shape and advance width: a label that fits today may be squeezed by
`drawFittedText` or ellipsised by `drawText`. Mitigation: same face on
Windows (today's face, recorded in story 41), device legs W154 / F170, and
the two existing width tests (`PadGridTests.cpp:2293`, `ManualTests.cpp:138`)
keep running. Pixel-identical text is not a goal of this epic and is not
achievable; rect-identical layout is.

**F2 - Newly imported audio may differ by a few LSB.** Library content hashes
are over raw source bytes (AD-9), so hashes, relink and the index are
unchanged. Already-stored blobs are never re-decoded. Only an import made
after the cutover produces different float samples if the WAV/AIFF integer
to float conversion, the MP3 decoder or the resampler is not bit-identical.
Story 40 records decode fixtures so stories 44 can prove WAV/AIFF/resampler
identity; MP3 identity is not achievable with a different decoder and is
recorded, not hidden.

**F3 - Android `eventTime` is dispatch time.** JUCE stamps mouse events with
`Time::getCurrentTime()` when the peer delivers them, not with the OS touch
timestamp. The replacement stamps the same way, so the one input-latency
model (AD-4) and the `--latency-leg` numbers are comparable before and
after. (Verify in story 41 by reading `juce_ComponentHelpers.h:227` at the
pinned tag; that is what the census found.)

### 0.3 Conventions carried into every story

- `[no-manual]` on every commit (no code change under `ui/`, `core/`,
  `shells/` is user-facing in this epic). The one exception is 48/49 if the
  owner answers Q-h by dropping the confirmation; that becomes its own
  story, not an edit inside Epic 3.
- Gate: `build-windows.bat test` with `CMAKE_BUILD_PARALLEL_LEVEL=2` (close
  the Windows client first): ctest 4/4, `gc_core_tests` >= 407 cases /
  567,199 assertions, `gc_ui_tests` >= 265 cases / 14,543 assertions (case
  counts may rise, never fall), `manual_source_check`, `shell_twin_parity_check`
  (ratchet 1,794; new twin lines need an allow-list entry or must not exist).
  Goldens `affb3e0eddf2a747`, `0x87a86aeb5a008909`, `0x1e4528859f1d50fa`
  bit-identical at every story. Container stays v12.
- Android compile gate `build-fold7.bat assembleDebug` only when a Fold7 is
  attached; a story that touched `shells/android/` and could not run it says
  so in its Verification block and leaves its F rows OPEN.
- Per-story `juce` census line in the Verification block: the output of
  `rg -c -i juce core ui shells tests CMakeLists.txt` summarised per tree.
- The manual master `docs/manual/GridController-User-Manual.md` is not
  edited by any story. `generate_manual.py` scans only `ui/*.h` and
  `ui/*.cpp` (top level, `Path(ui_dir).glob("*.h")`), so the new framework
  code lives in `ui/fw/` and the panes stay where they are: every ALL-CAPS
  label literal stays in a scanned file and `manual_source_check` stays
  green with the master untouched.
- Review gate: three-lens review and a filled `## Review Triage Log` before
  any `done` stamp; session log via `write-run-logs`; deferred work appended,
  never spliced.
- Clean-room rule: every replacement is written from a behavioural
  specification and test vectors. No JUCE source file, header or fragment
  is copied into the repository, and nothing under a JUCE licence travels
  with the project. Reading the pinned JUCE tree to learn what a function
  does is allowed during the epic; the tree is deleted at cutover and stays
  reachable at `e944b89` through git.
- Hands-check rows: W152+ / F168+. Spec memlog from 158; architecture memlog
  from 62.

---

## 1. The replacement stack

### 1.1 Decision: no SDL - an own host layer, an own software canvas, stb_truetype for text

**Chosen**

| Layer | Choice | Licence | Where |
|---|---|---|---|
| Strings, JSON, arrays, time, audio block, hashing | Own C++20 (`core/base/`) | project licence | `gc::String`, `gc::var`, `gc::DynamicObject`, `gc::Json`, `gc::Array`, `gc::StringArray`, `gc::Path`, `gc::Time`, `gc::AudioBuffer<T>`, `gc::SHA256` |
| WAV / AIFF read | Own readers (PCM 8/16/24/32, IEEE float 32/64, `WAVE_FORMAT_EXTENSIBLE`, AIFF/AIFC big-endian) | project licence | `core/project/audio/` |
| MP3 read | **minimp3** (single header + source), pinned release | CC0-1.0 / public domain (verify in the vendored header at story time) | `third_party/minimp3/` |
| Zip read (`.xpa`) and the zip writer used by the pack smoke and tests | **miniz** (single header + source), pinned release | MIT (verify at story time) | `third_party/miniz/` |
| XML (kit-pack program files) | Own bounded parser (elements, attributes, text, the five built-in entities, no DTD) | project licence | `core/project/Xml.{h,cpp}` |
| Resampler | Own 4-tap Catmull-Rom, proven against the story-40 fixtures | project licence | `core/project/Resampler.h` |
| GUI types, component tree, input, widgets | Own (`ui/fw/`) | project licence | section 1.2 |
| Text rasterising and metrics | **stb_truetype** (single header), pinned release | public domain or MIT-0 (verify at story time) | `third_party/stb/` |
| Font files | Never shipped. Resolved from the OS at run time: Windows via GDI `GetFontData` for the face in use today; Android via the NDK font API (`AFontMatcher_match` / `AFont_getFontFilePath`, NDK r30 headers `android/font_matcher.h`), with a candidate-path fallback | OS-provided, not redistributed | shells |
| Window, surface, events, keyboard | Own: Win32 (`shells/windows/Win32Host.cpp`) and the existing `MainActivity` + a `SurfaceView` (`shells/android/AndroidHost.cpp`) | project licence | shells |
| File dialogs | Windows: COM `IFileOpenDialog` / `IFileSaveDialog` (ole32 is already linked). Android: the existing SAF intents and `ContentResolver` calls, moved from JUCE's `AndroidDocument` into our own JNI bridge | project licence | shells |
| Test framework | doctest 2.4.12 (unchanged) | MIT | already pinned |

Each third-party file is added once (story 43 for minimp3 and miniz, story
41 for stb_truetype) with its licence text intact and a row in the
ARCHITECTURE-SPINE stack table and in a new `THIRD-PARTY-NOTICES.md` (story
50), which sharing requires. Story 41 vendored stb_truetype early because
D41-b's clipped-text card exercises the real system-font path; its stack row
and story 45's scope line were updated then.

**Why not SDL3 + SDL3_ttf.** SDL3 (zlib) would remove the Win32 window, the
Android surface and most keyboard/IME code. It was rejected for this
project because:

1. It does not solve the two hard parts here. It has no system-font API
   (the font file problem stays), and its Android main-thread model moves
   `main()` onto a separate `SDLThread`, so every one of our twelve JNI
   bridges, the pinch detector, the keep-screen-on flag, the latency legs and
   the share-sheet path would be re-plumbed around SDL's `SDLActivity`.
2. It adds roughly 1.5 M lines of dependency to a project whose whole
   drawing surface is 13 call types on a flat dark theme, built at
   `CMAKE_BUILD_PARALLEL_LEVEL=2`.
3. Its event timestamps are SDL ticks, not wall-clock milliseconds, so the
   AD-4 stamp would have had to be rebuilt.
4. The existing `MainActivity` (911 lines) and the pinch bridge verified on
   the device on 2026-12-25 (F135/F136/F166) are kept as they are.

SDL3_ttf would additionally pull FreeType (FTL) and optionally HarfBuzz for
a UI that is ASCII-only by rule (the manual generator fails on non-ASCII,
labels are ASCII). stb_truetype is one header and no build cost.

**Why software rendering.** The UI is already software-rendered: the story-2
spike recorded that JUCE 9.0.6 renders software-only on the Fold7 at about
80 Hz in release. An own canvas (ARGB8888 back buffer, dirty-rectangle
repaint, glyph cache) has the same budget with no GPU path to validate.

### 1.2 Decision: a compat layer in `ui/fw/` (yes) - exact surface

A thin framework that mirrors the JUCE API shapes `ui/` uses today, so the
migration of the 27 pane files is a scripted token change plus a short list
of hand edits. Names differ from JUCE only where a name collides with a
Win32 macro (`Rectangle` is a wingdi.h macro): `Rectangle` -> `Rect`,
`Line` -> `LineSeg`. Everything lives in namespace `gc` so one scripted
rule (`juce::` -> `gc::`) covers core and UI types alike.

Drawing and value types (story 45):

| Type | Members the panes and tests use |
|---|---|
| `Colour` | `Colour (uint32 argb)`, `withAlpha (float)`, `withAlpha (uint8)`, `contrasting (Colour, float)`, `getARGB()`, `operator==` |
| `Rect<T>` (int and float) | `getX/getY/getWidth/getHeight/getRight/getBottom/getCentreX/getCentreY`, `isEmpty`, `contains (Point)`, `contains (Rect)`, `intersects`, `getIntersection`, `reduced`, `withTrimmedTop/Bottom/Left/Right`, `removeFromLeft/Top/Right/Bottom`, `translated`, `withX/withY/withWidth/withBottom/withSizeKeepingCentre`, `getTopLeft/TopRight/BottomLeft/BottomRight`, `toInt`, `toFloat`, `fromXYWH`, `operator==` |
| `Point<T>` | `getX/getY`, `toInt`, `toFloat`, `translated`, `getDistanceFrom`, `operator+/-/==` |
| `Justification` | `centred`, `centredLeft`, `centredRight`, `topLeft`, `topRight`, `bottomLeft`, `bottomRight` |
| `Font` | constructed from (height px, plain/bold) or (family, height, style); `getStringWidth`, `getStringWidthInt`, `getHeight`, `withStyle`, `boldened`; statics `getDefaultSansSerifFontName`, `getDefaultMonospacedFontName`; the old `FontOptions` and `GlyphArrangement::getStringWidth(Int)` call shapes are replaced by hand (`Font::getStringWidthInt`) |
| `Font::Style` | `plain`, `bold` |
| `Graphics` | `setColour`, `setFont (Font)`, `setFont (FontOptions)` shape removed by script, `getCurrentFont`, `fillAll`, `fillRect (Rect<int>)`, `fillRect (Rect<float>)`, `fillRect (int x, int y, int w, int h)`, `drawRect` (int and float), `drawText (String, Rect<int>, Justification, bool useEllipses)`, `drawFittedText (String, Rect<int>, Justification, int maxLines, float scale)`, `drawLine (LineSeg<float>, float thickness)`, `drawLine (x1, y1, x2, y2, thickness)`, `drawDashedLine`, `drawVerticalLine`, `reduceClipRegion (Rect<int>)`, `saveState`, `restoreState` |
| `Image` | `Image (int w, int h)` ARGB; `getPixelAt`, `setPixelAt`, `clear`; a `Graphics` can target one (the pixel tests) |
| `LineSeg<T>` | `getStart/getEnd/getLength` |

Component tree, input, widgets (story 46):

| Type | Members |
|---|---|
| `Component` | `paint (Graphics&)`, `paintOverChildren`, `resized()`, `visibilityChanged()`, `mouseDown/Drag/Up/DoubleClick (const MouseEvent&)`, `mouseMagnify (const MouseEvent&, float scaleFactor)`, `mouseWheelMove (const MouseEvent&, const MouseWheelDetails&)`, `setBounds (Rect<int>)`, `setBounds (x, y, w, h)`, `setSize`, `setPosition`, `getLocalBounds`, `getBounds`, `getX/getY/getWidth/getHeight`, `contains (Point<int>)`, `isVisible`, `setVisible`, `addAndMakeVisible (Component&)` (children are referenced, owned by their parent member as today), `toFront`, `getParentComponent`, `setOpaque`, `setInterceptsMouseClicks (bool, bool)`, `setWantsKeyboardFocus`, `grabKeyboardFocus`, `hasKeyboardFocus`, `giveAwayKeyboardFocus` (added; story 39 calls it on a `TextEditor`), `repaint()`, `repaint (Rect<int>)` |
| `MouseEvent` | aggregate: `position`, `eventWallMs` (replaces `eventTime.toMilliseconds()`), `pointerIndex` (replaces `source.getIndex()`), `mods.isLeftButtonDown()`, `mods.isShiftDown()`, `getDistanceFromDragStart()`, `getScreenPosition()` |
| `MouseWheelDetails` | `deltaX`, `deltaY`, `isReversed` (not used; kept for shape) |
| `Timer` | `timerCallback()`, `startTimer (int ms)`, `startTimerHz (int)`, `stopTimer()`, `isTimerRunning()` |
| `TextEditor` | `setText`, `getText`, `setColour (ColourId, Colour)` with ids `backgroundColourId`, `outlineColourId`, `focusedOutlineColourId`, `textColourId`, `highlightColourId`; `setFont`, `setIndents`, `setTextToShowWhenEmpty`, `selectAll`, `isVisible`/`setVisible` (from Component), `grabKeyboardFocus` |
| `Viewport` | `setViewedComponent`, `setScrollBarsShown (bool, bool)`, `setScrollBarThickness`, `ScrollOnDragMode::never` (the only mode), `getViewArea`, `getMaximumVisibleHeight`, `getViewPositionY`, `setViewPosition (0, y)`, `getVisibleAreaHeight`; vertical-only, 44 px thumb, wheel on Windows, thumb drag on both |

Hand edits in `ui/` (not scriptable): `AssignPane` is the only `ListBox` /
`ListBoxModel` / `TextButton` user and becomes a painted list component
(header-only, 151 lines today) with its own `Cancel` cell - the framework
has no `ListBox`. `JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (X)` becomes
`X (const X&) = delete; X& operator= (const X&) = delete;` through a
`GC_DECLARE_NON_COPYABLE (X)` macro. `MultiTouchGuard` keeps its logic; its
`juce::Array<int>` becomes `gc::Array<int>` (already migrated in story 42).

Delivery rules the framework must keep (they are what the panes rely on):

- A pointer-down finds the deepest visible child under the point whose
  `interceptsMouseClicks` allows it; that component receives the following
  drag and up events for that pointer even when the pointer leaves it
  (`PadGrid::mouseUp` relies on this: a release outside the grid releases
  the held pad). One event stream per pointer, in OS order, never merged
  (the sixteen-touch mechanism, `PadGrid.h:66-72`).
- `eventWallMs` is wall-clock milliseconds stamped at dispatch (0.2, F3).
- `repaint()` marks a dirty rectangle; painting happens once per frame on
  the UI thread from the root, clipped to the dirty rectangle, with
  `Graphics` translated to the component's origin.
- `Timer` callbacks and posted lambdas run on the UI thread, in order, and
  are never re-entered; a timer stopped or deleted inside its callback is
  not called again.

### 1.3 Decision: one shared root and a tiny per-shell backend (AD-1)

`ui/fw/Root.{h,cpp}` is platform-neutral and shared by both shells. It owns
the root component, the back buffer, the dirty rectangle, the timer list,
the posted-work queue and the text-input state, and turns normalised input
into `Component` callbacks:

```
Root::onPointerDown (int pointer, float x, float y, int64 wallMs)
Root::onPointerMove (int pointer, float x, float y, int64 wallMs)
Root::onPointerUp   (int pointer, float x, float y, int64 wallMs)
Root::onMagnify     (float x, float y, float scaleFactor, int64 wallMs)   // the pinch bridge
Root::onWheel       (float x, float y, float deltaX, float deltaY)
Root::onResize      (int w, int h)        // fold, display move, window resize
Root::onTextInput   (const char* utf8)    Root::onKey (Key)
Root::onFrame()                           // repaint + backend.present (buffer)
Root::post (std::function<void()>)        // replaces MessageManager::callAsync
```

A shell implements `Root::Backend` with five methods: `present (const
PixelBuffer&)`, `requestFrame()`, `post (std::function<void()>)`,
`startTextInput() / stopTextInput()`, and `systemFont (bool monospace, bool
bold)` returning the font file bytes. That is the whole twin surface
(about 60 lines per shell), so `shell_twin_parity_check` has almost nothing
new to compare; every other new shell-adjacent body goes into `ui/fw/` or
`ui/ShellOrchestration` first, per the README rule.

Platform facts each shell then has to supply:

| Concern | Windows (test bed) | Android (Fold7) |
|---|---|---|
| Window / surface | one Win32 top-level window, per-monitor-DPI aware, client pixels = framework pixels (what JUCE does on Windows at scale 1; verify in story 41) | `MainActivity` holds a `GcSurfaceView` (a `SurfaceView`); `ANativeWindow_lock` / `unlockAndPost` presents the buffer; `surfaceChanged` is the fold / display-move signal |
| Pointers | `WM_LBUTTONDOWN` and friends for the mouse; `WM_POINTER*` for touch and pen with pointer ids (the test bed has no digitiser; compile-gated, device-class proof on the Fold7) | `View.onTouchEvent (MotionEvent)`: pointer id, action index, `getEventTime()`; the existing `dispatchTouchEvent` pinch detector stays and calls `onPinchGesture` -> `Root::onMagnify` |
| Keyboard / text entry | `WM_CHAR` (UTF-16 surrogate pairs joined to UTF-8) and the navigation keys; IME composition left to the default `DefWindowProc` behaviour | a `BaseInputConnection` on `GcSurfaceView` (`onCheckIsTextEditor` true, `commitText`, `setComposingText`, `finishComposingText`, `deleteSurroundingText`) and `InputMethodManager.showSoftInput`; the keyboard hides when no `TextEditor` has focus |
| Frame pacing | present on `WM_PAINT` and on a frame request after a timer or input | `Choreographer.postFrameCallback` -> `nativeFrame()` |
| Timers / posted work | a `WM_APP` message posted to the window | `Handler (Looper.getMainLooper())` -> `nativePoll()` |
| Fold / display move | window resize | the same Activity gets a new surface size (`configChanges` already declares no recreation); `onDisplayChanged` reports the new size and `Root::onResize` re-lays out; the JUCE-era `DisplaySettleTimer` / `reattachToCurrentDisplay` workaround goes away because there is no peer to re-attach |
| Safe area | none | `reportSafeAreaInsets()` -> `onSafeAreaInsetsChanged` -> `MainView::setSafeAreaBottom` (unchanged path) |
| Keep-screen-on | n/a | `FLAG_KEEP_SCREEN_ON` in `MainActivity` (unchanged; never the system timeout setting) |
| Back button | n/a | unchanged default (the Activity finishes); recorded as a hands-check row, not changed |
| File pickers | `IFileOpenDialog` (files, multiple, or a folder with `FOS_PICKFOLDERS`) and `IFileSaveDialog` (with overwrite prompt), four call sites | `ACTION_OPEN_DOCUMENT` (multiple), `ACTION_OPEN_DOCUMENT_TREE`, `ACTION_CREATE_DOCUMENT`, the result URIs into the existing `onSaf*Picked` bridges |

Lifecycle stays as AD-2 requires: the engine is owned by the session object
(the process-lifetime part), not by the window or the Activity; a surface
loss on Android stops presenting, never the engine.

### 1.4 The core de-JUCE path

`core/base/` (story 42) - `gc::String` is the load-bearing piece (3,900 uses
across the trees). It is UTF-8 internally, with the method set the census
found: `isEmpty/isNotEmpty`, `length`, `contains/containsIgnoreCase`,
`startsWith/startsWithIgnoreCase/endsWith/endsWithIgnoreCase/endsWithChar`,
`indexOf/indexOfIgnoreCase/lastIndexOf`, `substring`, `fromFirstOccurrenceOf`,
`upToFirstOccurrenceOf/upToLastOccurrenceOf`, `replace/replaceCharacter`,
`trim/trimEnd`, `toUpperCase/toLowerCase`, `equalsIgnoreCase`,
`compareIgnoreCase`, `dropLastCharacters`, `getIntValue`, `toInt`, `append`,
`toRawUTF8`, `getNumBytesAsUTF8`, `toStdString`, `toHexString`; statics
`fromUTF8`, `charToString`, `formatted`; operators `+`, `+=`, `<<`, `==`,
`!=`, `<` (ordered containers sort by it). Number formatting must match
JUCE's text for every value the project writes to a file or a log:
integers of every width, and doubles as JUCE prints them (shortest text
that round-trips, as used by the refusal and status messages). Story 40
records the vectors; story 42 proves them.

| Replaced | By | Note |
|---|---|---|
| `juce::int64`, `juce::uint32`, `juce::uint8`, `juce_wchar` | `std::int64_t` etc. | script |
| `juce::ignoreUnused` | `gc::ignoreUnused` (variadic template) | script |
| `juce::jlimit/jmin/jmax` | `gc::clamp`, `gc::minOf`, `gc::maxOf` | script |
| `juce::MathConstants<float>` | `gc::MathConstants<T>` | `twoPi` |
| `juce::Time` (4 core, 14 Windows, 19 Android, 20 tests) | `gc::Time`: `getCurrentTime().toMilliseconds()`, `getMillisecondCounterHiRes()` | the AD-4 wall stamp |
| `juce::AudioBuffer<float>` (25 core, ports, 29 tests) | `gc::AudioBuffer<T>`: `clear`, `getWritePointer`, `getReadPointer`, `getArrayOfWritePointers`, `getNumSamples`, `getNumChannels`, `getSample`, `setSample`, `copyFrom` | no arithmetic of its own beyond a sample copy |
| `juce::Array<T>`, `juce::StringArray` | `gc::Array<T>`, `gc::StringArray`: `size`, `add`, `insert`, `remove`, `get`, `contains`, `addIfNotAlreadyThere`, `clear`, `begin/end`; `joinIntoString`, `addLines`, `addTokens` | |
| `juce::File` used as a path (`getChildFile`, `getFullPathName`, `getFileName`, `getParentDirectory`) | `gc::Path` (pure string joining; no I/O) | `core/` never opens a file with it (AD-11); `PlainFsAdapter` moves to `std::filesystem` |
| `juce::var`, `juce::DynamicObject` (story 43) | `gc::var` (void, bool, int64, string, array, object), `gc::DynamicObject` with insertion-ordered properties: `getProperty`, `setProperty`, `hasProperty`, `removeProperty`, `getProperties`, `clear`, `clone` | |
| `juce::JSON` | `gc::Json::parse` (refuses, never repairs), `gc::Json::toString (var, bool oneLine)` | byte-identical to today's output on the fixture corpus (a choice: it makes autosave diffs and any owner diff tooling stable) |
| `juce::XmlDocument` / `XmlElement` | `gc::XmlDocument::parse` -> `gc::XmlElement` (`getChildByName`, `getChildIterator`, `getStringAttribute`, `getIntAttribute`, `getTagName`, `getAllSubText`), depth and size caps | |
| `juce::ZipFile` (read) | `gc::ZipReader` over miniz: `getNumEntries`, `getEntry`, `createStreamForEntry` | bounded by `kMaxImportBytes` as today |
| `juce::ZipFile::Builder` (smoke and tests only) | `gc::ZipWriter` over miniz (store or deflate) | |
| `juce::SHA256` | `gc::SHA256` (FIPS 180-4), `toHexString` lower-case | digest equality on NIST vectors and the story-40 fixtures |
| `juce::CharPointer_UTF8::isValidString` | `gc::isValidUtf8` | |
| `juce::CharacterFunctions::isLetterOrDigit` | ASCII letters and digits only (track names are always `Track N`; no rename control exists - verify in story 44) | |
| `juce::MemoryInputStream` / `MemoryOutputStream` / `InputStream` | `gc::MemoryReader` / `gc::MemoryWriter` | decode and zip |
| `juce::AudioFormatReader` via `WavAudioFormat` / `AiffAudioFormat` / `MP3AudioFormat` (story 44) | `gc::AudioReader` (same five fields: `numChannels`, `sampleRate`, `bitsPerSample`, `lengthInSamples`, `read (int** dest, int start, int n)`) created by own WAV / AIFF readers and minimp3 | `GuardedDecode` keeps every guard: probe order wav, aiff, mp3; the length budget; channels checked before any sizing; the truncation guard with the MP3 exemption; the non-positive-rate refusal |
| `juce::Interpolators::CatmullRom` | `gc::CatmullRomResampler` | bit-identical on the fixtures (R2) |
| `juce::FloatVectorOperations::clear` (one use, Windows capture port) | `std::fill_n` | |

Order: 42 (value types + String, tree-wide token change) -> 43 (var/JSON,
XML, zip) -> 44 (decode, hash, resampler). After 44 `gc_core` links no JUCE
module and `core/CMakeLists.txt` drops them. Each story is green on its own
because `ui/` and the shells may still link JUCE for their own types while
the shared types are already ours.

### 1.5 The shell bridges

**Windows (story 48).** `int main` stays a plain `main` with the console
smokes and `--ui`. The UI branch creates a `Win32Host` (window, message
loop `GetMessage`/`DispatchMessage`, quit on close) instead of
`ScopedJuceInitialiser_GUI` + `runDispatchLoop`; `MainWindow :
DocumentWindow` becomes a host-owned root with the `MainView` as its root
component, centred at 1180 x 900, resizable, native title bar `Grid
Controller`; the three `juce::Timer` classes become `gc::Timer`; the four
`callAsync` sites become `Root::post`; the four `FileChooser` sites become
`gc::ui::PlatformPickers` calls implemented over the COM dialogs;
`AlertWindow` becomes the shared confirm card (1.6); the pack smoke's zip
builder becomes `gc::ZipWriter`; `PlainFsAdapter` moves from `juce::File`
to `std::filesystem` (same observable port contract: exclusive-create lock,
rename atomicity, flush status - `AppFsAdapterTests`-style checks exist in
`CoreTests`/`ProjectTests`).

**Android (story 49).** `MainActivity` gains the `GcSurfaceView`, the
`InputConnection`, the `Choreographer` frame callback and the `Handler`
poll, and loads our library itself (`System.loadLibrary ("gridcontroller")`).
`AndroidManifest.xml` loses `android:name="com.rmsl.juce.JuceApp"`;
`com/rmsl/juce/{Java,JuceApp}.java` are deleted; `shells/android/CMakeLists.txt`
replaces `juce_add_gui_app` with a plain `add_library (grid_controller_android
SHARED ...)` of the same sources (name `libgridcontroller.so`, the same
`-Wl,-z,max-page-size=16384`), plus a `JNI_OnLoad` that caches the
`JavaVM`. `SpikeUi.cpp` is renamed `AndroidShell.cpp` and its JUCE glue is
replaced: `SpikeApplication` -> `shellMain()` called from `JNI_OnLoad` /
the Activity create bridge (engine still owned by `PadSession`); `getEnv` ->
the cached VM; `AndroidDocument::fromFile/fromTree/fromDocument` and
`AndroidDocumentIterator` -> `shells/android/SafBridge.{h,cpp}` (content
URIs, `ContentResolver.openInputStream/openOutputStream`, child enumeration
through `DocumentsContract` query columns, display names); `URL` -> a
`juce`-free `SafUri` string wrapper on the `bind` signatures; `Thread::sleep`
-> `std::this_thread::sleep_for`; `onDisplayChanged` and
`reattachToCurrentDisplay` -> `Root::onResize` from `surfaceChanged`; the
pinch bridge and the safe-area bridge call `Root` directly.

**The confirm card (stories 48 and 49).** `ui/ConfirmCard.{h,cpp}`: a
full-pane overlay owned by `MainView` (the manual overlay's pattern,
ui-framework section 5 item 12) with the title `Remove track`, the message
built by the same string code that builds it today, a `Cancel` cell and a
danger-token `Remove` cell that is not adjacent to it (section 5 item 11).
Both shells' `AlertWindow` blocks become one shared body in
`ui/ShellOrchestration`. The wording is the wording the dialogs use today.

---

## 2. Story breakdown

| Id | Title | Type | One line | Device gate |
|---|---|---|---|---|
| 40 | Pre-cutover behaviour fixtures | refactor | Record, with JUCE still linked, the outputs Epic 3 must reproduce: text formatting vectors, JSON bytes, SHA-256, zip, XML, WAV/AIFF/MP3 decode and resampled PCM | none |
| 41 | Host spike: Win32 and Android windows, canvas, touch, text entry | spike | A test card on both platforms through `ui/fw/Root` + a backend; measures frame pacing; proves multi-touch, pinch, keyboard, fold, keep-screen-on | **yes** (F168) |
| 42 | `core/base`: String and the value types | refactor | `gc::String`, `Array`, `StringArray`, `Path`, `Time`, `AudioBuffer`, math helpers; tree-wide token change; JUCE still linked for the rest | none |
| 43 | `core/base`: var, JSON, XML and zip | refactor | `gc::var`/`DynamicObject`/`Json` (byte-identical writer), own XML parser, miniz zip reader and writer | none |
| 44 | `core/project/audio`: WAV/AIFF/MP3 decode, SHA-256, resampler | refactor | Own readers + minimp3 behind `GuardedDecode`, own SHA-256 and Catmull-Rom; `gc_core` drops JUCE | none |
| 45 | `ui/fw` part 1: canvas and text | feature (internal) | `Colour`, `Rect`, `Point`, `Justification`, `Font`, `Graphics`, `Image`, glyph cache, stb_truetype, system font loading | none |
| 46 | `ui/fw` part 2: component tree, input, widgets | feature (internal) | `Component`, `MouseEvent`, `Timer`, `TextEditor`, `Viewport`, `Root` + `Backend`; unit tests; built beside JUCE, not yet used | none |
| 47 | `ui/` migration | refactor | The 27 pane files move from JUCE types to `ui/fw`; pixel tests on `gc::Image`; 265 UI tests green; a temporary bridge hosts the tree inside the old windows until 48/49 | F168 before start; W154, F170 after |
| 48 | Windows shell host, pickers, confirm card | refactor | Win32 host, COM file dialogs, keyboard, timers; `PlainFsAdapter` on `std::filesystem`; Windows build links no JUCE | none |
| 49 | Android shell host and SAF bridge | refactor | `GcSurfaceView`, IME, frame and poll bridges, `SafBridge`, library and manifest changes; Android build links no JUCE | yes (F169, F170) |
| 50 | Cutover: delete JUCE, fix the records, licence | refactor | FetchContent, modules, defines, scripts, README, stack table, AD wording, ui-framework wording, `LICENSE`, `THIRD-PARTY-NOTICES.md`, `no_juce_check` | yes (F171) |

Sequencing: 40 -> 41 -> 42 -> 43 -> 44 -> 45 -> 46 -> 47 -> 48 -> 49 -> 50.
The only soft edge: 42-44 (core) and 45-46 (framework build only) are
independent of each other and may interleave in separate worktrees; 47
must not start before 44 and 46 are done and F168 is recorded. Every story
leaves the Windows gate green on its own; no story has a window in which
the tree does not build.

## 3. Manual impact (the complete list)

| Story | User-facing change | Manual chapters / sections |
|---|---|---|
| 40, 41, 42, 43, 44, 45, 46, 50 | none (fixtures, internals, records, build) | none |
| 47 | none. Same controls, labels, gestures, defaults and refusals; glyph shapes and text advance widths differ (F1) | none |
| 48, 49 | **One appearance change:** the remove-track confirmation is an in-app card instead of a dialog drawn by the toolkit (Windows) or a system alert (Android). Wording, buttons and outcome are unchanged. | none (the manual does not describe the dialog's look; its line 254 claim that no confirmation is asked is a pre-existing mismatch, owner call Q-h) |

No story adds, removes or renames a control, label, gesture, default,
range, limit, confirmation text, refusal text or workflow.

---

## 4. Risks, dependencies, owner calls

### 4.1 Risks and stop conditions

| # | Risk | Mitigation / stop condition |
|---|---|---|
| R1 | A JUCE behaviour Epic 3 must reproduce was not captured before the tree was deleted. | Story 40 runs first and lists what it captured. The JUCE tree stays reachable (`git show e944b89:...`); a missing fixture is added by rebuilding the old tag in a scratch worktree, never by guessing. |
| R2 | The resampler or the WAV/AIFF float conversion is not bit-identical to JUCE's. | Story 44 proves identity on the story-40 fixtures. A mismatch that survives a tap-order and rounding investigation is a stop: ledger it with the measured maximum difference (it affects only new imports at a non-project rate, F2) and let the owner decide. |
| R3 | A different text rasteriser makes a label squeeze or clip on the device. | Same face on Windows; `drawFittedText` keeps its squeeze behaviour; W154 / F170 walk every tab at three widths. A clipped label is a story-47 defect, not a manual change. |
| R4 | Android surface or IME behaviour differs from the spike's assumption (surface destroyed on fold, keyboard not showing, composing text not committed). | Story 41 is the gate and records F168 before 47 starts. A failed F168 item re-plans 46/49 before any pane is migrated. |
| R5 | Frame pacing is worse than the JUCE build (about 80 Hz sustained on the Fold7). | Dirty-rectangle repaint and a glyph cache; the spike measures a full-screen and a pads-only frame and records both. A frame over 12.5 ms in release on the spike card is a stop for 41. |
| R6 | Event ordering: a posted lambda or timer callback runs on a worker thread or re-enters. | `Root` owns both queues and runs them on the UI thread only; unit tests pin order and non-reentrancy; the `ShellOrchestration` tick tests stay as they are. |
| R7 | Windows coordinate space (DPI) differs from JUCE's, changing the compact-layout breakpoint. | Spike 41 records client size and `MainView` compact flag at 100 % and at a scaled DPI; the host sets the same DPI awareness JUCE used. |
| R8 | The nine scripted token changes (about 9,300 sites) hide a real change. | Each script is a one-line `rg`-verified substitution committed alone before the hand edits; the diff of each migration story is reviewed per file; the census line per tree is printed in the Verification block. |
| R9 | The NDK font API is not what the spike assumed (`AFontMatcher` unavailable or returning a different face). | Fallback list in the Android backend: `/system/fonts/Roboto-Regular.ttf`, `Roboto-Bold.ttf`, `DroidSansMono.ttf`; the chosen path is logged at start. |
| R10 | Shell-twin parity: two new host files look alike. | The twin surface is the five-method backend only; everything else goes to `ui/fw/`. A same-signature pair outside the backend needs an allow-list entry with a reason. |
| R11 | `PlainFsAdapter` on `std::filesystem` changes an observable port behaviour (exclusive create, rename atomicity). | The existing port tests and the `AppFsAdapter` legs on the device (F171) decide; a failed leg is a stop for 48/49. |
| R12 | MP3 decode differs from JUCE's decoder. | Accepted and recorded (F2): hashes are over raw bytes, nothing stored is re-decoded, no golden uses decode. |
| R13 | Story 41 or 49 runs with no Fold7 attached. | The Windows gate is still green; the F rows stay OPEN and the story says so. 47 may not start with F168 open. |

Stop conditions that need an owner (never resolved by guessing): any golden
that changes; any fixture that cannot be reproduced after R2's
investigation; any change that would need a manual edit; any answer to Q-h
other than "keep the confirmation".

### 4.2 Dependencies between stories

- 42 before 43 before 44 (same headers, growing `core/base/`).
- 45 before 46 (the canvas draws the components).
- 44 and 46 before 47 (the panes need both type sets).
- 47 before 48 and 49 (the shells host the migrated tree).
- 48 and 49 before 50 (nothing may still link JUCE when it is deleted).
- 40 before 42, 43, 44 (the fixtures are the truth those stories check).
- 41 before 47 (not before 45 or 46: the framework's unit tests need no device).

### 4.3 Owner calls (answered 2026-12-25)

Answers: **Q-h** keep the confirmation (manual line 254 sentence fixed in its own story after Epic 3, story 51); **Q-i** MIT (`Copyright (c) 2026 Steve Veitch`); **Q-j** keep the current Windows text face; **Q-k** as described (tap caret, double-tap word).

- **Q-h (stories 48, 49).** The manual says removing a track asks no
  confirmation; the app has asked one since story 16a. Keep the confirmation
  and correct the manual sentence (recommended; a one-line manual change in
  its own story after Epic 3), or drop the confirmation to match the manual
  (a behaviour change, its own story)?
- **Q-i (story 50).** The repository `LICENSE` is GNU GPL v3. Which
  permissive licence replaces it - MIT (the default story 50 writes), Apache-2.0
  with a NOTICE file, or another? The owner's name and year line as they
  should appear.
- **Q-j (story 41).** Windows text face: keep the face JUCE selects today
  (the default; recorded at the spike), or use the Windows UI face
  (Segoe UI) and its mono companion?
- **Q-k (story 46).** Touch text editing: a tap places the caret and a
  double tap selects the word (the default, closest to today); or a tap
  selects all, which is simpler and never leaves a half-edited name?

---

## 5. Records this blueprint comes with

Staged under `C:\Users\steve\.opencode\plan\epic-3-records\` (this planning
session ran in plan mode and could not write into the repository):

- `MANIFEST.md` - target path of every record and the two memlog commands.
- `epic-3.md` -> `_bmad-output/planning-artifacts/epics/epic-3.md`.
- `stories/40-...md` .. `stories/50-...md` ->
  `_bmad-output/specs/spec-grid-controller/stories/`.
- `registry-additions.md` - the `stories.yaml` entries, the
  `sprint-status.yaml` lines, the hands-check rows, the stack-table and AD
  wording, the README / script / ui-framework edits, the memlog texts.

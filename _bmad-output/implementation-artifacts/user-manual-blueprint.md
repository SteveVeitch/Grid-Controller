# Story 23 - User Manual: implementation blueprint

Status: PLAN (not implemented). Target repo `Grid-Controller`, head `a770a1b` (= release v1.0.0).
Scope: an in-app manual on both clients, one authored source with a build-time generator,
release v1.0.1 (version bump, manual HTML in `dist/`, sums, README).

## 0. Corrections to the brief (read first)

Everything below was checked against the repo at `a770a1b`.

1. **Written location.** This session was in plan mode, which only permits writes under
   `C:\Users\steve\.opencode\plan`. The requested destination was
   `_bmad-output/implementation-artifacts/user-manual-blueprint.md`; copy it there from a
   session that may write to the repo (the story 21 blueprint records the same note).
2. **`dist/` is git-ignored and untracked.** `.gitignore:39` lists `dist/` and
   `git ls-files dist` is empty: the v1.0.0 exe, APK, `.cer` and `SHA256SUMS.txt` are
   local files, not repo content. A manual HTML placed there is not versioned either.
   Default assumed: the repo carries the markdown master (GitHub renders it); the HTML
   exists only in `dist/`; the README links the markdown. See R1 in section 11.
3. **A single-row chapter chip bar cannot work at cover width.** Twelve or more labelled
   chips in one 355 px row give `(331 - 11 * 4) / 12 = 23.9 px` per chip, under the 44 dp
   floor; even unlabelled 44 px chips fit only 7 per row (`7 * 44 + 6 * 4 = 332`). The
   manual therefore opens on a **contents list** (full-width rows, 44 dp) and each chapter
   has a `CONTENTS` cell back. It is the PRESETS / BACK pattern already used in Steps.
4. **The Android entry point has no project version.** `shells/android/CMakeLists.txt:11`
   is `project (GridControllerAndroid LANGUAGES C CXX)` with no `VERSION`, so
   `PROJECT_VERSION` is empty inside `ui/` on that build. The bump must add a `VERSION`
   there as well as changing the `juce_add_gui_app` line (section 6).
5. **The generator hook already has one home.** Both entry points include the shared UI
   tree through `add_subdirectory (.../ui)`: root `CMakeLists.txt:80` and
   `shells/android/CMakeLists.txt:45`. The custom command goes in `ui/CMakeLists.txt` and
   nothing else is needed for either build to regenerate.
6. **One existing test pins the search width.** `tests/LibraryPaneTests.cpp:639` asserts
   `search.getWidth() >= 120` with the pane sized 355 / 401 / 748. The cell width in
   section 4.5 was chosen to keep that pin passing (123 px at pane width 355).

## 1. Content plan

### 1.1 How control names are kept exact

The master marks every painted control name as `**NAME**`. The generator fails unless the
name appears as a quoted literal in `ui/*.h` or `ui/*.cpp` (or starts with an allow-listed
prefix for names the paint code builds at run time). A wrong or stale name therefore
cannot ship. The names in the outline below were read from the paint code at `a770a1b`.

Verified in paint code:

| Surface | Names as painted | Source |
|---|---|---|
| Transport strip | `Play` `Stop` `Rec` `Q` `Undo` `Click`, tempo drawer caption `TEMPO` | `ui/MainView.cpp:96-156` |
| Steps: bank row | `B0` .. `B7` | `ui/Sequencer.cpp:58` |
| Steps: settings | `LEN <n>`, `SWING <n>%` | `ui/Sequencer.cpp:69,77` |
| Steps: record row | `IN <n>`, `Q <n>%`, `REPEAT`, `Q>NOW`, `PRESET` | `ui/Sequencer.cpp:92-122` |
| Steps: lane and editor | `VEL`; `VEL` `PROB` `RATCH` `LEN` `STEP` `DEL`; `LEN FULL`, `LEN <n>%`; `ON` / `OFF`; `NOTE` | `ui/Sequencer.cpp:249,268,296-301,376` |
| Steps: preset chooser | `PRESETS` `CLOSE` `BACK` `OVERWRITE` `CANCEL`, `OVERWRITE BANK <n>?` | `ui/Sequencer.cpp:1226-1292` |
| Perform: mode row | `Play` `Assign` `Mute` `Note` | `ui/PadGrid.cpp:114` |
| Perform: tiers | `Soft 50` `Medium 90` `Hard 120` | `ui/PadGrid.cpp:161-163` |
| Perform: pads | `unassigned`, `MUTED`, `MEL <n>Z`, `Bank <n>` | `ui/PadGrid.cpp:150,204,239,251` |
| Program | `DRUM` / `MELODIC`; `L1`..; `LVL` `PAN` `TUNE` `FLT` `CUT` `RES` `ATK` `DEC` `SUS` `REL`; `CHOKE` `MUTE`; `G<n>`; `+ Add layer`; `Z1`..; `KEY LO` `KEY HI` `BAND LO` `BAND HI` `TUNE` `LOOP IN` `LOOP OUT`; `+ Add zone (up to 8)` | `ui/ProgramEditor.cpp:70,92,102,137,161,225,272,283,323,353-362` |
| Mix | `+ Track` / `Add (8)`; `x`; `M`; `S`; sends `A` `B` `C` `D`; `Sends: A reverb | B delay | C filter | D saturation`; insert card `< TRK` `TRK >` `< SLOT` `SLOT >`, `MASTER <type>  (tap = next type)` | `ui/Mixer.cpp:27,44,54,59,90,172,206-211` |
| Session | `CAPTURE`; `armed`; clip editor `CLIP EDIT` `X` `LEN <n>b` `FOLLOW ->NEXT` / `FOLLOW none` `LOAD->LIVE` `REMOVE` | `ui/SessionGrid.cpp:31,40,143,153,162,169,177,184` |
| Arrange | `PLAY-ON` / `PLAY-OFF`; `CAPTURING` / `ARMED` / `CAP idle`; `EXPORT`; stream chips `RDY` `PRE` `MISS` `IDLE`; remove zone `X` | `ui/ArrangeTimeline.cpp:28,32-33,51,88-91,162,198` |
| Library: top band | `IMPORT`, `RESET` (new: `?`) | `ui/LibraryPane.cpp:565,577` |
| Library: cards | `CLOSE`; `MIC`; `TAGS:`; `ADD`; `DONE`; `REMOVE ENTRY`; `CANCEL`; `IMPORT REFUSED:`; `IMPORT SUMMARY:`; search placeholder `search the library` | `ui/LibraryPane.cpp:27,718,798,818,835-907` |
| Library: editor | `TRIM` `NORMALISE` `BACK` `TRIG` / `STOP` `ASSIGN` | `ui/SampleEditor.cpp:89-93` |
| Playback-only band | `BLUETOOTH: PLAYBACK ONLY - TIMING UNRELIABLE` | `ui/MainView.h:261` |

Not read before this blueprint (R7): the Q and tempo drawer cell captions
(`ui/MainView.cpp:165-300`), the Mix insert type names (`typeName` / `paramLabel`), the
capture card's record cell label, the row audition cell label, the Program `Out`
selector, the Export card's cells, the AssignPane cancel button, and the RegionCard /
SpanCard labels. The author reads those lines before writing the matching sections; the
generator's label check is the safety net.

### 1.2 Chapter and section titles (exact)

The generator pins chapter order; the numbers are part of the title text.

1. `Getting started`
   - What Grid Controller is
   - The screen: seven tabs, the transport strip, the pane
   - Touch gestures: tap, hold, drag, pinch
   - Opening and closing this manual
   - Finding a control by name
2. `Ideas and words`
   - Project, banks and pads
   - Drum pads and melodic pads
   - Patterns, steps and the step lane
   - Clips, tracks and regions
   - The sample library
   - Undo
   - Save and autosave
3. `Perform`
   - The pad grid and the banks
   - Assign mode
   - Mute mode
   - Note mode
   - Velocity tiers: Soft 50, Medium 90, Hard 120
   - What a muted or melodic pad looks like
4. `Steps`
   - Choosing a bank
   - The grid, the beat header, zoom and pan
   - The velocity lane
   - The step editor: VEL, PROB, RATCH, LEN, STEP, DEL
   - The NOTE lane
   - Pattern settings: LEN and SWING
   - The record row: IN, Q, REPEAT, Q>NOW
   - PRESET: starting patterns
5. `Program`
   - Drum and melodic programs
   - Layers and their controls
   - Velocity bands
   - CHOKE and MUTE groups
   - Melodic zones
   - The shared filter and envelope
   - Output routing
6. `Mix`
   - Tracks and the MASTER strip
   - Level and pan
   - Sends A, B, C, D
   - Inserts and the insert card
   - M and S
   - Routing pads to tracks
7. `Session`
   - The clip grid
   - CAPTURE: recording a clip
   - Launch and stop at the bar
   - The clip editor
8. `Arrange`
   - The bar ruler and locating
   - Lanes, spans and regions
   - Region and span cards
   - Stream chips: RDY, PRE, MISS, IDLE and drops
   - Arrangement playback: PLAY-ON and PLAY-OFF
   - The EXPORT card
9. `Library`
   - Search and tags
   - IMPORT: samples and kit packs
   - Recording with the microphone
   - Rows and audition
   - The sample editor: TRIM, NORMALISE, ASSIGN
   - Placing a sample on a track
   - RESET
10. `Transport and timing`
    - Play, Stop and rewind
    - Rec and the count-in
    - The Q drawer and quantise
    - Click
    - TEMPO
    - Undo
    - Note repeat
    - Recording a take step by step
11. `Bluetooth playback-only mode`
    - What changes
    - What still works
12. `Folding, the cover screen and the system bar`
    - Fold and unfold
    - The cover screen
    - Lock screen, calls and focus loss
13. `Files, backup and export`
    - The project file and autosave
    - The sample library on disk
    - Export: mix and stems
    - Backing up and moving a project
14. `Reset project`
15. `Controls glossary`

Coverage rule: each of the seven `MainView::tabName` values (`Perform`, `Steps`, `Mix`,
`Program`, `Session`, `Arrange`, `Library`) must appear as a whole word in at least one
chapter title. Chapters 3-9 satisfy it one each.

### 1.3 Writing rules (enforced by the generator or checked in review)

- Display strings are ASCII only; the generator fails on any byte above 0x7E. This means
  no curly quotes, dashes, arrows or the section sign (write `->`, `-`, 44 dp).
- Button names exactly as painted, inside `**...**`. Painted case is mixed for the
  transport (`Play`, `Rec`) and upper for pane cells (`IMPORT`); the manual follows the
  paint code, not one case rule.
- Short paragraphs (three sentences or fewer), concrete gestures ("Tap **IMPORT**", "Drag
  the level cell up"), one idea per bullet.
- A callout (`>`) for anything destructive, anything refused by design, and anything the
  screen states in the danger colour.

## 2. Source format and generator

### 2.1 Master file

`docs/manual/GridController-User-Manual.md` (one file, UTF-8, ASCII-only content). It is
a strict markdown subset so GitHub renders it and the parser stays small:

| Line form | Meaning |
|---|---|
| `# 1. Getting started` | Chapter. Must be unique and carry its number. |
| `## Section title` | Section inside the current chapter. |
| `- text` | One bullet (each `-` line is its own block). |
| `> text` | Callout. Consecutive `>` lines form one callout. |
| blank line | Block separator. |
| anything else | Paragraph; consecutive lines join with one space. |
| `**NAME**` inline | A painted control name; checked against `ui/`. |

No other markup (no links, tables, code blocks, nested lists, italics).

### 2.2 Generator: `scripts/generate_manual.py` (Python 3, standard library only)

Why Python: the project already depends on it (`uv run _bmad/scripts/memlog.py append`
is the spec convention), Python 3.14.6 is on PATH at `C:\Python314\python.exe`, and the
text handling (wrapping markers, HTML escaping, byte checks) is a few dozen lines. A
CMake-script generator needs no interpreter but CMake list escaping makes the generated
C++ fragile; a C++ generator tool cannot run in the Android build (it is cross-compiled).

```
generate_manual.py --source <master.md> --ui-dir <ui/> --version <1.0.1>
                  --cpp <out ManualContent.cpp> --html <out GridController-User-Manual.html>
generate_manual.py --source <master.md> --ui-dir <ui/> --version <v>
                  --check <generated ManualContent.cpp>        # validate + byte-compare
```

Validation (both modes; any failure is a non-zero exit naming file and line):

1. ASCII only (bytes `0x09`, `0x0A`, `0x20`-`0x7E`).
2. Chapter numbering `1..N` in order; chapter and section titles non-empty; no chapter
   without at least one block; no section without at least one block.
3. Each of the seven tab names is a whole word in some chapter title.
4. Every `**NAME**` token appears as a quoted literal in some `ui/*.h` / `ui/*.cpp`, or
   starts with one of the run-time-built prefixes held in `RUNTIME_LABEL_PREFIXES` in
   the script (`B`, `G`, `L`, `Z`, `LEN `, `LEN FULL`, `SWING `, `IN `, `Q `, `OVERWRITE BANK`,
   `Bank `, `Track `, `MEL `). An empty bullet, paragraph or callout is an error.
5. Balanced `**` markers (an odd count on a line is an error).

Outputs:

- `ManualContent.cpp`: the arrays of section 3, plus a final line
  `// generated from docs/manual/GridController-User-Manual.md - do not edit`.
- `GridController-User-Manual.html`: self-contained (inline CSS, no scripts, no external
  assets), one `<h1>` per chapter with `id="chapter-N"`, a linked table of contents,
  `<div class="callout">` for callouts, a `<meta name="generator" content="...">` tag with
  the version, and an `@media print` block so the owner can print to PDF from a browser.
  Output is byte-deterministic (no timestamps), so `--check` can compare bytes.

### 2.3 CMake wiring

Interpreter discovery, one line per entry point beside the JUCE fetch (imported targets
and variables flow down to `ui/` and `tests/` from the root only):

- Root `CMakeLists.txt`, after line 77 (`enable_testing()`), before `add_subdirectory (ui)`:
  `find_package (Python3 COMPONENTS Interpreter REQUIRED)`
- `shells/android/CMakeLists.txt`, after line 31 (`FetchContent_MakeAvailable (JUCE)`):
  the same line.

Generator hook, the one home, appended to `ui/CMakeLists.txt`:

```cmake
# Story 23: the user manual is authored once in docs/manual/ and generated into
# compiled content (both shells) and a standalone HTML page. Never committed.
set (gc_manual_master "${CMAKE_CURRENT_SOURCE_DIR}/../docs/manual/GridController-User-Manual.md")
set (gc_manual_dir   "${CMAKE_CURRENT_BINARY_DIR}/manual")
set (gc_manual_cpp   "${gc_manual_dir}/ManualContent.cpp")
set (gc_manual_html  "${gc_manual_dir}/GridController-User-Manual.html")
add_custom_command (
    OUTPUT "${gc_manual_cpp}" "${gc_manual_html}"
    COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/generate_manual.py"
            --source "${gc_manual_master}"
            --ui-dir "${CMAKE_CURRENT_SOURCE_DIR}"
            --version "${PROJECT_VERSION}"
            --cpp "${gc_manual_cpp}" --html "${gc_manual_html}"
    DEPENDS "${gc_manual_master}" "${CMAKE_CURRENT_SOURCE_DIR}/../scripts/generate_manual.py"
    COMMENT "Generating the user manual (C++ content + HTML)"
    VERBATIM)
target_sources (gc_ui PRIVATE "${gc_manual_cpp}")
```

`PROJECT_VERSION` resolves to `1.0.1` on both entry points once section 6 is applied.
Editing the master or the script regenerates the C++ on the next build with no manual
step; nothing generated is committed, so there is no committed copy to drift.

## 3. C++ content model

New `ui/ManualContent.h` (hand-written):

```cpp
#pragma once
#include <cstddef>
#include <string_view>
#include <vector>

namespace gc::ui::manual
{
// Story 23: the compiled user manual. Static data generated from
// docs/manual/GridController-User-Manual.md; no engine, doc or undo state.
enum class BlockKind : unsigned char { paragraph, bullet, callout };

struct Block  { BlockKind kind; const char* text; };            // text keeps **name** markup
struct Section { const char* title; const Block* blocks;   std::size_t blockCount; };
struct Chapter { const char* title; const Section* sections; std::size_t sectionCount; };
struct Content { const Chapter* chapters; std::size_t chapterCount; const char* appVersion; };

const Content& content() noexcept;                 // defined in the generated .cpp
struct Run { std::string_view text; bool bold; };
std::vector<Run> runsFromMarkup (std::string_view) noexcept;   // the ONE markup reader
bool isAscii (std::string_view) noexcept;
int chapterIndexForWord (std::string_view word) noexcept;       // whole-word title match; -1 = none
} // namespace gc::ui::manual
```

`ui/ManualMarkup.cpp` (hand-written, added to `gc_ui`) implements `runsFromMarkup`,
`isAscii` and `chapterIndexForWord`; the generated file implements `content()` only.
Rules that keep it clean under `/W4 /WX` and `-Wall -Wextra -Werror`: narrow string
literals only (ASCII is enforced upstream), `std::size_t` counts everywhere, no
unnamed namespace in the generated file, and `text` is never null.

Markup reader contract: `**` toggles bold; text outside markers is plain; an unbalanced
marker is rendered literally (the generator already refuses it in the master).

## 4. `ManualPane` and its entry point

### 4.1 `ui/ManualPane.h` (new; `ManualPane.cpp` holds paint and layout)

```cpp
class ManualPane final : public juce::Component
{
public:
    class Listener { public: virtual ~Listener() = default; virtual void manualCloseRequested() = 0; };
    explicit ManualPane (Listener&);

    void showContents();                 // the chapter list, scrolled to the top
    void openChapter (int index);        // an out-of-range index shows the contents
    [[nodiscard]] int currentChapter() const noexcept;      // -1 = contents
    [[nodiscard]] int chapterCount() const noexcept;

    // Geometry (public for the headless tests; local coordinates).
    static constexpr int headerH = 52;
    [[nodiscard]] juce::Rectangle<int> closeCell() const;       // 88 x 44, top right
    [[nodiscard]] juce::Rectangle<int> contentsCell() const;    // 96 x 44, top left
    [[nodiscard]] juce::Rectangle<int> viewportBounds() const;
    [[nodiscard]] juce::Rectangle<int> contentsRow (int index) const;  // pane coordinates
    [[nodiscard]] int bodyHeight() const noexcept;             // the viewed component's height
    [[nodiscard]] bool canScrollVertically() const noexcept;
    [[nodiscard]] bool canScrollHorizontally() const noexcept; // always false
    [[nodiscard]] static int contentWidthFor (int paneWidth);  // paneWidth - 44 - 16
    static std::vector<std::string_view> wrapWords (std::string_view text, bool bold,
                                                    const juce::Font&, int width); // pure helper
    void paint (juce::Graphics&) override;
    void resized() override;
private: ... };
```

### 4.2 Layout rules

- The pane fills whatever bounds its host gives it (`W x H`). Header: the top 52 px.
  `closeCell()` = top band `removeFromRight (96).reduced (4, 4)` = 88 x 44.
  `contentsCell()` = top band `removeFromLeft (104).reduced (4, 4)` = 96 x 44. The title
  sits between them: "USER MANUAL  v1.0.1" in the contents view, the chapter title
  (fitted text) in a chapter view.
- `viewportBounds()` = local bounds with the top 52 px removed. The viewport is the
  Mixer's pattern: `setScrollBarsShown (true, false, true, false)`,
  `setScrollBarThickness (44)`, `setSingleStepSizes (44, 44)`,
  `setScrollOnDragMode (juce::Viewport::ScrollOnDragMode::never)`.
- Content text width = `W - 44 - 16` (scrollbar, 8 px inset each side): 295 px at a 355
  window, 341 px at 401, 688 at 748. Text is word-wrapped to that width, so nothing ever
  extends horizontally.
- Contents rows: 52 px each, inset 4 px to a 48 x 44 cell, label "N  Title". The active
  chapter (when returning to the contents) is filled with `buttonActive`.
- Body spacing: chapter heading 24 px font, 16 px above; section heading 17 px bold, 12
  px above; body 15 px with 22 px line height; 10 px between blocks; bullets indented
  16 px with a painted 6 px dot; callouts inset 8 px with a `rowStripe` fill and a 2 px
  `detailText` left bar, the word `NOTE:` in bold.
- Body height is the laid-out content height, never less than the viewport height.
  Layouts are cached per content width and rebuilt only when the width changes (a fold is
  a resize: same chapter, scroll position kept and clamped).
- Tokens only: `background`, `paneBackground`, `rowStripe`, `text`, `detailText`,
  `buttonIdle`, `buttonActive`. The amber and teal tokens are not used (they mean
  "action active" and "RT telemetry"). The danger token is not used; the pane issues
  nothing.

At cover widths the result is: 44 dp header cells, 48 x 44 contents rows, body text at
295-341 px wide, vertical scroll only.

### 4.3 Hosting in `MainView`

`ui/MainView.h`:

- Include `ui/ManualPane.h`.
- `class MainView final : public juce::Component, private LibraryPane::Listener, private ManualPane::Listener`.
- Constructor: initialise `manualPane (*this)` last in the init list; after
  `addAndMakeVisible (arrangeTimeline)` (line 197) add `addChildComponent (manualPane);`
  so it is the last-added child and therefore topmost.
- New private overrides: `void libraryManualRequested() override { openManual(); }`
  (next to the story 22 forwards at line 349) and
  `void manualCloseRequested() override { closeManual(); }`.
- New private functions `openManual()` / `closeManual()`.
- `mouseDown`: after the left-button check (line 360) add
  `if (manualPane.isVisible()) return;`.
- `layoutPanes()`: last statement
  `manualPane.setBounds (appBounds().withTrimmedBottom (transport.playbackOnly ? warningH : 0));`.
- New public test seams: `[[nodiscard]] bool manualOpen() const noexcept`,
  `[[nodiscard]] ManualPane& manual() noexcept`.
- Member `ManualPane manualPane;` declared last, before the leak detector.

`openManual()` closes any open strip drawer (`openDrawer = Drawer::none;`) and drops a
running drawer drag (`drawerDrag = DrawerDrag::none`), shows the pane, calls
`manualPane.showContents()` on the first open only (a re-open returns to the chapter
being read), calls `manualPane.toFront (false)`, runs `layoutPanes()` and repaints.

Behaviour while open:

- The overlay covers the pane, the transport strip and the tab bar. JUCE delivers
  mouse events to the topmost child under the pointer, so nothing beneath receives a
  tap; the `mouseDown` guard is a second lock.
- The playback-only warning band stays visible: the overlay stops 26 px above the
  transport, which is where the band is painted, so the timing warning is never hidden
  (honesty rule: visible, never silent).
- Playback is not touched. A pad already sounding, the transport and the sequencer keep
  running underneath; only input is blocked.
- Dismissal is `CLOSE` only (44 dp). Selection and scroll position are UI-transient
  (AD-24); nothing is persisted or sent to the engine.

### 4.4 Shell wiring

None. `MainView::Listener` is unchanged, so `shells/windows/main.cpp` and
`shells/android/SpikeUi.cpp` compile without edits. `MainView` is the only
implementor of `LibraryPane::Listener` in production, and the shells already construct
`MainView` (`main.cpp:6625`, `SpikeUi.cpp:1620`).

### 4.5 Entry point in `LibraryPane` (the `?` cell)

`ui/LibraryPane.h`:

- `LibraryPane::Listener`, after line 158: `virtual void libraryManualRequested() {}`
  (default no-op, so the test listeners in `tests/LibraryPaneTests.cpp` and
  `tests/SessionTests.cpp` still compile).
- New geometry, derived exactly like `resetCell()` (line 276):

```cpp
// Story 23: the user manual's entry cell - the 56 px band immediately LEFT of RESET
// (48 x 44 after the insets). The destructive RESET keeps its place next to IMPORT.
[[nodiscard]] juce::Rectangle<int> manualCell() const
{
    return getLocalBounds().removeFromTop (52).withTrimmedRight (156).removeFromRight (56).reduced (4, 4);
}
[[nodiscard]] static const char* manualCellText() { return "?"; }
```

- `bandWidthForSearch()` (line 412): `getLocalBounds().getWidth() - 216` (was `- 160`).

`ui/LibraryPane.cpp`:

- `mouseDown`, before the `resetCell()` test (line 401):
  `if (manualCell().contains (position)) { listener.libraryManualRequested(); return; }`
  placed after the overlay block so an open confirmation keeps its gestures.
- `paint`, after the IMPORT cell (line 565): fill `manualCell()` with `buttonIdle`, draw
  `?` centred in `text` at 18 px bold. Idle token only: the cell is not destructive.

Top band at cover width (the pane is `appBounds` reduced by 4 px each side):

| Window | Pane W | `?` cell | RESET cell | IMPORT cell | Search field (W - 216 - 16) |
|---|---|---|---|---|---|
| 355 | 347 | 48 x 44 | 72 x 44 | 68 x 44 | 115 x 44 |
| 401 | 393 | 48 x 44 | 72 x 44 | 68 x 44 | 161 x 44 |
| 748 | 740 | 48 x 44 | 72 x 44 | 68 x 44 | 508 x 44 |

Left to right: search `[0, W-216)`, `?` `[W-212, W-156)`, RESET `[W-156, W-76)`,
IMPORT `[W-76, W)`. The bands touch; the 4 px insets leave a 4 px gap between painted
cells. No cell overlaps and the band is still one 52 px row.

## 5. Files: new and modified

New:

| File | Contents |
|---|---|
| `docs/manual/GridController-User-Manual.md` | The master (section 1). |
| `scripts/generate_manual.py` | Generator and checker (section 2). |
| `scripts/stage-manual.ps1` | Copies the HTML into `dist/`, refreshes `SHA256SUMS.txt` (section 7). |
| `ui/ManualContent.h`, `ui/ManualMarkup.cpp` | Content model and markup reader (section 3). |
| `ui/ManualPane.h`, `ui/ManualPane.cpp` | The overlay (section 4). |
| `tests/ManualTests.cpp` | Content and pane cases (section 8). |
| `_bmad-output/specs/spec-grid-controller/stories/23-user-manual.md` | Story file (section 9). |

Modified:

| File | Change |
|---|---|
| `ui/CMakeLists.txt` | Generator hook; add `ManualPane.{h,cpp}`, `ManualContent.h`, `ManualMarkup.cpp`. |
| `ui/LibraryPane.{h,cpp}` | `manualCell()`, `libraryManualRequested()`, search band 216, paint. |
| `ui/MainView.h` | Host the overlay (section 4.3). |
| `tests/CMakeLists.txt` | Add `ManualTests.cpp`; add the `manual_source_check` test. |
| `tests/LibraryPaneTests.cpp` | `?` cell cases beside the story 22 case (line 622). |
| `tests/PadGridTests.cpp` | Overlay hosting cases beside the story 22 MainView case (line 2647). |
| `CMakeLists.txt` | `VERSION 1.0.1` (line 9); `find_package (Python3 ...)` (line 77). |
| `shells/android/CMakeLists.txt` | `project (... VERSION 1.0.1 ...)` (line 11); `find_package (Python3 ...)` (after line 31); `VERSION ${PROJECT_VERSION}` (line 55). |
| `shells/android/app/build.gradle.kts` | `versionCode = 3`, `versionName = "1.0.1"` (lines 18-19). |
| `README.md` | Section 7. |
| `_bmad-output/specs/spec-grid-controller/ui-framework.md`, `.memlog.md`, `stories.yaml`; `_bmad-output/implementation-artifacts/sprint-status.yaml`, `HANDOFF.md`; `_bmad-output/planning-artifacts/epics/epic-1.md` | Section 9. |

## 6. Version bump

| File | Line | Before | After |
|---|---|---|---|
| `CMakeLists.txt` | 9 | `project (GridController VERSION 1.0.0 LANGUAGES C CXX)` | `... VERSION 1.0.1 ...` |
| `shells/android/CMakeLists.txt` | 11 | `project (GridControllerAndroid LANGUAGES C CXX)` | `project (GridControllerAndroid VERSION 1.0.1 LANGUAGES C CXX)` |
| `shells/android/CMakeLists.txt` | 55 | `VERSION 1.0.0` | `VERSION ${PROJECT_VERSION}` |
| `shells/android/app/build.gradle.kts` | 18 | `versionCode = 2      // v1.0.0 ...` | `versionCode = 3      // v1.0.1 (2026-12-21): 3 so it upgrades over the 1.0.0 build (code 2)` |
| `shells/android/app/build.gradle.kts` | 19 | `versionName = "1.0.0"` | `versionName = "1.0.1"` |

Display in the app: the only version string in either shell is
`JUCE_APPLICATION_VERSION_STRING` on Android (`SpikeUi.cpp:7144`), fed by
`JUCE_VERSION`. The Windows exe has no version define or resource and neither shell
prints a version on screen. The manual header is the first place the version appears in
the UI; it comes from the generator's `--version "${PROJECT_VERSION}"` argument, so it
reads `1.0.1` on both clients with no per-shell define.

## 7. Release packaging

1. Build both targets on the bumped version (commands in section 10).
2. `pwsh scripts/stage-manual.ps1 -Version 1.0.1` copies
   `build/ui/manual/GridController-User-Manual.html` to
   `dist/GridController-v1.0.1-User-Manual.html` (versioned like its siblings) and also
   writes `dist/GridController-User-Manual.html` as an unversioned copy for a stable
   link. The script then rewrites `SHA256SUMS.txt` with one `<sha256 lower-case>  <file
   name>` line per file in `dist/` except itself, in the existing two-space format.
3. Copy `app-release.apk` to `dist/GridController-v1.0.1-Android-arm64.apk` and the
   built exe to `dist/GridController-v1.0.1-Windows-x64.exe`, code-signed as for
   v1.0.0. The v1.0.0 files stay in `dist/`; the sums file covers both versions.
4. PDF: none is produced. There is no guaranteed dependency-free PDF toolchain on this
   machine; the HTML carries print styles, so "Print to PDF" from a browser is the
   documented route.

README edits:

- Line 8: status becomes v1.0.1, dated 2026-12-21, one clause: "adds an in-app manual".
- New `### Release v1.0.1 (2026-12-21)` above the v1.0.0 section (line 138): the version
  facts (`CMake 1.0.1`, `versionName 1.0.1` / `versionCode 3`), the manual (where it
  opens, the two `dist/` files), and a link to `docs/manual/GridController-User-Manual.md`.
- Story table: a row `| 23 | done | User manual - in-app overlay from the Library pane, one authored source, generated HTML (post-v1) |`.
- "Verification today": the new gate numbers once run.

## 8. Tests

`tests/CMakeLists.txt`: add `ManualTests.cpp` to `gc_ui_tests`; add

```cmake
add_test (NAME manual_source_check
    COMMAND ${Python3_EXECUTABLE} "${PROJECT_SOURCE_DIR}/scripts/generate_manual.py"
            --source "${PROJECT_SOURCE_DIR}/docs/manual/GridController-User-Manual.md"
            --ui-dir "${PROJECT_SOURCE_DIR}/ui" --version "${PROJECT_VERSION}"
            --check "${CMAKE_BINARY_DIR}/ui/manual/ManualContent.cpp")
```

`tests/ManualTests.cpp` (target `gc_ui_tests`), cases:

1. Content is well formed: `chapterCount >= 12`; every chapter and section has a title
   and at least one block; every block's text is non-empty and `isAscii`.
2. Coverage: for each `MainView::tabName (t)`,
   `chapterIndexForWord (tabName (t)) >= 0`.
3. Markup reader: plain text gives one plain run; `Tap **IMPORT** to add` gives three
   runs with the middle one bold; an unbalanced marker is returned literally.
4. `wrapWords` wraps at word boundaries with no line wider than the given width and
   never splits inside a word that fits on a line.
5. Geometry at 355, 401 and 748 (pane sized like the host bounds): `closeCell()` and
   `contentsCell()` are at least 44 x 44 and inside the pane; every `contentsRow (i)` is
   at least 48 x 44; `canScrollHorizontally()` is false.
6. Open and navigate: `showContents()` gives `currentChapter() == -1`;
   `openChapter (3)` gives 3; `openChapter (-1)` returns to the contents.
7. Scrolling: with the contents shown at 355 x 624 the body is taller than the viewport,
   `canScrollVertically()` is true, and after `openChapter` on the longest chapter the
   view position is 0.
8. CLOSE: a left-button `mouseDown` at `closeCell()` centre calls
   `manualCloseRequested` exactly once; a tap on the body text does not.
9. The title text carries the app version: `content().appVersion` equals a non-empty
   string.

`tests/LibraryPaneTests.cpp`, next to the story 22 case at line 622:

10. `?` cell geometry at pane widths 355 / 401 / 748: at least 48 x 44, same row as
    `importCell()`, no intersection with `resetCell()`, `importCell()` or
    `searchCell()`, `searchCell().getWidth() >= 120` still holds (123 at 355).
11. A tap at `manualCell()` centre calls `libraryManualRequested` once and opens no
    overlay; a tap on RESET still opens only the reset confirmation.

`tests/PadGridTests.cpp`, beside the story 22 MainView case at line 2647 (reuses the
file's `ShellListener` and listener recorders):

12. With the Library tab showing, a tap at `library().manualCell()` centre makes
    `manualOpen()` true and `manual().getBounds()` equal `appBounds` trimmed by the
    warning band only; no `MainView::Listener` callback fires.
13. While open, taps at each tab cell centre, at the Play cell and at the Stop cell
    reach nothing: the tab does not change and the recorded callbacks stay empty.
14. With `playbackOnly` fed, `manual().getBottom()` equals
    `view.getHeight() - 48 - 72 - 26`, so the warning band stays uncovered.
15. `manual()` CLOSE tap clears `manualOpen()`; the tab underneath is unchanged.
16. An open Q drawer is closed by opening the manual (`isQuantiseDrawerOpen()` false
    afterwards).
17. Resize 355 -> 748 -> 355 with the manual open: it stays open and its bounds follow
    `appBounds` each time.

The `manual_source_check` ctest covers the source itself (ASCII, numbering, coverage,
label existence, and byte-equality of the compiled file with a fresh generation).

## 9. Docs

- `ui-framework.md`: add to the LibraryPane bullet (line 67): "A `?` cell sits left of
  `RESET` in the same 52 px top band (idle token, 48 x 44; the search band narrows by a
  further 56 px) and opens the user manual: a full-pane overlay owned by `MainView`
  (contents list, vertical-only scroll with a 44 px scrollbar, a 44 dp `CLOSE` cell and a
  `CONTENTS` cell, tokens only, ASCII only). It is not an eighth tab; it covers the pane,
  the transport and the tab bar while open, never the playback-only warning band, and
  touches no engine, doc or undo state (UI-framework decision 2026-12-21, story 23)."
  Add checklist item 12: "A full-pane overlay has a 44 dp dismiss cell, covers the tab
  bar while open, never covers a persistent warning, and issues no command (story 23)."
- Memlog, then the SPEC re-derive with `bmad-spec` as the convention requires:

  ```
  uv run _bmad/scripts/memlog.py append --workspace "_bmad-output/specs/spec-grid-controller" --type decision --text "User manual (owner request 2026-12-21, story 23, post-v1): a ? cell left of RESET in the Library pane's top band opens an in-app manual as a full-pane overlay owned by MainView - not an eighth tab. One authored source (docs/manual/GridController-User-Manual.md, markdown subset, ASCII only) is generated at build time into compiled content for both shells and a standalone HTML page for dist/. Every control name in the manual is checked against the ui/ paint code by the generator. No engine, doc, container or undo change."
  ```

- Story file `stories/23-user-manual.md`, modelled on `22-reset-project.md`: frontmatter
  (title, type `feature`, created 2026-12-21, status, route, baseline_commit
  `a770a1b...`, the same three context paths), `Intent (frozen)`, `Decisions (frozen)`
  (D1 overlay not a tab; D2 one source plus generator; D3 `?` cell geometry; D4 contents
  list instead of a chip row; D5 release v1.0.1), then Implementation Notes and
  Verification.
- `stories.yaml`: an `- id: "23"` block with title, description and `invoke_dev_with`
  (AD-1, AD-24, ui-framework section 5), after the `22` block (line 312).
- `sprint-status.yaml`: `1-23-user-manual: done` after line 40.
- `epic-1.md`: `### Story 1.23: User manual (post-v1)` after line 360.
- `HANDOFF.md`: a dated bullet under the RESUME block (what shipped, the gate numbers,
  the `?` cell geometry, the open owner legs); `dist/` still ignored.
- Hands-check lists (`hands-checks/`): one Windows row and one Fold7 row: open the
  manual from Library on the cover, read three chapters, scroll, return with
  `CONTENTS`, close with `CLOSE`, confirm the tab underneath did not change.

## 10. Order of work and verification

1. Version bump (section 6) and `find_package` lines; confirm both configure.
2. Master file: chapters 1-2 and 15 first, then 3-14 (section 1), reading the paint
   lines named in R7 as each chapter is written.
3. `scripts/generate_manual.py`; run it by hand until validation passes.
4. `ui/ManualContent.h`, `ui/ManualMarkup.cpp`, the CMake hook.
5. `ui/ManualPane.{h,cpp}`.
6. `ui/LibraryPane.{h,cpp}`: the `?` cell.
7. `ui/MainView.h`: host the overlay.
8. Tests (section 8), then `tests/CMakeLists.txt`.
9. `scripts/stage-manual.ps1`; README.
10. Docs (section 9); commit; copy the exe, APK and manual into `dist/`; refresh sums.

Verification, Windows (close the running client first):

```
$env:CMAKE_BUILD_PARALLEL_LEVEL = '2'
.\build-windows.bat test
```

Expected: `gc_core_tests` unchanged at 362 cases with golden `affb3e0eddf2a747` and both
export goldens unchanged (no core change); `gc_ui_tests` 148 + the new cases;
`manual_source_check` passed. Then `.\build-windows.bat ui` for a hands look.

Android compile check (no device needed): `.\build-fold7.bat` (assembleDebug). It also
exercises the generator hook under Gradle. `.\build-fold7.bat release` for the APK and
`.\build-fold7.bat install` only with the Fold7 attached.

## 11. Risks and unresolved points (with the default assumed)

- **R1 `dist/` is not in git.** Default: markdown master in the repo, HTML only in
  `dist/`. If the HTML must be versioned, commit a second generated copy under
  `docs/manual/` and add it to the `--check` comparison.
- **R2 Cell label and width.** `?` in a 56 px band (48 x 44). `MANUAL` needs a 76 px
  band like IMPORT, which drops the search field to 103 px at pane width 355 and fails
  the existing `>= 120` pin. At a 355 px window the search field is 115 px and the
  placeholder `search the library` (14 px) may clip at its right edge; if it does,
  shorten the placeholder to `search` in the same change.
- **R3 Contents list, not a chip row** (section 0.3). If chips are wanted, the
  alternative is a wrapping chip grid of at least three 52 px rows at cover width, about
  27% of the first screen.
- **R4 Drag-to-scroll.** The brief fixes `ScrollOnDragMode::never` (the Mixer
  pattern), so on touch the reader drags the 44 px scrollbar; a finger drag on the text
  does nothing. For a reading surface `ScrollOnDragMode::perViewport` would be the
  natural feel, with contents rows committing on release inside a 10 px slop (the
  Sequencer `PendingTap` pattern). Default: follow the brief; decide after the first
  touch run.
- **R5 Python in the Android build.** Gradle runs CMake from the VS dev shell, where
  Python 3.14 is on PATH. If Android Studio's own Gradle sync configures CMake in an
  environment without Python, configure fails at `find_package` with a clear message.
  Fallback if that happens: port the script to `cmake -P`.
- **R6 Android system back gesture.** No back-key handler was found in either shell;
  default assumed: none exists, and `CLOSE` is the only way out.
- **R7 Unread labels.** The list in section 1.1. The generator's label check turns each
  into a build-time error rather than a silent wrong name.
- **R8 The overlay hides the transport and tabs while open.** This follows "full-pane
  overlay". Playback continues; the Bluetooth warning stays visible. If the transport
  should stay reachable, trim the overlay's bottom by `tabBarH + transportH` in one line
  (one test in section 8 changes its expected bounds).
- **R9 Story numbering.** Default: story 23 with the usual registry entries. If this is
  to be a release task rather than a story, skip the story file and registry rows and
  keep the memlog entry and README notes.
- **R10 SPEC re-derive.** The manual adds no capability. Default: append the memlog
  entry and run the re-derive; expect no SPEC change beyond the log-derived date lines.
- **R11 Windows exe version.** The exe has no version resource and no in-app version
  display before or after this change; adding one is out of scope.
- **R12 Release artifacts.** Signing, the `.cer` export and the APK copy are manual
  steps repeated from v1.0.0; `stage-manual.ps1` only stages the manual and rewrites the
  sums.

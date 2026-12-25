#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cmath>
#include <vector>

#include "Constants.h"
#include "ui/AssignPane.h"
#include "ui/MultiTouchGuard.h"
#include "seq/Sequencer.h"
#include "seq/StepPresets.h"

namespace gc::ui
{
//==============================================================================
// Story 9: the Sequencer component (CAP-8 + the step velocity lane) — the
// shared ui/ tree's Steps pane (AD-1: one component, both shells host it; no
// shell fork). ui-framework §3's Sequencer: the step grid (rows = the pane's
// selected bank's 16 pads, columns = the pattern's 16th slots — the owner's
// option A), the velocity lane, the step editor (velocity / probability /
// ratchet / gate / on-off) and the pattern settings (length, swing), with the
// honest story-10 placeholder for count-in/quantise (no fake controls).
//
// Every flag renders from its ONE named home (AD-24):
//
//   pattern steps / lane / length / swing = PROJECT state (the doc mirror the
//       shells feed via setPattern; every mutation is ONE undoable command
//       through the shell, AD-10/AD-22)
//   playhead column                       = RT telemetry (setPlayhead; the UI
//       never runs a competing musical clock — the column is the core's own
//       sixteenth-grid math applied to the telemetry playhead, AD-4)
//   selection (bank, row, step)           = UI-transient (owned here, never
//       persisted, never engine state)
//
// Tokens only (ui-framework §2/§5): every colour reads PadUiColours — the
// amber Accent (tierActive) marks the selection, the RT-teal-adjacent
// padPlaying token is reserved for the playhead column (RT telemetry), no new
// colours. Numbers (velocity/probability/ratchet/gate, the settings) render in
// the mono face. The pane's interactive rows (bank, settings, lane, step
// editor) clear 44 dp; the grid's cells derive from the pane's size (data
// display — the fold/cover layout refinement is story 17's).
//
// Gestures: a tap on an empty cell hands the tap to the shell
// (sequencerCellTapped — the shell programs the step with the documented
// defaults through ONE SetStepCommand); a vertical drag on a lane bar or an
// editor/settings cell previews locally and commits exactly ONE command on
// release (AD-10: one command per gesture; intermediate drag values are never
// heard and never persist). The step editor's STEP cell keeps the on/off
// toggle (a silenced record keeps its authored fields); the sixth DEL cell
// deletes the selected record for real (ONE SetStepCommand to an absent slot
// — the slot loses the record, a re-program starts from the defaults, and
// undo restores every field exactly).
//
// Story 9a (owner decision 2026-12-09): a beat header above the grid shows the
// absolute beat number once per beat group, emphasises bar starts and carries
// the zoom readout (data display at 24 px, not a control); the grid itself is
// opt-in pinch-zoomable (pinch / header drag / wheel or Shift+wheel pan).
// The zoom and the first visible column are UI-transient. The DEFAULT zoom
// still fits every column at every length, so the cover-screen "no horizontal
// scroll" success rule is unchanged — panning happens only inside the grid's
// own bounds once the owner opts in. The playhead's follow-scroll derives from
// the RT telemetry feed only (AD-4), never from a UI clock.
//==============================================================================
class Sequencer final : public juce::Component
{
public:
    enum StepField : int { velocity = 0, probability, ratchet, length, on };

    // Story 21: the LEN drag's ONE non-linear axis. Value 0 (natural) sits at
    // the top notch; 1..100 % maps at 2 px per percent; above one 16th the axis
    // jumps in whole 16ths at 8 px each up to one bar (1600 %); story 30: above
    // one bar it jumps in whole beats (400 %) at 8 px each up to the cap
    // (6400 %), natural one notch above (424 px). Pure static so the headless
    // tests pin the endpoints and monotonicity.
    [[nodiscard]] static int lengthDragAxis (int lengthValue) noexcept;
    [[nodiscard]] static int lengthFromDragAxis (int axisPx) noexcept;
    // Epic-1 retro A7 (F6): a drag of deltaPx from a persisted length. When the
    // drag stays inside the start value's axis notch the exact start value is
    // preserved (a recorded 233 / 570 / 1796 no longer quantises on a no-travel
    // drag); only stepping to a different notch commits the axis' quantised value.
    [[nodiscard]] static int lengthAfterDrag (int lengthValue, int deltaPx) noexcept;
    // Story 30: the pattern LEN steppers' ladder walk (blueprint D30-b). `up`
    // returns the smallest ladder value greater than the current length (the
    // length itself at 64); `down` the greatest ladder value less than it (the
    // length itself at 4 or below). A result equal to the input is inert.
    [[nodiscard]] static int ladderUp (int length) noexcept;
    [[nodiscard]] static int ladderDown (int length) noexcept;

    // The running gesture kinds (the headless tests observe the armed drag).
    enum class Drag : int
    {
        none,
        lane,
        editorVelocity,
        editorProbability,
        editorRatchet,
        editorLength,
        settingsLength,
        settingsSwing,
        // Story 10: the record/quantise row's drag cells (the LEN/SWING
        // template — one undoable command per gesture, unchanged commits
        // nothing).
        settingsCountIn,
        settingsStrength,
        // Story 12 (CAP-5's note lane): the note editor's gestures over the
        // melodic row's records — the selected record's velocity (the lane)
        // and its note move (the cell's vertical drag). The SAME one-command
        // gesture path, note-qualified.
        noteLane,
        noteMove,
        // Story 19 hands-check (2026-12-11): the note axis's TOUCH scroll —
        // the Fold7 has no wheel, and a full-range zone maps 128 rows into a
        // ~3-row window, so records far from the top were unreachable.
        noteScroll,
        // Story 9a: the beat header's horizontal pan (UI-transient — no
        // command, never persisted).
        pan
    };

    class Listener
    {
    public:
        virtual ~Listener() = default;

        // A tap on an EMPTY grid slot: the shell programs the step (ONE
        // undoable SetStepCommand with the documented defaults — the capture
        // tier's velocity, probability 100 %, ratchet 1, gate 100 %) and feeds
        // the pattern mirror back. A tap on a programmed slot is selection
        // only (the component owns it; the step editor edits the fields).
        virtual void sequencerCellTapped (int bank, int pad, int stepIndex) = 0;
        // The velocity lane's drag commit: ONE command per gesture, 1..127.
        virtual void sequencerLaneCommitted (int bank, int pad, int stepIndex, int velocity) = 0;
        // The step editor's drag/toggle commit: ONE command per gesture.
        // `field` is a StepField id; `value` is the persisted integer.
        // Story 12: `note` qualifies the record (the drum sentinel for the
        // drum rows — a melodic row's selected record's note).
        virtual void sequencerStepEdited (int bank, int pad, int stepIndex, int field, int value, int note = gc::core::kNoteUnset) = 0;
        // The step editor's DEL: delete the selected record for real — ONE
        // note-qualified SetStepCommand to an absent slot (the shell removes
        // the mirror record on success; undo restores it exactly). The
        // component hands exactly the record the editor is displaying
        // (the drum sentinel or the melodic row's selected note).
        virtual void sequencerStepDeleted (int bank, int pad, int stepIndex, int note = gc::core::kNoteUnset) = 0;
        // The pattern settings' drag commits: ONE command per gesture.
        virtual void sequencerLengthSet (int length) = 0;
        virtual void sequencerSwingSet (int swing) = 0;
        // Story 10 (dual edit surfaces, owner option C): the record/quantise
        // row's commits — ONE undoable command per gesture, the SAME commands
        // the transport Q drawer issues (the doc value is the one home).
        virtual void sequencerCountInSet (int bars) = 0;
        virtual void sequencerQuantiseStrengthSet (int strength) = 0;
        virtual void sequencerNoteRepeatSet (bool enabled) = 0;
        virtual void sequencerQuantiseNow() = 0;
        // Story 12 (the note lane): the selected note record's velocity drag
        // commit — ONE note-qualified command per gesture (1..127). The
        // record's identity is (bank, pad, stepIndex, note).
        virtual void sequencerNoteLaneCommitted (int bank, int pad, int stepIndex, int note, int velocity) = 0;
        // The selected note record's note MOVE (the cell's vertical drag):
        // ONE note-qualified command per gesture — the record leaves the
        // old note key for the new one (the shell builds the pair of
        // SetStepCommands or the one move command; the component hands the
        // identity and the target).
        virtual void sequencerNoteMoved (int bank, int pad, int stepIndex, int note, int newNote) = 0;
        // Story 20: the overwrite gesture confirmed (or an empty target chosen)
        // — exactly once per apply; the shell resolves the bank's sample names,
        // builds the steps and issues the ONE ApplyStepPresetCommand.
        virtual void sequencerPresetChosen (int bank, int presetId) = 0;
        // Story 20: does the bank already equal what applying this preset would
        // write? The shell answers from its authoritative mirror (patterns +
        // tempo), so the OVERWRITE prompt is never shown for a no-op and the
        // identity rule stays in ONE place (the emit path's pre-check).
        virtual bool sequencerPresetAlreadyMatches (int bank, int presetId) = 0;
        // Story 39 (Epic 2 W5): the pattern-file chooser's gestures. SAVE FILE's
        // DONE (after any overwrite confirmation) asks the shell to write the
        // selected bank to <name>.gcpat; LOAD FILE's chosen name asks it to
        // import the file into the selected bank; the identity query answers
        // whether the file already equals the bank (the
        // sequencerPresetAlreadyMatches pattern through the ONE planPatternFile
        // rule); the step-count query feeds the overwrite confirmation's built
        // step count. Defaulted so a listener implementing only the preset
        // surface still compiles.
        virtual void sequencerPatternSaveRequested (const juce::String&) {}
        virtual void sequencerPatternLoadChosen (const juce::String&) {}
        virtual bool sequencerPatternAlreadyMatches (const juce::String&) { return false; }
        virtual int sequencerPatternStepCount (const juce::String&) { return 0; }
        // Story 39.2: the load list card's EXPORT and IMPORT cells (the
        // platform picker; owned by the shell).
        virtual void sequencerPatternExportRequested (const juce::String&) {}
        virtual void sequencerPatternImportRequested() {}
    };

    // The doc mirror's step record (the shell's feed shape). Story 12: the
    // note identity — a melodic record carries 0..127, a drum one the
    // sentinel.
    struct StepCell
    {
        int bank = 0;
        int pad = 0;
        int stepIndex = 0;
        int on = 0;
        int velocity = gc::core::kDefaultCaptureVelocity;
        int probability = gc::core::kDefaultStepProbability;
        int ratchet = gc::core::kDefaultRatchet;
        int length = gc::core::kDefaultStepLengthPercent;   // story 21: % of one 16th (0 = natural)
        int note = gc::core::kNoteUnset;

        [[nodiscard]] bool sameSlotAs (int bankIn, int padIn, int stepIn) const noexcept
        {
            return bank == bankIn && pad == padIn && stepIndex == stepIn;
        }

        // Story 12: the note-qualified identity (the note lane's key).
        [[nodiscard]] bool sameRecordAs (int bankIn, int padIn, int stepIn, int noteIn) const noexcept
        {
            return sameSlotAs (bankIn, padIn, stepIn) && note == noteIn;
        }
    };

    // Story 36: the grid cell's readout markers (paint and the headless tests
    // share the one rule). The three flags are the drum record's non-default
    // fields; noteCount is the number of note-keyed records in the slot.
    struct CellMarks
    {
        bool probability = false;
        bool ratchet = false;
        bool length = false;
        int noteCount = 0;
    };

    struct PatternSummary
    {
        int length = gc::core::kDefaultPatternLength;
        int swing = gc::core::kDefaultSwingPercent;
        // Story 10: count-in bars + quantise strength are PROJECT state (the
        // doc), note repeat is ENGINE state (the reflected target) — all
        // three are DISPLAY feeds the shells push; the components invent
        // nothing and the commands carry the changes.
        int countInBars = gc::core::kDefaultCountInBars;
        int quantiseStrength = gc::core::kDefaultQuantiseStrength;
        bool noteRepeatEnabled = false;
        std::vector<StepCell> steps;
    };

    // Story 20: the chooser's stage (UI-transient; never persisted).
    // Story 39: patternSave (the name row) and patternLoad (the stored list)
    // extend the same modal card.
    enum class PresetCard : int { closed = 0, families, subgenres, confirm, patternSave, patternLoad };

    // The selected bank's live role mapping (the shell's feed; -1 = unmatched).
    struct PresetKitReport
    {
        int bank = 0;
        bool available = false;
        std::array<int, gc::core::seq::kStepPresetRoleCount> padForRole {};
    };

    // The shell's apply verdict for the card's status row.
    struct PresetResult
    {
        // Story 39: `saved` reports a pattern file written; patternName names
        // the file for load/save results; saving selects the "Not saved" word
        // for a refused save (otherwise a pattern refusal reads "Not loaded").
        enum class Outcome : int { none = 0, applied, refused, unchanged, saved, exported };
        Outcome outcome = Outcome::none;
        int presetId = -1;
        int bank = 0;
        int stepCount = 0;
        std::vector<int> unmatchedRoleIds;
        juce::String reason;
        juce::String patternName;
        bool saving = false;
    };

    // Story 39: the pattern-file name rule (story 34's: 1..32 letters, digits,
    // '-' or '_') and the next default name Pattern-N (the first unused). Both
    // pure statics so the row refusal and the headless tests share one rule.
    [[nodiscard]] static bool isValidPatternName (const juce::String& name, juce::String& outReason);
    [[nodiscard]] static juce::String nextDefaultPatternName (const juce::StringArray& existing);

    //==========================================================================
    // Layout geometry, computed once per resize — shared with the headless
    // tests (the PadGrid/ProgramEditor pattern: if the layout changes, both
    // sides change together and the tests say so).
    //==========================================================================
    struct Geometry
    {
        static constexpr int bankRowH = 44;      // ≥ 44 dp
        static constexpr int settingsRowH = 44;  // ≥ 44 dp
        static constexpr int editorRowH = 44;    // ≥ 44 dp
        static constexpr int laneH = 72;         // the lane's drag target clears 44 dp
        static constexpr int minRowH = 14;       // the grid rows' floor (data display)
        static constexpr int gap = 4;
        static constexpr int nameCellW = 56;     // the grid row's pad-id label
        static constexpr int editorCells = 6;    // velocity / probability / ratchet / gate / on-off / delete
        static constexpr int editorDeleteIndex = 5;
        static constexpr int recordCells = 5;    // story 10's four + story 20's PRESET
        static constexpr int recordPresetIndex = 4;
        // Story 9a: the beat header band — data display, never a control.
        static constexpr int beatHeaderH = 24;
        // Story 9a: the zoomed-in column ceiling (a UI rule, so it lives here,
        // not in the core's Constants.h).
        static constexpr int maxColWidth = 72;
        // Story 9a: an empty-slot tap's release slop (a pinch / drag cancels).
        static constexpr float tapSlopPx = 10.0f;

        int width = 0;
        int height = 0;
        int length = gc::core::kDefaultPatternLength;
        int beatTop = 0;      // story 9a: the beat header's top
        int gridTop = 0;
        int laneTop = 0;
        int editorTop = 0;
        int recordTop = 0;
        int noteTop = 0;      // story 12: the note editor strip's top (the records surface)
        int noteH = 0;        // ... its height (the note axis scrolls within)
        // Story 9a: the zoom/window state the layout used (the exposed zoom is
        // always the EFFECTIVE one — colWidthPx / fitColW — never the raw feed).
        float zoom = 1.0f;
        int firstCol = 0;
        int fitColW = 2;
        int colWidthPx = 2;
        int visibleColCount = 1;

        static constexpr int noteCellH = 44;   // the note editor's row (≥ 44 dp — the §5 pin)

        [[nodiscard]] static Geometry compute (int widthIn, int heightIn, int lengthIn,
                                               float zoomIn = 1.0f, int firstColIn = 0)
        {
            Geometry g;
            g.width = widthIn;
            g.height = heightIn;
            g.length = juce::jlimit (gc::core::kMinPatternLength, gc::core::kMaxPatternLength, lengthIn);

            // Story 9a: the column window (fit at zoom 1; the first visible
            // column clamps to the window).
            g.zoom = clampedZoom (widthIn, g.length, zoomIn);
            g.fitColW = fitColumnWidth (widthIn, g.length);
            g.colWidthPx = columnWidthFor (widthIn, g.length, g.zoom);
            const int fitWidth = juce::jmax (0, widthIn - 12 - nameCellW);
            g.visibleColCount = juce::jmax (1, fitWidth / g.colWidthPx);
            g.firstCol = g.visibleColCount >= g.length
                             ? 0
                             : juce::jlimit (0, g.length - g.visibleColCount, firstColIn);

            // Story 10: the record/quantise row is a SECOND 44 dp settings band
            // (the story-9 placeholder retired for the real cells).
            g.recordTop = bankRowH + gap + settingsRowH + gap;
            // Story 9a: the beat header sits between the record row and the grid.
            g.beatTop = g.recordTop + settingsRowH + gap;
            g.gridTop = g.beatTop + beatHeaderH + gap;
            g.laneTop = g.gridTop + gc::core::kPadsPerBank * rowHeight (heightIn) + gap;
            g.editorTop = g.laneTop + laneH + gap;
            // Story 12: the note editor strip — whatever remains below the
            // editor row, floored at two 44 dp rows (the axis scrolls within;
            // vertical scroll ONLY — the §5 checklist).
            g.noteTop = g.editorTop + editorRowH + gap;
            g.noteH = juce::jmax (2 * noteCellH, heightIn - g.noteTop - 4);
            return g;
        }

        // The grid row height: the pane's remaining space split across the 16
        // pad rows, floored at minRowH (the grid is data display; the pane's
        // interactive rows are the fixed 44 dp bands).
        //
        // Story 19 hands-check (2026-12-11): the note lane's two-row floor is
        // RESERVED here. It used to be added after the rows took the whole
        // remainder, so on the Fold7's 624 dp pane the lane began at ~620 dp
        // and was clipped out of the pane entirely (the owner's "the stack
        // isn't there" - the records were in the doc and the note axis could
        // not be reached). Reserving the floor keeps the lane inside the pane
        // at every height; the data-display rows give up the space.
        [[nodiscard]] static int rowHeight (int paneHeight)
        {
            const int fixed = bankRowH + gap + settingsRowH + gap + settingsRowH + gap
                              + beatHeaderH + gap + gap + laneH + gap + editorRowH;
            const int available = paneHeight - fixed - (2 * noteCellH + gap);
            return juce::jlimit (minRowH, 80, available / gc::core::kPadsPerBank);
        }

        // Story 9a: the columns' ONE math (fit, ceiling, clamps). The ceiling is
        // never below the fit width, so a short pattern (length 1) still shows
        // one full-width column at zoom 1 (effectiveZoom stays 1).
        [[nodiscard]] static int fitColumnWidth (int widthIn, int lengthIn) noexcept
        {
            const int fitWidth = juce::jmax (0, widthIn - 12 - nameCellW);
            return juce::jmax (2, fitWidth / juce::jmax (1, lengthIn));
        }

        [[nodiscard]] static float maxZoomFor (int widthIn, int lengthIn) noexcept
        {
            const int fit = fitColumnWidth (widthIn, lengthIn);
            const int ceiling = juce::jmax (fit, maxColWidth);
            return ceiling <= fit ? 1.0f : (float) ceiling / (float) fit;
        }

        [[nodiscard]] static float clampedZoom (int widthIn, int lengthIn, float zoomIn) noexcept
        {
            if (! std::isfinite (zoomIn) || zoomIn < 1.0f)
                return 1.0f;
            return juce::jmin (zoomIn, maxZoomFor (widthIn, lengthIn));
        }

        [[nodiscard]] static int columnWidthFor (int widthIn, int lengthIn, float zoomIn) noexcept
        {
            const int fit = fitColumnWidth (widthIn, lengthIn);
            const int ceiling = juce::jmax (fit, maxColWidth);
            return juce::jmax (2, juce::jmin (ceiling,
                                              (int) std::lround ((double) fit * (double) zoomIn)));
        }

        // Story 9a: the beat/bar rule (the UI's display grouping only; the
        // scheduler keeps its own sixteenth math).
        [[nodiscard]] static int beatNumberForColumn (int col) noexcept
        {
            return col / gc::core::kSixteenthsPerBeat + 1;
        }

        [[nodiscard]] static bool isBeatBoundary (int col) noexcept
        {
            return col % gc::core::kSixteenthsPerBeat == 0;
        }

        [[nodiscard]] static bool isBarBoundary (int col) noexcept
        {
            return col % (gc::core::kSixteenthsPerBeat * gc::core::kMetronomeBeatsPerBar) == 0;
        }

        [[nodiscard]] int gridLeft() const noexcept { return 6 + nameCellW; }

        // The column's x for the CURRENT window (off-window columns return
        // out-of-band x, which the callers clip or bound).
        [[nodiscard]] int columnLeft (int col) const noexcept
        {
            return gridLeft() + (col - firstCol) * colWidthPx;
        }

        [[nodiscard]] int lastVisibleColumn() const noexcept
        {
            return juce::jmin (length - 1, firstCol + visibleColCount - 1);
        }

        [[nodiscard]] bool columnVisible (int col) const noexcept
        {
            return col >= firstCol && col <= lastVisibleColumn();
        }

        [[nodiscard]] bool zoomed() const noexcept { return visibleColCount < length; }

        // The displayed zoom = the EFFECTIVE one (integer column width over fit).
        [[nodiscard]] float effectiveZoom() const noexcept
        {
            return (float) colWidthPx / (float) juce::jmax (1, fitColW);
        }

        [[nodiscard]] int colWidth() const { return colWidthPx; }

        [[nodiscard]] juce::Rectangle<int> gridBounds() const
        {
            return { gridLeft(), gridTop, juce::jmax (0, width - 12 - nameCellW),
                     gc::core::kPadsPerBank * rowHeight (height) };
        }

        [[nodiscard]] juce::Rectangle<int> laneBounds() const
        {
            return { gridLeft(), laneTop, juce::jmax (0, width - 12 - nameCellW), laneH };
        }

        [[nodiscard]] juce::Rectangle<int> columnsBounds() const
        {
            return { gridLeft(), beatTop, juce::jmax (0, width - 12 - nameCellW),
                     laneTop + laneH - beatTop };
        }

        [[nodiscard]] juce::Rectangle<int> beatHeaderBounds() const
        {
            return { 6, beatTop, juce::jmax (0, width - 12), beatHeaderH };
        }

        [[nodiscard]] juce::Rectangle<int> zoomReadoutCell() const
        {
            return { 6, beatTop, nameCellW, beatHeaderH };
        }

        // The beat group's label cell (a beat boundary's column through the
        // next beat boundary, clipped into the grid's width and the window).
        [[nodiscard]] juce::Rectangle<int> beatGroupCell (int col) const
        {
            const int gridRight = gridLeft() + juce::jmax (0, width - 12 - nameCellW);
            const int left = juce::jmax (gridLeft(), columnLeft (col));
            const int right = juce::jmin (gridRight,
                                          columnLeft (juce::jmin (length, col + gc::core::kSixteenthsPerBeat)));
            return { left, beatTop, juce::jmax (0, right - left), beatHeaderH };
        }

        [[nodiscard]] juce::Rectangle<int> bankCell (int bank) const
        {
            const int cellW = juce::jmin (72, (width - 12 - (gc::core::kPadBanks - 1) * gap) / gc::core::kPadBanks);
            return { 6 + bank * (cellW + gap), 0, cellW, bankRowH };
        }

        [[nodiscard]] juce::Rectangle<int> lengthCell() const
        {
            return { 6, bankRowH + gap, 120, settingsRowH };
        }

        [[nodiscard]] juce::Rectangle<int> swingCell() const
        {
            return { 6 + 120 + gap, bankRowH + gap, 120, settingsRowH };
        }

        // Story 30: the two pattern-length stepper cells right of SWING (44 px
        // wide so the row fits at 355 px: - 254..298, + 302..346).
        static constexpr int lenStepperW = 44;

        [[nodiscard]] juce::Rectangle<int> lengthMinusCell() const
        {
            return { 250 + gap, bankRowH + gap, lenStepperW, settingsRowH };
        }

        [[nodiscard]] juce::Rectangle<int> lengthPlusCell() const
        {
            return { 250 + gap + lenStepperW + gap, bankRowH + gap, lenStepperW, settingsRowH };
        }

        // Story 10: the record/quantise row — four cells (count-in bars,
        // quantise strength, note-repeat toggle, quantise-now), each clearing
        // the 44 dp band (the row's height) and the 44 dp width floor.
        [[nodiscard]] juce::Rectangle<int> recordCell (int index) const
        {
            const int cellW = juce::jmax (44, (width - 12 - (recordCells - 1) * gap) / recordCells);
            return { 6 + index * (cellW + gap), recordTop, cellW, settingsRowH };
        }

        [[nodiscard]] juce::Rectangle<int> countInCell() const { return recordCell (0); }
        [[nodiscard]] juce::Rectangle<int> strengthCell() const { return recordCell (1); }
        [[nodiscard]] juce::Rectangle<int> repeatCell() const { return recordCell (2); }
        [[nodiscard]] juce::Rectangle<int> quantiseNowCell() const { return recordCell (3); }
        [[nodiscard]] juce::Rectangle<int> presetCell() const { return recordCell (recordPresetIndex); }

        [[nodiscard]] juce::Rectangle<int> gridCell (int row, int col) const
        {
            const int rowH = rowHeight (height);
            return { columnLeft (col), gridTop + row * rowH, colWidthPx, rowH };
        }

        [[nodiscard]] juce::Rectangle<int> rowLabel (int row) const
        {
            const int rowH = rowHeight (height);
            return { 6, gridTop + row * rowH, nameCellW, rowH };
        }

        [[nodiscard]] juce::Rectangle<int> laneBar (int col) const
        {
            return { columnLeft (col), laneTop, colWidthPx, laneH };
        }

        [[nodiscard]] juce::Rectangle<int> editorCell (int index) const
        {
            const int cellW = juce::jmax (44, (width - 12 - (editorCells - 1) * gap) / editorCells);
            return { 6 + index * (cellW + gap), editorTop, cellW, editorRowH };
        }

        // Story 12: the note editor's record cell — x by the step column, y by
        // the note's position in the MAPPED range (top = the highest note),
        // scrolled by the note axis's offset. Vertical scroll only. A record
        // authored BELOW the mapped base (a raised keyBase re-mapped under
        // it) clamps into the axis — visible and selectable, never a lost
        // record.
        [[nodiscard]] juce::Rectangle<int> noteCell (int step, int note, int keyBase, int scrollY) const
        {
            const int mappedRows = juce::jmax (1, gc::core::kMaxNote - keyBase + 1);   // the mapped range's rows
            const int rowsFromTop = juce::jlimit (0, mappedRows - 1, mappedRows - 1 - (note - keyBase));   // the highest note on top; below-base clamps in
            const int y = noteTop + rowsFromTop * noteCellH - scrollY;
            return { columnLeft (step), y, colWidthPx, noteCellH };
        }

        [[nodiscard]] juce::Rectangle<int> noteLabel() const
        {
            return { 6, noteTop, nameCellW, noteH };
        }
    };

    explicit Sequencer (Listener& listenerIn)
        : listener (listenerIn)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
        setupPatternNameField();
    }

    //==========================================================================
    // One-home feeds (message thread; guarded repaints).
    //==========================================================================

    // From the project doc (the shells' pattern mirror): the whole pattern
    // state. Guarded like the other feeds — an unchanged push repaints nothing.
    // Story 10: the change detection covers the record row's fields too (an
    // unchanged length/steps push that carries a new count-in or strength
    // value must still land).
    void setPattern (const PatternSummary& summary)
    {
        bool changed = summary.length != pattern.length || summary.swing != pattern.swing
                       || summary.countInBars != pattern.countInBars
                       || summary.quantiseStrength != pattern.quantiseStrength
                       || summary.noteRepeatEnabled != pattern.noteRepeatEnabled
                       || summary.steps.size() != pattern.steps.size();
        if (! changed)
            for (std::size_t i = 0; i < summary.steps.size(); ++i)
            {
                const auto& a = summary.steps[i];
                const auto& b = pattern.steps[i];
                if (a.bank != b.bank || a.pad != b.pad || a.stepIndex != b.stepIndex || a.on != b.on
                    || a.velocity != b.velocity || a.probability != b.probability || a.ratchet != b.ratchet
                    || a.length != b.length || a.note != b.note)
                {
                    changed = true;
                    break;
                }
            }
        if (! changed)
            return;
        pattern = summary;
        selectedStep = juce::jlimit (0, juce::jmax (0, pattern.length - 1), selectedStep);
        recomputeGeometry (geometry.firstCol);   // the column width tracks the length; the window re-clamps
        ensureRowNotesVisible();                 // a take's records must land in the visible note window
        repaint();
    }

    // Story 20: the selected bank's role mapping (guarded; a feed that changes
    // only one pad/availability must land).
    void setPresetKitReport (const PresetKitReport& report)
    {
        if (report.bank == presetKit.bank && report.available == presetKit.available
            && report.padForRole == presetKit.padForRole)
            return;
        presetKit = report;
        repaint();
    }

    // Story 20: the shell's apply verdict (guarded).
    void setPresetResult (const PresetResult& result)
    {
        if (result.outcome == presetResult.outcome && result.presetId == presetResult.presetId
            && result.bank == presetResult.bank && result.stepCount == presetResult.stepCount
            && result.unmatchedRoleIds == presetResult.unmatchedRoleIds
            && result.reason == presetResult.reason && result.patternName == presetResult.patternName
            && result.saving == presetResult.saving)
            return;
        presetResult = result;
        repaint();
    }

    // Story 39 (D39-b): the stored pattern files' names (the shell lists the
    // patterns folder and pushes the names; the LOAD FILE list and the default
    // save name read this one feed).
    void setPatternFiles (const juce::StringArray& names)
    {
        if (names == patternFileNames)
            return;
        patternFileNames = names;
        if (selectedPatternName.isNotEmpty() && ! patternFileNames.contains (selectedPatternName))
            selectedPatternName.clear();
        repaint();
    }

    // Story 12 (the note editor's feeds): the melodic truth and the mapping
    // base — UI-transient state (AD-24).
    // Story 36: the per-row melodic truth of the selected bank (bit = row,
    // fed by the shell's program mirror). Without a mask the selected row's
    // truth stands for every row (the older single-feed behaviour).
    void setMelodicRowMask (std::uint32_t mask)
    {
        if (melodicRowsMaskValid && mask == melodicRowsMask)
            return;
        melodicRowsMask = mask;
        melodicRowsMaskValid = true;
        repaint();
    }

    [[nodiscard]] bool rowIsMelodic (int row) const noexcept
    {
        if (melodicRowsMaskValid)
            return (melodicRowsMask & (std::uint32_t { 1 } << (unsigned) juce::jlimit (0, 15, row))) != 0u;
        return rowMelodic;
    }

    void setNoteEditorFeeds (bool rowIsMelodic, int keyBaseIn)
    {
        const bool changed = rowMelodic != rowIsMelodic || noteKeyBase != keyBaseIn;
        rowMelodic = rowIsMelodic;
        noteKeyBase = keyBaseIn;
        // Always run the visibility check: the shell pushes the feeds on a
        // Steps row change even when the melodic truth and key base are
        // unchanged, and the new row's records must land in the window.
        ensureRowNotesVisible();
        if (changed)
            repaint();
    }

    // Story 19 hands-check (2026-12-11): bring the selected melodic row's
    // records into the note window when they are not already visible. The
    // note lane is a ~3-row window over a 128-row mapped axis (a full-range
    // zone), and the Fold7 has no wheel - a take whose notes sit far below the
    // axis top used to be invisible and unreachable. The rule is conservative:
    // if ANY record is visible, the owner's window is left alone (manual
    // scrolling is never fought); otherwise the record span's middle is
    // centred.
    void ensureRowNotesVisible()
    {
        if (! rowMelodic || geometry.noteH <= 0)
            return;
        int minNote = gc::core::kMaxNote + 1;
        int maxNote = gc::core::kMinNote - 1;
        for (const auto& record : pattern.steps)
            if (record.bank == bank && record.pad == selectedRow && record.note != gc::core::kNoteUnset)
            {
                minNote = juce::jmin (minNote, (int) record.note);
                maxNote = juce::jmax (maxNote, (int) record.note);
            }
        if (minNote > maxNote)
            return;

        const int mappedRows = juce::jmax (1, gc::core::kMaxNote - noteKeyBase + 1);
        const auto rowOf = [this, mappedRows] (int note)
        {
            return juce::jlimit (0, mappedRows - 1, mappedRows - 1 - (note - noteKeyBase));
        };
        const int cellH = Geometry::noteCellH;
        // Visible if the cell's top lies inside the window (the bottom may
        // clip at the window edge - still reachable).
        for (const auto& record : pattern.steps)
            if (record.bank == bank && record.pad == selectedRow && record.note != gc::core::kNoteUnset)
            {
                const int y = rowOf ((int) record.note) * cellH - noteScrollY;
                if (y >= 0 && y < geometry.noteH)
                    return;
            }

        const int midNote = (minNote + maxNote) / 2;
        const int target = rowOf (midNote) * cellH - geometry.noteH / 2 + cellH / 2;
        scrollNoteAxisTo (target);
    }

    // The note axis's scroll target (vertical only — the §5 rule). The
    // wheel's gesture path derives from this; the headless tests and a
    // shell-side scrollbar set it directly.
    void scrollNoteAxisTo (int scrollYIn)
    {
        const int mappedRows = gc::core::kMaxNote - noteKeyBase + 1;
        const int maxScroll = juce::jmax (0, mappedRows * Geometry::noteCellH - geometry.noteH);
        const int clamped = juce::jlimit (0, maxScroll, scrollYIn);
        if (noteScrollY == clamped)
            return;
        noteScrollY = clamped;
        repaint();
    }

    // RT telemetry (AD-4): the playhead column's only source. The component
    // maps the telemetry playhead onto the core's own sixteenth grid (never a
    // competing clock); a stopped playhead freezes the column.
    void setPlayhead (std::int64_t playheadSamples, int rateHz, int tempoMilliBpm, bool playing)
    {
        if (playhead.playheadSamples == playheadSamples && playhead.rateHz == rateHz
            && playhead.tempoMilliBpm == tempoMilliBpm && playhead.playing == playing)
            return;
        playhead = { playheadSamples, rateHz, tempoMilliBpm, playing };
        // Story 9a: follow the playhead on a ZOOMED grid (a pure function of
        // the feed — no UI clock, AD-4). An owner pan (an armed Drag::pan) is
        // never overridden; a stopped transport never scrolls on its own.
        if (playing && geometry.zoomed() && drag != Drag::pan)
        {
            const int slot = playheadSlot();
            if (slot >= 0 && ! geometry.columnVisible (slot))
                recomputeGeometry (slot < geometry.firstCol
                                       ? slot
                                       : slot - geometry.visibleColCount + 1);
        }
        repaint();
    }

    // The playhead column's slot (the mapped telemetry value the paint draws
    // and the tests assert). -1: no valid feed yet.
    [[nodiscard]] int playheadSlot() const
    {
        if (playhead.rateHz <= 0 || playhead.tempoMilliBpm <= 0)
            return -1;
        const int length = juce::jmax (1, pattern.length);
        return (int) (gc::core::seq::sixteenthIndexAt (playhead.rateHz, playhead.tempoMilliBpm,
                                                      playhead.playheadSamples)
                      % (std::int64_t) length);
    }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

    void mouseDown (const juce::MouseEvent& event) override;
    void mouseDrag (const juce::MouseEvent& event) override;
    void mouseUp (const juce::MouseEvent& event) override;
    void mouseWheelMove (const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;
    // Story 9a: the pinch gesture (JUCE synthesises it from two-finger touch on
    // Android and from a trackpad pinch on Windows).
    void mouseMagnify (const juce::MouseEvent& event, float scaleFactor) override;
    void visibilityChanged() override;

    // The note axis's scroll target's observer (the tests' pin — the ONE
    // scroll path's clamp).
    [[nodiscard]] int noteScrollYForTests() const noexcept { return noteScrollY; }

    // Story 36: the grid cell's readout marks (the three drum flags + the note
    // record count). The paint and the headless tests share this one rule.
    [[nodiscard]] CellMarks cellMarks (int row, int col) const;

    // Story 9a: the zoom/window's observed state + the ONE programmatic path
    // (the tests' pins; a shell need not call these).
    [[nodiscard]] float zoomFactor() const noexcept { return geometry.effectiveZoom(); }
    [[nodiscard]] int firstVisibleColumn() const noexcept { return geometry.firstCol; }
    [[nodiscard]] int visibleColumns() const noexcept { return geometry.visibleColCount; }
    void setZoomFactor (float newZoom);   // centre-anchored, clamped
    void panColumns (int firstColIn);     // clamped, no command

    // Story 20: the preset card's observed state and cells (the headless tests'
    // pins; the shells need none of these).
    [[nodiscard]] bool presetCardOpen() const noexcept { return presetCard != PresetCard::closed; }
    [[nodiscard]] PresetCard presetCardStage() const noexcept { return presetCard; }
    [[nodiscard]] int presetFamily() const noexcept { return (int) presetFamily_; }
    [[nodiscard]] int pendingPresetId() const noexcept { return presetPending; }
    [[nodiscard]] juce::String presetStatusText() const;
    [[nodiscard]] juce::String presetMissingRoles() const;
    // Story 20: the confirm card's summary line — the BUILT step count (roles
    // the bank actually maps), never the preset's raw stepCount.
    [[nodiscard]] juce::String presetConfirmSummaryText() const;
    [[nodiscard]] juce::Rectangle<int> presetCardBounds() const;
    [[nodiscard]] juce::Rectangle<int> presetFamilyCell (int index) const;
    [[nodiscard]] juce::Rectangle<int> presetChipCell (int index) const;
    [[nodiscard]] juce::Rectangle<int> presetBackCell() const;
    [[nodiscard]] juce::Rectangle<int> presetCloseCell() const;
    [[nodiscard]] juce::Rectangle<int> presetConfirmCell() const;
    [[nodiscard]] juce::Rectangle<int> presetCancelCell() const;

    // Story 39: the pattern-file cards' observed state and cells (the
    // headless tests' pins; the shells need none of these).
    [[nodiscard]] const juce::StringArray& patternFiles() const noexcept { return patternFileNames; }
    [[nodiscard]] juce::TextEditor& patternNameEditor() noexcept { return patternNameField; }
    [[nodiscard]] juce::String patternSaveRefusal() const { return patternSaveRefusal_; }
    [[nodiscard]] juce::String selectedPattern() const { return selectedPatternName; }
    [[nodiscard]] juce::String patternConfirmSummaryText() const;
    [[nodiscard]] juce::Rectangle<int> patternSaveRowCell() const;
    [[nodiscard]] juce::Rectangle<int> patternLoadRowCell() const;
    [[nodiscard]] juce::Rectangle<int> patternNameFieldCell() const;
    [[nodiscard]] juce::Rectangle<int> patternSaveDoneCell() const;
    [[nodiscard]] juce::Rectangle<int> patternSaveCancelCell() const;
    [[nodiscard]] juce::Rectangle<int> patternListRowCell (int index) const;
    // The shared visible-list bottom for the LOAD FILE paint and hit test.
    [[nodiscard]] int patternListLimit (bool withStatus) const;
    [[nodiscard]] juce::Rectangle<int> patternExportCell() const;
    [[nodiscard]] juce::Rectangle<int> patternImportCell() const;

    //==========================================================================
    // UI-transient state the headless tests observe (the PadGrid precedent).
    //==========================================================================
    [[nodiscard]] int getBank() const noexcept { return bank; }
    [[nodiscard]] int getSelectedRow() const noexcept { return selectedRow; }
    [[nodiscard]] int getSelectedStep() const noexcept { return selectedStep; }
    [[nodiscard]] const Geometry& sequencerGeometry() const noexcept { return geometry; }
    [[nodiscard]] Drag dragKind() const noexcept { return drag; }
    // Story 10: the record row's fed display state (the tests' feed-guard pins
    // — a feed that changes only these fields must land).
    [[nodiscard]] int getCountInBars() const noexcept { return pattern.countInBars; }
    [[nodiscard]] int getQuantiseStrength() const noexcept { return pattern.quantiseStrength; }
    [[nodiscard]] bool getNoteRepeatEnabled() const noexcept { return pattern.noteRepeatEnabled; }
    // Story 12: the note editor's observed state (the tests' pins).
    [[nodiscard]] bool rowIsMelodic() const noexcept { return rowMelodic; }
    [[nodiscard]] int selectedNote() const noexcept { return selectedNote_; }
    // Story 28.3 (Epic 1 retro A14): the visible reason of a refused note move
    // (empty when none). The shell latches it into the transport strip's
    // message slot for three seconds; a successful move or a selection/bank
    // change clears it.
    [[nodiscard]] juce::String noteMoveRefusal() const { return noteMoveRefusal_; }

private:
    // The step record for a slot in the mirror (nullptr: the slot is empty).
    [[nodiscard]] const StepCell* findStep (int bankIn, int padIn, int stepIn) const
    {
        for (const auto& step : pattern.steps)
            if (step.sameSlotAs (bankIn, padIn, stepIn))
                return &step;
        return nullptr;
    }

    // Story 36: the slot's DRUM record (note sentinel only) — note-keyed
    // records are the melodic row's notes, not the cell's drum step.
    [[nodiscard]] const StepCell* findDrumRecord (int bankIn, int padIn, int stepIn) const
    {
        const std::size_t bound = std::min<std::size_t> (pattern.steps.size(), gc::core::kMaxPatternSteps);
        for (std::size_t i = 0; i < bound; ++i)
            if (pattern.steps[i].sameSlotAs (bankIn, padIn, stepIn)
                && pattern.steps[i].note == gc::core::kNoteUnset)
                return &pattern.steps[i];
        return nullptr;
    }

    // Story 12: the NOTE-QUALIFIED record for a slot (the melodic row's
    // records; nullptr when the slot carries no record for that note).
    [[nodiscard]] const StepCell* findNoteRecord (int bankIn, int padIn, int stepIn, int noteIn) const
    {
        for (const auto& step : pattern.steps)
            if (step.sameRecordAs (bankIn, padIn, stepIn, noteIn))
                return &step;
        return nullptr;
    }

    [[nodiscard]] static juce::Font monoFont (float size)
    {
        return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), size, juce::Font::plain));
    }

    // Starts a drag gesture if the position sits on its cell; returns true
    // when armed.
    bool armDrag (Drag kind, juce::Point<float> position, int startValue);

    // Story 9a: the ONE geometry path (recompute from the raw zoom + the
    // requested first column; returns true when the layout changed).
    bool recomputeGeometry (int firstColIn);
    // Story 9a: the ONE zoom-anchoring path (pinch and setZoomFactor): keep the
    // column under `focalX` under the same x after the zoom.
    void applyZoomAt (float focalX, float newZoom);

    // Story 20: the modal chooser's one press handler and its emit.
    void handlePresetCardPress (juce::Point<int> position);
    void emitPendingPreset();
    void paintPresetCard (juce::Graphics& g) const;
    // Story 39: the chooser's stage/confirm helpers (the one place the name
    // field's visibility and bounds follow the card state).
    void setupPatternNameField();
    void setPresetCardStage (PresetCard stage);
    void openPatternSave();
    void commitPatternSave();
    void emitPatternSave (const juce::String& name);
    void emitPatternLoad (const juce::String& name);
    void paintPresetStatusBlock (juce::Graphics& g, int x, int y, int width) const;

    Listener& listener;

    // ---- UI-transient state (AD-24) ----
    int bank = 0;
    int selectedRow = 0;     // the grid row (the pad within the selected bank)
    int selectedStep = 0;    // the selected 16th slot
    Drag drag = Drag::none;
    // 2026-12-25 (F166 hands-check): a two-finger touch pinch cancels the armed
    // pointer gesture and swallows the pointer stream; the shell bridge's
    // mouseMagnify owns the zoom (see ui/MultiTouchGuard.h).
    MultiTouchGuard pinchGuard;
    juce::Point<float> dragStart;
    int dragStartValue = 0;
    int dragPreview = 0;
    int dragTargetPad = 0;
    int dragTargetStep = 0;
    // Story 21: the LEN cell's tap anchor — the last non-natural length shown,
    // so a tap toggles natural <-> that value (the one-touch way back).
    int lengthAnchor = 100;
    int dragTargetNote = gc::core::kNoteUnset;   // story 12: the note-qualified drag's record

    // Story 12: the note editor's feeds + state (AD-24 — the melodic truth
    // and the mapping base are the shells' program-mirror feeds; the selected
    // note record, the scroll and the axis are UI-transient).
    bool rowMelodic = false;
    int noteKeyBase = 0;              // the instrument's lowest mapped key
    int selectedNote_ = gc::core::kNoteUnset;   // the selected record's note (-1: a drum selection)
    juce::String noteMoveRefusal_;    // story 28.3: the refused note move's visible reason
    int noteScrollY = 0;              // the note axis's scroll offset (vertical only)
    // Story 9a: the grid's zoom/window (UI-transient; never persisted, never
    // a command, never engine state). `zoom` is the raw clamped factor feeding
    // Geometry::compute; `panWheelRemainder` accumulates fractional wheel pan.
    float zoom = 1.0f;
    float panWheelRemainder = 0.0f;

    // Story 20: the preset chooser (UI-transient) and its two shell feeds.
    PresetCard presetCard = PresetCard::closed;
    gc::core::seq::StepPresetFamily presetFamily_ = gc::core::seq::StepPresetFamily::drumAndBass;
    int presetPending = -1;
    PresetKitReport presetKit {};
    PresetResult presetResult {};
    // Story 39: the pattern-file chooser's state. The confirm card is shared
    // by the preset and the two pattern prompts (confirmKind selects the
    // wording and the emit, confirmReturnCard the CANCEL destination).
    enum class ConfirmKind : int { preset = 0, patternSaveOverwrite, patternLoad };
    ConfirmKind confirmKind = ConfirmKind::preset;
    PresetCard confirmReturnCard = PresetCard::subgenres;
    juce::StringArray patternFileNames;
    juce::String selectedPatternName;
    juce::String pendingPatternName;
    int pendingPatternSteps = 0;
    juce::String patternSaveRefusal_;
    juce::TextEditor patternNameField;

    // Story 9a: an EMPTY slot's tap commits on RELEASE, so a pinch whose first
    // finger lands on the grid never programs a step (the magnify cancels it).
    struct PendingTap
    {
        bool valid = false;
        int bank = 0;
        int row = 0;
        int step = 0;
        juce::Point<float> start;
    };
    PendingTap pendingTap {};
    // Story 30 QA: a LEN stepper commits on RELEASE (like the grid tap), so a
    // pinch or a drag starting on the cell changes nothing.
    struct PendingStepper
    {
        bool valid = false;
        int direction = 0;
        juce::Point<float> start;
    };
    PendingStepper pendingStepper {};
    std::uint32_t melodicRowsMask = 0;
    bool melodicRowsMaskValid = false;

    // ---- the flags' one homes ----
    PatternSummary pattern {};
    struct Playhead
    {
        std::int64_t playheadSamples = 0;
        int rateHz = 0;          // 0: no valid feed yet (the column hides)
        int tempoMilliBpm = 0;
        bool playing = false;
    };
    Playhead playhead {};

    Geometry geometry {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Sequencer)
};
} // namespace gc::ui

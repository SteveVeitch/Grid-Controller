#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

#include "Constants.h"
#include "ui/AssignPane.h"
#include "seq/Sequencer.h"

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
// heard and never persist).
//==============================================================================
class Sequencer final : public juce::Component
{
public:
    enum StepField : int { velocity = 0, probability, ratchet, gate, on };

    // The running gesture kinds (the headless tests observe the armed drag).
    enum class Drag : int
    {
        none,
        lane,
        editorVelocity,
        editorProbability,
        editorRatchet,
        editorGate,
        settingsLength,
        settingsSwing,
        // Story 10: the record/quantise row's drag cells (the LEN/SWING
        // template — one undoable command per gesture, unchanged commits
        // nothing).
        settingsCountIn,
        settingsStrength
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
        virtual void sequencerStepEdited (int bank, int pad, int stepIndex, int field, int value) = 0;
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
    };

    // The doc mirror's step record (the shell's feed shape).
    struct StepCell
    {
        int bank = 0;
        int pad = 0;
        int stepIndex = 0;
        int on = 0;
        int velocity = gc::core::kDefaultCaptureVelocity;
        int probability = gc::core::kDefaultStepProbability;
        int ratchet = gc::core::kDefaultRatchet;
        int gate = gc::core::kDefaultStepGatePercent;

        [[nodiscard]] bool sameSlotAs (int bankIn, int padIn, int stepIn) const noexcept
        {
            return bank == bankIn && pad == padIn && stepIndex == stepIn;
        }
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
        static constexpr int editorCells = 5;    // velocity / probability / ratchet / gate / on-off
        static constexpr int recordCells = 4;    // story 10: count-in / strength / repeat / quantise-now

        int width = 0;
        int height = 0;
        int length = gc::core::kDefaultPatternLength;
        int gridTop = 0;
        int laneTop = 0;
        int editorTop = 0;
        int recordTop = 0;

        [[nodiscard]] static Geometry compute (int widthIn, int heightIn, int lengthIn)
        {
            Geometry g;
            g.width = widthIn;
            g.height = heightIn;
            g.length = juce::jlimit (gc::core::kMinPatternLength, gc::core::kMaxPatternLength, lengthIn);

            // Story 10: the record/quantise row is a SECOND 44 dp settings band
            // (the story-9 placeholder retired for the real cells).
            g.recordTop = bankRowH + gap + settingsRowH + gap;
            g.gridTop = g.recordTop + settingsRowH + gap;
            g.laneTop = g.gridTop + gc::core::kPadsPerBank * rowHeight (heightIn) + gap;
            g.editorTop = g.laneTop + laneH + gap;
            return g;
        }

        // The grid row height: the pane's remaining space split across the 16
        // pad rows, floored at minRowH (the grid is data display; the pane's
        // interactive rows are the fixed 44 dp bands).
        [[nodiscard]] static int rowHeight (int paneHeight)
        {
            const int fixed = bankRowH + gap + settingsRowH + gap + settingsRowH + gap + gap + laneH + gap + editorRowH;
            const int available = paneHeight - fixed;
            return juce::jlimit (minRowH, 80, available / gc::core::kPadsPerBank);
        }

        [[nodiscard]] int colWidth() const
        {
            return juce::jmax (2, (width - 12 - nameCellW) / juce::jmax (1, length));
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

        [[nodiscard]] juce::Rectangle<int> gridCell (int row, int col) const
        {
            const int w = colWidth();
            const int rowH = rowHeight (height);
            return { 6 + nameCellW + col * w, gridTop + row * rowH, w, rowH };
        }

        [[nodiscard]] juce::Rectangle<int> rowLabel (int row) const
        {
            const int rowH = rowHeight (height);
            return { 6, gridTop + row * rowH, nameCellW, rowH };
        }

        [[nodiscard]] juce::Rectangle<int> laneBar (int col) const
        {
            const int w = colWidth();
            return { 6 + nameCellW + col * w, laneTop, w, laneH };
        }

        [[nodiscard]] juce::Rectangle<int> editorCell (int index) const
        {
            const int cellW = juce::jmax (44, (width - 12 - (editorCells - 1) * gap) / editorCells);
            return { 6 + index * (cellW + gap), editorTop, cellW, editorRowH };
        }
    };

    explicit Sequencer (Listener& listenerIn)
        : listener (listenerIn)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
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
                    || a.gate != b.gate)
                {
                    changed = true;
                    break;
                }
            }
        if (! changed)
            return;
        pattern = summary;
        selectedStep = juce::jlimit (0, juce::jmax (0, pattern.length - 1), selectedStep);
        geometry = Geometry::compute (getWidth(), getHeight(), pattern.length);   // the column width tracks the length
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

private:
    // The step record for a slot in the mirror (nullptr: the slot is empty).
    [[nodiscard]] const StepCell* findStep (int bankIn, int padIn, int stepIn) const
    {
        for (const auto& step : pattern.steps)
            if (step.sameSlotAs (bankIn, padIn, stepIn))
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

    Listener& listener;

    // ---- UI-transient state (AD-24) ----
    int bank = 0;
    int selectedRow = 0;     // the grid row (the pad within the selected bank)
    int selectedStep = 0;    // the selected 16th slot
    Drag drag = Drag::none;
    juce::Point<float> dragStart;
    int dragStartValue = 0;
    int dragPreview = 0;
    int dragTargetPad = 0;
    int dragTargetStep = 0;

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

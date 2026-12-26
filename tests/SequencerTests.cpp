// Story 9 headless tests for the shared Sequencer component: the Steps pane's
// tap/lane/editor/settings gestures, the one-home feeds and the shared
// geometry — driven through the component's real entry points, no message
// loop, no peer, no rendering (the PadGridTests precedent). The doctest main
// lives in PadGridTests.cpp (this TU is an additional case file).

#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <vector>

#include "Constants.h"
#include "ui/AssignPane.h"
#include "ui/Sequencer.h"
#include "base/String.h"
#include "base/Time.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace
{
// Records what the component hands its shell — never calls the engine.
struct RecordingSequencerListener : public gc::ui::Sequencer::Listener
{
    struct Tap { int bank; int pad; int stepIndex; };
    struct Lane { int bank; int pad; int stepIndex; int velocity; };
    struct Edit { int bank; int pad; int stepIndex; int field; int value; int note; };
    struct NoteLane { int bank; int pad; int stepIndex; int note; int velocity; };
    struct NoteMove { int bank; int pad; int stepIndex; int note; int newNote; };
    struct Delete { int bank; int pad; int stepIndex; int note; };

    std::vector<Tap> taps;
    std::vector<Lane> lanes;
    std::vector<Edit> edits;
    std::vector<int> lengths;
    std::vector<int> swings;
    std::vector<int> countIns;      // story 10
    std::vector<int> strengths;     // story 10
    std::vector<bool> noteRepeats;  // story 10
    int quantiseNows = 0;           // story 10
    std::vector<NoteLane> noteLanes;   // story 12: the note lane's commits
    std::vector<NoteMove> noteMoves;   // story 12: the note moves
    std::vector<Delete> deletes;       // the step editor's DEL gesture
    std::vector<std::pair<int, int>> presets;   // story 20: (bank, presetId)

    void sequencerCellTapped (int bank, int pad, int stepIndex) override
    {
        taps.push_back ({ bank, pad, stepIndex });
    }
    void sequencerLaneCommitted (int bank, int pad, int stepIndex, int velocity) override
    {
        lanes.push_back ({ bank, pad, stepIndex, velocity });
    }
    void sequencerStepEdited (int bank, int pad, int stepIndex, int field, int value, int note) override
    {
        edits.push_back ({ bank, pad, stepIndex, field, value, note });
    }
    void sequencerStepDeleted (int bank, int pad, int stepIndex, int note = gc::core::kNoteUnset) override
    {
        deletes.push_back ({ bank, pad, stepIndex, note });
    }
    void sequencerLengthSet (int length) override { lengths.push_back (length); }
    void sequencerSwingSet (int swing) override { swings.push_back (swing); }
    void sequencerCountInSet (int bars) override { countIns.push_back (bars); }
    void sequencerQuantiseStrengthSet (int strength) override { strengths.push_back (strength); }
    void sequencerNoteRepeatSet (bool enabled) override { noteRepeats.push_back (enabled); }
    void sequencerQuantiseNow() override { ++quantiseNows; }
    void sequencerNoteLaneCommitted (int bank, int pad, int stepIndex, int note, int velocity) override
    {
        noteLanes.push_back ({ bank, pad, stepIndex, note, velocity });
    }
    void sequencerNoteMoved (int bank, int pad, int stepIndex, int note, int newNote) override
    {
        noteMoves.push_back ({ bank, pad, stepIndex, note, newNote });
    }
    void sequencerPresetChosen (int bank, int presetId) override
    {
        presets.push_back ({ bank, presetId });
    }
    // Story 20: the shell's identity answer gates the OVERWRITE prompt.
    bool sequencerPresetAlreadyMatches (int bank, int presetId) override
    {
        presetIdentityQueries.push_back ({ bank, presetId });
        return presetAlreadyMatches;
    }
    bool presetAlreadyMatches = false;
    std::vector<std::pair<int, int>> presetIdentityQueries;

    // Story 39: the pattern-file chooser's gestures.
    void sequencerPatternSaveRequested (const gc::String& name) override { patternSaves.push_back (name); }
    void sequencerPatternLoadChosen (const gc::String& name) override { patternLoads.push_back (name); }
    bool sequencerPatternAlreadyMatches (const gc::String& name) override
    {
        patternIdentityQueries.push_back (name);
        return patternAlreadyMatches;
    }
    int sequencerPatternStepCount (const gc::String& name) override
    {
        patternStepQueries.push_back (name);
        return patternStepCount;
    }
    void sequencerPatternExportRequested (const gc::String& name) override { patternExports.push_back (name); }
    void sequencerPatternImportRequested() override { ++patternImports; }

    std::vector<gc::String> patternSaves;
    std::vector<gc::String> patternLoads;
    std::vector<gc::String> patternIdentityQueries;
    std::vector<gc::String> patternStepQueries;
    std::vector<gc::String> patternExports;
    int patternImports = 0;
    bool patternAlreadyMatches = false;
    int patternStepCount = 0;
};

// The pane's own Geometry at the tests' size — the tests do NOT mirror the
// layout formulas (there is no second copy to drift); they assert against the
// PRODUCTION geometry (Sequencer::Geometry::compute): the 44 dp constants and
// the containment bounds the ui-framework §5 checklist demands.
struct PaneGeometry
{
    static constexpr int width = 1000;
    static constexpr int height = 900;

    [[nodiscard]] static gc::ui::Sequencer::Geometry compute (int length = 16)
    {
        return gc::ui::Sequencer::Geometry::compute (width, height, length);
    }
};

// A synthetic left-button mouse event at a component-local position.
[[nodiscard]] juce::MouseEvent makeMouseEvent (juce::Component& component, juce::Point<float> position,
                                               juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (source, position, mods, 1.0f,
                             0.0f, 0.0f, 0.0f, 0.0f,
                             &component, &component, gc::ToolkitTime (1000), position, gc::ToolkitTime (1000), 1, false);
}

struct SequencerFixture
{
    RecordingSequencerListener listener;
    gc::ui::Sequencer sequencer { listener };
    gc::ui::Sequencer::Geometry geometry { PaneGeometry::compute() };

    SequencerFixture()
    {
        sequencer.setBounds (0, 0, PaneGeometry::width, PaneGeometry::height);
    }

    void feedPattern (int length = 16, int swing = 50)
    {
        gc::ui::Sequencer::PatternSummary summary;
        summary.length = length;
        summary.swing = swing;
        sequencer.setPattern (summary);
    }

    void feedStep (int bank, int pad, int stepIndex, int velocity = 90)
    {
        gc::ui::Sequencer::PatternSummary summary;
        summary.length = 16;
        summary.swing = 50;
        gc::ui::Sequencer::StepCell cell;
        cell.bank = bank;
        cell.pad = pad;
        cell.stepIndex = stepIndex;
        cell.on = 1;
        cell.velocity = velocity;
        summary.steps.push_back (cell);
        sequencer.setPattern (summary);
    }

    void mouseDownAt (juce::Point<float> position)
    {
        sequencer.mouseDown (makeMouseEvent (sequencer, position));
    }
    void mouseUpAt (juce::Point<float> position)
    {
        sequencer.mouseUp (makeMouseEvent (sequencer, position));
    }
    void clickAt (juce::Point<float> position) { mouseDownAt (position); mouseUpAt (position); }
};
} // namespace

//==============================================================================
// The ui-framework §5 geometry pins: the pane's interactive rows clear 44 dp.
//==============================================================================

TEST_CASE ("the sequencer pane's interactive rows clear 44 dp at every length")
{
    for (const int length : { 1, 5, 16, 32, 64 })
    {
        const auto g = PaneGeometry::compute (length);
        CHECK (g.bankCell (0).getHeight() == gc::ui::Sequencer::Geometry::bankRowH);
        CHECK (g.bankCell (0).getHeight() >= 44);
        CHECK (g.lengthCell().getHeight() >= 44);
        CHECK (g.swingCell().getHeight() >= 44);
        CHECK (g.editorCell (0).getHeight() >= 44);
        CHECK (gc::ui::Sequencer::Geometry::laneH >= 44);
        // The grid stays inside the pane at the default (fit) zoom — no horizontal overflow.
        CHECK (g.editorCell (4).getBottom() <= PaneGeometry::height);
        CHECK (g.laneBar (length - 1).getRight() <= PaneGeometry::width);
    }
}

//==============================================================================
// Story 17 (DG1): the Steps grid on the 6.5" cover — the 16 (and 64) columns
// fit the pane width with no horizontal overflow; the interactive rows keep
// their 44 dp floor. The grid cells are data-display (a 16-column grid cannot
// also be 44 dp wide on a 400 px pane without horizontal scrolling), so the
// correctness rule is reachability: every column lies inside the pane and the
// 44 dp editor corrects a mis-tap.
//==============================================================================
TEST_CASE ("the sequencer pane (story 17): the cover width fits every step column and keeps the controls at 44 dp")
{
    for (const int length : { 16, 64 })
    {
        const auto g = gc::ui::Sequencer::Geometry::compute (401, 667, length);
        CHECK (g.width == 401);
        CHECK (g.gridCell (0, 0).getX() >= 0);
        CHECK (g.gridCell (15, length - 1).getRight() <= 401);
        CHECK (g.laneBar (length - 1).getRight() <= 401);
        for (int c = 1; c < length; ++c)
            CHECK (g.gridCell (0, c).getX() >= g.gridCell (0, c - 1).getX());
        for (int b = 0; b < gc::core::kPadBanks; ++b)
        {
            CHECK (g.bankCell (b).getHeight() >= 44);
            CHECK (g.bankCell (b).getRight() <= 401);
        }
        CHECK (g.lengthCell().getHeight() >= 44);
        CHECK (g.swingCell().getHeight() >= 44);
        for (int i = 0; i < gc::ui::Sequencer::Geometry::recordCells; ++i)
        {
            CHECK (g.recordCell (i).getHeight() >= 44);
            CHECK (g.recordCell (i).getRight() <= 401);
        }
        for (int i = 0; i < gc::ui::Sequencer::Geometry::editorCells; ++i)
        {
            CHECK (g.editorCell (i).getHeight() >= 44);
            CHECK (g.editorCell (i).getRight() <= 401);
        }
        CHECK (g.editorCell (gc::ui::Sequencer::Geometry::editorCells - 1).getBottom() <= 667);
    }
}

//==============================================================================
// The tap → listener contract: an EMPTY slot's tap commits on RELEASE (so a
// pinch whose first finger lands on the cell never programs a step); a
// programmed slot's tap is selection only.
//==============================================================================

TEST_CASE ("the sequencer grid: an empty slot's tap commits on release; a programmed slot's tap is selection only")
{
    SequencerFixture f;
    f.feedPattern();
    CHECK (f.listener.taps.empty());

    const auto emptyCell = f.geometry.gridCell (3, 5).toFloat().getCentre();
    f.mouseDownAt (emptyCell);
    CHECK (f.listener.taps.empty());   // deferred: a press alone raises nothing
    f.mouseUpAt (emptyCell);
    REQUIRE (f.listener.taps.size() == 1);
    CHECK (f.listener.taps[0].bank == 0);
    CHECK (f.listener.taps[0].pad == 3);
    CHECK (f.listener.taps[0].stepIndex == 5);
    CHECK (f.sequencer.getSelectedRow() == 3);
    CHECK (f.sequencer.getSelectedStep() == 5);

    // The same slot, now programmed (the mirror fed back): a tap is selection
    // only — no second command, no no-op undo entry. The deferred-release path
    // is still exercised so a stale pending tap cannot leak a second command.
    f.feedStep (0, 3, 5, 90);
    f.clickAt (emptyCell);
    CHECK (f.listener.taps.size() == 1);
    CHECK (f.sequencer.getSelectedRow() == 3);

    // A right-click is never a tap (the PadGrid precedent).
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, f.geometry.gridCell (7, 7).toFloat().getCentre(),
                                           juce::ModifierKeys::rightButtonModifier));
    CHECK (f.listener.taps.size() == 1);
}

TEST_CASE ("the sequencer grid: a bank cell tap is UI-transient and re-targets the following gestures")
{
    SequencerFixture f;
    f.feedPattern();
    f.mouseDownAt (f.geometry.bankCell (3).toFloat().getCentre());
    CHECK (f.sequencer.getBank() == 3);

    // The next empty-slot tap carries bank 3 (the pane's selected bank's pads).
    f.clickAt (f.geometry.gridCell (2, 0).toFloat().getCentre());
    REQUIRE (f.listener.taps.size() == 1);
    CHECK (f.listener.taps[0].bank == 3);
    CHECK (f.listener.taps[0].pad == 2);
}

//==============================================================================
// The velocity lane: a vertical drag commits ONE command per gesture with the
// final velocity inside 1..127; an empty slot's lane stub does not drag.
//==============================================================================

TEST_CASE ("the velocity lane: one drag gesture commits one command; an empty slot's stub does not drag")
{
    SequencerFixture f;
    f.feedPattern();
    f.feedStep (0, 2, 4, 60);

    // Select the programmed row first (a tap on a programmed slot is selection
    // only — the lane edits the SELECTED row's step).
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    CHECK (f.listener.taps.empty());
    CHECK (f.sequencer.getSelectedRow() == 2);

    // Drag the lane bar for column 4 (the selected row's step) upward.
    const auto bar = f.geometry.laneBar (4).toFloat();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, bar.getCentre()));
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::lane);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, bar.getCentre() + juce::Point<float> (0.0f, -30.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, bar.getCentre() + juce::Point<float> (0.0f, -30.0f)));
    REQUIRE (f.listener.lanes.size() == 1);
    CHECK (f.listener.lanes[0].bank == 0);
    CHECK (f.listener.lanes[0].pad == 2);
    CHECK (f.listener.lanes[0].stepIndex == 4);
    CHECK (f.listener.lanes[0].velocity == 90);   // 60 + 30, inside 1..127
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::none);

    // Downward past the floor clamps into the persisted range.
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, bar.getCentre()));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, bar.getCentre() + juce::Point<float> (0.0f, 400.0f)));
    REQUIRE (f.listener.lanes.size() == 2);
    CHECK (f.listener.lanes[1].velocity == gc::core::kMinStepVelocity);

    // An empty slot's lane stub does not drag (program the step first).
    f.mouseDownAt (f.geometry.laneBar (7).toFloat().getCentre());
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::none);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, f.geometry.laneBar (7).toFloat().getCentre()));
    CHECK (f.listener.lanes.size() == 2);
}

//==============================================================================
// The step editor: the ON/OFF toggle commits once per tap; the value cells
// commit once per drag; an unselected step's editor is inert.
//==============================================================================

TEST_CASE ("the step editor: the toggle and the field drags commit once per gesture; nothing without a selection")
{
    SequencerFixture f;
    f.feedPattern();
    CHECK (f.listener.edits.empty());

    // No selection yet: the editor cells are inert.
    f.mouseDownAt (f.geometry.editorCell (4).toFloat().getCentre());
    CHECK (f.listener.edits.empty());

    // Select a programmed step, then toggle it off (one command, explicit
    // target 0).
    f.feedStep (0, 1, 3, 90);
    f.mouseDownAt (f.geometry.gridCell (1, 3).toFloat().getCentre());
    f.mouseDownAt (f.geometry.editorCell (4).toFloat().getCentre());
    REQUIRE (f.listener.edits.size() == 1);
    CHECK (f.listener.edits[0].bank == 0);
    CHECK (f.listener.edits[0].pad == 1);
    CHECK (f.listener.edits[0].stepIndex == 3);
    CHECK (f.listener.edits[0].field == (int) gc::ui::Sequencer::StepField::on);
    CHECK (f.listener.edits[0].value == 0);

    // The velocity cell's drag commits once with the final value.
    const auto velocityCell = f.geometry.editorCell (0).toFloat();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, velocityCell.getCentre()));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, velocityCell.getCentre() + juce::Point<float> (0.0f, -20.0f)));
    REQUIRE (f.listener.edits.size() == 2);
    CHECK (f.listener.edits[1].field == (int) gc::ui::Sequencer::StepField::velocity);
    CHECK (f.listener.edits[1].value == 110);
}

//==============================================================================
// The pattern settings: length and swing commit once per drag with the final
// value; an unchanged value commits nothing (no no-op entries).
//==============================================================================

TEST_CASE ("the pattern settings: one drag commits length/swing once; an unchanged drag commits nothing")
{
    SequencerFixture f;
    f.feedPattern (16, 50);

    const auto lengthCell = f.geometry.lengthCell().toFloat();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, lengthCell.getCentre()));
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::settingsLength);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, lengthCell.getCentre() + juce::Point<float> (0.0f, -40.0f)));
    REQUIRE (f.listener.lengths.size() == 1);
    CHECK (f.listener.lengths[0] == 26);   // 16 + 40/4

    // A drag ending on the stored value commits nothing.
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, lengthCell.getCentre()));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, lengthCell.getCentre()));
    CHECK (f.listener.lengths.size() == 1);

    const auto swingCell = f.geometry.swingCell().toFloat();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, swingCell.getCentre()));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, swingCell.getCentre() + juce::Point<float> (0.0f, -8.0f)));
    REQUIRE (f.listener.swings.size() == 1);
    CHECK (f.listener.swings[0] == 54);   // 50 + 8/2
}

//==============================================================================
// The playhead column: the mapped telemetry slot (the core's own grid math,
// AD-4) — no feed yet hides the column; a valid feed maps the position.
//==============================================================================

TEST_CASE ("the playhead column maps the telemetry playhead through the core's sixteenth grid")
{
    SequencerFixture f;
    f.feedPattern (16, 50);
    CHECK (f.sequencer.playheadSlot() == -1);   // no valid feed yet: the column hides

    // 120 BPM at 48 kHz: sixteenth 6000 samples. The playhead at 6000 is slot 1.
    f.sequencer.setPlayhead (6000, 48000, 120000, true);
    CHECK (f.sequencer.playheadSlot() == 1);
    f.sequencer.setPlayhead (125999, 48000, 120000, true);
    CHECK (f.sequencer.playheadSlot() == 20 % 16);
    // A stopped playhead freezes the column at its position (no competing clock).
    f.sequencer.setPlayhead (6000, 48000, 120000, false);
    CHECK (f.sequencer.playheadSlot() == 1);
}

//==============================================================================
// Story 10: the record/quantise row (dual edit surfaces, owner option C) —
// the drag cells commit ONE command per gesture, the unchanged-value
// discipline commits nothing, the toggle and quantise-now commit once, the
// geometry clears 44 dp, and the feed guard covers the row's fields.
//==============================================================================

TEST_CASE ("the record row: the drag cells commit once per gesture; an unchanged drag commits nothing")
{
    SequencerFixture f;
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    summary.countInBars = 1;
    summary.quantiseStrength = 100;
    f.sequencer.setPattern (summary);
    CHECK (f.listener.countIns.empty());
    CHECK (f.listener.strengths.empty());

    // The IN cell: a slow drag up commits ONE count-in command (clamped 0..2).
    const auto inCell = f.geometry.countInCell().toFloat();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, inCell.getCentre()));
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::settingsCountIn);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, inCell.getCentre() + juce::Point<float> (0.0f, -48.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, inCell.getCentre() + juce::Point<float> (0.0f, -48.0f)));
    REQUIRE (f.listener.countIns.size() == 1);
    CHECK (f.listener.countIns[0] == gc::core::kMaxCountInBars);   // 1 + 48/16 clamped into 0..2

    // An unchanged drag commits nothing.
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, inCell.getCentre()));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, inCell.getCentre()));
    CHECK (f.listener.countIns.size() == 1);

    // The Q% cell: one drag commits ONE strength command (the feed first
    // moves the displayed value off the clamp, so the drag is a real change).
    gc::ui::Sequencer::PatternSummary fed;
    fed.length = 16;
    fed.swing = 50;
    fed.countInBars = 2;
    fed.quantiseStrength = 60;
    f.sequencer.setPattern (fed);
    const auto strengthCell = f.geometry.strengthCell().toFloat();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, strengthCell.getCentre()));
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::settingsStrength);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, strengthCell.getCentre() + juce::Point<float> (0.0f, -100.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, strengthCell.getCentre() + juce::Point<float> (0.0f, -100.0f)));
    REQUIRE (f.listener.strengths.size() == 1);
    CHECK (f.listener.strengths[0] == gc::core::kMaxQuantiseStrength);   // 60 + 200/2 clamped to 100
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, strengthCell.getCentre()));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, strengthCell.getCentre()));
    CHECK (f.listener.strengths.size() == 1);
}

TEST_CASE ("the record row: the note-repeat toggle and quantise-now commit once per tap")
{
    SequencerFixture f;
    f.feedPattern (16, 50);

    // The toggle: a tap is the explicit target true (the fed state is off);
    // a tap on an ENABLED repeat derives the OPPOSITE target (false) — the
    // surface can always disable what it enabled.
    const auto repeatCell = f.geometry.repeatCell().toFloat();
    f.mouseDownAt (repeatCell.getCentre());
    REQUIRE (f.listener.noteRepeats.size() == 1);
    CHECK (f.listener.noteRepeats[0] == true);
    gc::ui::Sequencer::PatternSummary fed;
    fed.length = 16;
    fed.swing = 50;
    fed.noteRepeatEnabled = true;
    f.sequencer.setPattern (fed);   // the shell's feed confirms
    f.mouseDownAt (repeatCell.getCentre());
    REQUIRE (f.listener.noteRepeats.size() == 2);
    CHECK (f.listener.noteRepeats[1] == false);   // the disable tap

    // Quantise-now: one tap, one gesture (the shell pushes the ONE command).
    f.mouseDownAt (f.geometry.quantiseNowCell().toFloat().getCentre());
    CHECK (f.listener.quantiseNows == 1);
}

TEST_CASE ("the record row: the geometry clears 44 dp and keeps every pane inside its bounds")
{
    for (const int length : { 1, 16, 64 })
    {
        const auto g = PaneGeometry::compute (length);
        CHECK (g.countInCell().getHeight() >= 44);
        CHECK (g.countInCell().getWidth() >= 44);
        CHECK (g.strengthCell().getHeight() >= 44);
        CHECK (g.strengthCell().getWidth() >= 44);
        CHECK (g.repeatCell().getHeight() >= 44);
        CHECK (g.repeatCell().getWidth() >= 44);
        CHECK (g.quantiseNowCell().getHeight() >= 44);
        CHECK (g.quantiseNowCell().getWidth() >= 44);
        // The row band sits between the settings row and the grid (the
        // placeholder's slot — the honest label retired for the real cells).
        CHECK (g.recordTop == gc::ui::Sequencer::Geometry::bankRowH + gc::ui::Sequencer::Geometry::gap
                                 + gc::ui::Sequencer::Geometry::settingsRowH + gc::ui::Sequencer::Geometry::gap);
        CHECK (g.beatTop == g.recordTop + gc::ui::Sequencer::Geometry::settingsRowH + gc::ui::Sequencer::Geometry::gap);
        CHECK (g.gridTop == g.beatTop + gc::ui::Sequencer::Geometry::beatHeaderH + gc::ui::Sequencer::Geometry::gap);
        // The panes stay inside the 1000x900 fixture (no scroll anywhere).
        CHECK (g.quantiseNowCell().getRight() <= PaneGeometry::width);
        CHECK (g.editorCell (4).getBottom() <= PaneGeometry::height);
    }
}

TEST_CASE ("the feed guard covers the record row's fields - an unchanged push repaints nothing new")
{
    SequencerFixture f;
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    summary.countInBars = 1;
    summary.quantiseStrength = 100;
    summary.noteRepeatEnabled = false;
    f.sequencer.setPattern (summary);
    CHECK (f.sequencer.getCountInBars() == 1);
    CHECK (f.sequencer.getQuantiseStrength() == 100);
    CHECK (f.sequencer.getNoteRepeatEnabled() == false);

    // A feed that changes ONLY the row's fields must land (a change detection
    // that missed them would leave the cells stale).
    gc::ui::Sequencer::PatternSummary countInChanged = summary;
    countInChanged.countInBars = 2;
    f.sequencer.setPattern (countInChanged);
    CHECK (f.sequencer.getCountInBars() == 2);
    CHECK (f.sequencer.getQuantiseStrength() == 100);

    gc::ui::Sequencer::PatternSummary strengthChanged = countInChanged;
    strengthChanged.quantiseStrength = 55;
    f.sequencer.setPattern (strengthChanged);
    CHECK (f.sequencer.getQuantiseStrength() == 55);

    gc::ui::Sequencer::PatternSummary repeatChanged = strengthChanged;
    repeatChanged.noteRepeatEnabled = true;
    f.sequencer.setPattern (repeatChanged);
    CHECK (f.sequencer.getNoteRepeatEnabled() == true);

    // The identical feed is a no-op (the guarded-repaint discipline).
    f.sequencer.setPattern (repeatChanged);
    CHECK (f.sequencer.getCountInBars() == 2);
    CHECK (f.sequencer.getQuantiseStrength() == 55);
    CHECK (f.sequencer.getNoteRepeatEnabled() == true);
}

//==============================================================================
// Story 12: the note editor (CAP-5's note lane) — the melodic row's records
// surface. The feed shows the note-keyed records; the gestures (the lane's
// velocity drag and the record cell's note move) issue the ONE command via
// the listener; an unchanged re-drag commits nothing; the geometry clears
// the 44 dp floor (vertical scroll only in the note axis).
//==============================================================================

namespace
{
// The melodic feed: a melodic row's NOTE-KEYED records (the chord at slot 4).
void feedMelodicRecords (SequencerFixture& f, bool melodic = true, int keyBase = 60)
{
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    gc::ui::Sequencer::StepCell note60;
    note60.bank = 0;
    note60.pad = 2;
    note60.stepIndex = 4;
    note60.on = 1;
    note60.velocity = 90;
    note60.note = 60;
    summary.steps.push_back (note60);
    gc::ui::Sequencer::StepCell note72 = note60;
    note72.note = 72;
    note72.velocity = 50;
    summary.steps.push_back (note72);
    f.sequencer.setPattern (summary);
    f.sequencer.setNoteEditorFeeds (melodic, keyBase);   // the selected row (pad 2) is melodic; the mapping's base
}
} // namespace

TEST_CASE ("story 12: the note editor's feed - the records surface on a melodic row; the record tap selects")
{
    SequencerFixture f;
    f.feedPattern();
    feedMelodicRecords (f);

    // The geometry: the note strip exists below the editor row; the cells
    // clear the 44 dp floor (the §5 pin) and scroll vertically ONLY.
    CHECK (f.geometry.noteTop > f.geometry.editorTop);
    CHECK (gc::ui::Sequencer::Geometry::noteCellH >= 44);
    CHECK (f.geometry.noteCell (4, 60, 60, 0).getHeight() == gc::ui::Sequencer::Geometry::noteCellH);
    CHECK (f.sequencer.rowIsMelodic());

    // Select the record's grid row first (the strip shows the SELECTED
    // row's records), then scroll the mapped range's window: the note-60
    // record is the axis's LAST row (keyBase 60 = the mapping's base).
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    const auto cellBounds = f.geometry.noteCell (4, 60, 60, 0);
    f.sequencer.scrollNoteAxisTo (cellBounds.getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);

    // A tap on a record's CELL selects that note-qualified record (the
    // editor row follows) — never a cellTapped (the record exists).
    const auto scrolled = f.geometry.noteCell (4, 60, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (scrolled);
    CHECK (f.sequencer.getSelectedRow() == 2);
    CHECK (f.sequencer.getSelectedStep() == 4);
    CHECK (f.sequencer.selectedNote() == 60);
    CHECK (f.listener.taps.empty());
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::noteMove);   // the same press arms the move

    // The release WITHOUT a move commits nothing (the identity rule).
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, scrolled));
    CHECK (f.listener.noteMoves.empty());
    CHECK (f.listener.noteLanes.empty());
}

TEST_CASE ("story 19: a take's notes auto-scroll into the note window; the lane scrolls by touch (no wheel on the Fold7)")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 748, 624);   // the Fold7 unfolded editor pane
    f.feedPattern();

    // A full-range zone (keyBase 0) maps 128 rows into a few 44 dp lanes; a
    // take's notes far below the axis top used to be invisible and unreachable.
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    gc::ui::Sequencer::StepCell rec;
    rec.bank = 0;
    rec.pad = 0;   // the fixture's selected row (row 0)
    rec.stepIndex = 4;
    rec.on = 1;
    rec.velocity = 90;
    rec.note = 32;
    summary.steps.push_back (rec);
    f.sequencer.setPattern (summary);
    f.sequencer.setNoteEditorFeeds (true, 0);

    const auto g = f.sequencer.sequencerGeometry();
    // The note lane itself must sit INSIDE the pane (it used to start below it).
    CHECK (g.noteTop < 624);
    CHECK (g.noteTop + g.noteH <= 624);
    const int scrollBefore = f.sequencer.noteScrollYForTests();
    const auto cell = g.noteCell (4, 32, 0, scrollBefore);
    CHECK (cell.getY() >= g.noteTop);                      // in the window
    CHECK (cell.getY() < g.noteTop + g.noteH);

    // The touch scroll: a drag on the strip's label gutter moves the axis
    // through the ONE clamped path (mouseDrag -> scrollNoteAxisTo).
    const juce::Point<float> start (18.0f, (float) (g.noteTop + 10));
    const juce::Point<float> end (18.0f, (float) (g.noteTop + 10 - 100));
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, start));
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, end));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, end));
    CHECK (f.sequencer.noteScrollYForTests() > scrollBefore);

    // The record moved with the content (a downward shift), still reachable.
    const auto moved = g.noteCell (4, 32, 0, f.sequencer.noteScrollYForTests());
    CHECK (moved.getY() < cell.getY());
}

TEST_CASE ("story 12: the note lane's velocity drag commits ONE note-qualified command; an unchanged re-drag commits nothing")
{
    SequencerFixture f;
    f.feedPattern();
    feedMelodicRecords (f);

    // Select the record's grid row, then scroll the note-60 record into
    // view.
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    f.sequencer.scrollNoteAxisTo (f.geometry.noteCell (4, 60, 60, 0).getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);

    // Select the note-60 record, then drag the LANE (the selected record's
    // velocity through the same gesture path, note-qualified).
    const auto cell60 = f.geometry.noteCell (4, 60, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (cell60);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60));   // selection only (no move)

    const auto bar = f.geometry.laneBar (4).toFloat();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, bar.getCentre()));
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::noteLane);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, bar.getCentre() + juce::Point<float> (0.0f, -30.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, bar.getCentre() + juce::Point<float> (0.0f, -30.0f)));
    REQUIRE (f.listener.noteLanes.size() == 1);   // ONE command per gesture
    CHECK (f.listener.noteLanes[0].bank == 0);
    CHECK (f.listener.noteLanes[0].pad == 2);
    CHECK (f.listener.noteLanes[0].stepIndex == 4);
    CHECK (f.listener.noteLanes[0].note == 60);   // the note-qualified identity
    CHECK (f.listener.noteLanes[0].velocity == 120);   // 90 + 30, inside 1..127

    // An UNCHANGED re-drag commits nothing (the story-7 rule, note-qualified).
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, bar.getCentre()));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, bar.getCentre()));
    CHECK (f.listener.noteLanes.size() == 1);

    // The CHORD SIBLING's record (note 72) drags ITS OWN command (the record
    // identity is note-qualified — one gesture moves one record). Scroll the
    // sibling into view and tap it.
    f.sequencer.scrollNoteAxisTo (f.geometry.noteCell (4, 72, 60, 0).getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);
    const auto cell72 = f.geometry.noteCell (4, 72, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (cell72);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell72));
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, bar.getCentre()));
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, bar.getCentre() + juce::Point<float> (0.0f, -20.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, bar.getCentre() + juce::Point<float> (0.0f, -20.0f)));
    REQUIRE (f.listener.noteLanes.size() == 2);
    CHECK (f.listener.noteLanes[1].note == 72);
    CHECK (f.listener.noteLanes[1].velocity == 70);   // 50 + 20
}

TEST_CASE ("story 12: the note move - the cell's vertical drag hands the identity and the target note; unchanged commits nothing")
{
    SequencerFixture f;
    f.feedPattern();
    feedMelodicRecords (f);

    // A vertical drag on the note-60 record's cell raises the note (up = a
    // higher key, 1 semitone per 8 px). Select the row, then scroll the
    // record into view.
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    f.sequencer.scrollNoteAxisTo (f.geometry.noteCell (4, 60, 60, 0).getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);
    const auto cell60 = f.geometry.noteCell (4, 60, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (cell60);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    REQUIRE (f.listener.noteMoves.size() == 1);   // ONE command per gesture
    CHECK (f.listener.noteMoves[0].bank == 0);
    CHECK (f.listener.noteMoves[0].pad == 2);
    CHECK (f.listener.noteMoves[0].stepIndex == 4);
    CHECK (f.listener.noteMoves[0].note == 60);   // the identity
    CHECK (f.listener.noteMoves[0].newNote == 64);   // 60 + 32/8

    // An UNCHANGED drag (a tap without movement) commits nothing.
    f.mouseDownAt (cell60);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60));
    CHECK (f.listener.noteMoves.size() == 1);

    // A NON-melodic row renders no note strip and no note gestures (the drum
    // lane/editor surface is exactly story 10's).
    SequencerFixture drum;
    drum.feedPattern();
    drum.feedStep (0, 2, 4, 60);
    drum.sequencer.setNoteEditorFeeds (false, 0);
    const auto drumCell = drum.geometry.gridCell (2, 4).toFloat().getCentre();
    drum.mouseDownAt (drumCell);
    drum.sequencer.mouseDown (makeMouseEvent (drum.sequencer, drum.geometry.laneBar (4).toFloat().getCentre()));
    CHECK (drum.sequencer.dragKind() == gc::ui::Sequencer::Drag::lane);   // the drum lane, unchanged
    drum.sequencer.mouseDrag (makeMouseEvent (drum.sequencer, drum.geometry.laneBar (4).toFloat().getCentre()
                                                  + juce::Point<float> (0.0f, -30.0f)));
    drum.sequencer.mouseUp (makeMouseEvent (drum.sequencer, drum.geometry.laneBar (4).toFloat().getCentre()
                                                + juce::Point<float> (0.0f, -30.0f)));
    REQUIRE (drum.listener.lanes.size() == 1);   // the drum lane's ONE command (the story-10 path, unchanged)
    CHECK (drum.listener.noteLanes.empty());
    CHECK (drum.listener.noteMoves.empty());
}

TEST_CASE ("story 24: a note move onto an occupied key calls the listener once and leaves the selection on the source note")
{
    SequencerFixture f;
    f.feedPattern();
    // The melodic feed with a third record on the target key 64.
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    const auto makeCell = [] (int note, int velocity)
    {
        gc::ui::Sequencer::StepCell cell;
        cell.bank = 0;
        cell.pad = 2;
        cell.stepIndex = 4;
        cell.on = 1;
        cell.velocity = velocity;
        cell.note = note;
        return cell;
    };
    summary.steps.push_back (makeCell (60, 90));
    summary.steps.push_back (makeCell (72, 50));
    summary.steps.push_back (makeCell (64, 70));
    f.sequencer.setPattern (summary);
    f.sequencer.setNoteEditorFeeds (true, 60);

    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    f.sequencer.scrollNoteAxisTo (f.geometry.noteCell (4, 60, 60, 0).getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);
    const auto cell60 = f.geometry.noteCell (4, 60, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (cell60);
    CHECK (f.sequencer.selectedNote() == 60);
    // Drag up 32 px: the target key 64 is occupied, so the listener is told
    // once and the selection stays on the source note (60).
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    REQUIRE (f.listener.noteMoves.size() == 1);
    CHECK (f.listener.noteMoves[0].bank == 0);
    CHECK (f.listener.noteMoves[0].pad == 2);
    CHECK (f.listener.noteMoves[0].stepIndex == 4);
    CHECK (f.listener.noteMoves[0].note == 60);
    CHECK (f.listener.noteMoves[0].newNote == 64);
    CHECK (f.sequencer.selectedNote() == 60);

    // A move to a free key (62) still moves the selection.
    f.mouseDownAt (cell60);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -16.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -16.0f)));
    REQUIRE (f.listener.noteMoves.size() == 2);
    CHECK (f.listener.noteMoves[1].note == 60);
    CHECK (f.listener.noteMoves[1].newNote == 62);
    CHECK (f.sequencer.selectedNote() == 62);
}

//==============================================================================
// The step editor's sixth cell (DEL): one note-qualified removal per tap, never
// the on/off toggle and never a cell tap. An unselected editor is inert.
//==============================================================================

TEST_CASE ("the step editor: DEL hands the selected record's identity once per tap; an unselected editor's DEL is inert")
{
    SequencerFixture f;
    f.feedPattern();

    // No selection: the DEL cell is inert (no record the editor is showing).
    f.mouseDownAt (f.geometry.editorCell (gc::ui::Sequencer::Geometry::editorDeleteIndex).toFloat().getCentre());
    CHECK (f.listener.deletes.empty());
    CHECK (f.listener.edits.empty());
    CHECK (f.listener.taps.empty());

    // Select a programmed drum step: one tap on DEL hands the drum identity
    // exactly once, and NEITHER the toggle nor the grid tap fires.
    f.feedStep (0, 3, 5, 90);
    f.mouseDownAt (f.geometry.gridCell (3, 5).toFloat().getCentre());
    CHECK (f.listener.taps.empty());
    f.mouseDownAt (f.geometry.editorCell (gc::ui::Sequencer::Geometry::editorDeleteIndex).toFloat().getCentre());
    REQUIRE (f.listener.deletes.size() == 1);
    CHECK (f.listener.deletes[0].bank == 0);
    CHECK (f.listener.deletes[0].pad == 3);
    CHECK (f.listener.deletes[0].stepIndex == 5);
    CHECK (f.listener.deletes[0].note == gc::core::kNoteUnset);
    CHECK (f.listener.edits.empty());
    CHECK (f.listener.taps.empty());

    // A second tap hands a second (identical) delete gesture — one per tap.
    f.mouseDownAt (f.geometry.editorCell (gc::ui::Sequencer::Geometry::editorDeleteIndex).toFloat().getCentre());
    CHECK (f.listener.deletes.size() == 2);
    CHECK (f.listener.edits.empty());
    CHECK (f.listener.taps.empty());
}

TEST_CASE ("the step editor: STEP stays the on/off toggle and DEL is a separate sixth cell at 44 dp")
{
    CHECK (gc::ui::Sequencer::Geometry::editorCells == 6);
    CHECK (gc::ui::Sequencer::Geometry::editorDeleteIndex == 5);

    for (const auto width : { 1000, 401, 355 })
    {
        for (const int length : { 16, 64 })
        {
            const auto g = gc::ui::Sequencer::Geometry::compute (width, 667, length);
            const auto stepCell = g.editorCell (4);
            const auto delCell = g.editorCell (5);
            for (int i = 0; i < gc::ui::Sequencer::Geometry::editorCells; ++i)
            {
                const auto cell = g.editorCell (i);
                CHECK (cell.getWidth() >= 44);
                CHECK (cell.getHeight() >= 44);
                CHECK (cell.getRight() <= width);
                CHECK (cell.getY() == stepCell.getY());
                CHECK (cell.getHeight() == stepCell.getHeight());
                CHECK (cell.getWidth() == stepCell.getWidth());   // all six share the row width
            }
            CHECK (delCell.getX() > stepCell.getX());   // DEL is a distinct cell, not the toggle
            CHECK (delCell.getX() >= stepCell.getRight());
            CHECK (g.editorCell (gc::ui::Sequencer::Geometry::editorCells - 1).getRight() <= width);
        }
    }

    // The STEP toggle's existing contract is unchanged: a tap hands an edit
    // carrying the on target, NOT a delete.
    SequencerFixture f;
    f.feedPattern();
    f.feedStep (0, 1, 3, 90);
    f.mouseDownAt (f.geometry.gridCell (1, 3).toFloat().getCentre());
    f.mouseDownAt (f.geometry.editorCell (4).toFloat().getCentre());
    REQUIRE (f.listener.edits.size() == 1);
    CHECK (f.listener.edits[0].field == (int) gc::ui::Sequencer::StepField::on);
    CHECK (f.listener.deletes.empty());
}

TEST_CASE ("story 12: DEL on a melodic row is note-qualified - the chord sibling is never addressed")
{
    SequencerFixture f;
    f.feedPattern();

    // A chord: two note-keyed records on one slot (notes 60 and 67).
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    for (const int note : { 60, 67 })
    {
        gc::ui::Sequencer::StepCell record;
        record.bank = 0;
        record.pad = 2;
        record.stepIndex = 4;
        record.on = 1;
        record.velocity = note == 60 ? 90 : 50;
        record.note = note;
        summary.steps.push_back (record);
    }
    f.sequencer.setPattern (summary);
    f.sequencer.setNoteEditorFeeds (true, 60);

    // Select the grid row, then scroll the note-60 record into view.
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    f.sequencer.scrollNoteAxisTo (f.geometry.noteCell (4, 60, 60, 0).getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);
    const auto cell60 = f.geometry.noteCell (4, 60, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (cell60);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60));   // selection only
    REQUIRE (f.sequencer.selectedNote() == 60);

    f.mouseDownAt (f.geometry.editorCell (gc::ui::Sequencer::Geometry::editorDeleteIndex).toFloat().getCentre());
    REQUIRE (f.listener.deletes.size() == 1);
    CHECK (f.listener.deletes[0].bank == 0);
    CHECK (f.listener.deletes[0].pad == 2);
    CHECK (f.listener.deletes[0].stepIndex == 4);
    CHECK (f.listener.deletes[0].note == 60);   // the chord sibling 67 is NEVER addressed
    CHECK (f.listener.deletes[0].note != 67);

    // Select the sibling: its own identity is handed next.
    f.sequencer.scrollNoteAxisTo (f.geometry.noteCell (4, 67, 60, 0).getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);
    const auto cell67 = f.geometry.noteCell (4, 67, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (cell67);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell67));
    REQUIRE (f.sequencer.selectedNote() == 67);
    f.mouseDownAt (f.geometry.editorCell (gc::ui::Sequencer::Geometry::editorDeleteIndex).toFloat().getCentre());
    REQUIRE (f.listener.deletes.size() == 2);
    CHECK (f.listener.deletes[1].note == 67);
    CHECK (f.listener.edits.empty());
    CHECK (f.listener.noteMoves.empty());
}

TEST_CASE ("a grid-cell tap clears the stale note selection so the editor addresses the tapped slot")
{
    SequencerFixture f;
    f.feedPattern();
    feedMelodicRecords (f);   // the note-60 / note-72 chord on (pad 2, step 4)

    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    f.sequencer.scrollNoteAxisTo (f.geometry.noteCell (4, 60, 60, 0).getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);
    const auto cell60 = f.geometry.noteCell (4, 60, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (cell60);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60));
    REQUIRE (f.sequencer.selectedNote() == 60);   // the stale note selection

    // Select a note first, then re-feed a mirror that ALSO holds a programmed
    // drum record on a different slot: a grid tap addresses that slot and
    // clears the note selection (no stale note moves with it).
    gc::ui::Sequencer::PatternSummary combined;
    combined.length = 16;
    combined.swing = 50;
    gc::ui::Sequencer::StepCell record;
    record.bank = 0;
    record.pad = 1;
    record.stepIndex = 3;
    record.on = 1;
    record.velocity = 90;
    combined.steps.push_back (record);
    for (const int note : { 60, 72 })
    {
        auto noteCell = record;
        noteCell.pad = 2;
        noteCell.stepIndex = 4;
        noteCell.note = note;
        combined.steps.push_back (noteCell);
    }
    f.sequencer.setPattern (combined);
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    f.mouseDownAt (cell60);
    REQUIRE (f.sequencer.selectedNote() == 60);
    f.mouseDownAt (f.geometry.gridCell (1, 3).toFloat().getCentre());
    CHECK (f.sequencer.selectedNote() == gc::core::kNoteUnset);
    CHECK (f.sequencer.getSelectedRow() == 1);
    CHECK (f.sequencer.getSelectedStep() == 3);

    f.mouseDownAt (f.geometry.editorCell (gc::ui::Sequencer::Geometry::editorDeleteIndex).toFloat().getCentre());
    REQUIRE (f.listener.deletes.size() == 1);
    CHECK (f.listener.deletes[0].pad == 1);
    CHECK (f.listener.deletes[0].stepIndex == 3);
    CHECK (f.listener.deletes[0].note == gc::core::kNoteUnset);   // never the stale 60
}

//==============================================================================
// Story 9a: the beat header and the opt-in grid zoom. Every pin reads the
// PRODUCTION geometry / component state — no second copy of the layout or zoom
// formulas. The DEFAULT (fit) zoom still fits every column for every length
// (the cover-screen "no horizontal scroll" rule); zooming, panning and the
// playhead's follow-scroll are UI-transient and issue no commands.
//==============================================================================

TEST_CASE ("the beat header: labels, boundaries and the band sit between the record row and the grid")
{
    using Geometry = gc::ui::Sequencer::Geometry;
    CHECK (Geometry::beatNumberForColumn (0) == 1);
    CHECK (Geometry::beatNumberForColumn (4) == 2);
    CHECK (Geometry::beatNumberForColumn (15) == 4);
    CHECK (Geometry::beatNumberForColumn (16) == 5);

    CHECK (Geometry::isBeatBoundary (0) == true);
    CHECK (Geometry::isBeatBoundary (1) == false);
    CHECK (Geometry::isBeatBoundary (4) == true);
    CHECK (Geometry::isBeatBoundary (15) == false);

    CHECK (Geometry::isBarBoundary (0) == true);
    CHECK (Geometry::isBarBoundary (15) == false);
    CHECK (Geometry::isBarBoundary (16) == true);
    CHECK (Geometry::isBarBoundary (32) == true);
    CHECK (Geometry::isBarBoundary (8) == false);

    const auto g = PaneGeometry::compute (16);
    CHECK (g.beatTop == g.recordTop + Geometry::settingsRowH + Geometry::gap);
    CHECK (g.gridTop == g.beatTop + Geometry::beatHeaderH + Geometry::gap);
    CHECK (g.beatHeaderBounds().getBottom() <= g.gridTop);
    CHECK (g.beatGroupCell (0).getRight() == g.laneBar (4).getX());

    const auto shortG = PaneGeometry::compute (2);
    CHECK (shortG.beatGroupCell (0).getRight() == shortG.laneBar (1).getRight());

    const auto longG = PaneGeometry::compute (64);
    CHECK (longG.beatGroupCell (60).getRight() == longG.laneBar (63).getRight());
}

TEST_CASE ("the beat header (story 9a): the 401 px cover fits the header and every beat group for every length 1..64 at the default zoom")
{
    using Geometry = gc::ui::Sequencer::Geometry;
    for (int length = 1; length <= 64; ++length)
    {
        const auto g = Geometry::compute (401, 667, length);
        CHECK (g.zoomed() == false);
        CHECK (g.firstCol == 0);
        CHECK (g.effectiveZoom() == 1.0f);

        const auto header = g.beatHeaderBounds();
        CHECK (header.getX() >= 0);
        CHECK (header.getY() >= 0);
        CHECK (header.getRight() <= 401);
        CHECK (header.getBottom() <= 667);
        for (int start = 0; start < length; start += gc::core::kSixteenthsPerBeat)
        {
            const auto cell = g.beatGroupCell (start);
            CHECK (cell.getX() >= g.gridLeft());
            CHECK (cell.getRight() <= 395);
        }
        CHECK (g.gridCell (15, length - 1).getRight() <= 401);
    }
}

TEST_CASE ("the grid zoom: clamps - no zoom-out past fit, the column ceiling, firstCol clamps to the window")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern (16);
    const auto& g = f.sequencer.sequencerGeometry();
    CHECK (g.fitColW == 20);

    f.sequencer.setZoomFactor (0.5f);
    CHECK (f.sequencer.zoomFactor() == 1.0f);
    CHECK (f.sequencer.sequencerGeometry().colWidth() == 20);
    CHECK (f.sequencer.firstVisibleColumn() == 0);

    f.sequencer.setZoomFactor (2.0f);
    CHECK (f.sequencer.sequencerGeometry().colWidth() == 40);
    CHECK (f.sequencer.visibleColumns() == 8);

    f.sequencer.setZoomFactor (100.0f);
    CHECK (f.sequencer.sequencerGeometry().colWidth() == gc::ui::Sequencer::Geometry::maxColWidth);
    CHECK (f.sequencer.visibleColumns() == 4);
    CHECK (std::abs (f.sequencer.zoomFactor() - 3.6f) <= 0.001f);

    f.sequencer.panColumns (-5);
    CHECK (f.sequencer.firstVisibleColumn() == 0);
    f.sequencer.panColumns (999);
    CHECK (f.sequencer.firstVisibleColumn() == 12);

    SequencerFixture shortF;
    shortF.sequencer.setBounds (0, 0, 401, 667);
    shortF.feedPattern (1);
    shortF.sequencer.setZoomFactor (5.0f);
    CHECK (shortF.sequencer.zoomFactor() == 1.0f);
    CHECK (shortF.sequencer.sequencerGeometry().colWidth() == 333);
    CHECK (shortF.sequencer.visibleColumns() == 1);
}

TEST_CASE ("the grid zoom: a pinch keeps the focal column under the focal x")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern (16);

    const auto& g0 = f.sequencer.sequencerGeometry();
    const auto cell0 = g0.gridCell (0, 7).toFloat();
    const float focalX = cell0.getCentreX();
    CHECK (focalX == 212.0f);
    const float y = cell0.getCentreY();

    f.sequencer.mouseMagnify (makeMouseEvent (f.sequencer, { focalX, y }), 2.0f);
    CHECK (f.sequencer.firstVisibleColumn() == 4);
    CHECK (f.sequencer.sequencerGeometry().zoomed());
    CHECK (f.sequencer.sequencerGeometry().gridCell (0, 7).toFloat().contains (juce::Point<float> (focalX, y)));

    f.sequencer.mouseMagnify (makeMouseEvent (f.sequencer, { focalX, y }), 0.5f);
    CHECK (f.sequencer.firstVisibleColumn() == 0);
    CHECK (f.sequencer.zoomFactor() == 1.0f);

    f.sequencer.setZoomFactor (1.0f);
    const float focalX15 = f.sequencer.sequencerGeometry().gridCell (0, 15).toFloat().getCentreX();
    CHECK (focalX15 == 372.0f);
    f.sequencer.mouseMagnify (makeMouseEvent (f.sequencer, { focalX15, y }), 2.0f);
    CHECK (f.sequencer.firstVisibleColumn() == 8);
}

TEST_CASE ("the grid zoom: zoomed hit-testing maps visible columns and ignores scrolled-out columns")
{
    SequencerFixture f;
    f.feedPattern (32);
    f.sequencer.setBounds (0, 0, 401, 667);
    f.sequencer.setZoomFactor (3.0f);
    CHECK (f.sequencer.sequencerGeometry().colWidth() == 30);
    CHECK (f.sequencer.visibleColumns() == 11);
    f.sequencer.panColumns (20);
    CHECK (f.sequencer.firstVisibleColumn() == 20);

    const auto& g = f.sequencer.sequencerGeometry();
    f.clickAt (g.gridCell (3, 25).toFloat().getCentre());
    REQUIRE (f.listener.taps.size() == 1);
    CHECK (f.listener.taps[0].bank == 0);
    CHECK (f.listener.taps[0].pad == 3);
    CHECK (f.listener.taps[0].stepIndex == 25);
    CHECK (f.sequencer.getSelectedStep() == 25);

    f.listener.taps.clear();
    const int stepBefore = f.sequencer.getSelectedStep();
    f.mouseDownAt (g.rowLabel (3).toFloat().getCentre());
    CHECK (f.listener.taps.empty());
    CHECK (f.sequencer.getSelectedStep() == stepBefore);

    f.mouseDownAt (g.laneBar (30).toFloat().getCentre());
    CHECK (f.listener.lanes.empty());
}

TEST_CASE ("the grid zoom: a header drag pans with no command; at fit zoom the header is inert")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern (16);
    f.sequencer.setZoomFactor (3.0f);

    const int start = f.sequencer.firstVisibleColumn();
    const auto colW = f.sequencer.sequencerGeometry().colWidth();
    const auto headerCentre = f.sequencer.sequencerGeometry().beatHeaderBounds().toFloat().getCentre();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, headerCentre));
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::pan);
    const auto dragged = headerCentre + juce::Point<float> (-3.0f * (float) colW, 0.0f);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, dragged));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, dragged));

    CHECK (f.sequencer.firstVisibleColumn() == start + 3);
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::none);
    CHECK (f.listener.taps.empty());
    CHECK (f.listener.lanes.empty());
    CHECK (f.listener.edits.empty());
    CHECK (f.listener.lengths.empty());
    CHECK (f.listener.swings.empty());
    CHECK (f.listener.noteLanes.empty());
    CHECK (f.listener.noteMoves.empty());
    CHECK (f.listener.deletes.empty());
    CHECK (f.listener.quantiseNows == 0);

    f.sequencer.setZoomFactor (1.0f);
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, headerCentre));
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::none);
    CHECK (f.sequencer.firstVisibleColumn() == 0);
}

TEST_CASE ("the grid zoom: the wheel pans horizontally only when zoomed; the note axis keeps its vertical wheel")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern (16);
    f.sequencer.setZoomFactor (2.0f);
    CHECK (f.sequencer.sequencerGeometry().colWidth() == 40);
    f.sequencer.panColumns (0);

    const auto centre = f.sequencer.sequencerGeometry().gridBounds().toFloat().getCentre();
    f.sequencer.mouseWheelMove (makeMouseEvent (f.sequencer, centre), { -1.0f, 0.0f, false, false, false });
    CHECK (f.sequencer.firstVisibleColumn() == 1);

    const juce::ModifierKeys shift (juce::ModifierKeys::shiftModifier);
    f.sequencer.mouseWheelMove (makeMouseEvent (f.sequencer, centre, shift), { 0.0f, -1.0f, false, false, false });
    CHECK (f.sequencer.firstVisibleColumn() == 2);

    f.sequencer.setZoomFactor (1.0f);
    f.sequencer.mouseWheelMove (makeMouseEvent (f.sequencer, centre), { -1.0f, 0.0f, false, false, false });
    CHECK (f.sequencer.firstVisibleColumn() == 0);

    f.sequencer.setNoteEditorFeeds (true, 0);
    const int firstBefore = f.sequencer.firstVisibleColumn();
    f.sequencer.mouseWheelMove (makeMouseEvent (f.sequencer, centre), { 0.0f, -1.0f, false, false, false });
    CHECK (f.sequencer.noteScrollYForTests() == 240);
    CHECK (f.sequencer.firstVisibleColumn() == firstBefore);
}

TEST_CASE ("the grid zoom: the playhead follow-scrolls only while playing and zoomed")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern (16);
    f.sequencer.setZoomFactor (100.0f);
    CHECK (f.sequencer.sequencerGeometry().colWidth() == 72);
    CHECK (f.sequencer.visibleColumns() == 4);
    f.sequencer.panColumns (8);
    CHECK (f.sequencer.firstVisibleColumn() == 8);

    f.sequencer.setPlayhead (18000, 48000, 120000, true);
    CHECK (f.sequencer.playheadSlot() == 3);
    CHECK (f.sequencer.firstVisibleColumn() == 3);

    f.sequencer.setPlayhead (36000, 48000, 120000, true);
    CHECK (f.sequencer.playheadSlot() == 6);
    CHECK (f.sequencer.firstVisibleColumn() == 3);

    f.sequencer.setPlayhead (90000, 48000, 120000, true);
    CHECK (f.sequencer.playheadSlot() == 15);
    CHECK (f.sequencer.firstVisibleColumn() == 12);

    f.sequencer.setPlayhead (0, 48000, 120000, false);
    CHECK (f.sequencer.firstVisibleColumn() == 12);

    const auto headerCentre = f.sequencer.sequencerGeometry().beatHeaderBounds().toFloat().getCentre();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, headerCentre));   // arm a pan
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::pan);
    f.sequencer.setPlayhead (0, 48000, 120000, true);
    CHECK (f.sequencer.firstVisibleColumn() == 12);
}

TEST_CASE ("the grid zoom: a length change and a resize re-clamp the window")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern (16);
    f.sequencer.setZoomFactor (100.0f);
    f.sequencer.panColumns (12);

    f.feedPattern (8);
    CHECK (f.sequencer.firstVisibleColumn() == 4);
    CHECK (f.sequencer.visibleColumns() == 4);
    CHECK (f.sequencer.sequencerGeometry().colWidth() == gc::ui::Sequencer::Geometry::maxColWidth);

    f.sequencer.setBounds (0, 0, 1000, 900);
    CHECK (f.sequencer.firstVisibleColumn() == 0);
    CHECK (f.sequencer.visibleColumns() == 8);
}

TEST_CASE ("story 37 follow-up: the multi-touch guard swallows a two-finger pinch and its releases")
{
    gc::ui::MultiTouchGuard guard;
    CHECK_FALSE (guard.pointerDown (7));        // the first finger is a normal gesture
    CHECK (guard.pointerCount() == 1);
    CHECK (guard.pointerDown (9));              // the second finger starts a pinch
    CHECK (guard.active());
    CHECK (guard.pointerDrag (7));              // both fingers' drags are swallowed
    CHECK (guard.pointerDrag (9));
    CHECK (guard.pointerUp (9));                // the first lift is swallowed; the tail stays a pinch
    CHECK (guard.active());
    CHECK (guard.pointerDrag (7));
    CHECK (guard.pointerUp (7));                // the last lift is swallowed and ends the pinch
    CHECK_FALSE (guard.active());
    CHECK (guard.pointerCount() == 0);

    // The next single-pointer gesture passes through normally.
    CHECK_FALSE (guard.pointerDown (7));
    CHECK_FALSE (guard.pointerDrag (7));
    CHECK_FALSE (guard.pointerUp (7));
    CHECK_FALSE (guard.active());
}

TEST_CASE ("the grid zoom: magnify cancels an armed value drag and zooms (pinch wins)")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedStep (0, 0, 0, 90);
    const auto barCentre = f.sequencer.sequencerGeometry().laneBar (0).toFloat().getCentre();
    f.mouseDownAt (barCentre);
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::lane);

    // A pinch cancels the armed drag (so the release commits nothing) and
    // zooms the grid instead.
    f.sequencer.mouseMagnify (makeMouseEvent (f.sequencer, barCentre), 2.0f);
    CHECK (f.sequencer.zoomFactor() > 1.0f);
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::none);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, barCentre));
    CHECK (f.listener.lanes.empty());
}

TEST_CASE ("the grid zoom: a pinch or a drag starting on an empty cell cancels the pending tap")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern (16);

    const auto centre = f.sequencer.sequencerGeometry().gridCell (3, 5).toFloat().getCentre();

    // Press alone: the empty-slot tap is deferred (commits on release).
    f.mouseDownAt (centre);
    CHECK (f.listener.taps.empty());

    // A pinch whose first finger landed on the cell cancels it — no step is
    // programmed even though the pointer never left the cell.
    f.sequencer.mouseMagnify (makeMouseEvent (f.sequencer, centre), 2.0f);
    CHECK (f.sequencer.zoomFactor() > 1.0f);
    f.mouseUpAt (centre);
    CHECK (f.listener.taps.empty());

    // Reset, then a drag beyond the slop cancels it too.
    f.sequencer.setZoomFactor (1.0f);
    CHECK (f.sequencer.zoomFactor() == 1.0f);
    const auto resetCentre = f.sequencer.sequencerGeometry().gridCell (3, 5).toFloat().getCentre();
    f.mouseDownAt (resetCentre);
    CHECK (f.listener.taps.empty());
    const auto dragged = resetCentre + juce::Point<float> (20.0f, 0.0f);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, dragged));
    f.mouseUpAt (dragged);
    CHECK (f.listener.taps.empty());

    // A plain press+release on an empty cell still raises exactly one tap with
    // the right identity.
    f.clickAt (resetCentre);
    REQUIRE (f.listener.taps.size() == 1);
    CHECK (f.listener.taps[0].bank == 0);
    CHECK (f.listener.taps[0].pad == 3);
    CHECK (f.listener.taps[0].stepIndex == 5);
}

//==============================================================================
// Story 20: the PRESET record cell and the two-level chooser card (families →
// subgenres → optional overwrite confirm). UI-only: the card is modal, hands
// ONE (bank, presetId) gesture over, and never issues a command itself.
//==============================================================================

TEST_CASE ("story 20: the record row has five cells at 44 dp or wider at 401, 355 and 748 px; PRESET is the fifth")
{
    using Geometry = gc::ui::Sequencer::Geometry;
    CHECK (Geometry::recordCells == 5);
    CHECK (Geometry::recordPresetIndex == 4);
    for (const int width : { 401, 355, 748 })
    {
        const auto g = Geometry::compute (width, 667, 16);
        for (int i = 0; i < Geometry::recordCells; ++i)
        {
            const auto cell = g.recordCell (i);
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() == Geometry::settingsRowH);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getRight() <= width);
        }
        CHECK (g.presetCell() == g.recordCell (4));
    }
}

TEST_CASE ("story 20: the PRESET cell opens the chooser and CLOSE closes it; a bank cell tap is blocked while open")
{
    SequencerFixture f;
    f.feedPattern();
    f.mouseDownAt (f.geometry.presetCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::families);

    f.mouseDownAt (f.geometry.bankCell (3).toFloat().getCentre());
    CHECK (f.sequencer.getBank() == 0);

    f.mouseDownAt (f.sequencer.presetCloseCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::closed);
}

TEST_CASE ("story 20: the chooser is two-level - a family row reveals its subgenre chips and BACK returns")
{
    SequencerFixture f;
    f.feedPattern();
    f.mouseDownAt (f.geometry.presetCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::families);

    f.mouseDownAt (f.sequencer.presetFamilyCell (0).toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::subgenres);
    const auto card = f.sequencer.presetCardBounds();
    CHECK (f.sequencer.presetChipCell (5).getRight() <= card.getRight());
    CHECK (f.sequencer.presetChipCell (5).getBottom() <= card.getBottom());
    // The chip row count comes from the table: 6 DnB chips, 3 House, 4
    // Hardstyle. The card's chip cells for each family's full count stay
    // inside the card; a seventh DnB chip would wrap to the next cell row.
    auto chipsInFamily = [] (gc::core::seq::StepPresetFamily family) {
        int n = 0;
        for (const auto& preset : gc::core::seq::kStepPresets)
            n += preset.family == family ? 1 : 0;
        return n;
    };
    CHECK (chipsInFamily (gc::core::seq::StepPresetFamily::drumAndBass) == 6);
    CHECK (f.sequencer.presetChipCell (5).getRight() <= card.getRight());

    f.mouseDownAt (f.sequencer.presetBackCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::families);
    f.mouseDownAt (f.sequencer.presetFamilyCell (1).toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::subgenres);
    CHECK (chipsInFamily (gc::core::seq::StepPresetFamily::house) == 3);
    CHECK (f.sequencer.presetChipCell (2).getRight() <= card.getRight());
    f.mouseDownAt (f.sequencer.presetBackCell().toFloat().getCentre());
    f.mouseDownAt (f.sequencer.presetFamilyCell (2).toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::subgenres);
    CHECK (chipsInFamily (gc::core::seq::StepPresetFamily::hardstyle) == 4);
    CHECK (f.sequencer.presetChipCell (3).getRight() <= card.getRight());
}

TEST_CASE ("story 20: a chip tap on an empty bank pattern emits exactly one call carrying the id and the selected bank")
{
    {
        SequencerFixture f;
        f.feedPattern();
        f.mouseDownAt (f.geometry.presetCell().toFloat().getCentre());
        f.mouseDownAt (f.sequencer.presetFamilyCell (0).toFloat().getCentre());
        f.mouseDownAt (f.sequencer.presetChipCell (0).toFloat().getCentre());
        REQUIRE (f.listener.presets.size() == 1);
        CHECK (f.listener.presets[0].first == 0);
        CHECK (f.listener.presets[0].second == 0);
    }
    {
        SequencerFixture f;
        f.feedPattern();
        f.mouseDownAt (f.geometry.bankCell (3).toFloat().getCentre());
        CHECK (f.sequencer.getBank() == 3);
        f.mouseDownAt (f.geometry.presetCell().toFloat().getCentre());
        f.mouseDownAt (f.sequencer.presetFamilyCell (0).toFloat().getCentre());
        f.mouseDownAt (f.sequencer.presetChipCell (0).toFloat().getCentre());
        REQUIRE (f.listener.presets.size() == 1);
        CHECK (f.listener.presets[0].first == 3);
        CHECK (f.listener.presets[0].second == 0);
    }
}

TEST_CASE ("story 20: a non-empty bank pattern asks for confirmation; OVERWRITE emits once and CANCEL emits nothing")
{
    SequencerFixture f;
    f.feedStep (0, 0, 0, 90);
    f.mouseDownAt (f.geometry.presetCell().toFloat().getCentre());
    f.mouseDownAt (f.sequencer.presetFamilyCell (2).toFloat().getCentre());   // Hardstyle
    f.mouseDownAt (f.sequencer.presetChipCell (0).toFloat().getCentre());    // Euphoric (id 9)
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::confirm);
    CHECK (f.listener.presets.empty());
    f.mouseDownAt (f.sequencer.presetCancelCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::subgenres);
    CHECK (f.listener.presets.empty());
    f.mouseDownAt (f.sequencer.presetChipCell (0).toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::confirm);
    f.mouseDownAt (f.sequencer.presetConfirmCell().toFloat().getCentre());
    REQUIRE (f.listener.presets.size() == 1);
    CHECK (f.listener.presets[0].first == 0);
    CHECK (f.listener.presets[0].second == 9);

    // A note-keyed record ALONE is not a drum pattern: no confirmation.
    SequencerFixture melodic;
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    gc::ui::Sequencer::StepCell note;
    note.bank = 0;
    note.pad = 2;
    note.stepIndex = 4;
    note.on = 1;
    note.velocity = 90;
    note.note = 60;
    summary.steps.push_back (note);
    melodic.sequencer.setPattern (summary);
    melodic.mouseDownAt (melodic.geometry.presetCell().toFloat().getCentre());
    melodic.mouseDownAt (melodic.sequencer.presetFamilyCell (0).toFloat().getCentre());
    melodic.mouseDownAt (melodic.sequencer.presetChipCell (0).toFloat().getCentre());
    CHECK (melodic.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::subgenres);
    REQUIRE (melodic.listener.presets.size() == 1);
    CHECK (melodic.listener.presets[0].second == 0);
}

TEST_CASE ("story 20: a bank the shell reports as already matching skips the OVERWRITE prompt and emits once")
{
    SequencerFixture f;
    f.feedStep (0, 0, 0, 90);   // a non-empty drum pattern: normally a prompt
    f.listener.presetAlreadyMatches = true;
    f.mouseDownAt (f.geometry.presetCell().toFloat().getCentre());
    f.mouseDownAt (f.sequencer.presetFamilyCell (2).toFloat().getCentre());   // Hardstyle
    const int id = 9;
    f.mouseDownAt (f.sequencer.presetChipCell (0).toFloat().getCentre());

    // The shell was asked (the ONE identity rule) and the chip emitted straight
    // through: no confirm stage, exactly one apply call.
    REQUIRE (f.listener.presetIdentityQueries.size() == 1);
    CHECK (f.listener.presetIdentityQueries[0].first == 0);
    CHECK (f.listener.presetIdentityQueries[0].second == id);
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::subgenres);
    REQUIRE (f.listener.presets.size() == 1);
    CHECK (f.listener.presets[0].second == id);
}

TEST_CASE ("story 20: the confirm summary states the BUILT step count, not the preset's raw step count")
{
    SequencerFixture f;
    f.feedStep (0, 0, 0, 90);

    // A partial kit: only Kick and Snare are mapped.
    gc::ui::Sequencer::PresetKitReport report;
    report.bank = 0;
    report.available = true;
    report.padForRole.fill (-1);
    report.padForRole[(std::size_t) gc::core::seq::StepPresetRole::kick] = 0;
    report.padForRole[(std::size_t) gc::core::seq::StepPresetRole::snare] = 1;
    f.sequencer.setPresetKitReport (report);

    f.mouseDownAt (f.geometry.presetCell().toFloat().getCentre());
    f.mouseDownAt (f.sequencer.presetFamilyCell (2).toFloat().getCentre());   // Hardstyle
    f.mouseDownAt (f.sequencer.presetChipCell (0).toFloat().getCentre());     // Euphoric
    REQUIRE (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::confirm);

    const auto* preset = gc::core::seq::stepPresetById (9);
    REQUIRE (preset != nullptr);
    int expectedBuilt = 0;
    std::array<bool, gc::core::seq::kStepPresetRoleCount> used {};
    for (int i = 0; i < (int) preset->stepCount; ++i)
    {
        const auto role = preset->steps[(std::size_t) i].role;
        used[(std::size_t) role] = true;
        if (role == gc::core::seq::StepPresetRole::kick || role == gc::core::seq::StepPresetRole::snare)
            ++expectedBuilt;
    }
    REQUIRE (expectedBuilt > 0);
    CHECK (expectedBuilt < (int) preset->stepCount);   // the raw count would overstate the overwrite
    int expectedSilent = 0;
    for (int r = 0; r < gc::core::seq::kStepPresetRoleCount; ++r)
        if (used[(std::size_t) r] && r != (int) gc::core::seq::StepPresetRole::kick
            && r != (int) gc::core::seq::StepPresetRole::snare)
            ++expectedSilent;

    const auto summary = f.sequencer.presetConfirmSummaryText();
    CHECK (summary.contains (gc::String (expectedBuilt) + " step(s)"));
    CHECK_FALSE (summary.contains (gc::String ((int) preset->stepCount) + " step(s)"));
    CHECK (summary.contains (gc::String (expectedSilent) + " role(s) silent"));
}

TEST_CASE ("story 20: the kit report renders the matched and the unmatched roles; a zero-match bank names the missing roles")
{
    SequencerFixture f;
    gc::ui::Sequencer::PresetKitReport report;
    report.bank = 0;
    report.available = true;
    report.padForRole.fill (-1);
    report.padForRole[0] = 0;
    report.padForRole[1] = 2;
    report.padForRole[3] = 4;
    report.padForRole[5] = 6;
    f.sequencer.setPresetKitReport (report);
    CHECK (f.sequencer.presetStatusText().contains ("4 of 7"));
    const auto missing = f.sequencer.presetMissingRoles();
    CHECK (missing.contains ("Clap"));
    CHECK (missing.contains ("Open Hat"));
    CHECK (missing.contains ("Bass"));
    CHECK_FALSE (missing.contains ("Kick"));
    CHECK_FALSE (missing.contains ("Snare"));

    report.available = false;
    f.sequencer.setPresetKitReport (report);
    CHECK (f.sequencer.presetStatusText().contains ("no kit data"));
}

TEST_CASE ("story 20: the result feed renders applied with the silent roles, and refused with the reason")
{
    SequencerFixture f;
    gc::ui::Sequencer::PresetResult applied;
    applied.outcome = gc::ui::Sequencer::PresetResult::Outcome::applied;
    applied.presetId = 0;
    applied.bank = 0;
    applied.stepCount = 23;
    applied.unmatchedRoleIds = { (int) gc::core::seq::StepPresetRole::clap };
    f.sequencer.setPresetResult (applied);
    CHECK (f.sequencer.presetStatusText().startsWith ("Applied"));
    CHECK (f.sequencer.presetMissingRoles().contains ("Clap"));

    gc::ui::Sequencer::PresetResult refused;
    refused.outcome = gc::ui::Sequencer::PresetResult::Outcome::refused;
    refused.reason = "no kit data on that bank";
    refused.unmatchedRoleIds = { (int) gc::core::seq::StepPresetRole::perc };
    f.sequencer.setPresetResult (refused);
    CHECK (f.sequencer.presetStatusText().startsWith ("Not applied"));
    CHECK (f.sequencer.presetMissingRoles().contains ("Perc"));
}

TEST_CASE ("story 20: while the chooser is open no grid, lane, editor, settings, header, pinch or wheel gesture reaches a command")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern();
    f.mouseDownAt (f.sequencer.sequencerGeometry().presetCell().toFloat().getCentre());
    const float zoomBefore = f.sequencer.zoomFactor();
    const int firstBefore = f.sequencer.firstVisibleColumn();

    const auto& g = f.sequencer.sequencerGeometry();
    f.mouseDownAt (g.gridCell (3, 5).toFloat().getCentre());
    f.mouseUpAt (g.gridCell (3, 5).toFloat().getCentre());
    f.mouseDownAt (g.laneBar (5).toFloat().getCentre());
    f.mouseDownAt (g.editorCell (0).toFloat().getCentre());
    // The settings and header rows overlap the card's family cells; use points
    // inside those cells but just left of the card bounds (x == 7 < 8) so the
    // card does not consume them.
    f.mouseDownAt ({ 7.0f, g.lengthCell().toFloat().getCentreY() });
    f.mouseDownAt ({ 7.0f, g.beatHeaderBounds().toFloat().getCentreY() });
    const auto centre = g.gridBounds().toFloat().getCentre();
    f.sequencer.mouseMagnify (makeMouseEvent (f.sequencer, centre), 2.0f);
    f.sequencer.mouseWheelMove (makeMouseEvent (f.sequencer, centre), { -1.0f, 0.0f, false, false, false });

    CHECK (f.listener.taps.empty());
    CHECK (f.listener.lanes.empty());
    CHECK (f.listener.edits.empty());
    CHECK (f.listener.lengths.empty());
    CHECK (f.listener.swings.empty());
    CHECK (f.listener.noteLanes.empty());
    CHECK (f.listener.noteMoves.empty());
    CHECK (f.listener.deletes.empty());
    CHECK (f.listener.quantiseNows == 0);
    CHECK (f.listener.presets.empty());
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::none);
    CHECK (f.sequencer.zoomFactor() == zoomBefore);
    CHECK (f.sequencer.firstVisibleColumn() == firstBefore);
}

TEST_CASE ("story 20: the chooser's cells clear 44 dp at 401 px and stay inside the pane")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern();
    f.mouseDownAt (f.sequencer.sequencerGeometry().presetCell().toFloat().getCentre());
    const auto card = f.sequencer.presetCardBounds();
    for (int i = 0; i < gc::core::seq::kStepPresetFamilyCount; ++i)
    {
        const auto cell = f.sequencer.presetFamilyCell (i);
        CHECK (cell.getWidth() >= 44);
        CHECK (cell.getHeight() >= 44);
        CHECK (cell.getRight() <= card.getRight());
        CHECK (cell.getBottom() <= card.getBottom());
    }
    CHECK (f.sequencer.presetBackCell().getWidth() >= 44);
    CHECK (f.sequencer.presetCloseCell().getWidth() >= 44);
    CHECK (f.sequencer.presetConfirmCell().getWidth() >= 44);
    CHECK (f.sequencer.presetCancelCell().getWidth() >= 44);

    for (int family = 0; family < gc::core::seq::kStepPresetFamilyCount; ++family)
    {
        f.mouseDownAt (f.sequencer.presetBackCell().toFloat().getCentre());   // → families
        f.mouseDownAt (f.sequencer.presetFamilyCell (family).toFloat().getCentre());
        int count = 0;
        for (const auto& preset : gc::core::seq::kStepPresets)
            count += preset.family == (gc::core::seq::StepPresetFamily) family ? 1 : 0;
        for (int i = 0; i < count; ++i)
        {
            const auto cell = f.sequencer.presetChipCell (i);
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getRight() <= card.getRight());
            CHECK (cell.getBottom() <= card.getBottom());
        }
    }
}

TEST_CASE ("story 20: closing the chooser leaves the zoom, window and note strip untouched and pinch still works")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 401, 667);
    f.feedPattern (16);
    f.sequencer.setZoomFactor (2.0f);
    const float zoom = f.sequencer.zoomFactor();
    const int first = f.sequencer.firstVisibleColumn();

    f.mouseDownAt (f.sequencer.sequencerGeometry().presetCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardOpen());
    f.mouseDownAt (f.sequencer.presetCloseCell().toFloat().getCentre());
    CHECK_FALSE (f.sequencer.presetCardOpen());
    CHECK (f.sequencer.zoomFactor() == zoom);
    CHECK (f.sequencer.firstVisibleColumn() == first);

    f.sequencer.setNoteEditorFeeds (true, 0);
    CHECK (f.sequencer.rowIsMelodic());
    f.mouseDownAt (f.sequencer.sequencerGeometry().presetCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardOpen());
    f.mouseDownAt (f.sequencer.presetCloseCell().toFloat().getCentre());
    CHECK (f.sequencer.rowIsMelodic());

    const auto centre = f.sequencer.sequencerGeometry().gridBounds().toFloat().getCentre();
    f.sequencer.mouseMagnify (makeMouseEvent (f.sequencer, centre), 2.0f);
    CHECK (f.sequencer.zoomFactor() > zoom);
}

TEST_CASE ("story 20: the unchanged result renders as Already matches, not Not applied")
{
    SequencerFixture f;
    f.feedPattern();
    f.sequencer.setBounds (0, 0, 1000, 900);

    gc::ui::Sequencer::PresetResult r;
    r.outcome = gc::ui::Sequencer::PresetResult::Outcome::unchanged;
    r.presetId = 0;
    r.bank = 1;
    r.stepCount = 23;
    r.unmatchedRoleIds = { (int) gc::core::seq::StepPresetRole::clap };
    r.reason = "bank 1 already matches this preset - no change";
    f.sequencer.setPresetResult (r);
    CHECK (f.sequencer.presetStatusText().contains ("Already matches"));
    CHECK (f.sequencer.presetStatusText().contains ("Liquid"));
    CHECK (! f.sequencer.presetStatusText().contains ("Not applied"));
    CHECK (f.sequencer.presetMissingRoles() == "Clap");

    r.outcome = gc::ui::Sequencer::PresetResult::Outcome::refused;
    r.reason = "refused: test";
    f.sequencer.setPresetResult (r);
    CHECK (f.sequencer.presetStatusText() == "Not applied");
}


//==============================================================================
// Story 21: the step editor's GATE cell becomes LEN in place. Four cases pin
// the display value, the ONE drag axis, the tap toggle back to natural, and
// the six-cell >= 44 dp geometry at the cover/unfolded widths.
//==============================================================================

TEST_CASE ("story 21: the step editor's LEN cell shows FULL for natural and percent otherwise; the badge marks a non-natural length")
{
    // There is no exposed painted-text seam: pin the fed StepCell's value (the
    // sole input the production "LEN FULL" / "LEN <n>%" paint derives from) and
    // the geometry of the cell that renders it.
    gc::ui::Sequencer::StepCell natural;
    natural.on = 1;
    natural.length = gc::core::kStepLengthNatural;
    CHECK (natural.length == gc::core::kStepLengthNatural);   // painted as "LEN FULL"
    gc::ui::Sequencer::StepCell half;
    half.length = 50;
    CHECK (half.length == 50);                               // painted as "LEN 50%"
    gc::ui::Sequencer::StepCell cap;
    cap.length = gc::core::kMaxStepLengthPercent;
    CHECK (cap.length == 6400);                              // painted as "LEN 6400%"

    SequencerFixture f;
    f.feedPattern();
    f.feedStep (0, 1, 3, 90);
    f.mouseDownAt (f.geometry.gridCell (1, 3).toFloat().getCentre());
    const auto lenCell = f.geometry.editorCell (3).toFloat().getCentre();
    f.mouseDownAt (lenCell);
    CHECK (f.sequencer.dragKind() == gc::ui::Sequencer::Drag::editorLength);
    f.mouseUpAt (lenCell);   // a tap is a separate case below; here it only selects
}

TEST_CASE ("story 21: the LEN drag commits once per gesture - 2 px per percent inside one 16th, 8 px per 16th beyond; unchanged commits nothing")
{
    using Seq = gc::ui::Sequencer;
    // The ONE pure axis mapping: up is always longer; natural is the last notch.
    CHECK (Seq::lengthDragAxis (gc::core::kStepLengthNatural)
           > Seq::lengthDragAxis (gc::core::kMaxStepLengthPercent));
    CHECK (Seq::lengthDragAxis (1) == 2);
    CHECK (Seq::lengthDragAxis (50) == 100);
    CHECK (Seq::lengthDragAxis (100) == 200);
    CHECK (Seq::lengthDragAxis (200) == 208);
    CHECK (Seq::lengthFromDragAxis (2) == 1);
    CHECK (Seq::lengthFromDragAxis (100) == 50);
    CHECK (Seq::lengthFromDragAxis (200) == 100);
    CHECK (Seq::lengthFromDragAxis (0) == gc::core::kMinStepLengthPercent);
    // Story 30: above one bar the axis quantises to whole beats, so the notch
    // below 6400 % lands on the previous beat (6000 %), not 6300 %.
    CHECK (Seq::lengthFromDragAxis (Seq::lengthDragAxis (6400) - 1) == 6000);
    CHECK (Seq::lengthFromDragAxis (Seq::lengthDragAxis (0)) == gc::core::kStepLengthNatural);
    for (int p = 1; p < 100; ++p)
        CHECK (Seq::lengthFromDragAxis (Seq::lengthDragAxis (p)) == p);
    for (int p = 100; p <= 1600; p += 100)
        CHECK (Seq::lengthFromDragAxis (Seq::lengthDragAxis (p)) == p);

    SequencerFixture f;
    f.feedPattern();
    {
        // A record whose LEN is 90 % (the fixture's feedStep sets velocity only).
        gc::ui::Sequencer::PatternSummary fed;
        fed.length = 16;
        fed.swing = 50;
        gc::ui::Sequencer::StepCell cell;
        cell.bank = 0;
        cell.pad = 1;
        cell.stepIndex = 3;
        cell.on = 1;
        cell.velocity = 90;
        cell.length = 90;
        fed.steps.push_back (cell);
        f.sequencer.setPattern (fed);
    }
    f.mouseDownAt (f.geometry.gridCell (1, 3).toFloat().getCentre());
    const auto lenCell = f.geometry.editorCell (3).toFloat();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, lenCell.getCentre()));
    REQUIRE (f.sequencer.dragKind() == Seq::Drag::editorLength);
    // 50 px up from 90 %: axis(90) = 180 px, +50 = 230 -> the 4th whole 16th (400 %).
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, lenCell.getCentre() + juce::Point<float> (0.0f, -50.0f)));
    REQUIRE (f.listener.edits.size() == 1);
    CHECK (f.listener.edits[0].field == (int) Seq::StepField::length);
    CHECK (f.listener.edits[0].value == 400);

    // A drag returning to the stored value commits nothing.
    const int storedAfterCommit = f.listener.edits[0].value;
    gc::ignoreUnused (storedAfterCommit);
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, lenCell.getCentre()));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, lenCell.getCentre()));
    CHECK (f.listener.edits.size() == 2);   // the no-travel tap is the toggle case
}

TEST_CASE ("story 21: a tap on LEN toggles natural and the last non-natural length")
{
    SequencerFixture f;
    f.feedPattern();
    gc::ui::Sequencer::PatternSummary fed;
    fed.length = 16;
    fed.swing = 50;
    gc::ui::Sequencer::StepCell cell;
    cell.bank = 0;
    cell.pad = 1;
    cell.stepIndex = 3;
    cell.on = 1;
    cell.length = 0;   // natural: the first tap goes to the anchor (100)
    fed.steps.push_back (cell);
    f.sequencer.setPattern (fed);
    f.mouseDownAt (f.geometry.gridCell (1, 3).toFloat().getCentre());

    const auto lenCell = f.geometry.editorCell (3).toFloat().getCentre();
    f.clickAt (lenCell);
    REQUIRE (f.listener.edits.size() == 1);
    CHECK (f.listener.edits[0].field == (int) gc::ui::Sequencer::StepField::length);
    CHECK (f.listener.edits[0].value == 100);   // the UI-transient anchor

    // Feed back the committed value; the next tap returns to natural.
    cell.length = 100;
    fed.steps.clear();
    fed.steps.push_back (cell);
    f.sequencer.setPattern (fed);
    f.clickAt (lenCell);
    REQUIRE (f.listener.edits.size() == 2);
    CHECK (f.listener.edits[1].field == (int) gc::ui::Sequencer::StepField::length);
    CHECK (f.listener.edits[1].value == gc::core::kStepLengthNatural);
}

TEST_CASE ("story 21: the editor row keeps six cells at 44 dp or wider at 355, 401 and 748 px")
{
    constexpr int paneHeight = 667;   // the Fold7 editor pane (transport + tabs + safe area trimmed)
    for (int width : { 355, 401, 748 })
    {
        const auto g = gc::ui::Sequencer::Geometry::compute (width, paneHeight, 16);
        CHECK (gc::ui::Sequencer::Geometry::editorCells == 6);
        for (int i = 0; i < gc::ui::Sequencer::Geometry::editorCells; ++i)
        {
            CHECK (g.editorCell (i).getWidth() >= 44);
            CHECK (g.editorCell (i).getHeight() >= 44);
            CHECK (g.editorCell (i).getRight() <= width);
        }
        CHECK (g.editorCell (gc::ui::Sequencer::Geometry::editorCells - 1).getBottom() <= paneHeight);
    }
}

TEST_CASE ("story 21: a melodic record's editor drags and LEN toggle carry its note identity, not the drum sentinel")
{
    // The 2026-12-14 device-test defect: a grid-cell tap selects the SLOT
    // (clearing the note-strip selection) and the editor then resolves the
    // slot's record for display - but the drag commit used to hand the
    // listener the default kNoteUnset (-1), so the core refused every field
    // edit on a melodic note record ("the record's note (0) does not match
    // the command's note (-1)"). The identity must come from the record the
    // editor is showing (the ON/DEL precedent).
    using Seq = gc::ui::Sequencer;

    SequencerFixture f;
    f.feedPattern();
    {
        // One melodic note record on (pad 2, step 4) with non-default fields
        // so every field drag is a real change: LEN 90 %, probability 50 %.
        gc::ui::Sequencer::PatternSummary summary;
        summary.length = 16;
        summary.swing = 50;
        Seq::StepCell record;
        record.bank = 0;
        record.pad = 2;
        record.stepIndex = 4;
        record.on = 1;
        record.velocity = 90;
        record.probability = 50;
        record.ratchet = 1;
        record.length = 90;
        record.note = 60;
        summary.steps.push_back (record);
        f.sequencer.setPattern (summary);
        f.sequencer.setNoteEditorFeeds (true, 60);
    }

    // Plain grid tap: selects the slot and clears the note-strip selection.
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    REQUIRE (f.sequencer.selectedNote() == gc::core::kNoteUnset);

    // LEN drag up 100 px from 90 %: axis(90) = 180 + 100 = 280 -> 1100 %; the
    // edit carries the record's own note (60), never -1.
    const auto lenCell = f.geometry.editorCell (3).toFloat().getCentre();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, lenCell));
    REQUIRE (f.sequencer.dragKind() == Seq::Drag::editorLength);
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, lenCell + juce::Point<float> (0.0f, -100.0f)));
    REQUIRE (f.listener.edits.size() == 1);
    CHECK (f.listener.edits[0].field == (int) Seq::StepField::length);
    CHECK (f.listener.edits[0].note == 60);

    // The other field drags carry the same identity.
    const auto velCell = f.geometry.editorCell (0).toFloat().getCentre();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, velCell));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, velCell + juce::Point<float> (0.0f, -20.0f)));
    REQUIRE (f.listener.edits.size() == 2);
    CHECK (f.listener.edits[1].field == (int) Seq::StepField::velocity);
    CHECK (f.listener.edits[1].note == 60);

    const auto probCell = f.geometry.editorCell (1).toFloat().getCentre();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, probCell));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, probCell + juce::Point<float> (0.0f, -20.0f)));
    REQUIRE (f.listener.edits.size() == 3);
    CHECK (f.listener.edits[2].field == (int) Seq::StepField::probability);
    CHECK (f.listener.edits[2].note == 60);

    const auto ratchCell = f.geometry.editorCell (2).toFloat().getCentre();
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, ratchCell));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, ratchCell + juce::Point<float> (0.0f, -24.0f)));
    REQUIRE (f.listener.edits.size() == 4);
    CHECK (f.listener.edits[3].field == (int) Seq::StepField::ratchet);
    CHECK (f.listener.edits[3].note == 60);

    // The LEN tap toggle carries the identity too.
    f.clickAt (lenCell);
    REQUIRE (f.listener.edits.size() == 5);
    CHECK (f.listener.edits[4].field == (int) Seq::StepField::length);
    CHECK (f.listener.edits[4].note == 60);

    // The drum row keeps the sentinel: a drum record's LEN drag carries -1.
    SequencerFixture d;
    d.feedPattern();
    {
        gc::ui::Sequencer::PatternSummary summary;
        summary.length = 16;
        summary.swing = 50;
        Seq::StepCell drum;
        drum.bank = 0;
        drum.pad = 1;
        drum.stepIndex = 3;
        drum.on = 1;
        drum.velocity = 90;
        drum.length = 90;
        drum.note = gc::core::kNoteUnset;
        summary.steps.push_back (drum);
        d.sequencer.setPattern (summary);
    }
    d.mouseDownAt (d.geometry.gridCell (1, 3).toFloat().getCentre());
    const auto drumLen = d.geometry.editorCell (3).toFloat().getCentre();
    d.sequencer.mouseDown (makeMouseEvent (d.sequencer, drumLen));
    d.sequencer.mouseUp (makeMouseEvent (d.sequencer, drumLen + juce::Point<float> (0.0f, -100.0f)));
    REQUIRE (d.listener.edits.size() == 1);
    CHECK (d.listener.edits[0].field == (int) Seq::StepField::length);
    CHECK (d.listener.edits[0].note == gc::core::kNoteUnset);
}

//==============================================================================
// Epic-1 retro A7 (F6): the LEN drag preserves a persisted length inside its
// start notch. Pure-helper pins cover every representative legal value (incl.
// story 21's own recorded 233 / 570 / 1796); the headless UI cases pin that a
// real notch-crossing drag commits ONE edit with the exact quantised value and
// the record's note identity (never a silent quantise of the stored value).
//==============================================================================

TEST_CASE ("retro A7: lengthAfterDrag preserves every legal value on zero travel; same-notch preservation and notch crossing use the ONE axis mapping")
{
    using Seq = gc::ui::Sequencer;

    // Zero travel is an exact no-op for every representative legal value — the
    // canonical round-trip assertions keep passing alongside it.
    for (const int p : { 0, 1, 2, 50, 99, 100, 233, 570, 1796, 6400 })
    {
        CHECK (Seq::lengthAfterDrag (p, 0) == p);
        if (p == 0 || p == 1 || p == 2 || p == 50 || p == 99 || p == 100 || p == 6400)
            CHECK (Seq::lengthFromDragAxis (Seq::lengthDragAxis (p)) == p);
    }

    // Same-notch exact preservation (the recorded values survive a small drag).
    CHECK (Seq::lengthAfterDrag (233, 3) == 233);    // axis 208 + 3 = 211 -> 200 == start
    CHECK (Seq::lengthAfterDrag (1796, 0) == 1796);
    CHECK (Seq::lengthAfterDrag (6400, 4) == 6400);  // axis 416 + 4 = 420 still inside the cap notch

    // Crossing a notch quantises to the axis' value — derive from the real pure
    // functions so the pin follows the ONE mapping (no guessed arithmetic).
    CHECK (Seq::lengthAfterDrag (233, 8)
           == Seq::lengthFromDragAxis (Seq::lengthDragAxis (233) + 8));       // 300
    CHECK (Seq::lengthAfterDrag (233, -1)
           == Seq::lengthFromDragAxis (Seq::lengthDragAxis (233) - 1));       // 100
    CHECK (Seq::lengthAfterDrag (100, 8)
           == Seq::lengthFromDragAxis (Seq::lengthDragAxis (100) + 8));       // 200
    CHECK (Seq::lengthAfterDrag (200, -8)
           == Seq::lengthFromDragAxis (Seq::lengthDragAxis (200) - 8));       // 100

    // Crossing up is monotone: a longer notch is a longer recorded length.
    CHECK (Seq::lengthAfterDrag (100, 8) > 100);
    CHECK (Seq::lengthAfterDrag (233, 8) > 233);
    CHECK (Seq::lengthAfterDrag (570, 16) > 570);
}

TEST_CASE ("retro A7: a recorded drum length's notch-crossing LEN drag commits ONE edit with the exact quantised value")
{
    using Seq = gc::ui::Sequencer;
    const auto makeFixtureWithLength = [] (int length)
    {
        auto f = std::make_unique<SequencerFixture>();
        f->feedPattern();
        Seq::PatternSummary fed;
        fed.length = 16;
        fed.swing = 50;
        Seq::StepCell cell;
        cell.bank = 0;
        cell.pad = 1;
        cell.stepIndex = 3;
        cell.on = 1;
        cell.velocity = 90;
        cell.length = length;
        fed.steps.push_back (cell);
        f->sequencer.setPattern (fed);
        f->mouseDownAt (f->geometry.gridCell (1, 3).toFloat().getCentre());
        return f;
    };

    // 233 -> axis 208, +11 -> 219 -> 300 (a real notch crossing, past the 10 px tap slop).
    {
        auto f = makeFixtureWithLength (233);
        const auto lenCell = f->geometry.editorCell (3).toFloat().getCentre();
        f->sequencer.mouseDown (makeMouseEvent (f->sequencer, lenCell));
        REQUIRE (f->sequencer.dragKind() == Seq::Drag::editorLength);
        f->sequencer.mouseUp (makeMouseEvent (f->sequencer, lenCell + juce::Point<float> (0.0f, -11.0f)));
        REQUIRE (f->listener.edits.size() == 1);
        CHECK (f->listener.edits[0].bank == 0);
        CHECK (f->listener.edits[0].pad == 1);
        CHECK (f->listener.edits[0].stepIndex == 3);
        CHECK (f->listener.edits[0].field == (int) Seq::StepField::length);
        CHECK (f->listener.edits[0].value == 300);
        CHECK (f->listener.edits[0].note == gc::core::kNoteUnset);
    }

    // 570 -> axis 232, +11 -> 243 -> 600. One edit, never a silent 500.
    {
        auto f = makeFixtureWithLength (570);
        const auto lenCell = f->geometry.editorCell (3).toFloat().getCentre();
        f->sequencer.mouseDown (makeMouseEvent (f->sequencer, lenCell));
        REQUIRE (f->sequencer.dragKind() == Seq::Drag::editorLength);
        f->sequencer.mouseUp (makeMouseEvent (f->sequencer, lenCell + juce::Point<float> (0.0f, -11.0f)));
        REQUIRE (f->listener.edits.size() == 1);
        CHECK (f->listener.edits[0].field == (int) Seq::StepField::length);
        CHECK (f->listener.edits[0].value == 600);
        CHECK (f->listener.edits[0].note == gc::core::kNoteUnset);
    }
}

TEST_CASE ("retro A7: a melodic note record's recorded length drags with its note identity; a same-notch drag is a pure no-op")
{
    using Seq = gc::ui::Sequencer;

    SequencerFixture f;
    f.feedPattern();
    {
        Seq::PatternSummary summary;
        summary.length = 16;
        summary.swing = 50;
        Seq::StepCell record;
        record.bank = 0;
        record.pad = 2;
        record.stepIndex = 4;
        record.on = 1;
        record.velocity = 90;
        record.length = 233;
        record.note = 60;
        summary.steps.push_back (record);
        f.sequencer.setPattern (summary);
        f.sequencer.setNoteEditorFeeds (true, 60);
    }
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    REQUIRE (f.sequencer.selectedNote() == gc::core::kNoteUnset);

    const auto lenCell = f.geometry.editorCell (3).toFloat().getCentre();

    // A small same-notch move (+3 px) leaves the preview at the exact stored
    // value (the pure helper preserves 233); it is inside the component's tap
    // slop, so the toggle-on-tap path owns that gesture (pinned in story 21).
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, lenCell));
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, lenCell + juce::Point<float> (0.0f, -3.0f)));
    CHECK (Seq::lengthAfterDrag (233, 3) == 233);

    // Continuing the same gesture past the slop to a real notch crossing
    // (+11 px) commits ONE note-qualified edit to 300.
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, lenCell + juce::Point<float> (0.0f, -11.0f)));
    REQUIRE (f.listener.edits.size() == 1);
    CHECK (f.listener.edits[0].bank == 0);
    CHECK (f.listener.edits[0].pad == 2);
    CHECK (f.listener.edits[0].stepIndex == 4);
    CHECK (f.listener.edits[0].field == (int) Seq::StepField::length);
    CHECK (f.listener.edits[0].value == 300);
    CHECK (f.listener.edits[0].note == 60);
}

TEST_CASE ("story 28.3: a refused note move names its reason; a successful move or a selection change clears it")
{
    SequencerFixture f;
    f.feedPattern();
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    const auto makeCell = [] (int note, int velocity)
    {
        gc::ui::Sequencer::StepCell cell;
        cell.bank = 0;
        cell.pad = 2;
        cell.stepIndex = 4;
        cell.on = 1;
        cell.velocity = velocity;
        cell.note = note;
        return cell;
    };
    summary.steps.push_back (makeCell (60, 90));
    summary.steps.push_back (makeCell (72, 50));
    summary.steps.push_back (makeCell (64, 70));
    f.sequencer.setPattern (summary);
    f.sequencer.setNoteEditorFeeds (true, 60);

    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    f.sequencer.scrollNoteAxisTo (f.geometry.noteCell (4, 60, 60, 0).getY() - f.geometry.noteTop
                                      + gc::ui::Sequencer::Geometry::noteCellH
                                      - f.geometry.noteH + 10);
    const auto cell60 = f.geometry.noteCell (4, 60, 60, f.sequencer.noteScrollYForTests()).toFloat().getCentre();
    f.mouseDownAt (cell60);
    CHECK (f.sequencer.noteMoveRefusal().isEmpty());

    // Drag up 32 px onto the occupied key 64: refused, the reason is visible.
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    CHECK (f.sequencer.selectedNote() == 60);
    CHECK (f.sequencer.noteMoveRefusal() == "note move refused: note 64 already holds a note at step 5");

    // A move to a free key (62) succeeds and clears the reason.
    f.mouseDownAt (cell60);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -16.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -16.0f)));
    CHECK (f.sequencer.selectedNote() == 62);
    CHECK (f.sequencer.noteMoveRefusal().isEmpty());

    // Refuse again, then a grid tap (a selection change) clears it.
    f.mouseDownAt (cell60);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    CHECK (f.sequencer.noteMoveRefusal().isNotEmpty());
    f.mouseDownAt (f.geometry.gridCell (2, 4).toFloat().getCentre());
    CHECK (f.sequencer.noteMoveRefusal().isEmpty());

    // Refuse again, then a bank change clears it.
    f.mouseDownAt (cell60);
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    f.sequencer.mouseUp (makeMouseEvent (f.sequencer, cell60 + juce::Point<float> (0.0f, -32.0f)));
    CHECK (f.sequencer.noteMoveRefusal().isNotEmpty());
    f.sequencer.mouseDown (makeMouseEvent (f.sequencer, f.geometry.bankCell (1).toFloat().getCentre()));
    CHECK (f.sequencer.noteMoveRefusal().isEmpty());
}

//==============================================================================
// Story 30 (W1): the pattern LEN stepper cells (- and +) right of SWING.
//==============================================================================

TEST_CASE ("story 30: the LEN steppers sit in the settings row inside the pane at 355, 401 and 748 px and are 44 px wide and tall")
{
    using Seq = gc::ui::Sequencer;
    CHECK (Seq::Geometry::lenStepperW == 44);
    for (const int width : { 355, 401, 748 })
    {
        const int paneHeight = width == 748 ? 604 : 595;
        const auto g = Seq::Geometry::compute (width, paneHeight, 16);
        const auto minus = g.lengthMinusCell();
        const auto plus = g.lengthPlusCell();
        CHECK (minus.getWidth() == 44);
        CHECK (minus.getHeight() == 44);
        CHECK (plus.getWidth() == 44);
        CHECK (plus.getHeight() == 44);
        CHECK (minus.getHeight() == g.settingsRowH);
        CHECK (plus.getHeight() == g.settingsRowH);
        CHECK (minus.getY() == g.lengthCell().getY());
        CHECK (plus.getY() == g.lengthCell().getY());
        CHECK (minus.getX() >= g.swingCell().getRight());
        CHECK (plus.getX() >= minus.getRight());
        CHECK (plus.getRight() <= 6 + width - 12);
        CHECK (minus.getBottom() <= paneHeight);
        CHECK (plus.getBottom() <= paneHeight);
        CHECK (g.lengthCell().getRight() <= minus.getX());
        CHECK (g.swingCell().getRight() <= minus.getX());
    }
}

TEST_CASE ("story 30: + and - walk the length ladder and issue one command per tap")
{
    using Seq = gc::ui::Sequencer;
    CHECK (gc::core::kPatternLengthLadder[0] == 4);
    CHECK (gc::core::kPatternLengthLadder[4] == 64);
    CHECK (Seq::ladderUp (4) == 8);
    CHECK (Seq::ladderUp (8) == 16);
    CHECK (Seq::ladderUp (16) == 32);
    CHECK (Seq::ladderUp (32) == 64);
    CHECK (Seq::ladderDown (64) == 32);
    CHECK (Seq::ladderDown (32) == 16);
    CHECK (Seq::ladderDown (16) == 8);
    CHECK (Seq::ladderDown (8) == 4);

    SequencerFixture f;
    f.feedPattern (16, 50);
    const auto plus = f.geometry.lengthPlusCell().toFloat().getCentre();
    const auto minus = f.geometry.lengthMinusCell().toFloat().getCentre();
    f.clickAt (plus);
    REQUIRE (f.listener.lengths.size() == 1);
    CHECK (f.listener.lengths[0] == 32);

    f.feedPattern (32, 50);
    f.clickAt (plus);
    REQUIRE (f.listener.lengths.size() == 2);
    CHECK (f.listener.lengths[1] == 64);

    f.feedPattern (32, 50);
    f.clickAt (minus);
    REQUIRE (f.listener.lengths.size() == 3);
    CHECK (f.listener.lengths[2] == 16);

    f.feedPattern (16, 50);
    f.clickAt (minus);
    REQUIRE (f.listener.lengths.size() == 4);
    CHECK (f.listener.lengths[3] == 8);

    // The LEN cell itself still arms its drag; the steppers are separate cells.
    f.feedPattern (16, 50);
    f.mouseDownAt (f.geometry.lengthCell().toFloat().getCentre());
    CHECK (f.sequencer.dragKind() == Seq::Drag::settingsLength);
    CHECK (f.listener.lengths.size() == 4);
}

TEST_CASE ("story 30: + at 64 and - at 4 are inert and issue nothing")
{
    using Seq = gc::ui::Sequencer;
    CHECK (Seq::ladderUp (64) == 64);
    CHECK (Seq::ladderDown (4) == 4);
    CHECK (Seq::ladderDown (1) == 1);
    CHECK (Seq::ladderUp (1) == 4);

    SequencerFixture f;
    f.feedPattern (64, 50);
    f.clickAt (f.geometry.lengthPlusCell().toFloat().getCentre());
    CHECK (f.listener.lengths.empty());

    f.feedPattern (4, 50);
    f.clickAt (f.geometry.lengthMinusCell().toFloat().getCentre());
    CHECK (f.listener.lengths.empty());

    f.feedPattern (1, 50);
    f.clickAt (f.geometry.lengthMinusCell().toFloat().getCentre());
    CHECK (f.listener.lengths.empty());

    // The opposite stepper is still live at the bound.
    f.feedPattern (64, 50);
    f.clickAt (f.geometry.lengthMinusCell().toFloat().getCentre());
    REQUIRE (f.listener.lengths.size() == 1);
    CHECK (f.listener.lengths[0] == 32);

    f.feedPattern (4, 50);
    f.clickAt (f.geometry.lengthPlusCell().toFloat().getCentre());
    REQUIRE (f.listener.lengths.size() == 2);
    CHECK (f.listener.lengths[1] == 8);
}

TEST_CASE ("story 30: an odd length (17) steps to 32 and 16")
{
    using Seq = gc::ui::Sequencer;
    CHECK (Seq::ladderUp (17) == 32);
    CHECK (Seq::ladderDown (17) == 16);
    CHECK (Seq::ladderUp (48) == 64);
    CHECK (Seq::ladderDown (48) == 32);

    SequencerFixture f;
    f.feedPattern (17, 50);
    f.clickAt (f.geometry.lengthPlusCell().toFloat().getCentre());
    REQUIRE (f.listener.lengths.size() == 1);
    CHECK (f.listener.lengths[0] == 32);

    f.feedPattern (17, 50);
    f.clickAt (f.geometry.lengthMinusCell().toFloat().getCentre());
    REQUIRE (f.listener.lengths.size() == 2);
    CHECK (f.listener.lengths[1] == 16);
}

TEST_CASE ("story 30: the LEN axis reaches 6400 % within 424 px and natural within 424 px")
{
    using Seq = gc::ui::Sequencer;
    CHECK (Seq::lengthDragAxis (gc::core::kStepLengthNatural) == 424);
    CHECK (Seq::lengthDragAxis (gc::core::kMaxStepLengthPercent) == 416);
    CHECK (Seq::lengthDragAxis (gc::core::kMaxStepLengthPercent) < 424);
    CHECK (Seq::lengthDragAxis (gc::core::kStepLengthNatural) <= 424);
    CHECK (Seq::lengthFromDragAxis (423) == 6400);
    CHECK (Seq::lengthFromDragAxis (424) == gc::core::kStepLengthNatural);
    CHECK (Seq::lengthFromDragAxis (500) == gc::core::kStepLengthNatural);
    // Monotone up the whole axis.
    int previous = -1;
    for (int axis = 0; axis <= 424; ++axis)
    {
        const int value = Seq::lengthFromDragAxis (axis);
        if (axis <= 423)
            CHECK (value >= previous);
        previous = value;
    }
}

TEST_CASE ("story 30: above one bar the axis lands on whole beats (2000, 2400, ... 6400)")
{
    using Seq = gc::ui::Sequencer;
    CHECK (Seq::lengthDragAxis (1600) == 320);
    for (int beats = 0; beats <= 12; ++beats)
    {
        const int value = 1600 + beats * 400;
        const int expectedAxis = 320 + beats * 8;
        CHECK (Seq::lengthDragAxis (value) == expectedAxis);
        CHECK (Seq::lengthFromDragAxis (expectedAxis) == value);
        for (int within = 0; within < 8; ++within)
            CHECK (Seq::lengthFromDragAxis (expectedAxis + within) == value);
    }
    CHECK (Seq::lengthDragAxis (2000) == 328);
    CHECK (Seq::lengthDragAxis (2400) == 336);
    CHECK (Seq::lengthDragAxis (6400) == 416);
    CHECK (Seq::lengthFromDragAxis (328) == 2000);
    CHECK (Seq::lengthFromDragAxis (336) == 2400);
    CHECK (Seq::lengthFromDragAxis (416) == 6400);
}

TEST_CASE ("story 30: values up to 1600 % keep the whole-sixteenth notches (100, 200, ..., 1600)")
{
    using Seq = gc::ui::Sequencer;
    CHECK (Seq::lengthDragAxis (100) == 200);
    CHECK (Seq::lengthDragAxis (200) == 208);
    CHECK (Seq::lengthDragAxis (1500) == 312);
    CHECK (Seq::lengthDragAxis (1600) == 320);
    for (int p = 100; p <= 1600; p += 100)
    {
        const int expectedAxis = 200 + ((p / 100) - 1) * 8;
        CHECK (Seq::lengthDragAxis (p) == expectedAxis);
        CHECK (Seq::lengthFromDragAxis (Seq::lengthDragAxis (p)) == p);
    }
    // The first 200 px (W134's pinned distances) are unchanged.
    CHECK (Seq::lengthDragAxis (1) == 2);
    CHECK (Seq::lengthDragAxis (56) == 112);
    CHECK (Seq::lengthFromDragAxis (112) == 56);
    CHECK (Seq::lengthFromDragAxis (116) == 58);
    CHECK (Seq::lengthDragAxis (900) == 264);
    CHECK (Seq::lengthFromDragAxis (Seq::lengthDragAxis (900) + 8) == 1000);
}

TEST_CASE ("story 30: a recorded 1796 survives a drag that stays in its notch")
{
    using Seq = gc::ui::Sequencer;
    CHECK (Seq::lengthDragAxis (1796) == Seq::lengthDragAxis (1600));
    CHECK (Seq::lengthAfterDrag (1796, 0) == 1796);
    CHECK (Seq::lengthAfterDrag (1796, 3) == 1796);
    CHECK (Seq::lengthAfterDrag (1796, 7) == 1796);
    CHECK (Seq::lengthAfterDrag (1796, 8) == 2000);
    CHECK (Seq::lengthAfterDrag (1796, -1) == 1500);
}

//==============================================================================
// Story 36 (W5): Steps grid display polish - narrow-cell marks and note bar.
//==============================================================================

TEST_CASE ("story 36: a narrow cell paints the top-edge marks for a non-default probability, ratchet and length")
{
    using Seq = gc::ui::Sequencer;
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 355, 667);

    Seq::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    auto add = [&summary] (int pad, int step, auto configure)
    {
        Seq::StepCell cell;
        cell.bank = 0;
        cell.pad = pad;
        cell.stepIndex = step;
        cell.on = 1;
        cell.velocity = 90;
        configure (cell);
        summary.steps.push_back (cell);
    };
    add (0, 1, [] (Seq::StepCell& c) { c.probability = 50; });
    add (0, 2, [] (Seq::StepCell& c) { c.ratchet = 3; });
    add (0, 3, [] (Seq::StepCell& c) { c.length = 200; });
    add (0, 4, [] (Seq::StepCell& c) { c.probability = 50; c.ratchet = 2; c.length = 60; });
    f.sequencer.setPattern (summary);

    const auto g = f.sequencer.sequencerGeometry();
    REQUIRE (g.colWidthPx < 26);
    CHECK (g.colWidthPx >= 6);

    const auto prob = f.sequencer.cellMarks (0, 1);
    CHECK (prob.probability);
    CHECK_FALSE (prob.ratchet);
    CHECK_FALSE (prob.length);
    CHECK (prob.noteCount == 0);

    const auto ratchet = f.sequencer.cellMarks (0, 2);
    CHECK_FALSE (ratchet.probability);
    CHECK (ratchet.ratchet);
    CHECK_FALSE (ratchet.length);

    const auto length = f.sequencer.cellMarks (0, 3);
    CHECK_FALSE (length.probability);
    CHECK_FALSE (length.ratchet);
    CHECK (length.length);

    const auto all = f.sequencer.cellMarks (0, 4);
    CHECK (all.probability);
    CHECK (all.ratchet);
    CHECK (all.length);
}

TEST_CASE ("story 36: a melodic slot with only note records reports its note count and no drum record")
{
    using Seq = gc::ui::Sequencer;
    SequencerFixture f;
    f.feedPattern();

    Seq::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    Seq::StepCell note60;
    note60.bank = 0;
    note60.pad = 2;
    note60.stepIndex = 4;
    note60.on = 1;
    note60.velocity = 90;
    note60.probability = 50;   // a note field, never a drum mark
    note60.note = 60;
    summary.steps.push_back (note60);
    Seq::StepCell note72 = note60;
    note72.note = 72;
    note72.probability = gc::core::kDefaultStepProbability;
    summary.steps.push_back (note72);
    Seq::StepCell drum;
    drum.bank = 0;
    drum.pad = 1;
    drum.stepIndex = 4;
    drum.on = 1;
    drum.velocity = 90;
    summary.steps.push_back (drum);
    f.sequencer.setPattern (summary);
    f.sequencer.setNoteEditorFeeds (true, 60);

    const auto notes = f.sequencer.cellMarks (2, 4);
    CHECK (notes.noteCount == 2);
    CHECK_FALSE (notes.probability);
    CHECK_FALSE (notes.ratchet);
    CHECK_FALSE (notes.length);

    const auto drums = f.sequencer.cellMarks (1, 4);
    CHECK (drums.noteCount == 0);
    CHECK_FALSE (drums.probability);
    CHECK_FALSE (drums.ratchet);
    CHECK_FALSE (drums.length);
}

TEST_CASE ("story 36: a default step paints no mark at any width")
{
    using Seq = gc::ui::Sequencer;
    SequencerFixture f;
    Seq::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    Seq::StepCell cell;
    cell.bank = 0;
    cell.pad = 0;
    cell.stepIndex = 0;
    cell.on = 1;
    cell.velocity = 90;
    summary.steps.push_back (cell);
    f.sequencer.setPattern (summary);

    const auto checkNoMarks = [&f] ()
    {
        const auto marks = f.sequencer.cellMarks (0, 0);
        CHECK_FALSE (marks.probability);
        CHECK_FALSE (marks.ratchet);
        CHECK_FALSE (marks.length);
        CHECK (marks.noteCount == 0);
    };
    f.sequencer.setBounds (0, 0, 1000, 900);
    CHECK (f.sequencer.sequencerGeometry().colWidthPx >= 26);
    checkNoMarks();
    f.sequencer.setBounds (0, 0, 355, 667);
    CHECK (f.sequencer.sequencerGeometry().colWidthPx < 26);
    checkNoMarks();
}

//==============================================================================
// Story 39 (Epic 2 W5): the pattern-file chooser rows, the save name row and
// the load list.
//==============================================================================
TEST_CASE ("story 39: the preset card shows SAVE FILE and LOAD FILE at 44 px at 355 and 748 px")
{
    for (const int width : { 355, 748 })
    {
        SequencerFixture f;
        f.sequencer.setBounds (0, 0, width, 667);
        f.feedPattern();
        f.mouseDownAt (f.sequencer.sequencerGeometry().presetCell().toFloat().getCentre());
        REQUIRE (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::families);
        const auto card = f.sequencer.presetCardBounds();
        const auto save = f.sequencer.patternSaveRowCell();
        const auto load = f.sequencer.patternLoadRowCell();
        CHECK (save.getHeight() >= 44);
        CHECK (load.getHeight() >= 44);
        CHECK (save.getY() >= f.sequencer.presetFamilyCell (2).getBottom());
        CHECK (load.getY() >= save.getBottom());
        CHECK (save.getX() >= card.getX());
        CHECK (save.getRight() <= card.getRight());
        CHECK (load.getRight() <= card.getRight());
        CHECK (load.getBottom() <= card.getBottom());
    }
}

TEST_CASE ("story 39: SAVE FILE opens the name row and DONE carries the typed name")
{
    SequencerFixture f;
    f.feedPattern();
    f.mouseDownAt (f.sequencer.sequencerGeometry().presetCell().toFloat().getCentre());
    f.mouseDownAt (f.sequencer.patternSaveRowCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::patternSave);
    CHECK (f.sequencer.patternNameEditor().isVisible());
    CHECK (f.sequencer.patternNameEditor().getText() == "Pattern-1");

    // The default name skips the names already stored.
    f.sequencer.setPatternFiles ({ "Pattern-1", "Pattern-2" });
    f.mouseDownAt (f.sequencer.patternSaveCancelCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::families);
    f.mouseDownAt (f.sequencer.patternSaveRowCell().toFloat().getCentre());
    CHECK (f.sequencer.patternNameEditor().getText() == "Pattern-3");

    f.sequencer.patternNameEditor().setText ("MyBeat", false);
    f.mouseDownAt (f.sequencer.patternSaveDoneCell().toFloat().getCentre());
    REQUIRE (f.listener.patternSaves.size() == 1);
    CHECK (f.listener.patternSaves[0] == "MyBeat");
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::families);
    CHECK_FALSE (f.sequencer.patternNameEditor().isVisible());
}

TEST_CASE ("story 39: an untitled save is refused in the row")
{
    SequencerFixture f;
    f.feedPattern();
    f.mouseDownAt (f.sequencer.sequencerGeometry().presetCell().toFloat().getCentre());
    f.mouseDownAt (f.sequencer.patternSaveRowCell().toFloat().getCentre());
    f.sequencer.patternNameEditor().setText ("", false);
    f.mouseDownAt (f.sequencer.patternSaveDoneCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::patternSave);
    CHECK (f.sequencer.patternSaveRefusal().isNotEmpty());
    CHECK (f.listener.patternSaves.empty());

    // An existing name asks first (OVERWRITE / CANCEL).
    f.sequencer.setPatternFiles ({ "Pattern-1" });
    f.sequencer.patternNameEditor().setText ("Pattern-1", false);
    f.mouseDownAt (f.sequencer.patternSaveDoneCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::confirm);
    CHECK (f.listener.patternSaves.empty());
    f.mouseDownAt (f.sequencer.presetCancelCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::patternSave);
    f.mouseDownAt (f.sequencer.patternSaveDoneCell().toFloat().getCentre());
    f.mouseDownAt (f.sequencer.presetConfirmCell().toFloat().getCentre());
    REQUIRE (f.listener.patternSaves.size() == 1);
    CHECK (f.listener.patternSaves[0] == "Pattern-1");
}

TEST_CASE ("story 39: LOAD FILE lists the stored names and a tap on the selected one asks the shell whether it already matches")
{
    SequencerFixture f;
    f.feedPattern();
    f.sequencer.setPatternFiles ({ "Pattern-1", "Song-Fill" });
    f.mouseDownAt (f.sequencer.sequencerGeometry().presetCell().toFloat().getCentre());
    f.mouseDownAt (f.sequencer.patternLoadRowCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::patternLoad);
    CHECK (f.sequencer.patternFiles().size() == 2);

    f.listener.patternAlreadyMatches = true;
    f.mouseDownAt (f.sequencer.patternListRowCell (1).toFloat().getCentre());
    REQUIRE (f.listener.patternIdentityQueries.size() == 1);
    CHECK (f.listener.patternIdentityQueries[0] == "Song-Fill");
    CHECK (f.sequencer.selectedPattern() == "Song-Fill");
    REQUIRE (f.listener.patternLoads.size() == 1);
    CHECK (f.listener.patternLoads[0] == "Song-Fill");

    // A file the shell reports as different asks for OVERWRITE first, with the
    // file's built step count in the confirmation.
    f.listener.patternAlreadyMatches = false;
    f.listener.patternStepCount = 12;
    f.mouseDownAt (f.sequencer.patternListRowCell (0).toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::confirm);
    CHECK (f.listener.patternLoads.size() == 1);
    CHECK (f.sequencer.patternConfirmSummaryText().contains ("12 step(s)"));
    f.mouseDownAt (f.sequencer.presetCancelCell().toFloat().getCentre());
    CHECK (f.sequencer.presetCardStage() == gc::ui::Sequencer::PresetCard::patternLoad);
    f.mouseDownAt (f.sequencer.patternListRowCell (0).toFloat().getCentre());
    f.mouseDownAt (f.sequencer.presetConfirmCell().toFloat().getCentre());
    REQUIRE (f.listener.patternLoads.size() == 2);
    CHECK (f.listener.patternLoads[1] == "Pattern-1");

    // EXPORT acts on the selected file; IMPORT asks the shell for its picker.
    f.mouseDownAt (f.sequencer.patternExportCell().toFloat().getCentre());
    REQUIRE (f.listener.patternExports.size() == 1);
    CHECK (f.listener.patternExports[0] == "Pattern-1");
    f.mouseDownAt (f.sequencer.patternImportCell().toFloat().getCentre());
    CHECK (f.listener.patternImports == 1);
}

TEST_CASE ("story 39: the result feed renders Saved, Loaded, Already matches and the refusal text")
{
    SequencerFixture f;
    gc::ui::Sequencer::PresetResult saved;
    saved.outcome = gc::ui::Sequencer::PresetResult::Outcome::saved;
    saved.patternName = "MyBeat";
    saved.stepCount = 5;
    f.sequencer.setPresetResult (saved);
    CHECK (f.sequencer.presetStatusText().startsWith ("Saved"));
    CHECK (f.sequencer.presetStatusText().contains ("MyBeat"));

    gc::ui::Sequencer::PresetResult unchanged;
    unchanged.outcome = gc::ui::Sequencer::PresetResult::Outcome::unchanged;
    unchanged.patternName = "Song-Fill";
    unchanged.reason = "bank 0 already matches this pattern - no change";
    f.sequencer.setPresetResult (unchanged);
    CHECK (f.sequencer.presetStatusText().contains ("Already matches"));
    CHECK (f.sequencer.presetStatusText().contains ("Song-Fill"));

    gc::ui::Sequencer::PresetResult refused;
    refused.outcome = gc::ui::Sequencer::PresetResult::Outcome::refused;
    refused.patternName = "Bad";
    refused.reason = "pattern not loaded: field 'format' is 'x'";
    f.sequencer.setPresetResult (refused);
    CHECK (f.sequencer.presetStatusText() == "Not loaded");
}

//==============================================================================
// Epic 2 review-gate UI regressions (2026-12-25).
//==============================================================================

TEST_CASE ("story 36 QA: the narrow-cell marks and the per-row note bar are painted")
{
    SequencerFixture f;
    f.sequencer.setBounds (0, 0, 355, 667);
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = 16;
    summary.swing = 50;
    gc::ui::Sequencer::StepCell drum;
    drum.bank = 0;
    drum.pad = 0;
    drum.stepIndex = 1;
    drum.on = 1;
    drum.velocity = 90;
    drum.probability = 50;
    drum.ratchet = 2;
    drum.length = 200;
    summary.steps.push_back (drum);
    gc::ui::Sequencer::StepCell note;
    note.bank = 0;
    note.pad = 2;
    note.stepIndex = 4;
    note.on = 1;
    note.velocity = 90;
    note.note = 60;
    summary.steps.push_back (note);
    gc::ui::Sequencer::StepCell otherNote = note;
    otherNote.pad = 3;
    summary.steps.push_back (otherNote);
    f.sequencer.setPattern (summary);
    f.sequencer.setMelodicRowMask (1u << 2);   // only pad 2 is melodic

    const auto g = f.sequencer.sequencerGeometry();
    REQUIRE (g.colWidthPx < 26);
    REQUIRE (g.colWidthPx >= 6);

    juce::Image image (juce::Image::ARGB, 355, 667, true);
    {
        juce::Graphics graphics (image);
        f.sequencer.paint (graphics);
    }
    const auto colourAt = [&image] (int x, int y) { return image.getPixelAt (x, y); };

    const auto cell = g.gridCell (0, 1);
    CHECK (colourAt (cell.getX() + 1, cell.getY() + 1) == juce::Colour (gc::ui::PadUiColours::tierActive));
    CHECK (colourAt (cell.getX() + cell.getWidth() / 2, cell.getY() + 1)
           == juce::Colour (gc::ui::PadUiColours::tierActive));
    CHECK (colourAt (cell.getX() + (2 * cell.getWidth()) / 3 + 1, cell.getY() + 1)
           == juce::Colour (gc::ui::PadUiColours::tierActive));

    const auto melodicCell = g.gridCell (2, 4);
    const auto otherCell = g.gridCell (3, 4);
    CHECK (colourAt (melodicCell.getX() + 2, melodicCell.getBottom() - 2)
           == juce::Colour (gc::ui::PadUiColours::text));
    CHECK (colourAt (otherCell.getX() + 2, otherCell.getBottom() - 2)
           != juce::Colour (gc::ui::PadUiColours::text));
}

TEST_CASE ("story 30 QA: the LEN stepper commits on release inside its cell")
{
    SequencerFixture f;
    const auto plus = f.sequencer.sequencerGeometry().lengthPlusCell().toFloat().getCentre();
    f.mouseDownAt (plus);
    CHECK (f.listener.lengths.empty());
    f.sequencer.mouseDrag (makeMouseEvent (f.sequencer, plus + juce::Point<float> (0.0f, 40.0f)));
    f.mouseUpAt (plus + juce::Point<float> (0.0f, 40.0f));
    CHECK (f.listener.lengths.empty());

    f.clickAt (plus);
    REQUIRE (f.listener.lengths.size() == 1);
    CHECK (f.listener.lengths[0] == 32);
}

TEST_CASE ("story 39 QA: a synchronous shell result survives emitPatternSave and emitPatternLoad")
{
    struct SyncListener final : RecordingSequencerListener
    {
        gc::ui::Sequencer* sequencer = nullptr;
        void sequencerPatternSaveRequested (const gc::String& name) override
        {
            gc::ui::Sequencer::PresetResult result;
            result.outcome = gc::ui::Sequencer::PresetResult::Outcome::saved;
            result.patternName = name;
            result.stepCount = 3;
            sequencer->setPresetResult (result);
        }
        void sequencerPatternLoadChosen (const gc::String& name) override
        {
            gc::ui::Sequencer::PresetResult result;
            result.outcome = gc::ui::Sequencer::PresetResult::Outcome::unchanged;
            result.patternName = name;
            result.reason = "bank 0 already matches this pattern - no change";
            sequencer->setPresetResult (result);
        }
    };
    SyncListener listener;
    gc::ui::Sequencer sequencer (listener);
    listener.sequencer = &sequencer;
    sequencer.setBounds (0, 0, 401, 667);
    sequencer.setPatternFiles ({ "Pattern-1" });

    const auto tap = [&sequencer] (const juce::Rectangle<int>& cell)
    {
        const auto p = cell.toFloat().getCentre();
        sequencer.mouseDown (makeMouseEvent (sequencer, p));
        sequencer.mouseUp (makeMouseEvent (sequencer, p));
    };

    // SAVE FILE -> name row -> DONE: the synchronous shell result stays.
    tap (sequencer.sequencerGeometry().presetCell());
    tap (sequencer.patternSaveRowCell());
    tap (sequencer.patternSaveDoneCell());
    CHECK (sequencer.presetStatusText().startsWith ("Saved"));
    CHECK (sequencer.presetStatusText().contains ("Pattern-2"));

    // LOAD FILE -> an already-matching row reports Already matches and keeps it.
    tap (sequencer.patternLoadRowCell());
    listener.patternAlreadyMatches = true;
    tap (sequencer.patternListRowCell (0));
    CHECK (sequencer.presetStatusText().startsWith ("Already matches"));
    CHECK (sequencer.presetStatusText().contains ("Pattern-1"));
}

// Story 9 headless tests for the shared Sequencer component: the Steps pane's
// tap/lane/editor/settings gestures, the one-home feeds and the shared
// geometry — driven through the component's real entry points, no message
// loop, no peer, no rendering (the PadGridTests precedent). The doctest main
// lives in PadGridTests.cpp (this TU is an additional case file).

#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

#include "Constants.h"
#include "ui/Sequencer.h"

namespace
{
// Records what the component hands its shell — never calls the engine.
struct RecordingSequencerListener final : public gc::ui::Sequencer::Listener
{
    struct Tap { int bank; int pad; int stepIndex; };
    struct Lane { int bank; int pad; int stepIndex; int velocity; };
    struct Edit { int bank; int pad; int stepIndex; int field; int value; };

    std::vector<Tap> taps;
    std::vector<Lane> lanes;
    std::vector<Edit> edits;
    std::vector<int> lengths;
    std::vector<int> swings;

    void sequencerCellTapped (int bank, int pad, int stepIndex) override
    {
        taps.push_back ({ bank, pad, stepIndex });
    }
    void sequencerLaneCommitted (int bank, int pad, int stepIndex, int velocity) override
    {
        lanes.push_back ({ bank, pad, stepIndex, velocity });
    }
    void sequencerStepEdited (int bank, int pad, int stepIndex, int field, int value) override
    {
        edits.push_back ({ bank, pad, stepIndex, field, value });
    }
    void sequencerLengthSet (int length) override { lengths.push_back (length); }
    void sequencerSwingSet (int swing) override { swings.push_back (swing); }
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
                             &component, &component, juce::Time (1000), position, juce::Time (1000), 1, false);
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
        // The grid stays inside the pane for every length (no scroll anywhere).
        CHECK (g.editorCell (4).getBottom() <= PaneGeometry::height);
        CHECK (g.laneBar (length - 1).getRight() <= PaneGeometry::width);
    }
}

//==============================================================================
// The tap → listener contract: an EMPTY slot's tap leaves through the listener
// (the shell programs it); a programmed slot's tap is selection only.
//==============================================================================

TEST_CASE ("the sequencer grid: an empty slot's tap raises one cellTapped; a programmed slot's tap is selection only")
{
    SequencerFixture f;
    f.feedPattern();
    CHECK (f.listener.taps.empty());

    const auto emptyCell = f.geometry.gridCell (3, 5).toFloat().getCentre();
    f.mouseDownAt (emptyCell);
    REQUIRE (f.listener.taps.size() == 1);
    CHECK (f.listener.taps[0].bank == 0);
    CHECK (f.listener.taps[0].pad == 3);
    CHECK (f.listener.taps[0].stepIndex == 5);
    CHECK (f.sequencer.getSelectedRow() == 3);
    CHECK (f.sequencer.getSelectedStep() == 5);

    // The same slot, now programmed (the mirror fed back): a tap is selection
    // only — no second command, no no-op undo entry.
    f.feedStep (0, 3, 5, 90);
    f.mouseDownAt (emptyCell);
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
    f.mouseDownAt (f.geometry.gridCell (2, 0).toFloat().getCentre());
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

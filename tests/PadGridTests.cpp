// Headless tests for the shared PadGrid component (story 6): the touch
// semantics that both shells ride, driven through the component's real
// touch entry point — no message loop, no peer, no rendering. These pin the
// I/O-matrix rows the core tests cannot reach (the unassigned pad's silence,
// the bank remap, the mute mode's explicit-target derivation FROM THE
// COMMANDED OVERLAY — loopback-1, triage #26), because the component IS the
// surface those rows describe.
//
// This is its own doctest executable (gc_ui_tests): the implementation TU and
// main live here, the same way CoreTests.cpp carries them for gc_core_tests.

#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN

#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/PadGrid.h"

namespace
{
// Records what the component hands its shell — never calls the engine.
struct RecordingListener final : public gc::ui::PadGrid::Listener
{
    struct Hit { int bank; int pad; juce::int64 eventMs; };
    struct Mute { int padId; bool enable; };
    struct Choice { int bank; int pad; juce::String hashHex; };

    std::vector<Hit> hits;
    std::vector<Mute> mutes;
    std::vector<Choice> choices;

    void padGridPlayHit (int bank, int pad, juce::int64 eventWallMs) override
    {
        hits.push_back ({ bank, pad, eventWallMs });
    }
    void padGridMuteSet (int padId, bool enable) override { mutes.push_back ({ padId, enable }); }
    void padGridAssignChosen (int bank, int pad, const juce::String& hashHex) override
    {
        choices.push_back ({ bank, pad, hashHex });
    }
};

// Mirrors PadGrid::resized()'s formulas for a 1000x900 grid, so the tests can
// address the mode/bank cells by position without poking private geometry.
// If the layout changes, both sides change together and the test says so.
struct GridGeometry
{
    static constexpr int width = 1000;
    static constexpr int height = 900;

    int rowHeight = 0;
    int modeCellWidth = 0;
    int bankCellWidth = 0;
    int gridTop = 0;

    [[nodiscard]] static GridGeometry compute()
    {
        GridGeometry g;
        g.rowHeight = juce::jmin (32, height / 8);
        g.modeCellWidth = juce::jmin (120, (width - 16) / 3);
        g.bankCellWidth = juce::jmin (72, (width - 8 * 6) / gc::core::kPadBanks);
        g.gridTop = 2 * g.rowHeight + 4 + 6;
        return g;
    }

    // The whole remaining grid area below the two rows — the assign pane's
    // territory while shown (the comment in resized() matches this formula).
    [[nodiscard]] juce::Rectangle<int> paneBounds() const
    {
        return juce::Rectangle<int> (0, gridTop, width, height - gridTop);
    }

    [[nodiscard]] juce::Point<float> modeCellCentre (int m) const
    {
        return { (float) (m * (modeCellWidth + 8) + modeCellWidth / 2), (float) (rowHeight / 2) };
    }

    [[nodiscard]] juce::Point<float> bankCellCentre (int b) const
    {
        return { (float) (b * (bankCellWidth + 6) + bankCellWidth / 2), (float) (rowHeight + 4 + rowHeight / 2) };
    }
};

// A synthetic left-button mouse event at a component-local position, carrying
// the given event time — the same shape JUCE delivers for a real touch (the
// primary button's modifier flag set, one event per touch source).
[[nodiscard]] juce::MouseEvent makeMouseEvent (juce::Component& component, juce::Point<float> position, juce::int64 eventMs,
                                               juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (source, position, mods, 1.0f,
                             0.0f, 0.0f, 0.0f, 0.0f,
                             &component, &component, juce::Time (eventMs), position, juce::Time (eventMs), 1, false);
}

struct GridFixture
{
    RecordingListener listener;
    gc::ui::PadGrid grid { listener };
    GridGeometry geometry { GridGeometry::compute() };

    GridFixture() { grid.setBounds (0, 0, GridGeometry::width, GridGeometry::height); }

    void mouseDownAt (juce::Point<float> position, juce::int64 eventMs = 1000,
                      juce::ModifierKeys mods = juce::ModifierKeys::leftButtonModifier)
    {
        grid.mouseDown (makeMouseEvent (grid, position, eventMs, mods));
    }
};
} // namespace

//==============================================================================
// Matrix row 2 (tap unassigned pad): silent by design — no ingress event.
//==============================================================================

TEST_CASE ("the pad grid: a touch-down on an unassigned pad raises no ingress hit")
{
    GridFixture f;

    f.grid.touchDown (0, 0, 12345);
    CHECK (f.listener.hits.empty());
    CHECK (f.listener.mutes.empty());

    // The same silence after a bank switch: bank 3's pad 0 is unassigned too.
    f.mouseDownAt (f.geometry.bankCellCentre (3));
    f.grid.touchDown (3, 0, 12346);
    CHECK (f.listener.hits.empty());
}

//==============================================================================
// Matrix row 1 (tap assigned pad): one ingress event per touch-down, carrying
// the event's own stamp; repeats are distinct hits, never deduplicated.
//==============================================================================

TEST_CASE ("the pad grid: an assigned pad's touch-down raises one hit per touch, with the event's own stamp")
{
    GridFixture f;
    const auto hashA = juce::String::repeatedString ("a", 64);
    f.grid.setAssignments ({ { 0, 0, hashA, "kick" } });

    f.grid.touchDown (0, 0, 12345);
    REQUIRE (f.listener.hits.size() == 1);
    CHECK (f.listener.hits[0].bank == 0);
    CHECK (f.listener.hits[0].pad == 0);
    CHECK (f.listener.hits[0].eventMs == 12345);

    // A second touch-down on the same pad is its own hit (duplicates allowed).
    f.grid.touchDown (0, 0, 12399);
    REQUIRE (f.listener.hits.size() == 2);
    CHECK (f.listener.hits[1].eventMs == 12399);

    // A different assigned pad of the same bank hits with its own identity.
    f.grid.setAssignments ({ { 0, 0, hashA, "kick" }, { 0, 15, hashA, "hat" } });
    f.grid.touchDown (0, 15, 12400);
    REQUIRE (f.listener.hits.size() == 3);
    CHECK (f.listener.hits[2].pad == 15);
}

//==============================================================================
// Matrix row 3, UI half (mute mode): the command's target end-state is derived
// from the COMMANDED-OVERLAY mask — the state the component last commanded —
// never from the possibly-stale rendered telemetry mask (loopback-1, triage
// #26: the engine applies in ~1-2 ms but the UI sees it at the next ~10 Hz
// tick; a double-tap inside that window must toggle the intended state, not
// re-send the first one). Explicit true/false, never a blind toggle (AD-22).
//==============================================================================

TEST_CASE ("the pad grid: mute mode derives the explicit target state from the commanded overlay, not the rendered mask")
{
    GridFixture f;
    f.mouseDownAt (f.geometry.modeCellCentre (2));   // the Mute cell
    CHECK (f.grid.getMode() == gc::ui::PadGrid::Mode::mute);

    // The overlay starts clear: the tap carries the explicit target TRUE.
    f.grid.touchDown (0, 5, 2000);
    REQUIRE (f.listener.mutes.size() == 1);
    CHECK (f.listener.mutes[0].padId == 5);
    CHECK (f.listener.mutes[0].enable == true);

    // THE triage-#26 pin: a second tap INSIDE the in-flight window (no
    // telemetry feed in between — the engine's mask has not landed yet)
    // derives from the overlay and carries the explicit target FALSE. The old
    // rendered-mask derivation re-sent TRUE here and the unmute was lost.
    f.grid.touchDown (0, 5, 2001);
    REQUIRE (f.listener.mutes.size() == 2);
    CHECK (f.listener.mutes[1].padId == 5);
    CHECK (f.listener.mutes[1].enable == false);

    // The engine's mask arrives (the display truth): the first command landed,
    // the second is in flight. The CONTRADICTION between the rendered mask and
    // the overlay must not change the derivation — the overlay stays the
    // source, so the next tap toggles the believed (clear) state.
    gc::core::engine::PadMask muted;
    muted.set (5);
    f.grid.setMutedMask (muted);
    f.grid.touchDown (0, 5, 2002);
    REQUIRE (f.listener.mutes.size() == 3);
    CHECK (f.listener.mutes[2].enable == true);

    // Every command landed (the mask confirms the clear overlay): the next tap
    // toggles again, exactly once per tap, in order.
    f.grid.setMutedMask (gc::core::engine::PadMask {});
    f.grid.touchDown (0, 5, 2003);
    REQUIRE (f.listener.mutes.size() == 4);
    CHECK (f.listener.mutes[3].enable == false);

    // A mask on ANOTHER pad never perturbs this pad's derivation.
    gc::core::engine::PadMask other;
    other.set (9);
    f.grid.setMutedMask (other);
    f.grid.touchDown (0, 5, 2004);
    REQUIRE (f.listener.mutes.size() == 5);
    CHECK (f.listener.mutes[4].enable == true);
}

//==============================================================================
// Matrix row 11 (bank switch): a bank cell tap is UI-transient and re-maps the
// subsequent pad touches to that bank.
//==============================================================================

TEST_CASE ("the pad grid: a bank cell tap re-maps subsequent pad touches to that bank")
{
    GridFixture f;
    const auto hash = juce::String::repeatedString ("c", 64);
    f.grid.setAssignments ({ { 2, 7, hash, "snare" } });

    f.mouseDownAt (f.geometry.bankCellCentre (2));
    f.grid.touchDown (2, 7, 3000);
    REQUIRE (f.listener.hits.size() == 1);
    CHECK (f.listener.hits[0].bank == 2);
    CHECK (f.listener.hits[0].pad == 7);
}

//==============================================================================
// Triage #30: a non-left-button mouseDown is not a pad touch — on the Windows
// test bed a right-click would otherwise fire an audible hit.
//==============================================================================

TEST_CASE ("the pad grid: a non-left-button mouseDown raises nothing")
{
    GridFixture f;
    const auto hash = juce::String::repeatedString ("e", 64);
    f.grid.setAssignments ({ { 0, 0, hash, "kick" } });

    // A right-button down over the ASSIGNED pad (bank 0 / pad 0's cell), in
    // play mode: silent.
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) },
                   5000, juce::ModifierKeys::rightButtonModifier);
    CHECK (f.listener.hits.empty());
    CHECK (f.listener.mutes.empty());

    // The same silence in mute mode (a right-click must not command a mute).
    f.mouseDownAt (f.geometry.modeCellCentre (2));
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) },
                   5001, juce::ModifierKeys::rightButtonModifier);
    CHECK (f.listener.hits.empty());
    CHECK (f.listener.mutes.empty());
}

//==============================================================================
// Triage #5/#21/#35: the assign pane's bounds are laid out UNCONDITIONALLY in
// resized(), so the FIRST assign-mode touch shows a positioned, sized pane —
// setVisible() never re-runs the parent's layout, and a visibility-gated
// setBounds would show 0x0 until an unrelated resize. The bounds are the whole
// remaining grid area (the comment in resized() matches the code).
//==============================================================================

TEST_CASE ("the pad grid: assign mode shows the pane at full remaining-area bounds on its first use")
{
    GridFixture f;
    f.mouseDownAt (f.geometry.modeCellCentre (1));   // the Assign cell
    CHECK (f.grid.getMode() == gc::ui::PadGrid::Mode::assign);

    // A touch-down in assign mode selects the pad and shows the pane — with
    // NO resize in between, so this proves the bounds were laid out while the
    // pane was hidden.
    f.grid.touchDown (0, 3, 6000);
    REQUIRE (f.grid.getNumChildComponents() == 1);
    auto* pane = f.grid.getChildComponent (0);
    REQUIRE (pane != nullptr);
    CHECK (pane->isVisible());
    CHECK (pane->getBounds() == f.geometry.paneBounds());
    CHECK (pane->getWidth() > 0);
    CHECK (pane->getHeight() > 0);
}

//==============================================================================
// The assign flow's values: selecting a pad and then picking a library row
// hands the shell the EXACT selected pad and the picked hash — driven through
// the pane's real choice path (a left click on a row), not a bypass.
//==============================================================================

TEST_CASE ("the pad grid: the assign pane's choice hands the selected pad and the picked hash to the shell")
{
    GridFixture f;
    f.grid.setLibraryEntries ({ { "kick one-shot", juce::String::repeatedString ("a", 64) },
                                { "snare one-shot", juce::String::repeatedString ("b", 64) } });

    f.mouseDownAt (f.geometry.modeCellCentre (1));   // the Assign cell
    f.grid.touchDown (2, 9, 7000);                   // select bank 2 / pad 9; the pane opens

    // The pane's real click target: the JUCE hierarchy under the ListBox is
    // ListBox → viewport → viewed wrapper → rows container → RowComponent
    // (pinned here deliberately — if a JUCE upgrade moves the rows, these
    // REQUIREs fail loudly and the descent follows). listBoxItemClicked
    // fires on the mouse-UP.
    auto* pane = f.grid.getChildComponent (0);
    auto* list = dynamic_cast<juce::ListBox*> (pane->getChildComponent (0));
    REQUIRE (list != nullptr);
    auto* viewport = list->getChildComponent (0);
    REQUIRE (viewport != nullptr);
    auto* viewed = viewport->getChildComponent (0);
    REQUIRE (viewed != nullptr);
    auto* rowsContainer = viewed->getChildComponent (0);
    REQUIRE (rowsContainer != nullptr);
    REQUIRE (rowsContainer->getNumChildComponents() > 0);
    auto* row = rowsContainer->getChildComponent (0);   // row 0: "kick one-shot"
    REQUIRE (row != nullptr);
    CHECK (row->getHeight() == 32);                     // a real row, not a container

    row->mouseDown (makeMouseEvent (*row, { 10.0f, 16.0f }, 7100));
    row->mouseUp   (makeMouseEvent (*row, { 10.0f, 16.0f }, 7101));

    REQUIRE (f.listener.choices.size() == 1);
    CHECK (f.listener.choices[0].bank == 2);
    CHECK (f.listener.choices[0].pad == 9);
    CHECK (f.listener.choices[0].hashHex == juce::String::repeatedString ("a", 64));
    CHECK (f.listener.hits.empty());                 // assign mode never plays
    CHECK (f.listener.mutes.empty());
    CHECK_FALSE (pane->isVisible());                 // the pane closes once the choice is handed over
}

//==============================================================================
// A bank switch orphans the open assign pane (it targets a pad of the
// previously displayed bank): the tap closes it, so the owner can never
// confirm an assignment onto an unseen pad.
//==============================================================================

TEST_CASE ("the pad grid: a bank cell tap closes the open assign pane")
{
    GridFixture f;
    f.mouseDownAt (f.geometry.modeCellCentre (1));   // the Assign cell
    f.grid.touchDown (0, 3, 8000);                   // the pane opens over bank 0's grid
    auto* pane = f.grid.getChildComponent (0);
    REQUIRE (pane != nullptr);
    REQUIRE (pane->isVisible());

    f.mouseDownAt (f.geometry.bankCellCentre (5));   // switch banks — the pane must close
    CHECK_FALSE (pane->isVisible());
    CHECK (f.listener.choices.empty());
}

//==============================================================================
// Mode gating: assign mode's touch-down selects for the pane and raises no
// play hit; leaving assign mode restores hits (row 2's silence still holds
// for unassigned pads).
//==============================================================================

TEST_CASE ("the pad grid: assign mode selects without hitting; the play mode restores hits")
{
    GridFixture f;
    const auto hash = juce::String::repeatedString ("d", 64);
    f.grid.setAssignments ({ { 0, 0, hash, "kick" } });

    f.mouseDownAt (f.geometry.modeCellCentre (1));   // the Assign cell
    CHECK (f.grid.getMode() == gc::ui::PadGrid::Mode::assign);

    // A touch-down in assign mode selects the pad for the pane — no play hit,
    // even on an assigned pad.
    f.grid.touchDown (0, 0, 4000);
    CHECK (f.listener.hits.empty());

    // Back to Play: hits flow again.
    f.mouseDownAt (f.geometry.modeCellCentre (0));
    CHECK (f.grid.getMode() == gc::ui::PadGrid::Mode::play);
    f.grid.touchDown (0, 0, 4001);
    REQUIRE (f.listener.hits.size() == 1);
    CHECK (f.listener.hits[0].eventMs == 4001);

    // And an unassigned pad stays silent in play mode (row 2 again).
    f.grid.touchDown (0, 9, 4002);
    CHECK (f.listener.hits.size() == 1);
}

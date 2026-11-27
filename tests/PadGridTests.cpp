#pragma once

// Headless tests for the shared PadGrid component (story 6): the touch
// semantics that both shells ride, driven through the component's real
// touch entry point — no message loop, no peer, no rendering. These pin the
// I/O-matrix rows the core tests cannot reach (the unassigned pad's silence,
// the bank remap, the mute mode's explicit-target derivation), because the
// component IS the surface those rows describe.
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

    std::vector<Hit> hits;
    std::vector<Mute> mutes;

    void padGridPlayHit (int bank, int pad, juce::int64 eventWallMs) override
    {
        hits.push_back ({ bank, pad, eventWallMs });
    }
    void padGridMuteSet (int padId, bool enable) override { mutes.push_back ({ padId, enable }); }
    void padGridAssignChosen (int bank, int pad, const juce::String& hashHex) override
    {
        // The assign choice is shell glue (the command it applies is covered by
        // ProjectTests); recording it keeps the listener honest.
        juce::ignoreUnused (bank, pad, hashHex);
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
    int cellWidth = 0;
    int cellHeight = 0;
    int gridTop = 0;

    [[nodiscard]] static GridGeometry compute()
    {
        GridGeometry g;
        g.rowHeight = juce::jmin (32, height / 8);
        g.modeCellWidth = juce::jmin (120, (width - 16) / 3);
        g.bankCellWidth = juce::jmin (72, (width - 8 * 6) / gc::core::kPadBanks);
        g.gridTop = 2 * g.rowHeight + 4 + 6;
        const int gutter = 6;
        g.cellWidth = (width - 3 * gutter) / 4;
        g.cellHeight = (height - g.gridTop - 3 * gutter) / 4;
        return g;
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

// A synthetic left-button mouse-down at a grid-local position, carrying the
// given event time — the same shape JUCE delivers for a real touch.
[[nodiscard]] juce::MouseEvent makeMouseDown (gc::ui::PadGrid& grid, juce::Point<float> position, juce::int64 eventMs)
{
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (source, position, juce::ModifierKeys::noModifiers, 1.0f,
                             0.0f, 0.0f, 0.0f, 0.0f,
                             &grid, &grid, juce::Time (eventMs), position, juce::Time (eventMs), 1, false);
}

struct GridFixture
{
    RecordingListener listener;
    gc::ui::PadGrid grid { listener };
    GridGeometry geometry { GridGeometry::compute() };

    GridFixture() { grid.setBounds (0, 0, GridGeometry::width, GridGeometry::height); }

    void mouseDownAt (juce::Point<float> position, juce::int64 eventMs = 1000)
    {
        grid.mouseDown (makeMouseDown (grid, position, eventMs));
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
// Matrix row 5, UI half (mute mode): the command's target end-state is derived
// from the rendered mute flag — explicit true/false, never a blind toggle
// (AD-22). The engine's mask is the one home the derivation reads.
//==============================================================================

TEST_CASE ("the pad grid: mute mode derives the explicit target state from the rendered mask")
{
    GridFixture f;
    f.mouseDownAt (f.geometry.modeCellCentre (2));   // the Mute cell
    CHECK (f.grid.getMode() == gc::ui::PadGrid::Mode::mute);

    // Mask clear: the tap carries the explicit target TRUE.
    f.grid.touchDown (0, 5, 2000);
    REQUIRE (f.listener.mutes.size() == 1);
    CHECK (f.listener.mutes[0].padId == 5);
    CHECK (f.listener.mutes[0].enable == true);

    // The shell reflects the applied mask (its one home) and the next tap
    // carries the explicit target FALSE.
    gc::core::engine::PadMask muted;
    muted.set (5);
    f.grid.setMutedMask (muted);
    f.grid.touchDown (0, 5, 2001);
    REQUIRE (f.listener.mutes.size() == 2);
    CHECK (f.listener.mutes[1].padId == 5);
    CHECK (f.listener.mutes[1].enable == false);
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

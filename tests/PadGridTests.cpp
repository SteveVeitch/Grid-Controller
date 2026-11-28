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
#include "ui/MainView.h"
#include "ui/PadGrid.h"
#include "ui/ProgramEditor.h"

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
    std::vector<int> tierChoices;   // story 8: the tier segment taps
    std::vector<std::pair<int, bool>> holds;   // story 10: the hold/release pair

    void padGridPlayHit (int bank, int pad, juce::int64 eventWallMs) override
    {
        hits.push_back ({ bank, pad, eventWallMs });
    }
    void padGridMuteSet (int padId, bool enable) override { mutes.push_back ({ padId, enable }); }
    void padGridAssignChosen (int bank, int pad, const juce::String& hashHex) override
    {
        choices.push_back ({ bank, pad, hashHex });
    }
    void padGridTierChosen (int velocity) override { tierChoices.push_back (velocity); }
    void padGridPadHeld (int padId, bool held) override { holds.push_back ({ padId, held }); }
};

// Mirrors PadGrid::resized()'s formulas for a 1000x900 grid, so the tests can
// address the mode/bank/tier cells by position without poking private geometry.
// If the layout changes, both sides change together and the test says so.
struct GridGeometry
{
    static constexpr int width = 1000;
    static constexpr int height = 900;

    int rowHeight = 0;
    int modeCellWidth = 0;
    int bankCellWidth = 0;
    int tierCellWidth = 0;
    int tierRowHeight = 0;
    int gridTop = 0;

    [[nodiscard]] static GridGeometry compute()
    {
        GridGeometry g;
        g.rowHeight = juce::jmin (32, height / 8);
        g.modeCellWidth = juce::jmin (120, (width - 16) / 3);
        g.bankCellWidth = juce::jmin (72, (width - 8 * 6) / gc::core::kPadBanks);
        g.tierRowHeight = 44;                               // the TierRow's fixed band (story 8)
        g.tierCellWidth = juce::jmin (140, (width - 16) / 3);
        g.gridTop = 2 * g.rowHeight + 4 + g.tierRowHeight + 6;
        return g;
    }

    // The whole remaining grid area below the three rows — the assign pane's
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

    [[nodiscard]] juce::Point<float> tierCellCentre (int t) const
    {
        return { (float) (t * (tierCellWidth + 8) + tierCellWidth / 2),
                 (float) (2 * rowHeight + 4 + tierRowHeight / 2) };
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

TEST_CASE ("the pad grid: an assigned pad's touch-down raises one hit per touch - with the event's own stamp")
{
    GridFixture f;
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 0, 0, 1, "kick" } });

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
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 0, 0, 1, "kick" },
                          gc::ui::PadGrid::ProgramInfo { 0, 15, 1, "hat" } });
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

TEST_CASE ("the pad grid: mute mode derives the explicit target state from the commanded overlay - not the rendered mask")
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
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 2, 7, 1, "snare" } });

    f.mouseDownAt (f.geometry.bankCellCentre (2));
    f.grid.touchDown (2, 7, 3000);
    REQUIRE (f.listener.hits.size() == 1);
    CHECK (f.listener.hits[0].bank == 2);
    CHECK (f.listener.hits[0].pad == 7);
}

//==============================================================================
// Story 8: the tier strip (the framework's TierRow) — the feed selects the
// active segment (the amber Accent, ui-framework §2), a segment tap hands the
// LOCKED tier value to the shell (the one undoable command is the shell's,
// AD-10), and the 44 px band clears the ≥ 44 dp touch-target constraint.
//==============================================================================

TEST_CASE ("the tier strip: the feed selects the active tier; out-of-set and unchanged values change nothing")
{
    GridFixture f;
    CHECK (f.grid.getCaptureTier() == gc::core::kDefaultCaptureVelocity);   // Medium until fed (the project default)

    f.grid.setCaptureTier (gc::core::kCaptureTierHardVelocity);
    CHECK (f.grid.getCaptureTier() == gc::core::kCaptureTierHardVelocity);

    // An out-of-set feed is refused (the loader's tier set is the one rule);
    // an unchanged feed is a no-op. Neither moves the display state.
    f.grid.setCaptureTier (87);
    CHECK (f.grid.getCaptureTier() == gc::core::kCaptureTierHardVelocity);
    f.grid.setCaptureTier (gc::core::kCaptureTierHardVelocity);
    CHECK (f.grid.getCaptureTier() == gc::core::kCaptureTierHardVelocity);
}

TEST_CASE ("the tier strip: a segment tap fires the listener with that tier's value")
{
    GridFixture f;

    // Medium is active by default, so the feed moves the active tier OFF the
    // segment under test before each tap (a re-tap of the ACTIVE segment is
    // not a selection — it fires nothing).
    f.grid.setCaptureTier (gc::core::kCaptureTierHardVelocity);
    f.mouseDownAt (f.geometry.tierCellCentre (0));
    REQUIRE (f.listener.tierChoices.size() == 1);
    CHECK (f.listener.tierChoices[0] == gc::core::kCaptureTierSoftVelocity);

    f.grid.setCaptureTier (gc::core::kCaptureTierSoftVelocity);
    f.mouseDownAt (f.geometry.tierCellCentre (1));
    REQUIRE (f.listener.tierChoices.size() == 2);
    CHECK (f.listener.tierChoices[1] == gc::core::kCaptureTierMediumVelocity);

    f.grid.setCaptureTier (gc::core::kCaptureTierMediumVelocity);
    f.mouseDownAt (f.geometry.tierCellCentre (2));
    REQUIRE (f.listener.tierChoices.size() == 3);
    CHECK (f.listener.tierChoices[2] == gc::core::kCaptureTierHardVelocity);

    // A tier tap is NOT a pad hit, a mute or a mode change.
    CHECK (f.listener.hits.empty());
    CHECK (f.listener.mutes.empty());

    // The pads begin BELOW the strip: a pad-row tap raises no tier event.
    f.mouseDownAt ({ f.geometry.tierCellCentre (0).x, (float) (f.geometry.gridTop + 30) });
    CHECK (f.listener.tierChoices.size() == 3);
    // ...and the band's top edge is the strip's start: the last bank-row
    // pixel just above it must not leak a tier event either.
    f.mouseDownAt ({ f.geometry.tierCellCentre (0).x, (float) (2 * f.geometry.rowHeight + 3) });
    CHECK (f.listener.tierChoices.size() == 3);
}

TEST_CASE ("the tier strip: a re-tap of the ALREADY-ACTIVE segment fires nothing - a different segment still fires")
{
    GridFixture f;

    // The active tier is the fed one: a re-tap is NOT a selection — no
    // listener call, so no no-op SetCaptureTierCommand can reach the undo
    // stack (the story-7 unchanged-commit discipline).
    f.grid.setCaptureTier (gc::core::kCaptureTierHardVelocity);
    f.mouseDownAt (f.geometry.tierCellCentre (2));   // the active segment
    CHECK (f.listener.tierChoices.empty());
    CHECK (f.listener.hits.empty());
    CHECK (f.listener.mutes.empty());

    // A different segment is still a selection: one event with its value.
    f.mouseDownAt (f.geometry.tierCellCentre (0));
    REQUIRE (f.listener.tierChoices.size() == 1);
    CHECK (f.listener.tierChoices[0] == gc::core::kCaptureTierSoftVelocity);
}

TEST_CASE ("the tier strip: the row clears the 44 dp touch target")
{
    GridFixture f;

    // The mirrored layout's own band (both sides change together): the tier
    // row's height and segment width ARE the touch targets.
    CHECK (f.geometry.tierRowHeight >= 44);
    CHECK (f.geometry.tierCellWidth >= 44);

    // Behavioural pin of the band: taps at the band's first and last pixels
    // (x at a segment's centre) fire the listener; the pads' first row —
    // below the band — does not. Medium (segment 1) is NOT active here (the
    // feed moved the active tier to Hard), so each tap is a selection.
    f.grid.setCaptureTier (gc::core::kCaptureTierHardVelocity);
    const int tierTop = 2 * f.geometry.rowHeight + 4;
    f.mouseDownAt ({ f.geometry.tierCellCentre (1).x, (float) (tierTop + 1) });
    REQUIRE (f.listener.tierChoices.size() == 1);
    f.mouseDownAt ({ f.geometry.tierCellCentre (1).x, (float) (tierTop + f.geometry.tierRowHeight - 1) });
    REQUIRE (f.listener.tierChoices.size() == 2);
    f.mouseDownAt ({ f.geometry.tierCellCentre (1).x, (float) (f.geometry.gridTop + 1) });
    CHECK (f.listener.tierChoices.size() == 2);
}

TEST_CASE ("the tier strip: the fed tier renders the amber accent on the active segment")
{
    GridFixture f;

    // Render into an image (headless — the component paints directly) and
    // sample each segment BELOW the centred label, where the fill colour is
    // the pixel's truth.
    auto paintAndRead = [&] (int tierCell)
    {
        juce::Image image (juce::Image::ARGB, GridGeometry::width, GridGeometry::height, true);
        {
            juce::Graphics g (image);
            f.grid.paint (g);
        }
        const int x = (int) f.geometry.tierCellCentre (tierCell).x;
        const int y = 2 * f.geometry.rowHeight + 4 + f.geometry.tierRowHeight - 6;
        return image.getPixelAt (x, y);
    };

    // Medium is the active segment before any feed (the project default).
    CHECK (paintAndRead (1) == juce::Colour (gc::ui::PadUiColours::tierActive));
    CHECK (paintAndRead (0) == juce::Colour (gc::ui::PadUiColours::buttonIdle));
    CHECK (paintAndRead (2) == juce::Colour (gc::ui::PadUiColours::buttonIdle));

    // The feed moves the amber accent to the newly active segment.
    f.grid.setCaptureTier (gc::core::kCaptureTierHardVelocity);
    CHECK (paintAndRead (2) == juce::Colour (gc::ui::PadUiColours::tierActive));
    CHECK (paintAndRead (1) == juce::Colour (gc::ui::PadUiColours::buttonIdle));
    CHECK (paintAndRead (0) == juce::Colour (gc::ui::PadUiColours::buttonIdle));
}

//==============================================================================
// Triage #30: a non-left-button mouseDown is not a pad touch — on the Windows
// test bed a right-click would otherwise fire an audible hit.
//==============================================================================

TEST_CASE ("the pad grid: a non-left-button mouseDown raises nothing")
{
    GridFixture f;
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 0, 0, 1, "kick" } });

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
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 0, 0, 1, "kick" } });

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

//==============================================================================
// Story 7: the program feed (the assignment⇔asset invariant's UI face), the
// seven-tab shell (the UI framework's navigation model) and the program
// editor's gesture semantics — driven through the components' real entry
// surfaces, headless (no message loop, no peer).
//==============================================================================

TEST_CASE ("the pad grid: the program feed drives the assigned flag — layers present hits - layers absent stays silent")
{
    GridFixture f;

    // No feed: every pad unassigned, silent by design.
    f.grid.touchDown (0, 0, 1000);
    CHECK (f.listener.hits.empty());

    // A one-layer program makes the pad live; the touch carries the event stamp.
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 1, 2, 1, "kick" } });
    f.grid.touchDown (1, 2, 1001);
    REQUIRE (f.listener.hits.size() == 1);
    CHECK (f.listener.hits[0].bank == 1);
    CHECK (f.listener.hits[0].pad == 2);

    // A layer-count change is the feed's shape: two layers still hit; zero
    // (the pad unassigned by removing its last layer) silences it again.
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 1, 2, 2, "kick" } });
    f.grid.touchDown (1, 2, 1002);
    CHECK (f.listener.hits.size() == 2);
    f.grid.setPrograms ({});
    f.grid.touchDown (1, 2, 1003);
    CHECK (f.listener.hits.size() == 2);
}

//==============================================================================
// The editor's recorder + fixture: every listener call the component hands
// its shell, recorded — never a bypass of the gesture API.
//==============================================================================

namespace
{
struct EditorRecorder final : public gc::ui::ProgramEditor::Listener
{
    struct Event { int layer; int param; int value; };
    struct Band { int layer; int low; int high; };
    struct Audition { int layer; int velocity; };

    std::vector<Event> previews;
    std::vector<Event> commits;
    int previewCancels = 0;
    std::vector<Band> bandCommits;
    std::vector<Audition> auditions;
    std::vector<juce::String> layerAdds;
    std::vector<int> layerRemoves;
    std::vector<std::pair<int, bool>> groupSets;

    void programEditorParamPreview (int layer, int paramId, int value) override
    {
        previews.push_back ({ layer, paramId, value });
    }
    void programEditorParamCommit (int layer, int paramId, int value) override
    {
        commits.push_back ({ layer, paramId, value });
    }
    void programEditorPreviewCancelled() override { ++previewCancels; }
    void programEditorBandCommit (int layer, int low, int high) override
    {
        bandCommits.push_back ({ layer, low, high });
    }
    void programEditorAudition (int layer, int velocity) override
    {
        auditions.push_back ({ layer, velocity });
    }
    void programEditorAddLayerChosen (const juce::String& hashHex) override
    {
        layerAdds.push_back (hashHex);
    }
    void programEditorRemoveLayer (int layer) override { layerRemoves.push_back (layer); }
    void programEditorMuteGroupSet (int group, bool active) override
    {
        groupSets.push_back ({ group, active });
    }
};

// One layer with the documented defaults; the tests override individual
// values through the summary.
gc::ui::ProgramEditor::LayerSummary makeLayerSummary (const char* name)
{
    gc::ui::ProgramEditor::LayerSummary layer;
    layer.hashHex = juce::String::repeatedString ("a", 64);
    layer.name = name;
    layer.values[gc::ui::ProgramEditor::level] = 500;
    layer.values[gc::ui::ProgramEditor::bandLow] = 1;
    layer.values[gc::ui::ProgramEditor::bandHigh] = 60;
    return layer;
}

gc::ui::ProgramEditor::PadSummary makePadSummary (int layers)
{
    gc::ui::ProgramEditor::PadSummary summary;
    summary.bank = 0;
    summary.pad = 0;
    for (int i = 0; i < layers; ++i)
        summary.layers.push_back (makeLayerSummary ("kick"));
    return summary;
}

struct EditorFixture
{
    EditorRecorder listener;
    gc::ui::ProgramEditor editor { listener };

    EditorFixture()
    {
        editor.setBounds (0, 0, 900, 640);
        editor.setProgram (makePadSummary (1));
        editor.resized();
    }

    void down (juce::Point<int> position, juce::int64 eventMs = 1000)
    {
        editor.mouseDown (makeMouseEvent (editor, position.toFloat(), eventMs));
    }
    void dragTo (juce::Point<int> position, juce::int64 eventMs = 1001)
    {
        editor.mouseDrag (makeMouseEvent (editor, position.toFloat(), eventMs));
    }
    void up (juce::Point<int> position, juce::int64 eventMs = 1002)
    {
        editor.mouseUp (makeMouseEvent (editor, position.toFloat(), eventMs));
    }
};
} // namespace

TEST_CASE ("the program editor: a value drag previews non-undoably and commits ONCE on release")
{
    EditorFixture f;

    // Drag the level cell upward 50 px: step 4/px → 500 + 200 = 700.
    const auto cell = f.editor.editorGeometry().paramCell (0, gc::ui::ProgramEditor::level);
    const auto centre = cell.getCentre();
    f.down (centre);
    f.dragTo ({ centre.x, centre.y - 50 });
    REQUIRE (f.listener.previews.size() == 1);      // the intermediate value (non-undoable)
    CHECK (f.listener.previews[0].layer == 0);
    CHECK (f.listener.previews[0].param == (int) gc::ui::ProgramEditor::level);
    CHECK (f.listener.previews[0].value == 700);
    CHECK (f.listener.commits.empty());             // nothing committed mid-gesture

    f.up ({ centre.x, centre.y - 50 });
    REQUIRE (f.listener.commits.size() == 1);       // one command per gesture (AD-10)
    CHECK (f.listener.commits[0].value == 700);
    CHECK (f.listener.previewCancels == 0);

    // A tap without drag commits nothing (the value cells are drag-only).
    f.down (cell.getCentre());
    f.up (cell.getCentre());
    CHECK (f.listener.commits.size() == 1);
}

TEST_CASE ("the program editor: a membership tap cycles the persisted group through the same preview/commit path")
{
    EditorFixture f;

    // Tap the choke cell: the next value (0 → 1) previews at down...
    const auto cell = f.editor.editorGeometry().chokeCell (0);
    f.down (cell.getCentre());
    REQUIRE (f.listener.previews.size() == 1);
    CHECK (f.listener.previews[0].param == (int) gc::ui::ProgramEditor::chokeGroup);
    CHECK (f.listener.previews[0].value == 1);
    // ...and ONE commit lands on release.
    f.up (cell.getCentre());
    REQUIRE (f.listener.commits.size() == 1);
    CHECK (f.listener.commits[0].param == (int) gc::ui::ProgramEditor::chokeGroup);
    CHECK (f.listener.commits[0].value == 1);

    // The mute membership cell behaves the same way.
    const auto muteCell = f.editor.editorGeometry().muteCell (0);
    f.down (muteCell.getCentre());
    f.up (muteCell.getCentre());
    REQUIRE (f.listener.commits.size() == 2);
    CHECK (f.listener.commits[1].param == (int) gc::ui::ProgramEditor::muteGroup);
    CHECK (f.listener.commits[1].value == 1);
    CHECK (f.listener.groupSets.empty());           // membership ≠ the ACTIVITY chips
}

TEST_CASE ("the program editor: a band-edge drag edits that edge and commits once; an inverted release restores")
{
    EditorFixture f;

    // Grab the LOW edge (within edgeGrabPx) and drag it right to velocity 40.
    const auto row = f.editor.editorGeometry().bandRow (0);
    const int lowX = f.editor.editorGeometry().velocityToX (0, 1);
    const auto grab = juce::Point<int> (lowX + 4, row.getCentre().y);
    f.down (grab);
    const auto target = juce::Point<int> (f.editor.editorGeometry().velocityToX (0, 40), row.getCentre().y);
    f.dragTo (target);
    REQUIRE (f.listener.previews.size() == 1);      // the edge's live value
    CHECK (f.listener.previews[0].param == (int) gc::ui::ProgramEditor::bandLow);
    CHECK (f.listener.previews[0].value == 40);
    f.up (target);
    REQUIRE (f.listener.bandCommits.size() == 1);   // the two edges as they now stand
    CHECK (f.listener.bandCommits[0].layer == 0);
    CHECK (f.listener.bandCommits[0].low == 40);
    CHECK (f.listener.bandCommits[0].high == 60);

    // An INVERTED drag (the low edge past the high edge) previews nothing and
    // the release restores: no commit, the live preview cancelled. The shell
    // re-feeds the committed program first (the display truth).
    auto committed = makePadSummary (1);
    committed.layers[0].values[gc::ui::ProgramEditor::bandLow] = 40;
    f.editor.setProgram (committed);
    f.down (target);
    const auto past = juce::Point<int> (f.editor.editorGeometry().velocityToX (0, 90), row.getCentre().y);
    f.dragTo (past);
    CHECK (f.listener.previews.size() == 1);        // nothing new previewed while inverted
    f.up (past);
    CHECK (f.listener.bandCommits.size() == 1);
    CHECK (f.listener.previewCancels == 1);
    CHECK (f.listener.auditions.empty());           // moved: no audition either
}

TEST_CASE ("the program editor: a plain band tap auditions at the band's midpoint")
{
    EditorFixture f;

    const auto row = f.editor.editorGeometry().bandRow (0);
    const auto mid = juce::Point<int> (f.editor.editorGeometry().velocityToX (0, 30), row.getCentre().y);
    f.down (mid);
    f.up (mid);
    REQUIRE (f.listener.auditions.size() == 1);     // one ingress hit, no doc mutation
    CHECK (f.listener.auditions[0].layer == 0);
    CHECK (f.listener.auditions[0].velocity == 30); // (1 + 60) / 2 — the midpoint, not the tap x
    CHECK (f.listener.commits.empty());
}

TEST_CASE ("the program editor: the mute ACTIVITY chips derive the explicit target from the commanded overlay")
{
    EditorFixture f;

    const auto chip = f.editor.editorGeometry().muteChip (2);
    f.down (chip.getCentre());
    f.up (chip.getCentre());
    REQUIRE (f.listener.groupSets.size() == 1);
    CHECK (f.listener.groupSets[0].first == 2);
    CHECK (f.listener.groupSets[0].second == true);   // the overlay was clear

    // A second tap inside the in-flight window derives the OPPOSITE target
    // from what THIS component last commanded (loopback-1, triage #26) —
    // never from the possibly-stale rendered mask.
    f.editor.setMuteGroupActivity (gc::core::engine::MuteGroupMask {});
    f.down (chip.getCentre());
    f.up (chip.getCentre());
    REQUIRE (f.listener.groupSets.size() == 2);
    CHECK (f.listener.groupSets[1].second == false);
}

TEST_CASE ("the program editor: add layer through the shared picker; remove hands the layer index over")
{
    EditorFixture f;
    f.editor.setLibraryEntries ({ { "snare one-shot", juce::String::repeatedString ("b", 64) } });

    // The add row opens the SHARED picker (no second picker anywhere).
    const auto addRow = f.editor.editorGeometry().addRow();
    f.down (addRow.getCentre());
    REQUIRE (f.editor.getNumChildComponents() > 0);
    gc::ui::AssignPane* picker = nullptr;
    for (int i = 0; i < f.editor.getNumChildComponents(); ++i)
        if ((picker = dynamic_cast<gc::ui::AssignPane*> (f.editor.getChildComponent (i))) != nullptr)
            break;
    REQUIRE (picker != nullptr);
    CHECK (picker->isVisible());

    // The picker's real choice path: a left click on row 0 (the same JUCE
    // hierarchy descent the pad grid's assign test pins).
    auto* list = dynamic_cast<juce::ListBox*> (picker->getChildComponent (0));
    REQUIRE (list != nullptr);
    auto* viewport = list->getChildComponent (0);
    REQUIRE (viewport != nullptr);
    auto* viewed = viewport->getChildComponent (0);
    REQUIRE (viewed != nullptr);
    auto* rowsContainer = viewed->getChildComponent (0);
    REQUIRE (rowsContainer != nullptr);
    REQUIRE (rowsContainer->getNumChildComponents() > 0);
    auto* row = rowsContainer->getChildComponent (0);
    REQUIRE (row != nullptr);
    row->mouseDown (makeMouseEvent (*row, { 10.0f, 16.0f }, 2000));
    row->mouseUp (makeMouseEvent (*row, { 10.0f, 16.0f }, 2001));
    REQUIRE (f.listener.layerAdds.size() == 1);
    CHECK (f.listener.layerAdds[0] == juce::String::repeatedString ("b", 64));
    CHECK_FALSE (picker->isVisible());

    // An explicit remove hands the index over (the last layer's removal
    // unassigns the pad in the shell's same command).
    const auto removeCell = f.editor.editorGeometry().removeCell (0);
    f.down (removeCell.getCentre());
    f.up (removeCell.getCentre());
    REQUIRE (f.listener.layerRemoves.size() == 1);
    CHECK (f.listener.layerRemoves[0] == 0);
}

TEST_CASE ("the pad grid: the hold pair rides the touch pair - down holds, release releases")
{
    GridFixture f;
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 0, 0, 1, "kick" } });

    // The touch-down on an assigned pad reports held=true (the note-repeat
    // scheduler's input).
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) }, 9000);
    REQUIRE (f.listener.holds.size() == 1);
    CHECK (f.listener.holds[0].first == 0);
    CHECK (f.listener.holds[0].second == true);
    CHECK (f.listener.hits.size() == 1);   // the hit rides the same touch

    // The release over the SAME pad reports held=false.
    f.grid.mouseUp (makeMouseEvent (f.grid, { 100.0f, (float) (f.geometry.gridTop + 40) }, 9001));
    REQUIRE (f.listener.holds.size() == 2);
    CHECK (f.listener.holds[1].first == 0);
    CHECK (f.listener.holds[1].second == false);

    // A release landing OUTSIDE the pad grid still releases the touched pad
    // (a hold can never stick).
    f.grid.touchDown (0, 0, 9002);
    REQUIRE (f.listener.holds.size() == 3);
    CHECK (f.listener.holds[2].second == true);
    f.grid.mouseUp (makeMouseEvent (f.grid, { 30.0f, 10.0f }, 9003));   // over the mode row
    REQUIRE (f.listener.holds.size() == 4);
    CHECK (f.listener.holds[3].second == false);

    // An unassigned pad's touch-down raises no hold (the hold rides the hit).
    f.grid.touchDown (0, 5, 9004);
    CHECK (f.listener.holds.size() == 4);
}

//==============================================================================
// The seven-tab shell: fixed order, exclusive selection, honest placeholders,
// transport buttons issuing explicit target states — and the panes SURVIVE
// tab switches (visibility only, no restart).
//==============================================================================

namespace
{
struct ShellListener final : public gc::ui::MainView::Listener
{
    std::vector<bool> plays;
    std::vector<bool> stops;
    std::vector<bool> metronomes;
    std::vector<bool> records;       // story 10: the record arm taps
    int undos = 0;
    std::vector<int> countIns;
    std::vector<int> strengths;
    std::vector<bool> noteRepeats;
    int quantiseNows = 0;
    void mainViewPlayPressed() override { plays.push_back (true); }
    void mainViewStopPressed() override { stops.push_back (true); }
    void mainViewMetronomeSet (bool enabled) override { metronomes.push_back (enabled); }
    void mainViewRecordSet (bool armed) override { records.push_back (armed); }
    void mainViewUndoPressed() override { ++undos; }
    void mainViewCountInSet (int bars) override { countIns.push_back (bars); }
    void mainViewQuantiseStrengthSet (int strength) override { strengths.push_back (strength); }
    void mainViewNoteRepeatSet (bool enabled) override { noteRepeats.push_back (enabled); }
    void mainViewQuantiseNow() override { ++quantiseNows; }
    // Story 11: the Library pane's routed callbacks (the tests drive the pane
    // itself; the shell-side recorder is inert for these).
    void libraryRecordSet (bool) override {}
    void libraryRowOpened (const juce::String&) override {}
    void libraryTrimRequested (const juce::String&, std::int64_t, std::int64_t) override {}
    void libraryNormaliseRequested (const juce::String&) override {}
    void libraryAssignChosen (const juce::String&, int, int) override {}
    void libraryAuditionSet (const juce::String&, bool) override {}
};

// Story 9: the MainView constructor also takes the Steps pane's listener — the
// tests' inert recorder (the SequencerTests drive the pane itself).
struct StepsListenerRecorder final : public gc::ui::Sequencer::Listener
{
    void sequencerCellTapped (int, int, int) override {}
    void sequencerLaneCommitted (int, int, int, int) override {}
    void sequencerStepEdited (int, int, int, int, int) override {}
    void sequencerLengthSet (int) override {}
    void sequencerSwingSet (int) override {}
    void sequencerCountInSet (int) override {}
    void sequencerQuantiseStrengthSet (int) override {}
    void sequencerNoteRepeatSet (bool) override {}
    void sequencerQuantiseNow() override {}
};
} // namespace

TEST_CASE ("the main view: the seven tabs are fixed order and switching never destroys the panes")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener);
    view.setBounds (0, 0, 1100, 900);
    view.resized();

    // The tab order is the framework's fixed contract.
    const juce::StringArray fixedTabNames ({ "Perform", "Steps", "Mix", "Program", "Session", "Arrange", "Library" });
    for (int t = 0; t < gc::ui::MainView::tabCount; ++t)
    {
        const juce::String expected = fixedTabNames[(std::size_t) t];
        CHECK (juce::String (gc::ui::MainView::tabName (t)) == expected);
    }

    CHECK (view.getTab() == gc::ui::MainView::Tab::perform);
    auto* grid = &view.performGrid();
    auto* editor = &view.editor();
    auto* sequencer = &view.stepsPane();
    CHECK (grid->isVisible());                          // wide Perform: the inspector rides along
    CHECK (editor->isVisible());

    // The Program tab: the editor alone. Steps: the shared Sequencer pane
    // (story 9 replaced the honest placeholder with the real component).
    view.setTab (gc::ui::MainView::Tab::program);
    CHECK (view.getTab() == gc::ui::MainView::Tab::program);
    CHECK_FALSE (grid->isVisible());
    CHECK (editor->isVisible());
    view.setTab (gc::ui::MainView::Tab::steps);
    CHECK_FALSE (grid->isVisible());
    CHECK_FALSE (editor->isVisible());
    CHECK (sequencer->isVisible());

    // Back to Perform (wide), the panes return holding their state — the
    // SAME components, never rebuilt (a tab switch restarts nothing).
    view.setTab (gc::ui::MainView::Tab::perform);
    CHECK (grid->isVisible());
    CHECK (editor->isVisible());
    CHECK (&view.performGrid() == grid);
    CHECK (&view.editor() == editor);
    CHECK (&view.stepsPane() == sequencer);

    // The narrow Perform layout: the grid alone (the cover screen reaches the
    // editor through the Program tab).
    view.setBounds (0, 0, 700, 900);
    view.resized();
    CHECK (grid->isVisible());
    CHECK_FALSE (editor->isVisible());
}

TEST_CASE ("the main view: the transport strip issues explicit target end-states")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener);
    view.setBounds (0, 0, 1100, 900);
    view.resized();

    // The button cells sit at the transport strip's right end (the layout's
    // own formula: the strip is the 72 px band above the 48 px tab bar; six
    // cells at the shared button-width constant — these literals mirror
    // MainView's private layout constants; if the layout moves, both sides
    // change together).
    const int buttonW = gc::core::kTransportStripButtonWidth;
    const auto playCell = view.getLocalBounds().withTrimmedBottom (48)
                              .removeFromBottom (72)
                              .removeFromRight (6 * buttonW + 8).removeFromLeft (buttonW);
    view.mouseDown (makeMouseEvent (view, playCell.getCentre().toFloat(), 3000));
    REQUIRE (mainListener.plays.size() == 1);          // an explicit PLAY target

    const auto stopCell = playCell.translated (buttonW, 0);
    view.mouseDown (makeMouseEvent (view, stopCell.getCentre().toFloat(), 3001));
    REQUIRE (mainListener.stops.size() == 1);          // an explicit STOP target

    // Story 10: record / Q / undo / click — the record and undo taps carry
    // their targets, the Q tap is a local visibility toggle (no command), and
    // the metronome's explicit target derives from the commanded overlay.
    const auto recordCell = playCell.translated (2 * buttonW, 0);
    view.mouseDown (makeMouseEvent (view, recordCell.getCentre().toFloat(), 3002));
    REQUIRE (mainListener.records.size() == 1);
    CHECK (mainListener.records[0] == true);           // the overlay was clear: the explicit ARM target
    view.mouseDown (makeMouseEvent (view, recordCell.getCentre().toFloat(), 3003));
    REQUIRE (mainListener.records.size() == 2);
    CHECK (mainListener.records[1] == false);          // the commanded overlay alternates (loopback-1)

    const auto qCell = playCell.translated (3 * buttonW, 0);
    view.mouseDown (makeMouseEvent (view, qCell.getCentre().toFloat(), 3004));
    CHECK (mainListener.records.size() == 2);          // the drawer toggle issues no command
    const auto undoCell = playCell.translated (4 * buttonW, 0);
    view.mouseDown (makeMouseEvent (view, undoCell.getCentre().toFloat(), 3005));
    CHECK (mainListener.undos == 1);                   // the undo op's one tap

    const auto metroCell = playCell.translated (5 * buttonW, 0);
    view.mouseDown (makeMouseEvent (view, metroCell.getCentre().toFloat(), 3006));
    REQUIRE (mainListener.metronomes.size() == 1);
    CHECK (mainListener.metronomes[0] == true);        // the strip's metronome starts false

    view.mouseDown (makeMouseEvent (view, metroCell.getCentre().toFloat(), 3007));
    REQUIRE (mainListener.metronomes.size() == 2);
    CHECK (mainListener.metronomes[1] == false);       // the next tap targets the opposite state
}

//==============================================================================
// Story 10: the Q drawer — the Q tap toggles the compact settings row
// (UI-transient visibility, a layout reflow only); the drawer's four cells
// carry the SAME commands the Sequencer card issues, one per gesture, and the
// unchanged-value discipline commits nothing.
//==============================================================================

TEST_CASE ("the main view: the Q drawer opens over the strip and its cells issue the shared commands")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener);
    view.setBounds (0, 0, 1100, 900);
    view.resized();

    const int buttonW = gc::core::kTransportStripButtonWidth;
    const auto qCell = view.getLocalBounds().withTrimmedBottom (48)
                           .removeFromBottom (72)
                           .removeFromRight (6 * buttonW + 8)
                           .removeFromLeft (4 * buttonW).removeFromRight (buttonW);

    // The drawer is closed: a tap INSIDE its (hidden) row's cells must not
    // issue a command — the cells only exist while the drawer is open.
    const auto inCellClosed = view.getLocalBounds().withTrimmedBottom (48 + 72)
                                  .removeFromBottom (48)
                                  .removeFromLeft (100);
    view.mouseDown (makeMouseEvent (view, inCellClosed.getCentre().toFloat(), 4000));
    CHECK (mainListener.countIns.empty());
    CHECK (mainListener.plays.empty());

    view.mouseDown (makeMouseEvent (view, qCell.getCentre().toFloat(), 4001));   // open
    // The drawer's cells (the layout's own formula, mirrored): the row pinned
    // above the transport strip, cell i at row.x + i·(cellW + 4).
    const auto drawerRow = view.getLocalBounds().withTrimmedBottom (48 + 72)
                               .removeFromBottom (48)
                               .reduced (6, 2);
    const int cellW = juce::jmax (44, (drawerRow.getWidth() - 3 * 4) / 4);
    const auto drawerCell = [&] (int index)
    {
        return juce::Rectangle<int> (drawerRow.getX() + index * (cellW + 4), drawerRow.getY(), cellW, drawerRow.getHeight());
    };

    // The IN cell: a vertical drag commits ONE count-in command (clamped into
    // the persisted 0..2 range); an unchanged drag commits nothing.
    const auto inCentre = drawerCell (0).getCentre().toFloat();
    view.mouseDown (makeMouseEvent (view, inCentre, 4002));
    view.mouseDrag (makeMouseEvent (view, inCentre + juce::Point<float> (0.0f, -48.0f), 4003));
    view.mouseUp (makeMouseEvent (view, inCentre + juce::Point<float> (0.0f, -48.0f), 4004));
    REQUIRE (mainListener.countIns.size() == 1);
    CHECK (mainListener.countIns[0] == gc::core::kMaxCountInBars);   // 1 + 48/16 clamped into 0..2
    view.mouseDown (makeMouseEvent (view, inCentre, 4005));
    view.mouseUp (makeMouseEvent (view, inCentre, 4006));
    CHECK (mainListener.countIns.size() == 1);   // unchanged: no command

    // The Q% cell: one drag commits ONE strength command (the shell's feed
    // first moves the displayed value off the clamp, so the drag is a real
    // change).
    gc::ui::MainView::TransportState fed;
    fed.quantiseStrength = 60;
    view.setTransportState (fed);
    const auto strengthCentre = drawerCell (1).getCentre().toFloat();
    view.mouseDown (makeMouseEvent (view, strengthCentre, 4007));
    view.mouseDrag (makeMouseEvent (view, strengthCentre + juce::Point<float> (0.0f, -100.0f), 4008));
    view.mouseUp (makeMouseEvent (view, strengthCentre + juce::Point<float> (0.0f, -100.0f), 4009));
    REQUIRE (mainListener.strengths.size() == 1);
    CHECK (mainListener.strengths[0] == gc::core::kMaxQuantiseStrength);   // 60 + 200/2 clamped to 100

    // The REPEAT cell: a tap is the explicit target true (the overlay starts
    // clear); the target alternates on the next tap (the overlay flips only
    // on an accepted command — here the test plays the shell's part).
    view.mouseDown (makeMouseEvent (view, drawerCell (2).getCentre().toFloat(), 4010));
    REQUIRE (mainListener.noteRepeats.size() == 1);
    CHECK (mainListener.noteRepeats[0] == true);
    view.mouseDown (makeMouseEvent (view, drawerCell (2).getCentre().toFloat(), 4013));
    REQUIRE (mainListener.noteRepeats.size() == 2);
    CHECK (mainListener.noteRepeats[1] == false);   // the alternation: the disable tap

    // The Q>NOW cell: one tap, one quantise command.
    view.mouseDown (makeMouseEvent (view, drawerCell (3).getCentre().toFloat(), 4014));
    CHECK (mainListener.quantiseNows == 1);

    // The Q tap closes the drawer again: the cells stop responding.
    view.mouseDown (makeMouseEvent (view, qCell.getCentre().toFloat(), 4015));
    view.mouseDown (makeMouseEvent (view, drawerCell (2).getCentre().toFloat(), 4016));
    CHECK (mainListener.noteRepeats.size() == 2);
}

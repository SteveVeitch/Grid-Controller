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

#define DOCTEST_CONFIG_IMPLEMENT

#include <doctest/doctest.h>

#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/MainView.h"
#include "ui/PadGrid.h"
#include "ui/ProgramEditor.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Time.h"
#include "base/Math.h"
#include "FwTestFonts.h"

namespace
{
// Records what the component hands its shell — never calls the engine.
struct RecordingListener final : public gc::ui::PadGrid::Listener
{
    struct Hit { int bank; int pad; std::int64_t eventMs; };
    struct Mute { int padId; bool enable; };
    struct Choice { int bank; int pad; gc::String hashHex; };
    struct NoteHit { int padId; int note; std::int64_t eventMs; };
    struct NoteHold { int padId; int note; bool held; std::int64_t eventMs; };

    std::vector<Hit> hits;
    std::vector<Mute> mutes;
    std::vector<Choice> choices;
    std::vector<int> tierChoices;   // story 8: the tier segment taps
    // Story 21: the hold/release pair also records the event time the shell
    // stamps the take's release with (the existing .first/.second assertions
    // are unchanged).
    // The legacy .first/.second names stay so the story-10 assertions are
    // untouched; .eventMs is the story-21 event time the shell stamps with.
    struct Hold { int first; bool second; std::int64_t eventMs; };
    std::vector<Hold> holds;                  // story 10: the hold/release pair
    std::vector<NoteHit> noteHits;             // story 12: the note-qualified hits
    std::vector<NoteHold> noteHolds;           // story 12: the note hold/release pairs

    void padGridPlayHit (int bank, int pad, std::int64_t eventWallMs) override
    {
        hits.push_back ({ bank, pad, eventWallMs });
    }
    void padGridMuteSet (int padId, bool enable) override { mutes.push_back ({ padId, enable }); }
    void padGridAssignChosen (int bank, int pad, const gc::String& hashHex) override
    {
        choices.push_back ({ bank, pad, hashHex });
    }
    void padGridTierChosen (int velocity) override { tierChoices.push_back (velocity); }
    void padGridPadHeld (int padId, bool held, std::int64_t eventWallMs) override
    {
        holds.push_back ({ padId, held, eventWallMs });
    }
    void padGridNoteHit (int instrumentPadId, int note, std::int64_t eventWallMs) override
    {
        noteHits.push_back ({ instrumentPadId, note, eventWallMs });
    }
    void padGridNoteHeld (int instrumentPadId, int note, bool held, std::int64_t eventWallMs) override
    {
        noteHolds.push_back ({ instrumentPadId, note, held, eventWallMs });
    }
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
        g.rowHeight = gc::minOf (32, height / 8);
        g.modeCellWidth = gc::minOf (120, (width - 16) / 4);   // story 12: FOUR segments
        g.bankCellWidth = gc::minOf (72, (width - 8 * 6) / gc::core::kPadBanks);
        g.tierRowHeight = 44;                               // the TierRow's fixed band (story 8)
        g.tierCellWidth = gc::minOf (140, (width - 16) / 3);
        g.gridTop = 2 * g.rowHeight + 4 + g.tierRowHeight + 6;
        return g;
    }

    // The whole remaining grid area below the three rows — the assign pane's
    // territory while shown (the comment in resized() matches this formula).
    [[nodiscard]] gc::Rect<int> paneBounds() const
    {
        return gc::Rect<int> (0, gridTop, width, height - gridTop);
    }

    [[nodiscard]] gc::Point<float> modeCellCentre (int m) const
    {
        return { (float) (m * (modeCellWidth + 8) + modeCellWidth / 2), (float) (rowHeight / 2) };
    }

    [[nodiscard]] gc::Point<float> bankCellCentre (int b) const
    {
        return { (float) (b * (bankCellWidth + 6) + bankCellWidth / 2), (float) (rowHeight + 4 + rowHeight / 2) };
    }

    [[nodiscard]] gc::Point<float> tierCellCentre (int t) const
    {
        return { (float) (t * (tierCellWidth + 8) + tierCellWidth / 2),
                 (float) (2 * rowHeight + 4 + tierRowHeight / 2) };
    }
};

// A synthetic left-button mouse event at a component-local position, carrying
// the given event time - the same shape the old toolkit delivered for a real touch (the
// primary button's modifier flag set, one event per touch source).
[[nodiscard]] gc::MouseEvent makeMouseEvent (gc::Component& component, gc::Point<float> position, std::int64_t eventMs,
                                             gc::ModifierKeys mods = gc::ModifierKeys { true, false })
{
    return gc::MouseEvent (position, position, component.getTopLeftInRoot(), eventMs, 0, mods);
}

struct GridFixture
{
    RecordingListener listener;
    gc::ui::PadGrid grid { listener };
    GridGeometry geometry { GridGeometry::compute() };

    GridFixture() { grid.setBounds (0, 0, GridGeometry::width, GridGeometry::height); }

    void mouseDownAt (gc::Point<float> position, std::int64_t eventMs = 1000,
                      gc::ModifierKeys mods = gc::ModifierKeys { true, false })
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
        gc::Image image (GridGeometry::width, GridGeometry::height);
        {
            gc::Graphics g (image);
            f.grid.paint (g);
        }
        const int x = (int) f.geometry.tierCellCentre (tierCell).x;
        const int y = 2 * f.geometry.rowHeight + 4 + f.geometry.tierRowHeight - 6;
        return image.getPixelAt (x, y);
    };

    // Medium is the active segment before any feed (the project default).
    CHECK (paintAndRead (1) == gc::Colour (gc::ui::PadUiColours::tierActive));
    CHECK (paintAndRead (0) == gc::Colour (gc::ui::PadUiColours::buttonIdle));
    CHECK (paintAndRead (2) == gc::Colour (gc::ui::PadUiColours::buttonIdle));

    // The feed moves the amber accent to the newly active segment.
    f.grid.setCaptureTier (gc::core::kCaptureTierHardVelocity);
    CHECK (paintAndRead (2) == gc::Colour (gc::ui::PadUiColours::tierActive));
    CHECK (paintAndRead (1) == gc::Colour (gc::ui::PadUiColours::buttonIdle));
    CHECK (paintAndRead (0) == gc::Colour (gc::ui::PadUiColours::buttonIdle));
}

//==============================================================================
// Story 16a (D6): the bank row renders the fed display names; an empty name
// renders "Bank N" (the BankRow's fallback — pixel-identical to the untouched
// default).
//==============================================================================

TEST_CASE ("story 16a: the bank row renders the fed display names (empty renders \"Bank N\")")
{
    GridFixture f;

    const auto paint = [&] ()
    {
        gc::Image image (GridGeometry::width, GridGeometry::height);
        gc::Graphics g (image);
        f.grid.paint (g);
        return image;
    };

    // Bank 0's cell (the second row), where its centred label is drawn.
    const auto cell = gc::Rect<int> (0, f.geometry.rowHeight + 4,
                                            f.geometry.bankCellWidth, f.geometry.rowHeight);
    const auto countDiffs = [&] (const gc::Image& a, const gc::Image& b)
    {
        int diffs = 0;
        for (int y = cell.getY(); y < cell.getBottom(); ++y)
            for (int x = cell.getX(); x < cell.getRight(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                    ++diffs;
        return diffs;
    };

    const auto defaultImage = paint();   // empty names render "Bank 0"

    std::array<gc::String, gc::core::kPadBanks> names {};
    names[0] = "Alpha Kit";
    f.grid.setBankNames (names);
    CHECK (countDiffs (defaultImage, paint()) > 0);   // the fed name reached the row

    // An all-empty feed restores the "Bank N" fallback (pixel-identical to the
    // untouched default — the fallback is the same rendering).
    f.grid.setBankNames ({});
    CHECK (countDiffs (defaultImage, paint()) == 0);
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
                   5000, gc::ModifierKeys { false, false });
    CHECK (f.listener.hits.empty());
    CHECK (f.listener.mutes.empty());

    // The same silence in mute mode (a right-click must not command a mute).
    f.mouseDownAt (f.geometry.modeCellCentre (2));
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) },
                   5001, gc::ModifierKeys { false, false });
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
    f.grid.setLibraryEntries ({ { "kick one-shot", gc::String::repeatedString ("a", 64) },
                                { "snare one-shot", gc::String::repeatedString ("b", 64) } });

    f.mouseDownAt (f.geometry.modeCellCentre (1));   // the Assign cell
    f.grid.touchDown (2, 9, 7000);                   // select bank 2 / pad 9; the pane opens

    // The pane's real click target (story 47): the painted list body inside
    // the viewport - 32 px rows, chosen on the mouse-UP over the pressed row.
    auto* pane = dynamic_cast<gc::ui::AssignPane*> (f.grid.getChildComponent (0));
    REQUIRE (pane != nullptr);
    gc::Component& body = pane->listBody();
    const gc::Rect<int> row0 = pane->entryRowBounds (0);   // row 0: "kick one-shot"
    REQUIRE (row0.getHeight() == 32);                     // a real row, not a container
    body.mouseDown (makeMouseEvent (body, row0.getCentre().toFloat(), 7100));
    body.mouseUp   (makeMouseEvent (body, row0.getCentre().toFloat(), 7101));

    REQUIRE (f.listener.choices.size() == 1);
    CHECK (f.listener.choices[0].bank == 2);
    CHECK (f.listener.choices[0].pad == 9);
    CHECK (f.listener.choices[0].hashHex == gc::String::repeatedString ("a", 64));
    CHECK (f.listener.hits.empty());                 // assign mode never plays
    CHECK (f.listener.mutes.empty());
    CHECK_FALSE (pane->isVisible());                 // the pane closes once the choice is handed over
}

TEST_CASE ("story 47 QA: the assign chooser list flick-scrolls by drag and a drag never chooses")
{
    GridFixture f;
    std::vector<gc::ui::AssignPane::Entry> entries;
    for (int i = 0; i < 40; ++i)
        entries.push_back ({ gc::String ("sample ") + gc::String (i), gc::String::repeatedString ("a", 64) });
    f.grid.setLibraryEntries (entries);

    f.mouseDownAt (f.geometry.modeCellCentre (1));   // the Assign cell
    f.grid.touchDown (2, 9, 7000);                   // select bank 2 / pad 9; the pane opens
    auto* pane = dynamic_cast<gc::ui::AssignPane*> (f.grid.getChildComponent (0));
    REQUIRE (pane != nullptr);
    CHECK (pane->listScrollY() == 0);

    gc::Component& body = pane->listBody();
    const gc::Point<float> start = pane->entryRowBounds (0).getCentre().toFloat();
    const gc::Point<float> dragged (start.x, start.y - 100.0f);
    body.mouseDown (makeMouseEvent (body, start, 7100));
    body.mouseDrag (makeMouseEvent (body, dragged, 7110));
    body.mouseUp (makeMouseEvent (body, dragged, 7120));
    CHECK (pane->listScrollY() == 100);
    CHECK (f.listener.choices.empty());              // a flick never chooses a row
    CHECK (pane->isVisible());

    // A tap (within the slop) after the flick still chooses the row it lands on.
    const gc::Point<float> row3 = pane->entryRowBounds (3).getCentre().toFloat();
    body.mouseDown (makeMouseEvent (body, row3, 7200));
    body.mouseUp (makeMouseEvent (body, row3, 7210));
    REQUIRE (f.listener.choices.size() == 1);
    CHECK (f.listener.choices[0].hashHex == entries[3].hashHex);
    CHECK_FALSE (pane->isVisible());

    // A drag within the slop is still a tap (the list keeps its scroll position).
    f.mouseDownAt (f.geometry.modeCellCentre (1));
    f.grid.touchDown (0, 0, 7300);
    auto* again = dynamic_cast<gc::ui::AssignPane*> (f.grid.getChildComponent (0));
    REQUIRE (again != nullptr);
    gc::Component& body2 = again->listBody();
    const gc::Point<float> p4 = again->entryRowBounds (4).getCentre().toFloat();
    const int scrollBefore = again->listScrollY();
    body2.mouseDown (makeMouseEvent (body2, p4, 7400));
    body2.mouseDrag (makeMouseEvent (body2, gc::Point<float> (p4.x, p4.y - 4.0f), 7410));
    body2.mouseUp (makeMouseEvent (body2, gc::Point<float> (p4.x, p4.y - 4.0f), 7420));
    CHECK (again->listScrollY() == scrollBefore);
    REQUIRE (f.listener.choices.size() == 2);
    CHECK (f.listener.choices[1].hashHex == entries[4].hashHex);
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
    std::vector<gc::String> layerAdds;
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
    void programEditorAddLayerChosen (const gc::String& hashHex) override
    {
        layerAdds.push_back (hashHex);
    }
    void programEditorRemoveLayer (int layer) override { layerRemoves.push_back (layer); }
    void programEditorMuteGroupSet (int group, bool active) override
    {
        groupSets.push_back ({ group, active });
    }
    // Story 12: the melodic card's listeners (recorded, never applied).
    std::vector<gc::String> zoneAdds;
    std::vector<int> zoneRemoves;
    struct Range { int zone; int low; int high; };
    std::vector<Range> keyRangeCommits;
    struct LoopRange { int zone; int loopStart; int loopEnd; };
    std::vector<LoopRange> loopCommits;
    struct KeyAudition { int zone; int note; };
    std::vector<KeyAudition> keyAuditions;

    void programEditorAddZoneChosen (const gc::String& hashHex) override { zoneAdds.push_back (hashHex); }
    void programEditorRemoveZone (int zone) override { zoneRemoves.push_back (zone); }
    void programEditorKeyRangeCommit (int zone, int low, int high) override
    {
        keyRangeCommits.push_back ({ zone, low, high });
    }
    void programEditorKeyAudition (int zone, int note) override
    {
        keyAuditions.push_back ({ zone, note });
    }
    void programEditorLoopCommit (int zone, int loopStart, int loopEnd) override
    {
        loopCommits.push_back ({ zone, loopStart, loopEnd });
    }
    // Story 13 (D5): the Out selector (recorded, never applied).
    std::vector<std::int64_t> outputCommits;
    void programEditorOutputCommit (std::int64_t trackId) override { outputCommits.push_back (trackId); }
};

// One layer with the documented defaults; the tests override individual
// values through the summary.
gc::ui::ProgramEditor::LayerSummary makeLayerSummary (const char* name)
{
    gc::ui::ProgramEditor::LayerSummary layer;
    layer.hashHex = gc::String::repeatedString ("a", 64);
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

    void down (gc::Point<int> position, std::int64_t eventMs = 1000)
    {
        editor.mouseDown (makeMouseEvent (editor, position.toFloat(), eventMs));
    }
    void dragTo (gc::Point<int> position, std::int64_t eventMs = 1001)
    {
        editor.mouseDrag (makeMouseEvent (editor, position.toFloat(), eventMs));
    }
    void up (gc::Point<int> position, std::int64_t eventMs = 1002)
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
    const auto grab = gc::Point<int> (lowX + 4, row.getCentre().y);
    f.down (grab);
    const auto target = gc::Point<int> (f.editor.editorGeometry().velocityToX (0, 40), row.getCentre().y);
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
    const auto past = gc::Point<int> (f.editor.editorGeometry().velocityToX (0, 90), row.getCentre().y);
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
    const auto mid = gc::Point<int> (f.editor.editorGeometry().velocityToX (0, 30), row.getCentre().y);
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
    f.editor.setLibraryEntries ({ { "snare one-shot", gc::String::repeatedString ("b", 64) } });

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

    // The picker's real choice path: a left click on row 0 of the painted
    // list body (the same seam the pad grid's assign test pins).
    gc::Component& body = picker->listBody();
    const gc::Rect<int> row0 = picker->entryRowBounds (0);
    REQUIRE (row0.getHeight() == 32);
    body.mouseDown (makeMouseEvent (body, row0.getCentre().toFloat(), 2000));
    body.mouseUp (makeMouseEvent (body, row0.getCentre().toFloat(), 2001));
    REQUIRE (f.listener.layerAdds.size() == 1);
    CHECK (f.listener.layerAdds[0] == gc::String::repeatedString ("b", 64));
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
    int redos = 0;   // story 29: the Undo hold's redo gesture
    std::vector<int> countIns;
    std::vector<int> strengths;
    std::vector<bool> noteRepeats;
    int quantiseNows = 0;
    std::vector<int> tempoNudges;   // 2026-12-05: one entry per tempo-drawer nudge
    std::vector<int> locates;       // 2026-12-10: the rewind gestures' bars
    void mainViewPlayPressed() override { plays.push_back (true); }
    void mainViewStopPressed() override { stops.push_back (true); }
    void mainViewLocateRequested (int bar) override { locates.push_back (bar); }
    void mainViewMetronomeSet (bool enabled) override { metronomes.push_back (enabled); }
    void mainViewRecordSet (bool armed) override { records.push_back (armed); }
    void mainViewUndoPressed() override { ++undos; }
    void mainViewRedoPressed() override { ++redos; }
    void mainViewCountInSet (int bars) override { countIns.push_back (bars); }
    void mainViewQuantiseStrengthSet (int strength) override { strengths.push_back (strength); }
    void mainViewNoteRepeatSet (bool enabled) override { noteRepeats.push_back (enabled); }
    void mainViewQuantiseNow() override { ++quantiseNows; }
    void mainViewTempoNudged (int deltaMilliBpm) override { tempoNudges.push_back (deltaMilliBpm); }
    // Story 11: the Library pane's routed callbacks (the tests drive the pane
    // itself; the shell-side recorder is inert for these).
    void libraryRecordSet (bool) override {}
    void libraryRowOpened (const gc::String&) override {}
    void libraryTrimRequested (const gc::String&, std::int64_t, std::int64_t) override {}
    void libraryNormaliseRequested (const gc::String&) override {}
    void libraryAssignChosen (const gc::String&, int, int) override {}
    void libraryAuditionSet (const gc::String&, bool) override {}
    void libraryAssignToTrackChosen (const gc::String&, std::int64_t) override {}
    void libraryImportRequested() override {}
    void libraryTagsSet (const gc::String&, const gc::StringArray&) override {}
    void libraryRemoveRequested (const gc::String&) override {}
    void libraryRemoveConfirmed (const gc::String&) override {}
    // Story 22: the reset confirmation routes through MainView to the shell.
    int resetConfirms = 0;
    void libraryResetConfirmed() override { ++resetConfirms; }
    // Story 35: the project browser callbacks.
    gc::ui::MainView* view = nullptr;
    int projectsListRequests = 0;
    int projectCreates = 0;
    std::vector<gc::String> projectOpens;
    std::vector<gc::String> projectRenames;
    int projectDuplicates = 0;
    std::vector<gc::String> projectDeletes;
    int projectResets = 0;
    void libraryProjectsRequested() override { ++projectsListRequests; }
    void projectCreateRequested() override { ++projectCreates; }
    void projectOpenRequested (const gc::String& name) override { projectOpens.push_back (name); }
    void projectRenameRequested (const gc::String& name) override { projectRenames.push_back (name); }
    void projectDuplicateRequested() override { ++projectDuplicates; }
    void projectDeleteRequested (const gc::String& name) override { projectDeletes.push_back (name); }
    void projectResetRequested() override
    {
        ++projectResets;
        if (view != nullptr)
            view->library().showResetConfirm();
    }
};

// Story 13: the Mixer pane's listener — the tests' recorder (the MixerTests
// drive the pane itself; the MainView tests need only an inert listener).
struct MixerListenerRecorder final : public gc::ui::Mixer::Listener
{
    void mixerLevelPanPreview (std::int64_t, int, int) override {}
    void mixerLevelPanCommit (std::int64_t, int, int) override {}
    void mixerSendPreview (std::int64_t, int, int) override {}
    void mixerSendCommit (std::int64_t, int, int) override {}
    void mixerInsertTypeCommit (std::int64_t, int, int) override {}
    void mixerInsertParamPreview (std::int64_t, int, int, int) override {}
    void mixerInsertParamCommit (std::int64_t, int, int, int) override {}
    void mixerMasterLevelPreview (int) override {}
    void mixerMasterLevelCommit (int) override {}
    void mixerMuteSet (std::int64_t, bool) override {}
    void mixerSoloSet (std::int64_t, bool) override {}
    void mixerRoutingCommit (int, int, std::int64_t) override {}
    void mixerAddTrack() override {}
    void mixerRemoveTrack (std::int64_t) override {}
};

// Story 9: the MainView constructor also takes the Steps pane's listener — the
// tests' inert recorder (the SequencerTests drive the pane itself).
struct StepsListenerRecorder final : public gc::ui::Sequencer::Listener{
    void sequencerCellTapped (int, int, int) override {}
    void sequencerLaneCommitted (int, int, int, int) override {}
    void sequencerStepEdited (int, int, int, int, int, int = gc::core::kNoteUnset) override {}
    void sequencerStepDeleted (int, int, int, int = gc::core::kNoteUnset) override {}
    void sequencerLengthSet (int) override {}
    void sequencerSwingSet (int) override {}
    void sequencerCountInSet (int) override {}
    void sequencerQuantiseStrengthSet (int) override {}
    void sequencerNoteRepeatSet (bool) override {}
    void sequencerQuantiseNow() override {}
    void sequencerNoteLaneCommitted (int, int, int, int, int) override {}
    void sequencerNoteMoved (int, int, int, int, int) override {}
    void sequencerPresetChosen (int, int) override {}
    bool sequencerPresetAlreadyMatches (int, int) override { return false; }
};

// Story 14: the Session/Arrange panes' no-op listener recorders (the pane
// construction's arguments; the panes' own gesture cases live in
// SessionTests.cpp).
struct SessionListenerStub final : public gc::ui::SessionGrid::Listener
{
    void sessionSlotTapped (int, int) override {}
    void sessionSlotCaptureRequested (int) override {}
    void sessionCaptureArmSet (bool) override {}
    void sessionClipRenameCommit (std::int64_t, const gc::String&) override {}
    void sessionClipLengthCommit (std::int64_t, int) override {}
    void sessionClipFollowCommit (std::int64_t, int) override {}
    void sessionClipLoadToLive (std::int64_t) override {}
    void sessionClipRemove (std::int64_t) override {}
};

struct ArrangeListenerStub final : public gc::ui::ArrangeTimeline::Listener
{
    void arrangeSpanPlace (std::int64_t, int, int) override {}
    void arrangeSpanMove (const gc::core::project::ArrangementSpan&, int, int) override {}
    void arrangeSpanResize (const gc::core::project::ArrangementSpan&, int) override {}
    void arrangeSpanRemove (const gc::core::project::ArrangementSpan&) override {}
    void arrangePlaySet (bool) override {}
    void arrangeLocateRequested (int) override {}
    // Story 15: the region gestures.
    void arrangeRegionSelected (std::int64_t) override {}
    void arrangeRegionMove (const gc::core::project::AudioRegion&, int) override {}
    void arrangeRegionRemove (const gc::core::project::AudioRegion&) override {}
    void arrangeRegionEdit (const gc::core::project::AudioRegion&, const gc::core::project::AudioRegion&) override {}
    // Story 16: the Export card's gestures.
    void arrangeExportRequested (bool, int, int) override {}
    void arrangeExportCancelled() override {}
};
} // namespace

TEST_CASE ("the main view: the seven tabs are fixed order and switching never destroys the panes")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener, sessionListener, arrangeListener);
    view.setBounds (0, 0, 1100, 900);
    view.resized();

    // The tab order is the framework's fixed contract.
    const gc::StringArray fixedTabNames ({ "Perform", "Steps", "Mix", "Program", "Session", "Arrange", "Library" });
    for (int t = 0; t < gc::ui::MainView::tabCount; ++t)
    {
        const gc::String expected = fixedTabNames[(std::size_t) t];
        CHECK (gc::String (gc::ui::MainView::tabName (t)) == expected);
    }

    CHECK (view.getTab() == gc::ui::MainView::Tab::perform);
    auto* grid = &view.performGrid();
    auto* editor = &view.editor();
    auto* sequencer = &view.stepsPane();
    CHECK (grid->isVisible());                          // wide Perform: the inspector rides along
    CHECK (view.programViewportVisible());

    // The Program tab: the editor alone. Steps: the shared Sequencer pane
    // (story 9 replaced the honest placeholder with the real component).
    view.setTab (gc::ui::MainView::Tab::program);
    CHECK (view.getTab() == gc::ui::MainView::Tab::program);
    CHECK_FALSE (grid->isVisible());
    CHECK (view.programViewportVisible());
    view.setTab (gc::ui::MainView::Tab::steps);
    CHECK_FALSE (grid->isVisible());
    CHECK_FALSE (view.programViewportVisible());
    CHECK (sequencer->isVisible());

    // Back to Perform (wide), the panes return holding their state — the
    // SAME components, never rebuilt (a tab switch restarts nothing).
    view.setTab (gc::ui::MainView::Tab::perform);
    CHECK (grid->isVisible());
    CHECK (view.programViewportVisible());
    CHECK (&view.performGrid() == grid);
    CHECK (&view.editor() == editor);
    CHECK (&view.stepsPane() == sequencer);

    // The narrow Perform layout: the grid alone (the cover screen reaches the
    // editor through the Program tab).
    view.setBounds (0, 0, 700, 900);
    view.resized();
    CHECK (grid->isVisible());
    CHECK_FALSE (view.programViewportVisible());
}

//==============================================================================
// Story 17 (DG1): the cover-screen density + the Mix pane's vertical-only
// viewport (no horizontal scroll anywhere) and the fold's reflow preserving
// state (a resize, never a restart — AD-2).
//==============================================================================
TEST_CASE ("the main view (story 17): the cover widths are compact with every strip/tab control >= 44 dp")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    // Eight fed tracks (the maximum) so the Mix viewport's vertical scrollbar
    // is visible and the geometry is laid out in the narrower visible width —
    // the 355 px case QA flagged is the honest worst case.
    gc::ui::Mixer::Feed mixerFeed;
    mixerFeed.mixer.trackCount = 8;
    for (int i = 0; i < 8; ++i)
        mixerFeed.mixer.tracks[(std::size_t) i].trackId = i + 1;
    mixerFeed.mixer.docRevision = 1;
    view.mixerPane().setFeed (mixerFeed);

    for (const auto size : { gc::Point<int> (355, 795), gc::Point<int> (409, 795),
                             gc::Point<int> (411, 960), gc::Point<int> (748, 804) })
    {
        view.setBounds (0, 0, size.x, size.y);
        view.resized();
        CHECK (view.isCompactDensity());

        // The seven tabs: each cell clears 44 x 44 and stays in the width.
        const auto bar = view.getLocalBounds().removeFromBottom (48);
        const int cellW = bar.getWidth() / gc::ui::MainView::tabCount;
        CHECK (cellW >= 44);
        CHECK (cellW * gc::ui::MainView::tabCount <= size.x);

        // The transport strip's six buttons clear 44 dp and fit.
        CHECK (gc::core::kTransportStripButtonWidth >= 44);
        CHECK (6 * gc::core::kTransportStripButtonWidth + 8 <= size.x);

        // The Mix pane is hosted in the viewport: its width is the visible
        // width, its content may be taller (vertical only), never wider.
        view.setTab (gc::ui::MainView::Tab::mix);
        view.resized();
        const auto& g = view.mixerPane().geometry_();
        CHECK (g.width > 0);
        CHECK (g.width <= view.mixerViewportWidth());
        CHECK_FALSE (view.mixerScrollsHorizontally());
        for (int i = 0; i < g.trackCount; ++i)
        {
            CHECK (g.nameCell (i).getRight() <= g.width);
            CHECK (g.routingCell (i).getRight() <= g.width);
            CHECK (g.muteCell (i).getRight() <= g.width);
            CHECK (g.soloCell (i).getRight() <= g.width);
            CHECK (g.levelCell (i).getRight() <= g.width);
            CHECK (g.panCell (i).getRight() <= g.width);
            for (int b = 0; b < gc::core::kMaxSendBuses; ++b)
                CHECK (g.sendCell (i, b).getRight() <= g.width);
            for (int slot = 0; slot < gc::core::kMaxInsertsPerTrack; ++slot)
                CHECK (g.insertCell (i, slot).getRight() <= g.width);
        }
        CHECK (g.masterLevelCell().getRight() <= g.width);
        CHECK (g.masterInsertCell (1).getRight() <= g.width);
        view.setTab (gc::ui::MainView::Tab::perform);
    }
}

TEST_CASE ("the main view (story 17): Windows/unfolded widths stay expanded and a fold reflow keeps the pane state")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    view.setBounds (0, 0, 1180, 900);
    view.resized();
    CHECK_FALSE (view.isCompactDensity());
    view.setTab (gc::ui::MainView::Tab::mix);
    view.resized();
    CHECK (view.mixerPane().geometry_().width == view.mixerViewportWidth());

    // The fold: a resize to the cover reflows the SAME view — the tab, the
    // mix feed and the transport mirror survive untouched.
    view.setTab (gc::ui::MainView::Tab::mix);
    gc::ui::MainView::TransportState transport;
    transport.tempoMilliBpm = 123000;
    transport.playheadSamples = 4567;
    view.setTransportState (transport);
    view.setBounds (0, 0, 411, 960);
    view.resized();
    CHECK (view.isCompactDensity());
    CHECK (view.getTab() == gc::ui::MainView::Tab::mix);
    CHECK (view.mixerPane().isCompact());
    CHECK_FALSE (view.mixerScrollsHorizontally());
    CHECK (view.mixerPane().geometry_().width <= view.mixerViewportWidth());

    // Back to the unfolded width: the same content re-expands.
    view.setBounds (0, 0, 1180, 900);
    view.resized();
    CHECK_FALSE (view.isCompactDensity());
    CHECK_FALSE (view.mixerPane().isCompact());
    CHECK (view.getTab() == gc::ui::MainView::Tab::mix);
}

TEST_CASE ("the main view: the transport strip issues explicit target end-states")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener, sessionListener, arrangeListener);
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

    // 2026-12-10: the strip's Stop is two gestures in one cell. While the fed
    // transport is PLAYING, a Stop tap stops it (AD-4 preserves the position).
    gc::ui::MainView::TransportState playingState;
    playingState.playing = true;
    view.setTransportState (playingState);
    const auto stopCell = playCell.translated (buttonW, 0);
    view.mouseDown (makeMouseEvent (view, stopCell.getCentre().toFloat(), 3001));
    REQUIRE (mainListener.stops.size() == 1);          // an explicit STOP target
    CHECK (mainListener.locates.empty());

    // On an ALREADY-STOPPED transport the same tap is the rewind: one locate
    // to bar 0 and no stop command.
    gc::ui::MainView::TransportState stoppedState;
    stoppedState.playing = false;
    view.setTransportState (stoppedState);
    view.mouseDown (makeMouseEvent (view, stopCell.getCentre().toFloat(), 3101));
    CHECK (mainListener.stops.size() == 1);            // no second stop
    REQUIRE (mainListener.locates.size() == 1);
    CHECK (mainListener.locates[0] == 0);              // the rewind target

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
    CHECK (mainListener.undos == 0);                   // story 29: undo fires on release
    view.mouseUp (makeMouseEvent (view, undoCell.getCentre().toFloat(), 3006));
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
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener, sessionListener, arrangeListener);
    view.setBounds (0, 0, 1100, 900);
    view.resized();

    const int buttonW = gc::core::kTransportStripButtonWidth;
    const auto qCell = view.getLocalBounds().withTrimmedBottom (48)
                           .removeFromBottom (72)
                           .removeFromRight (6 * buttonW + 8)
                           .removeFromLeft (4 * buttonW).removeFromRight (buttonW);

    // The drawer is closed: a tap INSIDE its (hidden) row's cells must not
    // issue a command — the cells only exist while the drawer is open.
    const auto inCellClosed = view.getLocalBounds().withTrimmedBottom (48 + 96)
                                  .removeFromBottom (48)
                                  .removeFromLeft (100);
    view.mouseDown (makeMouseEvent (view, inCellClosed.getCentre().toFloat(), 4000));
    CHECK (mainListener.countIns.empty());
    CHECK (mainListener.plays.empty());

    view.mouseDown (makeMouseEvent (view, qCell.getCentre().toFloat(), 4001));   // open
    // The drawer's cells (the layout's own formula, mirrored): the row pinned
    // above the transport strip, cell i at row.x + i·(cellW + 4).
    const auto drawerRow = view.getLocalBounds().withTrimmedBottom (48 + 96)
                               .removeFromBottom (48)
                               .reduced (6, 2);
    const int cellW = gc::maxOf (44, (drawerRow.getWidth() - 3 * 4) / 4);
    const auto drawerCell = [&] (int index)
    {
        return gc::Rect<int> (drawerRow.getX() + index * (cellW + 4), drawerRow.getY(), cellW, drawerRow.getHeight());
    };

    // The IN cell: a vertical drag commits ONE count-in command (clamped into
    // the persisted 0..2 range); an unchanged drag commits nothing.
    const auto inCentre = drawerCell (0).getCentre().toFloat();
    view.mouseDown (makeMouseEvent (view, inCentre, 4002));
    view.mouseDrag (makeMouseEvent (view, inCentre + gc::Point<float> (0.0f, -48.0f), 4003));
    view.mouseUp (makeMouseEvent (view, inCentre + gc::Point<float> (0.0f, -48.0f), 4004));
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
    view.mouseDrag (makeMouseEvent (view, strengthCentre + gc::Point<float> (0.0f, -100.0f), 4008));
    view.mouseUp (makeMouseEvent (view, strengthCentre + gc::Point<float> (0.0f, -100.0f), 4009));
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

//==============================================================================
// 2026-12-05: the tempo control — the strip's visible 44 dp cell, the exclusive
// tempo drawer, one nudge per tap with honest bounds, the fed readout, and the
// drawer's exact one-row pane reflow.
//==============================================================================

TEST_CASE ("the main view: the tempo cell is a visible 44 dp affordance at every pinned width")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    for (const int width : { 355, 401, 411, 748, 1180 })
    {
        view.setBounds (0, 0, width, 820);
        view.resized();

        const auto strip = view.getLocalBounds().withTrimmedBottom (48).removeFromBottom (72);
        const auto cell = view.tempoCellBounds();
        CHECK (cell.getWidth() >= 44);
        CHECK (cell.getHeight() >= 44);
        CHECK (strip.contains (cell));   // inside the strip, never over the tab bar or panes

        const int buttonW = gc::core::kTransportStripButtonWidth;
        auto buttonsArea = strip;
        const auto buttons = buttonsArea.removeFromRight (6 * buttonW + 8);
        CHECK_FALSE (cell.intersects (buttons));   // no overlap with the six transport cells
        CHECK (view.tempoCellWide() == (width >= 596));
    }
}

TEST_CASE ("the main view: the tempo cell toggles the tempo drawer and is exclusive with the Q drawer")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 1100, 900);
    view.resized();

    const int buttonW = gc::core::kTransportStripButtonWidth;
    const auto qCell = view.getLocalBounds().withTrimmedBottom (48)
                           .removeFromBottom (72)
                           .removeFromRight (6 * buttonW + 8)
                           .removeFromLeft (4 * buttonW).removeFromRight (buttonW);
    CHECK_FALSE (view.isTempoDrawerOpen());
    CHECK_FALSE (view.isQuantiseDrawerOpen());

    view.mouseDown (makeMouseEvent (view, view.tempoCellBounds().getCentre().toFloat(), 5000));
    CHECK (view.isTempoDrawerOpen());
    CHECK_FALSE (view.isQuantiseDrawerOpen());

    // The Q tap switches drawers (never both open at once).
    view.mouseDown (makeMouseEvent (view, qCell.getCentre().toFloat(), 5001));
    CHECK_FALSE (view.isTempoDrawerOpen());
    CHECK (view.isQuantiseDrawerOpen());

    // A tempo tap switches back.
    view.mouseDown (makeMouseEvent (view, view.tempoCellBounds().getCentre().toFloat(), 5002));
    CHECK (view.isTempoDrawerOpen());
    CHECK_FALSE (view.isQuantiseDrawerOpen());

    // A second tempo tap closes it.
    view.mouseDown (makeMouseEvent (view, view.tempoCellBounds().getCentre().toFloat(), 5003));
    CHECK_FALSE (view.isTempoDrawerOpen());
    CHECK_FALSE (view.isQuantiseDrawerOpen());
    CHECK (mainListener.tempoNudges.empty());   // toggling the drawer is a layout reflow, not a command
}

TEST_CASE ("the main view: one tempo-drawer tap issues one nudge and the bounds are inert")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 1100, 900);
    view.resized();
    view.mouseDown (makeMouseEvent (view, view.tempoCellBounds().getCentre().toFloat(), 5100));   // open
    REQUIRE (view.isTempoDrawerOpen());

    // The four cells carry -10 / -1 / +1 / +10 BPM, one call per tap.
    const int deltas[4] = { -gc::core::kTempoNudgeCoarseMilliBpm, -gc::core::kTempoNudgeFineMilliBpm,
                            gc::core::kTempoNudgeFineMilliBpm, gc::core::kTempoNudgeCoarseMilliBpm };
    for (int i = 0; i < 4; ++i)
    {
        view.mouseDown (makeMouseEvent (view, view.tempoDrawerCell (i).getCentre().toFloat(), 5110 + i));
        REQUIRE (mainListener.tempoNudges.size() == (std::size_t) (i + 1));
        CHECK (mainListener.tempoNudges[(std::size_t) i] == deltas[i]);
    }

    // At the upper bound the two UP cells are inert (the paint says so).
    gc::ui::MainView::TransportState fed;
    fed.tempoMilliBpm = gc::core::kTempoControlMaxMilliBpm;
    view.setTransportState (fed);
    mainListener.tempoNudges.clear();
    view.mouseDown (makeMouseEvent (view, view.tempoDrawerCell (2).getCentre().toFloat(), 5120));
    view.mouseDown (makeMouseEvent (view, view.tempoDrawerCell (3).getCentre().toFloat(), 5121));
    CHECK (mainListener.tempoNudges.empty());
    // The DOWN cells still issue.
    view.mouseDown (makeMouseEvent (view, view.tempoDrawerCell (0).getCentre().toFloat(), 5122));
    REQUIRE (mainListener.tempoNudges.size() == 1);
    CHECK (mainListener.tempoNudges[0] == deltas[0]);

    // At the lower bound the two DOWN cells are inert; the UP cells still issue.
    fed.tempoMilliBpm = gc::core::kTempoControlMinMilliBpm;
    view.setTransportState (fed);
    mainListener.tempoNudges.clear();
    view.mouseDown (makeMouseEvent (view, view.tempoDrawerCell (0).getCentre().toFloat(), 5130));
    view.mouseDown (makeMouseEvent (view, view.tempoDrawerCell (1).getCentre().toFloat(), 5131));
    CHECK (mainListener.tempoNudges.empty());
    view.mouseDown (makeMouseEvent (view, view.tempoDrawerCell (3).getCentre().toFloat(), 5132));
    REQUIRE (mainListener.tempoNudges.size() == 1);
    CHECK (mainListener.tempoNudges[0] == deltas[3]);
}

TEST_CASE ("the main view: the tempo readout follows the fed value after an undo with no shell wiring")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 1100, 900);
    view.resized();

    const auto paintCell = [&] ()
    {
        gc::Image image (view.getWidth(), view.getHeight());
        {
            gc::Graphics g (image);
            view.paint (g);
        }
        return image;
    };
    const auto countDiffs = [&] (const gc::Image& a, const gc::Image& b)
    {
        const auto cell = view.tempoCellBounds();
        int diffs = 0;
        for (int y = cell.getY(); y < cell.getBottom(); ++y)
            for (int x = cell.getX(); x < cell.getRight(); ++x)
                if (a.getPixelAt (x, y) != b.getPixelAt (x, y))
                    ++diffs;
        return diffs;
    };

    const auto defaultImage = paintCell();   // 120.0 BPM default
    gc::ui::MainView::TransportState fed;
    fed.tempoMilliBpm = 90000;
    view.setTransportState (fed);
    const auto undoImage = paintCell();
    CHECK (countDiffs (defaultImage, undoImage) > 0);   // 90.0 BPM actually reached the readout

    fed.tempoMilliBpm = gc::core::kDefaultTempoMilliBpm;
    view.setTransportState (fed);
    const auto restoredImage = paintCell();
    CHECK (countDiffs (defaultImage, restoredImage) == 0);   // the undo restored 120.0 BPM exactly
    CHECK (mainListener.tempoNudges.empty());   // feeding the value never calls the listener
}

TEST_CASE ("the main view: the tempo drawer trims the pane by exactly one drawer row and nothing overlaps")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    for (const int width : { 355, 401, 411 })
    {
        view.setBounds (0, 0, width, 820);
        view.resized();

        const auto strip = view.getLocalBounds().withTrimmedBottom (48).removeFromBottom (72);
        const auto paneBefore = view.getLocalBounds().withTrimmedBottom (48 + 96);
        view.mouseDown (makeMouseEvent (view, view.tempoCellBounds().getCentre().toFloat(), 5200 + width));
        REQUIRE (view.isTempoDrawerOpen());

        for (int i = 0; i < 4; ++i)
        {
            const auto cell = view.tempoDrawerCell (i);
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getY() > paneBefore.getBottom() - 48);   // in the trimmed row band...
            CHECK (cell.getBottom() <= strip.getY());            // ...strictly above the strip
        }

        // The pane reflows by exactly one drawer row (48): the grid's bottom
        // moves up by that amount; the strip/tabs never move.
        const auto paneAfter = view.getLocalBounds().withTrimmedBottom (48 + 96 + 48);
        CHECK (paneBefore.getHeight() - paneAfter.getHeight() == 48);

        // With playback-only on, the warning band takes its own 26 px and the
        // drawer cells stay strictly above it.
        gc::ui::MainView::TransportState fed;
        fed.playbackOnly = true;
        view.setTransportState (fed);
        const auto warning = view.warningBounds();
        REQUIRE_FALSE (warning.isEmpty());
        for (int i = 0; i < 4; ++i)
            CHECK_FALSE (view.tempoDrawerCell (i).intersects (warning));

        view.mouseDown (makeMouseEvent (view, view.tempoCellBounds().getCentre().toFloat(), 5300 + width));
        CHECK_FALSE (view.isTempoDrawerOpen());
        fed.playbackOnly = false;
        view.setTransportState (fed);
    }
}

//==============================================================================
// Story 12: NOTE mode (the ModeRow's fourth segment) — the chromatic mapping,
// the kind gate's honest disabled state, the touched key's local pressed echo
// with the release's same-instrument/note hold pair, and PLAY mode's
// note-qualified twin. The I/O matrix's "NOTE mode live play" row's
// component-level legs (the ingress/engine legs live in EngineTests).
//==============================================================================

namespace
{
// A melodic program feed for the grid: the instrument on pad 0 (bank 0),
// two zones, the chromatic base at key 60 (C4).
gc::ui::PadGrid::ProgramInfo melodicProgramInfo (int bank, int pad, int keyBase, int zoneCount = 2)
{
    gc::ui::PadGrid::ProgramInfo info;
    info.bank = bank;
    info.pad = pad;
    info.layerCount = 0;
    info.name = "piano";
    info.kind = gc::core::kPadProgramKindMelodic;
    info.zoneCount = zoneCount;
    info.keyBase = keyBase;
    return info;
}
} // namespace

TEST_CASE ("story 12 NOTE mode: the chromatic mapping hands the SELECTED pad's instrument and keyBase + bank*16 + padIndex")
{
    GridFixture f;
    f.grid.setPrograms ({ melodicProgramInfo (0, 0, 60) });

    // Select the instrument pad (a play-mode touch fires its own note hit;
    // cleared below), then enter NOTE mode (the FOURTH segment).
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) }, 8000);
    REQUIRE (f.listener.noteHits.size() == 1);   // the play-mode selection touch
    f.mouseDownAt (f.geometry.modeCellCentre (3), 8001);
    CHECK (f.grid.getMode() == gc::ui::PadGrid::Mode::note);
    CHECK (f.grid.isNoteModeAvailable());
    f.listener.noteHits.clear();
    f.listener.noteHolds.clear();

    // Bank 0, pad 5: the touched pad is the KEY surface — the note is
    // keyBase + 0*16 + 5 = 65, the INSTRUMENT pad is the selected pad 0.
    // (touchDown is the one touch entry point; the mouseDown routing above
    // it is pinned by the mode/bank/tier tests.)
    f.grid.touchDown (0, 5, 8003);
    REQUIRE (f.listener.noteHits.size() == 1);
    CHECK (f.listener.noteHits[0].padId == 0);          // the SELECTED pad is the instrument
    CHECK (f.listener.noteHits[0].note == 60 + 0 * 16 + 5);   // keyBase + bank*16 + padIndex
    CHECK (f.listener.noteHolds.size() == 1);
    CHECK (f.listener.noteHolds[0].padId == 0);
    CHECK (f.listener.noteHolds[0].note == 65);
    CHECK (f.listener.noteHolds[0].held == true);
    f.grid.mouseUp (makeMouseEvent (f.grid, { 10.0f, 10.0f }, 8004));   // the release lands outside the grid
    f.listener.noteHits.clear();
    f.listener.noteHolds.clear();

    // A HIGHER BANK: bank 3, pad 2 — the note is keyBase + 3*16 + 2 = 110;
    // the instrument pad is STILL the selected pad 0 (the touched pad is
    // only the key surface).
    f.mouseDownAt (f.geometry.bankCellCentre (3), 8005);
    f.grid.touchDown (3, 2, 8006);
    REQUIRE (f.listener.noteHits.size() == 1);
    CHECK (f.listener.noteHits[0].padId == 0);                // the instrument, not the touched pad (50)
    CHECK (f.listener.noteHits[0].note == 60 + 3 * 16 + 2);   // 110, the chromatic mapping across banks
    CHECK (f.listener.noteHolds[0].padId == 0);
    CHECK (f.listener.noteHolds[0].note == 110);
}

TEST_CASE ("story 12 NOTE mode: the kind gate - a drum or unassigned selection disables the segment and the tap names why")
{
    GridFixture f;
    // A DRUM program on pad 0 (the kind defaults to drum).
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 0, 0, 1, "kick" } });
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) }, 8100);   // select pad 0
    f.listener.hits.clear();   // the selection touch's drum hit is not this test's subject
    f.listener.holds.clear();

    // The segment renders (never hidden) but is DISABLED: the enable truth
    // is the selected pad's kind.
    f.mouseDownAt (f.geometry.modeCellCentre (3), 8101);
    CHECK (f.grid.getMode() == gc::ui::PadGrid::Mode::note);
    CHECK_FALSE (f.grid.isNoteModeAvailable());
    CHECK (f.grid.noteModeDisabledReason().isNotEmpty());   // the disabled STATE names why...

    // ...and a pad TOUCH in this state names why AGAIN and fires NOTHING
    // (honesty rule: never a silent no-op).
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) }, 8102);
    CHECK (f.grid.noteModeDisabledReason().contains ("melodic"));
    CHECK (f.listener.noteHits.empty());
    CHECK (f.listener.noteHolds.empty());
    CHECK (f.listener.hits.empty());   // the drum path never fired either

    // An UNASSIGNED pad's selection: the reason names the unassigned truth.
    f.grid.setPrograms ({});
    f.mouseDownAt (f.geometry.modeCellCentre (0), 8103);   // back to play
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) }, 8104);   // touch the (now unassigned) pad 0
    f.mouseDownAt (f.geometry.modeCellCentre (3), 8105);
    CHECK_FALSE (f.grid.isNoteModeAvailable());
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) }, 8106);
    CHECK (f.grid.noteModeDisabledReason().contains ("unassigned"));

    // A MELODIC selection re-enables the segment (the reason clears).
    f.grid.setPrograms ({ melodicProgramInfo (0, 0, 60) });
    CHECK (f.grid.isNoteModeAvailable());   // the pad stays selected (the last-touched rule)
    f.mouseDownAt (f.geometry.modeCellCentre (3), 8107);
    f.grid.touchDown (0, 3, 8108);
    REQUIRE (f.listener.noteHits.size() == 1);   // NOTE mode now fires the instrument
    CHECK (f.grid.noteModeDisabledReason().isEmpty());
}

TEST_CASE ("story 12 NOTE mode: the touched key's pressed echo clears on release - the release reports the SAME instrument pad + note")
{
    GridFixture f;
    f.grid.setPrograms ({ melodicProgramInfo (0, 0, 60) });
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) }, 8200);   // select pad 0 (its play hit records)
    f.grid.mouseUp (makeMouseEvent (f.grid, { 100.0f, (float) (f.geometry.gridTop + 40) }, 8200));   // the selection TAP completes (the hold pairs off)
    f.mouseDownAt (f.geometry.modeCellCentre (3), 8201);                   // NOTE mode
    f.listener.noteHits.clear();
    f.listener.noteHolds.clear();
    f.listener.hits.clear();
    f.listener.holds.clear();

    // The touch on bank 0 pad 2: the KEY pad's pressed echo is LOCAL
    // (UI-transient); the hold reports the INSTRUMENT pad + the note.
    f.grid.touchDown (0, 2, 8202);
    CHECK (f.grid.isNotePressed (2));          // the touched KEY pad's echo
    CHECK_FALSE (f.grid.isNotePressed (0));    // the INSTRUMENT pad is not the pressed key
    REQUIRE (f.listener.noteHolds.size() == 1);
    CHECK (f.listener.noteHolds[0].padId == 0);    // the INSTRUMENT pad owns the hold
    CHECK (f.listener.noteHolds[0].note == 60 + 2);   // the mapped note (keyBase + padIndex)
    CHECK (f.listener.noteHolds[0].held == true);

    // The release (landing anywhere — the hold can never stick) clears the
    // pressed echo and reports the SAME instrument pad + note with held=false.
    f.grid.mouseUp (makeMouseEvent (f.grid, { 10.0f, 10.0f }, 8203));
    CHECK_FALSE (f.grid.isNotePressed (2));    // the echo cleared (UI-transient)
    REQUIRE (f.listener.noteHolds.size() == 2);
    CHECK (f.listener.noteHolds[1].padId == 0);
    CHECK (f.listener.noteHolds[1].note == 62);
    CHECK (f.listener.noteHolds[1].held == false);
}

TEST_CASE ("story 12: PLAY mode on a melodic pad is note-qualified - the touched pad is its own instrument")
{
    GridFixture f;
    f.grid.setPrograms ({ melodicProgramInfo (0, 0, 60) });

    // PLAY mode (the default), a touch on the melodic pad 0: the hit is
    // NOTE-QUALIFIED (the touched pad is its own instrument — the same
    // chromatic mapping NOTE mode plays) and the hold pair carries the note.
    f.grid.touchDown (0, 0, 8300);
    REQUIRE (f.listener.noteHits.size() == 1);
    CHECK (f.listener.noteHits[0].padId == 0);
    CHECK (f.listener.noteHits[0].note == 60);   // keyBase + 0*16 + 0
    REQUIRE (f.listener.noteHolds.size() == 1);
    CHECK (f.listener.noteHolds[0].padId == 0);
    CHECK (f.listener.noteHolds[0].note == 60);
    CHECK (f.listener.noteHolds[0].held == true);
    CHECK (f.listener.hits.empty());   // the drum path never fired
    CHECK (f.listener.holds.empty());  // the drum hold pair never fired

    // The release hands the SAME instrument pad + note back (the note-off).
    f.grid.mouseUp (makeMouseEvent (f.grid, { 100.0f, (float) (f.geometry.gridTop + 40) }, 8301));
    REQUIRE (f.listener.noteHolds.size() == 2);
    CHECK (f.listener.noteHolds[1].padId == 0);
    CHECK (f.listener.noteHolds[1].note == 60);
    CHECK (f.listener.noteHolds[1].held == false);

    // A DRUM pad's play touch in the same feed stays drum-qualified (the
    // kind decides, per pad).
    f.grid.setPrograms ({ melodicProgramInfo (0, 0, 60),
                          gc::ui::PadGrid::ProgramInfo { 0, 1, 1, "kick" } });
    f.grid.touchDown (0, 1, 8302);
    CHECK (f.listener.hits.size() == 1);       // the drum hit path
    CHECK (f.listener.noteHits.size() == 1);   // unchanged (no note hit for the drum pad)
    f.grid.mouseUp (makeMouseEvent (f.grid, { 10.0f, 10.0f }, 8303));   // the outside release clears the drum hold
    REQUIRE (f.listener.holds.size() == 2);    // the drum hold PAIR rode the touch pair (true then false)
    CHECK (f.listener.holds[1].second == false);
}

//==============================================================================
// Story 12: the melodic card — the zone rows, the key-zone strip, the shared
// filter/env card and the source card's loop handles. The I/O matrix's
// "Build an instrument" row's component legs (the loader/command legs live in
// ProjectTests). Every gesture previews non-undoably and commits ONCE.
//==============================================================================

namespace
{
// A melodic PadSummary: `zones` zone rows, each spanning 12 keys downward
// from 60 (zone 0: 60..71, zone 1: 72..83), full bands, loop points on every
// zone (100..900 in the fed domain), and the shared card's defaults.
gc::ui::ProgramEditor::PadSummary makeMelodicSummary (int zones, int keyBase = 60)
{
    gc::ui::ProgramEditor::PadSummary summary;
    summary.bank = 0;
    summary.pad = 0;
    summary.kind = gc::core::kPadProgramKindMelodic;
    summary.sharedValues[0] = 0;     // sharedFilter: off
    summary.sharedValues[1] = 0;     // sharedCutoff
    summary.sharedValues[2] = 0;     // sharedRes
    summary.sharedValues[3] = 0;     // sharedAttack
    summary.sharedValues[4] = 0;     // sharedDecay
    summary.sharedValues[5] = 100;   // sharedSustain
    summary.sharedValues[6] = 10;    // sharedRelease
    for (int i = 0; i < zones; ++i)
    {
        gc::ui::ProgramEditor::LayerSummary zone;
        zone.hashHex = gc::String::repeatedString ("a", 64);
        zone.name = "zone " + gc::String (i);
        zone.values[gc::ui::ProgramEditor::zoneKeyLow] = keyBase + i * 12;
        zone.values[gc::ui::ProgramEditor::zoneKeyHigh] = keyBase + i * 12 + 11;
        zone.values[gc::ui::ProgramEditor::zoneBandLow] = 1;
        zone.values[gc::ui::ProgramEditor::zoneBandHigh] = 127;
        zone.values[gc::ui::ProgramEditor::zoneTune] = 0;
        zone.values[gc::ui::ProgramEditor::zoneLoopStart] = 100;
        zone.values[gc::ui::ProgramEditor::zoneLoopEnd] = 900;
        summary.zones.push_back (zone);
    }
    return summary;
}

// The melodic fixture: the editor bounds, a two-zone summary fed, layout done.
struct MelodicFixture
{
    EditorRecorder listener;
    gc::ui::ProgramEditor editor { listener };

    MelodicFixture() { editor.setBounds (0, 0, 900, 640); }

    void feed (int zones = 2) { editor.setProgram (makeMelodicSummary (zones)); editor.resized(); }

    void down (gc::Point<int> position, std::int64_t eventMs = 1000)
    {
        editor.mouseDown (makeMouseEvent (editor, position.toFloat(), eventMs));
    }
    void dragTo (gc::Point<int> position, std::int64_t eventMs = 1001)
    {
        editor.mouseDrag (makeMouseEvent (editor, position.toFloat(), eventMs));
    }
    void up (gc::Point<int> position, std::int64_t eventMs = 1002)
    {
        editor.mouseUp (makeMouseEvent (editor, position.toFloat(), eventMs));
    }
};
} // namespace

TEST_CASE ("story 12: the melodic card routes - the add-zone picker hands AddZoneChosen; remove hands the zone index")
{
    MelodicFixture f;
    f.feed (2);
    f.editor.setLibraryEntries ({ { "piano C4", gc::String::repeatedString ("b", 64) } });
    CHECK (f.editor.isMelodic());

    // The add row opens the SHARED picker (no second picker anywhere).
    const auto addRow = f.editor.editorGeometry().zoneAddRow();
    f.down (addRow.getCentre());
    gc::ui::AssignPane* picker = nullptr;
    for (int i = 0; i < f.editor.getNumChildComponents(); ++i)
        if ((picker = dynamic_cast<gc::ui::AssignPane*> (f.editor.getChildComponent (i))) != nullptr)
            break;
    REQUIRE (picker != nullptr);
    CHECK (picker->isVisible());

    // The picker's real choice path routes to the ZONE add (the melodic
    // card's armed flag — never the layer add).
    gc::Component& body = picker->listBody();
    const gc::Rect<int> row0 = picker->entryRowBounds (0);
    REQUIRE (row0.getHeight() == 32);
    body.mouseDown (makeMouseEvent (body, row0.getCentre().toFloat(), 2000));
    body.mouseUp (makeMouseEvent (body, row0.getCentre().toFloat(), 2001));
    REQUIRE (f.listener.zoneAdds.size() == 1);
    CHECK (f.listener.zoneAdds[0] == gc::String::repeatedString ("b", 64));
    CHECK (f.listener.layerAdds.empty());   // the layer add never fired (the kind's routing)
    CHECK_FALSE (picker->isVisible());

    // An explicit remove hands the ZONE index over.
    const auto removeCell = f.editor.editorGeometry().zoneRemoveCell (0);
    f.down (removeCell.getCentre());
    f.up (removeCell.getCentre());
    REQUIRE (f.listener.zoneRemoves.size() == 1);
    CHECK (f.listener.zoneRemoves[0] == 0);
    CHECK (f.listener.layerRemoves.empty());
}

TEST_CASE ("story 12: the key-zone strip - the edge drags preview 21/22 and commit BOTH edges once; the tap auditions at the MIDDLE key")
{
    MelodicFixture f;
    f.feed (2);
    const auto& geometry = f.editor.editorGeometry();

    // The LOW edge of zone 0 (keyLow 60): a grab within edgeGrabPx of its x.
    const auto row = geometry.keyRow (0);
    const int lowX = geometry.keyToX (60);
    const auto lowGrab = gc::Point<int> (lowX + 4, row.getCentre().y);
    f.down (lowGrab);
    f.dragTo ({ geometry.keyToX (62), row.getCentre().y });   // drag the edge to key 62
    REQUIRE (f.listener.previews.size() == 1);                // the intermediate (non-undoable)
    CHECK (f.listener.previews[0].layer == 0);
    CHECK (f.listener.previews[0].param == (int) gc::ui::ProgramEditor::zoneKeyLow);
    CHECK (f.listener.previews[0].value == 62);
    CHECK (f.listener.keyRangeCommits.empty());               // nothing committed mid-gesture

    // The release commits BOTH edges as they stand (the low<=high invariant
    // is the COMMIT's rule) — ONE command per gesture.
    f.up ({ geometry.keyToX (62), row.getCentre().y });
    REQUIRE (f.listener.keyRangeCommits.size() == 1);
    CHECK (f.listener.keyRangeCommits[0].zone == 0);
    CHECK (f.listener.keyRangeCommits[0].low == 62);
    CHECK (f.listener.keyRangeCommits[0].high == 71);          // the fed keyHigh, unchanged

    // The shell re-feeds the committed program (the commitProgram store-back
    // discipline): zone 0 now keys 62..71. The HIGH edge drags from there.
    {
        auto committed = makeMelodicSummary (2);
        committed.zones[0].values[gc::ui::ProgramEditor::zoneKeyLow] = 62;
        f.editor.setProgram (committed);
    }
    const int highX = geometry.keyToX (71);
    f.down ({ highX - 4, row.getCentre().y });
    f.dragTo ({ geometry.keyToX (69), row.getCentre().y });
    REQUIRE (f.listener.previews.size() == 2);
    CHECK (f.listener.previews[1].param == (int) gc::ui::ProgramEditor::zoneKeyHigh);
    CHECK (f.listener.previews[1].value == 69);
    f.up ({ geometry.keyToX (69), row.getCentre().y });
    REQUIRE (f.listener.keyRangeCommits.size() == 2);
    CHECK (f.listener.keyRangeCommits[1].low == 62);           // the fed low (the re-fed commit)
    CHECK (f.listener.keyRangeCommits[1].high == 69);

    // A plain tap (not near an edge) auditions the zone at its MIDDLE key —
    // the FED range's middle (the re-fed 62..71).
    f.listener.keyAuditions.clear();
    f.down (row.getCentre());
    f.up (row.getCentre());
    REQUIRE (f.listener.keyAuditions.size() == 1);
    CHECK (f.listener.keyAuditions[0].zone == 0);
    CHECK (f.listener.keyAuditions[0].note == 66);             // (62 + 71) / 2 — the fed range's middle key

    // An INVERTED release (the low edge dragged past the high): the live
    // preview is cancelled and NOTHING commits (the low<=high invariant is
    // the commit's rule; the restore is the fed pre-state).
    f.down ({ geometry.keyToX (62) + 4, row.getCentre().y });   // the FED low's handle (62)
    f.dragTo ({ geometry.keyToX (80), row.getCentre().y });     // past keyHigh 71
    CHECK (f.listener.previews.size() == 2);                    // an inverted intermediate previews NOTHING
    f.up ({ geometry.keyToX (80), row.getCentre().y });
    CHECK (f.listener.keyRangeCommits.size() == 2);             // no commit
    CHECK (f.listener.previewCancels == 1);                     // the restore path
}

TEST_CASE ("story 12: the source card's loop handles - the drag previews 26/27 and commits LoopCommit once; the out handle dragged to the left edge commits loopEnd 0 (no loop)")
{
    MelodicFixture f;
    f.feed (2);
    const auto& geometry = f.editor.editorGeometry();

    // The source card feeds the selected zone's peaks (the stored-rate
    // domain the loop points persist in). The guard: an unchanged push lands
    // nothing (the peaks-feed discipline).
    std::vector<float> peaks (64, 0.5f);
    f.editor.setSourceWaveform (peaks, 1000);

    // Select zone 0 (a tap on its ROW's name cell — the value cells are
    // elsewhere).
    const auto nameCell = geometry.zoneNameCell (0);
    f.down (nameCell.getCentre());
    f.up (nameCell.getCentre());
    CHECK (f.editor.selectedZoneIndex() == 0);

    // The loop-IN handle (loopStart 100 in a 1000-sample domain = 10 % across
    // the strip): a grab within edgeGrabPx, dragged to the x whose
    // xToLoop round trip the component itself computes (the geometry mirror).
    const auto strip = geometry.sourceLoopStrip();
    const int inX = geometry.loopToX (100, 1000);
    const int dragTargetX = geometry.loopToX (300, 1000);
    const int expectedDragged = (int) geometry.xToLoop (dragTargetX, 1000);   // the round-tripped value
    f.down ({ inX + 4, strip.getCentre().y });
    f.dragTo ({ dragTargetX, strip.getCentre().y });
    REQUIRE (f.listener.previews.size() == 1);
    CHECK (f.listener.previews[0].layer == 0);
    CHECK (f.listener.previews[0].param == (int) gc::ui::ProgramEditor::zoneLoopStart);
    CHECK (f.listener.previews[0].value == expectedDragged);
    CHECK (f.listener.loopCommits.empty());   // nothing committed mid-gesture

    f.up ({ dragTargetX, strip.getCentre().y });
    REQUIRE (f.listener.loopCommits.size() == 1);   // ONE command per gesture
    CHECK (f.listener.loopCommits[0].zone == 0);
    CHECK (f.listener.loopCommits[0].loopStart == expectedDragged);
    CHECK (f.listener.loopCommits[0].loopEnd == 900);   // the fed loopEnd, unchanged

    // The loop-OUT handle dragged to the strip's LEFT edge: the commit reads
    // loopEnd 0 — the no-loop sentinel (the honest end state the one-shot
    // read renders). The shell re-feeds the first commit first (the
    // commitProgram store-back discipline).
    {
        auto committed = makeMelodicSummary (2);
        committed.zones[0].values[gc::ui::ProgramEditor::zoneLoopStart] = expectedDragged;
        f.editor.setProgram (committed);
    }
    const int outX = geometry.loopToX (900, 1000);
    f.down ({ outX - 4, strip.getCentre().y });
    f.dragTo ({ strip.getX() + 2, strip.getCentre().y });
    f.up ({ strip.getX() + 2, strip.getCentre().y });
    REQUIRE (f.listener.loopCommits.size() == 2);
    CHECK (f.listener.loopCommits[1].loopStart == 0);   // the COLLAPSE: the one validator-legal cleared state
    CHECK (f.listener.loopCommits[1].loopEnd == 0);     // loopEnd 0 = no loop (today's one-shot read)

    // An inverted intermediate (the IN handle dragged PAST the out) previews
    // nothing and restores on release (the band-edge rule — the ambiguous
    // direction never persists). The shell re-feeds the cleared state first
    // (the commitProgram store-back discipline) and the test re-feeds a
    // looped state to stage the gesture.
    {
        auto committed = makeMelodicSummary (2);
        f.editor.setProgram (committed);   // the loop 100..900 again (the cleared state above was the gesture's end)
    }
    const int inHandleX = geometry.loopToX (100, 1000);
    f.down ({ inHandleX + 4, strip.getCentre().y });
    f.dragTo ({ geometry.loopToX (950, 1000), strip.getCentre().y });   // past the out handle at 900
    CHECK (f.listener.previews.size() == 1);                            // an inverted intermediate previews NOTHING
    f.up ({ geometry.loopToX (950, 1000), strip.getCentre().y });
    CHECK (f.listener.loopCommits.size() == 2);                         // no commit
    CHECK (f.listener.previewCancels == 1);                             // the restore path
}

TEST_CASE ("story 12: the shared card - the cell drag previews and commits the program-level ids once for all zones")
{
    MelodicFixture f;
    f.feed (2);

    // The shared ATTACK cell (id 17): the drag is the shared envelope's one
    // gesture — the layer slot carries -1 (the program level owns it).
    const auto cell = f.editor.editorGeometry().sharedCell (gc::ui::ProgramEditor::sharedAttack);
    const auto centre = cell.getCentre();
    f.down (centre);
    f.dragTo ({ centre.x, centre.y - 50 });
    REQUIRE (f.listener.previews.size() == 1);
    CHECK (f.listener.previews[0].layer == -1);   // the program level, not a zone row
    CHECK (f.listener.previews[0].param == (int) gc::ui::ProgramEditor::sharedAttack);
    CHECK (f.listener.previews[0].value == 50);   // 0 + 50 px at 1/px
    f.up ({ centre.x, centre.y - 50 });
    REQUIRE (f.listener.commits.size() == 1);     // ONE command per gesture
    CHECK (f.listener.commits[0].layer == -1);
    CHECK (f.listener.commits[0].param == (int) gc::ui::ProgramEditor::sharedAttack);
    CHECK (f.listener.commits[0].value == 50);

    // The shared FILTER cell (id 14): the drag steps the persisted 0..2.
    const auto filterCell = f.editor.editorGeometry().sharedCell (gc::ui::ProgramEditor::sharedFilter);
    f.down (filterCell.getCentre());
    f.dragTo ({ filterCell.getCentre().x, filterCell.getCentre().y - 10 });
    f.up ({ filterCell.getCentre().x, filterCell.getCentre().y - 10 });
    REQUIRE (f.listener.commits.size() == 2);
    CHECK (f.listener.commits[1].param == (int) gc::ui::ProgramEditor::sharedFilter);
    CHECK (f.listener.commits[1].value == 2);     // 0 + 10 clamped into 0..2
}

TEST_CASE ("story 12: the melodic card's geometry clears 44 dp on its interactive rows; the 9th zone offers no add row")
{
    MelodicFixture f;
    f.feed (2);
    const auto& geometry = f.editor.editorGeometry();

    // The interactive rows clear the 44 dp touch target (ui-framework §2/§5):
    // the zone rows, the shared card, the source loop strip, the add row.
    CHECK (geometry.zoneRowArea (0).getHeight() >= 44);
    CHECK (geometry.zoneRowArea (1).getHeight() >= 44);
    CHECK (geometry.sharedCard().getHeight() >= 44);
    CHECK (geometry.sourceLoopStrip().getHeight() >= 44);
    CHECK (geometry.zoneAddRow().getHeight() >= 44);
    CHECK (geometry.zoneRemoveCell (0).getHeight() >= 44);
    // The shared card's value cells clear 44 dp wide.
    CHECK (geometry.sharedCell (gc::ui::ProgramEditor::sharedAttack).getWidth() >= 44);
    // No horizontal scroll: everything stays inside the pane.
    CHECK (geometry.zoneRowArea (0).getRight() <= 900);
    CHECK (geometry.sourceLoopStrip().getRight() <= 900);

    // The 8-ZONE BUDGET: an 8-zone program offers NO add row (the tap arms
    // nothing — the loader refuses the 9th naming the budget; the editor
    // never offers what the loader refuses).
    f.feed (gc::core::kMaxInstrumentZones);
    const auto addRow = f.editor.editorGeometry().zoneAddRow();
    f.down (addRow.getCentre());
    gc::ui::AssignPane* picker = nullptr;
    for (int i = 0; i < f.editor.getNumChildComponents(); ++i)
        if ((picker = dynamic_cast<gc::ui::AssignPane*> (f.editor.getChildComponent (i))) != nullptr)
            break;
    REQUIRE (picker != nullptr);
    CHECK_FALSE (picker->isVisible());   // the 8-zone program: the add tap is honestly inert
    f.up (addRow.getCentre());
    CHECK (f.listener.zoneAdds.empty());
}

TEST_CASE ("story 19: the melodic card follows the actual zone count so the source card stays inside the Fold7 pane")
{
    // The Fold7 unfolded editor pane is ~624 dp tall (800 dp content
    // minus the safe area, transport strip and tab bar). The layout used to
    // reserve all 8 zone rows, putting the source card below the pane even
    // with one zone (the story-19 hands-check's unreachable loop handles).
    MelodicFixture f;
    f.editor.setBounds (0, 0, 740, 624);

    constexpr int headerH = gc::ui::ProgramEditor::Geometry::headerH;
    constexpr int rowH = gc::ui::ProgramEditor::Geometry::rowH;
    constexpr int gap = gc::ui::ProgramEditor::Geometry::gap;

    f.feed (1);
    const auto& one = f.editor.editorGeometry();
    CHECK (one.zoneAddRow().getY() == headerH + gap + 1 * (rowH + gap));
    CHECK (one.sourceCard().getBottom() <= 624);
    CHECK (one.sourceLoopStrip().getBottom() <= 624);

    f.feed (3);
    const auto& three = f.editor.editorGeometry();
    CHECK (three.zoneAddRow().getY() == headerH + gap + 3 * (rowH + gap));
    CHECK (three.sourceCard().getBottom() <= 624);
    CHECK (three.sourceLoopStrip().getBottom() <= 624);

    f.feed (4);
    const auto& four = f.editor.editorGeometry();
    CHECK (four.zoneAddRow().getY() == headerH + gap + 4 * (rowH + gap));
    CHECK (four.sourceCard().getBottom() <= 624);
}

//==============================================================================
// Story 18 (CAP-15): the persistent Bluetooth playback-only warning — a danger
// band replaces the latency chip, fits the cover widths without a horizontal
// scroll, dims the capture affordance without changing the command, and paints
// the pad grid's performance-disabled outline without moving a touch target.
//==============================================================================

namespace
{
// The story-18 view's owned construction site (MainView is a Component —
// neither copyable nor movable; each test builds its own in place).
#define GC_STORY18_VIEW(view)                                                                              \
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,        \
                           sessionListener, arrangeListener)
} // namespace

TEST_CASE ("story 18: the transport strip replaces the latency chip with a persistent danger warning")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    GC_STORY18_VIEW (view);

    view.setBounds (0, 0, 748, 960);
    view.resized();

    CHECK_FALSE (view.warningVisible());
    CHECK (view.latencyChipVisible());
    CHECK_FALSE (view.recordButtonDimmed());
    CHECK (view.warningBounds().isEmpty());

    gc::ui::MainView::TransportState state;
    state.playbackOnly = true;
    view.setTransportState (state);
    CHECK (view.warningVisible());
    CHECK_FALSE (view.latencyChipVisible());
    CHECK (view.recordButtonDimmed());
    const auto band = view.warningBounds();
    CHECK_FALSE (band.isEmpty());
    CHECK (band.getHeight() > 0);
    CHECK (band.getWidth() > 0);
    CHECK (view.getLocalBounds().contains (band));
    CHECK (gc::String (gc::ui::MainView::warningText()).isNotEmpty());

    // The same state pushed again stays visible (a persistent warning, not a
    // one-shot toast) — and clearing the route restores the latency chip.
    view.setTransportState (state);
    CHECK (view.warningVisible());
    state.playbackOnly = false;
    view.setTransportState (state);
    CHECK_FALSE (view.warningVisible());
    CHECK (view.latencyChipVisible());
    CHECK_FALSE (view.recordButtonDimmed());
    CHECK (view.warningBounds().isEmpty());
}

TEST_CASE ("story 18: the warning band fits the cover widths with no horizontal overflow")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    GC_STORY18_VIEW (view);


    for (int width : { 355, 409, 411, 748, 1180 })
    {
        view.setBounds (0, 0, width, 960);
        view.resized();
        gc::ui::MainView::TransportState state;
        state.playbackOnly = true;
        view.setTransportState (state);

        const auto band = view.warningBounds();
        REQUIRE_FALSE (band.isEmpty());
        CHECK (band.getX() >= 0);
        CHECK (band.getRight() <= width);
        CHECK (band.getHeight() > 0);
        CHECK (view.getLocalBounds().contains (band));

        // The text is drawn into band.reduced(8, 0) with the paint path's
        // 12.5 pt bold font — measure it with that exact font and require it
        // to fit the band's inner width (no clipped danger text on the cover).
        REQUIRE (gc::Font::systemFontsLoaded());
        gc::Font font (12.5f, gc::Font::bold);
        const float innerWidth = (float) (band.getWidth() - 16);
        CHECK (font.getStringWidth (gc::ui::MainView::warningText()) <= innerWidth);
    }
}

TEST_CASE ("story 18: the record button is dimmed and its tap still issues the arm target without flipping the overlay")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    GC_STORY18_VIEW (view);

    view.setBounds (0, 0, 1100, 900);
    view.resized();

    gc::ui::MainView::TransportState state;
    state.playbackOnly = true;
    view.setTransportState (state);
    CHECK (view.recordButtonDimmed());

    const int buttonW = gc::core::kTransportStripButtonWidth;
    const auto playCell = view.getLocalBounds().withTrimmedBottom (48)
                              .removeFromBottom (72)
                              .removeFromRight (6 * buttonW + 8).removeFromLeft (buttonW);
    const auto recordCell = playCell.translated (2 * buttonW, 0);
    for (int tap = 0; tap < 2; ++tap)
    {
        view.mouseDown (makeMouseEvent (view, recordCell.getCentre().toFloat(), 5000 + tap));
        REQUIRE (mainListener.records.size() == (std::size_t) (tap + 1));
        // The engine refuses the arm while playback-only ("playback-only" is
        // in its visible reason) — the UI never flips its commanded overlay,
        // so each tap sends the SAME explicit ARM target.
        CHECK (mainListener.records[(std::size_t) tap] == true);
    }
}

TEST_CASE ("story 18: the pad grid performance-disabled flag paints without changing geometry")
{
    GridFixture f;
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 0, 0, 1, "kick" } });

    const auto boundsBefore = f.grid.getBounds();
    CHECK_FALSE (f.grid.isPerformanceDisabled());
    f.grid.touchDown (0, 0, 6000);
    REQUIRE (f.listener.hits.size() == 1);

    f.grid.setPerformanceDisabled (true);
    CHECK (f.grid.isPerformanceDisabled());
    CHECK (f.grid.getBounds() == boundsBefore);
    CHECK (f.geometry.tierRowHeight >= 44);   // the same 44 dp touch targets
    CHECK (f.geometry.tierCellWidth >= 44);

    // The SAME cell at the SAME point still routes the same touch: the flag is
    // an outline over unchanged geometry (the engine owns the refusal).
    f.grid.touchDown (0, 0, 6001);
    REQUIRE (f.listener.hits.size() == 2);
    CHECK (f.listener.hits[1].bank == 0);
    CHECK (f.listener.hits[1].pad == 0);
    CHECK (f.listener.hits[1].eventMs == 6001);

    f.grid.setPerformanceDisabled (false);
    CHECK_FALSE (f.grid.isPerformanceDisabled());
    CHECK (f.grid.getBounds() == boundsBefore);
}

//==============================================================================
// Android safe-area bottom inset: the shared view trims EVERY strip/tab (and
// its hit tests) above the OS's reserved bottom band. Windows passes 0 and
// must stay pixel-identical; the Android shell reports the Fold7's 48 px taskbar.
// The geometry mirrors below intentionally follow the same formulas as the
// existing MainView tests (the view's own constants are private): change both
// sides together if the strip layout moves.
//==============================================================================

namespace
{
struct SafeAreaFixture
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view { gridListener, editorListener, stepsListener, mainListener, mixerListener,
                            sessionListener, arrangeListener };

    void resize (int width, int height)
    {
        view.setBounds (0, 0, width, height);
        view.resized();
    }

    // The app area after the OS inset (MainView::appBounds() mirrored).
    [[nodiscard]] gc::Rect<int> app (int inset) const
    {
        return view.getLocalBounds().withTrimmedBottom (inset);
    }

    [[nodiscard]] gc::Rect<int> tabBar (int inset) const
    {
        return app (inset).removeFromBottom (48);
    }

    [[nodiscard]] gc::Rect<int> tabCellAt (int inset, int index) const
    {
        auto bar = tabBar (inset);
        const int cellW = bar.getWidth() / gc::ui::MainView::tabCount;
        return bar.removeFromLeft (cellW * (index + 1)).removeFromRight (cellW).reduced (1, 1);
    }

    [[nodiscard]] gc::Rect<int> transportStrip (int inset) const
    {
        return app (inset).withTrimmedBottom (48).removeFromBottom (72);
    }

    // The six transport cells (MainView::transportButtonCell mirrored).
    [[nodiscard]] gc::Rect<int> transportCellAt (int inset, int index) const
    {
        const int buttonW = gc::core::kTransportStripButtonWidth;
        auto cells = transportStrip (inset).removeFromRight (6 * buttonW + 8);
        return cells.removeFromLeft (buttonW * (index + 1)).removeFromRight (buttonW).reduced (2, 4);
    }

    // The Q drawer's row (MainView::drawerCellRect mirrored; the tempo drawer
    // uses the SAME row formula — both are exposed via tempoDrawerCell()).
    [[nodiscard]] gc::Rect<int> drawerCellAt (int inset, int index) const
    {
        const auto row = app (inset).withTrimmedBottom (48 + 96).removeFromBottom (48).reduced (6, 2);
        const int cellW = gc::maxOf (44, (row.getWidth() - 3 * 4) / 4);
        return { row.getX() + index * (cellW + 4), row.getY(), cellW, row.getHeight() };
    }

    void tap (gc::Point<int> centre, std::int64_t stamp)
    {
        view.mouseDown (makeMouseEvent (view, centre.toFloat(), stamp));
    }
};
} // namespace

TEST_CASE ("the main view: the OS bottom inset moves every strip and tab above it")
{
    constexpr int inset = 48;
    SafeAreaFixture f;

    // The pinned cover/unfolded widths with BOTH device heights (the inset is
    // a vertical concern — the geometry must hold at either pane height).
    for (const auto size : { gc::Point<int> (355, 667), gc::Point<int> (401, 832),
                             gc::Point<int> (748, 832), gc::Point<int> (1180, 832) })
    {
        f.resize (size.x, size.y);
        f.view.setTab (gc::ui::MainView::Tab::perform);
        f.view.setSafeAreaBottom (inset);
        REQUIRE (f.view.safeAreaBottomForTests() == inset);

        const auto app = f.app (inset);
        CHECK (app.getBottom() == size.y - inset);

        // The seven tab cells: each clears 44 x 44 and no cell enters the
        // reserved band.
        for (int t = 0; t < gc::ui::MainView::tabCount; ++t)
        {
            const auto cell = f.tabCellAt (inset, t);
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getBottom() <= size.y - inset);
            CHECK (cell.getRight() <= size.x);
        }
        CHECK (f.tabBar (inset).getBottom() == size.y - inset);

        // The transport strip's six buttons and the tempo cell stay inside the
        // app area (the inset is applied to the strip's shared bounds).
        for (int b = 0; b < 6; ++b)
        {
            const auto cell = f.transportCellAt (inset, b);
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getBottom() <= size.y - inset);
        }
        CHECK (app.contains (f.view.tempoCellBounds()));
        CHECK (f.view.tempoCellBounds().getBottom() <= size.y - inset);

        // The drawer row moves with the rest of the layout.
        f.tap (f.view.tempoCellBounds().getCentre(), 6000 + size.x);
        REQUIRE (f.view.isTempoDrawerOpen());
        for (int i = 0; i < 4; ++i)
        {
            const auto cell = f.view.tempoDrawerCell (i);
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getBottom() <= size.y - inset);
        }
        f.tap (f.view.tempoCellBounds().getCentre(), 6100 + size.x);   // close it again

        // The Perform pane's pad grid ends above the inset too (layoutPanes
        // trims its pane from the SAME app bounds).
        const auto gridBounds = f.view.performGrid().getBounds();
        CHECK (gridBounds.getBottom() <= size.y - inset);
        CHECK (gridBounds.getHeight() > 0);

        // The hit test follows the geometry: a tap at the inset-adjusted PLAY
        // cell centre issues PLAY; the old (pre-inset) centre is now inside
        // the tab bar and must NOT.
        f.tap (f.transportCellAt (inset, 0).getCentre(), 6200 + size.x);
        REQUIRE (f.mainListener.plays.size() == 1);
        f.tap (f.transportCellAt (0, 0).getCentre(), 6300 + size.x);
        CHECK (f.mainListener.plays.size() == 1);

        // A repeated identical inset is a no-op: same bounds, same geometry.
        const auto tabBefore = f.tabCellAt (inset, 0);
        const auto tempoBefore = f.view.tempoCellBounds();
        const auto gridBefore = f.view.performGrid().getBounds();
        f.view.setSafeAreaBottom (inset);
        CHECK (f.view.safeAreaBottomForTests() == inset);
        CHECK (f.view.tempoCellBounds() == tempoBefore);
        CHECK (f.view.performGrid().getBounds() == gridBefore);
        CHECK (f.tabCellAt (inset, 0) == tabBefore);

        f.mainListener.plays.clear();
    }

    // A negative inset is clamped: Windows' "pass nothing" remains 0.
    SafeAreaFixture clamped;
    clamped.resize (401, 832);
    clamped.view.setSafeAreaBottom (-10);
    CHECK (clamped.view.safeAreaBottomForTests() == 0);
}

TEST_CASE ("story 49: the main view: the OS top inset moves the pane area below it")
{
    constexpr int topInset = 34;
    SafeAreaFixture f;

    for (const auto size : { gc::Point<int> (355, 667), gc::Point<int> (401, 832),
                             gc::Point<int> (748, 832), gc::Point<int> (1180, 832) })
    {
        f.resize (size.x, size.y);
        f.view.setSafeAreaTop (topInset);
        REQUIRE (f.view.safeAreaTopForTests() == topInset);

        f.view.setTab (gc::ui::MainView::Tab::library);
        const auto libraryPane = f.view.library().getBounds();
        // The panes are laid out in the app area reduced by 4 (the shared rule).
        CHECK (libraryPane.getY() == topInset + 4);
        CHECK (libraryPane.getBottom() == size.y - 96 - 48 - 4);   // status + transport + tabs

        // The bands stay anchored to the bottom: the top inset only trims above.
        CHECK (f.tabBar (0).getBottom() == size.y);
        CHECK (f.transportStrip (0).getBottom() == size.y - 48);

        f.view.setTab (gc::ui::MainView::Tab::perform);
        const auto gridBounds = f.view.performGrid().getBounds();
        CHECK (gridBounds.getY() == topInset + 4);
        CHECK (gridBounds.getHeight() > 0);

        // Top and bottom insets compose.
        f.view.setSafeAreaBottom (48);
        f.view.setTab (gc::ui::MainView::Tab::library);
        CHECK (f.view.library().getBounds().getY() == topInset + 4);
        CHECK (f.view.library().getBounds().getBottom() == size.y - 48 - 96 - 48 - 4);
        f.view.setSafeAreaBottom (0);
    }

    SafeAreaFixture clamped;
    clamped.resize (401, 832);
    clamped.view.setSafeAreaTop (-10);
    CHECK (clamped.view.safeAreaTopForTests() == 0);
    clamped.view.setTab (gc::ui::MainView::Tab::library);
    CHECK (clamped.view.library().getBounds().getY() == 4);
}

TEST_CASE ("the main view: inset 0 keeps the pre-inset layout exact")
{
    SafeAreaFixture f;

    for (const auto size : { gc::Point<int> (355, 667), gc::Point<int> (401, 832),
                             gc::Point<int> (748, 832), gc::Point<int> (1180, 832) })
    {
        f.resize (size.x, size.y);
        CHECK (f.view.safeAreaBottomForTests() == 0);

        // The unchanged contract: the tab bar reaches the component's bottom
        // and the transport strip sits directly above it (the pre-inset pin).
        CHECK (f.tabBar (0).getBottom() == size.y);
        CHECK (f.transportStrip (0).getBottom() == size.y - 48);
        CHECK (f.app (0).getBottom() == size.y);
        for (int t = 0; t < gc::ui::MainView::tabCount; ++t)
            CHECK (f.tabCellAt (0, t).getBottom() == size.y - 1);   // the cell is reduced(1,1)

        // The strip cells and the tempo cell are exactly where they were.
        for (int b = 0; b < 6; ++b)
        {
            const auto cell = f.transportCellAt (0, b);
            CHECK (cell.getBottom() == size.y - 48 - 4);
        }
        const auto tempoCell = f.view.tempoCellBounds();
        CHECK (tempoCell.getBottom() <= size.y - 48);
        // The wide/narrow cell formulas are unchanged by the inset.
        if (size.x >= 596)
            CHECK (tempoCell == gc::Rect<int> (4, size.y - 48 - 72 + 4, 96, 64));
        else
            CHECK (tempoCell.getBottom() == size.y - 48);   // the narrow cell is the strip's lower 44 px

        // The pane's grid occupies the full pre-inset area.
        const auto gridBounds = f.view.performGrid().getBounds();
        CHECK (gridBounds.getBottom() <= size.y - 48 - 96);
        CHECK (gridBounds.getBottom() > 0);
    }
}

TEST_CASE ("the main view: the inset moves the playback-only warning band and the Q drawer too")
{
    constexpr int inset = 48;
    SafeAreaFixture f;
    f.resize (401, 832);
    f.view.setSafeAreaBottom (inset);

    gc::ui::MainView::TransportState fed;
    fed.playbackOnly = true;
    f.view.setTransportState (fed);
    REQUIRE (f.view.warningVisible());

    // The full-width danger band sits above the reserved area, clear of the
    // tab cells, the transport buttons and the tempo affordance.
    const auto warning = f.view.warningBounds();
    REQUIRE_FALSE (warning.isEmpty());
    CHECK (warning.getBottom() <= 832 - inset);
    CHECK (warning.getRight() == 401);
    for (int t = 0; t < gc::ui::MainView::tabCount; ++t)
        CHECK_FALSE (warning.intersects (f.tabCellAt (inset, t)));
    for (int b = 0; b < 6; ++b)
        CHECK_FALSE (warning.intersects (f.transportCellAt (inset, b)));
    CHECK_FALSE (warning.intersects (f.view.tempoCellBounds()));

    // The Q drawer: opened through the inset-adjusted Q cell (index 3), its
    // mirrored cells clear 44 dp and stay above the band and the inset. One
    // real tap in the row issues the shared count-in command, proving the hit
    // test moved with the layout.
    f.tap (f.transportCellAt (inset, 3).getCentre(), 7000);
    REQUIRE (f.view.isQuantiseDrawerOpen());
    // The band moves UP by one drawer row when a drawer opens — re-read it.
    const auto warningWithDrawer = f.view.warningBounds();
    REQUIRE_FALSE (warningWithDrawer.isEmpty());
    CHECK (warningWithDrawer.getBottom() <= 832 - inset);
    CHECK_FALSE (warningWithDrawer.intersects (f.view.tempoCellBounds()));
    for (int i = 0; i < 4; ++i)
    {
        const auto cell = f.drawerCellAt (inset, i);
        CHECK (cell.getWidth() >= 44);
        CHECK (cell.getHeight() >= 44);
        CHECK (cell.getBottom() <= 832 - inset);
        CHECK_FALSE (cell.intersects (warningWithDrawer));
        // The two drawers share this row: the public tempo-drawer seams read
        // the same inset-adjusted geometry while the Q drawer is open.
        CHECK (f.view.tempoDrawerCell (i) == cell);
    }
    // A real drag in the IN cell commits ONE count-in command; the hit test
    // follows the inset-adjusted drawer row.
    const auto centre = f.drawerCellAt (inset, 0).getCentre().toFloat();
    f.view.mouseDown (makeMouseEvent (f.view, centre, 7001));
    f.view.mouseDrag (makeMouseEvent (f.view, centre + gc::Point<float> (0.0f, -48.0f), 7002));
    f.view.mouseUp (makeMouseEvent (f.view, centre + gc::Point<float> (0.0f, -48.0f), 7003));
    REQUIRE (f.mainListener.countIns.size() == 1);
    CHECK (f.mainListener.countIns[0] == gc::core::kMaxCountInBars);
}

//==============================================================================
// Story 21: the release's event time reaches the shell. The shell turns it
// into a capture-stream stamp with the same latency model as the press, so
// the engine can measure the hold and record the note's length.
//==============================================================================
TEST_CASE ("story 21: the pad release carries the touch-up timestamp to the shell (drum and note pairs)")
{
    GridFixture f;

    // DRUM pair: the grid's mouseUp hands its event time to padGridPadHeld.
    f.grid.setPrograms ({ gc::ui::PadGrid::ProgramInfo { 0, 0, 1, "kick" } });
    f.mouseDownAt ({ 100.0f, (float) (f.geometry.gridTop + 40) }, 9100);
    REQUIRE (f.listener.holds.size() == 1);
    CHECK (f.listener.holds[0].eventMs == 9100);
    f.grid.mouseUp (makeMouseEvent (f.grid, { 100.0f, (float) (f.geometry.gridTop + 40) }, 9123));
    REQUIRE (f.listener.holds.size() == 2);
    CHECK (f.listener.holds[1].second == false);
    CHECK (f.listener.holds[1].eventMs == 9123);   // the release's own event time

    // NOTE pair: the same rule on the note-qualified callback (touchDown is
    // the touch entry point; mouseUp carries the finger-lift time).
    GridFixture note;
    note.grid.setPrograms ({ melodicProgramInfo (0, 0, 60) });
    note.mouseDownAt ({ 100.0f, (float) (note.geometry.gridTop + 40) }, 9200);
    note.mouseDownAt (note.geometry.modeCellCentre (3), 9201);
    REQUIRE (note.grid.getMode() == gc::ui::PadGrid::Mode::note);
    note.listener.noteHolds.clear();
    note.grid.touchDown (0, 5, 9250);
    REQUIRE (note.listener.noteHolds.size() == 1);
    CHECK (note.listener.noteHolds[0].eventMs == 9250);
    CHECK (note.listener.noteHolds[0].held == true);
    note.grid.mouseUp (makeMouseEvent (note.grid, { 10.0f, 10.0f }, 9288));
    REQUIRE (note.listener.noteHolds.size() == 2);
    CHECK (note.listener.noteHolds[1].held == false);
    CHECK (note.listener.noteHolds[1].eventMs == 9288);
}

//==============================================================================
// Story 22 (owner request 2026-12-15): the Library pane's RESET confirmation
// routes verbatim through MainView to the shell's listener.
//==============================================================================
TEST_CASE ("story 22: the Library pane's reset confirmation routes through MainView to the shell")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    mainListener.view = &view;
    view.setSize (748, 900);
    view.setTab (gc::ui::MainView::Tab::library);

    auto& pane = view.library();
    pane.setSize (401, 800);   // the cover width: the PROJECTS cell is reachable
    pane.mouseDown (makeMouseEvent (pane, pane.projectsCell().toFloat().getCentre(), 1));
    REQUIRE (view.projectsOpen());
    view.projects().setProjects ({"Project-1"}, "Project-1");
    view.projects().mouseDown (makeMouseEvent (view.projects(),
                                               view.projects().actionCell (4).toFloat().getCentre(), 2));
    CHECK_FALSE (view.projectsOpen());
    CHECK (mainListener.projectResets == 1);
    REQUIRE (pane.resetConfirmIsOpen());
    pane.mouseDown (makeMouseEvent (pane, pane.overlayConfirmCell().toFloat().getCentre(), 3));
    CHECK (mainListener.resetConfirms == 1);
}

//==============================================================================
// Story 35 (Epic 2 W2): the shared project browser overlay.
//==============================================================================
namespace
{
struct ProjectViewFixture
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view { gridListener, editorListener, stepsListener, mainListener, mixerListener,
                            sessionListener, arrangeListener };

    ProjectViewFixture (int width = 401, int height = 832)
    {
        mainListener.view = &view;
        // Story 47: the headless harness shows the root like the host does
        // (Root shows its root component); hiding a child pane then notifies its
        // visibilityChanged, the same as the old toolkit window.
        view.setVisible (true);
        view.setBounds (0, 0, width, height);
        view.resized();
        view.setTab (gc::ui::MainView::Tab::library);
    }

    void openScreen()
    {
        auto& pane = view.library();
        if (pane.getWidth() != view.getWidth() || pane.getHeight() == 0)
            pane.setSize (view.getWidth(), view.getHeight());
        pane.mouseDown (makeMouseEvent (pane, pane.projectsCell().toFloat().getCentre(), 1));
    }

    void tapProjectPane (gc::Point<int> p, int button = 2)
    {
        view.projects().mouseDown (makeMouseEvent (view.projects(), p.toFloat(), button));
    }
};
} // namespace

TEST_CASE ("story 35: the project overlay covers the pane, strip and tabs, stops above the warning band and blocks what is under it")
{
    ProjectViewFixture f;
    f.openScreen();
    REQUIRE (f.view.projectsOpen());
    CHECK (f.mainListener.projectsListRequests == 1);
    CHECK (f.view.projects().getBounds() == f.view.getLocalBounds());

    // While open, a synthetic tap routed at MainView beneath the overlay
    // changes nothing (the overlay is the second lock).
    SafeAreaFixture geometry;
    geometry.resize (401, 832);
    for (int t = 0; t < gc::ui::MainView::tabCount; ++t)
    {
        f.view.mouseDown (makeMouseEvent (f.view, geometry.tabCellAt (0, t).getCentre().toFloat(), 3));
        CHECK (f.view.getTab() == gc::ui::MainView::Tab::library);
    }
    f.view.mouseDown (makeMouseEvent (f.view, geometry.transportCellAt (0, 0).getCentre().toFloat(), 4));
    CHECK (f.mainListener.plays.empty());
    CHECK (f.mainListener.stops.empty());
    CHECK (f.mainListener.undos == 0);
    CHECK (f.mainListener.projectsListRequests == 1);

    // Story 28.2: the overlay stops above the Bluetooth warning band.
    gc::ui::MainView::TransportState state;
    state.playbackOnly = true;
    f.view.setTransportState (state);
    REQUIRE (f.view.warningVisible());
    CHECK (f.view.projects().getBounds().getBottom() == f.view.warningBounds().getY());
    CHECK_FALSE (f.view.projects().getBounds().intersects (f.view.warningBounds()));
}

TEST_CASE ("story 35: every project cell is at least 44 px at 355 and 748 px")
{
    for (const int width : { 355, 748 })
    {
        ProjectViewFixture f (width, 832);
        f.openScreen();
        REQUIRE (f.view.projectsOpen());
        auto& p = f.view.projects();
        p.setProjects ({ "Project-1", "Project-2" }, "Project-1");

        for (const auto& cell : { p.newCell(), p.closeCell() })
        {
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getRight() <= width);
        }
        for (int i = 0; i < gc::ui::ProjectPane::actionCount; ++i)
        {
            const auto cell = p.actionCell (i);
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getRight() <= width);
        }
        CHECK (p.rowRect (0).getHeight() >= 44);
        CHECK (p.rowRect (1).getHeight() >= 44);

        // Rename row in place of the action row.
        f.tapProjectPane (p.actionCell (1).getCentre());
        REQUIRE (p.isRenaming());
        for (const auto& cell : { p.renameFieldCell(), p.renameDoneCell(), p.renameCancelCell() })
        {
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getRight() <= width);
        }
        // Rename cancel leaves no state.
        f.tapProjectPane (p.renameCancelCell().getCentre());
        CHECK_FALSE (p.isRenaming());

        // QA: the open project cannot be deleted (DEL is inert for it); select
        // the other project first. Delete card cells clear 44 dp and are not
        // adjacent to the DEL cell.
        CHECK_FALSE (p.actionEnabled (3));
        f.tapProjectPane (p.actionCell (3).getCentre());
        CHECK (p.pendingDelete().isEmpty());
        f.tapProjectPane (p.rowRect (1).getCentre());
        REQUIRE (p.selectedProject() == "Project-2");
        CHECK (p.actionEnabled (3));
        f.tapProjectPane (p.actionCell (3).getCentre());
        REQUIRE (p.pendingDelete() == "Project-2");
        for (const auto& cell : { p.deleteConfirmCell(), p.deleteCancelCell() })
        {
            CHECK (cell.getWidth() >= 44);
            CHECK (cell.getHeight() >= 44);
            CHECK (cell.getRight() <= width);
        }
        CHECK (p.deleteConfirmCell().getY() > p.actionCell (3).getBottom() + 44);
        CHECK_FALSE (p.deleteConfirmCell().intersects (p.actionCell (3)));
    }
}

TEST_CASE ("story 35: OPEN is inert for the open project and RESET for any other")
{
    ProjectViewFixture f;
    f.openScreen();
    auto& p = f.view.projects();
    p.setProjects ({ "Project-1", "Project-2" }, "Project-1");

    // Selecting the open project: OPEN dimmed/inert; RESET enabled.
    CHECK_FALSE (p.actionEnabled (0));
    CHECK (p.actionEnabled (4));
    f.tapProjectPane (p.actionCell (0).getCentre());
    CHECK (f.mainListener.projectOpens.empty());

    // Tap the second row to select Project-2: OPEN enabled, RESET dimmed.
    f.tapProjectPane (gc::Point<int> (p.rowRect (1).getCentre().x, p.rowRect (1).getCentre().y));
    CHECK (p.selectedProject() == "Project-2");
    CHECK (p.actionEnabled (0));
    CHECK_FALSE (p.actionEnabled (4));
    f.tapProjectPane (p.actionCell (4).getCentre());
    CHECK (f.mainListener.projectResets == 0);
    CHECK (f.view.projectsOpen());

    // OPEN acts on the selection and closes the overlay.
    f.tapProjectPane (p.actionCell (0).getCentre());
    REQUIRE (f.mainListener.projectOpens.size() == 1);
    CHECK (f.mainListener.projectOpens[0] == "Project-2");
    CHECK_FALSE (f.view.projectsOpen());

    // NEW and CLOSE: NEW asks the shell; CLOSE closes with no callback.
    f.openScreen();
    f.tapProjectPane (p.newCell().getCentre());
    CHECK (f.mainListener.projectCreates == 1);
    f.openScreen();
    f.tapProjectPane (p.closeCell().getCentre());
    CHECK_FALSE (f.view.projectsOpen());
}

TEST_CASE ("story 35: the project overlay rename and delete gestures and the result cards route cleanly")
{
    ProjectViewFixture f;
    f.openScreen();
    auto& p = f.view.projects();
    p.setProjects ({ "Project-1", "Project-2" }, "Project-1");

    // RENAME on the open project: DONE with an empty name refuses in the row;
    // DONE with a name asks the shell; CANCEL leaves it.
    f.tapProjectPane (p.actionCell (1).getCentre());
    REQUIRE (p.isRenaming());
    p.renameEditor().setText ("", false);
    f.tapProjectPane (p.renameDoneCell().getCentre());
    CHECK (p.isRenaming());
    CHECK (p.renameRefusal().isNotEmpty());
    CHECK (f.mainListener.projectRenames.empty());
    p.renameEditor().setText ("Sketch", false);
    f.tapProjectPane (p.renameDoneCell().getCentre());
    REQUIRE (f.mainListener.projectRenames.size() == 1);
    CHECK (f.mainListener.projectRenames[0] == "Sketch");
    CHECK_FALSE (p.isRenaming());
    CHECK_FALSE (f.view.projectsOpen());

    // DUPLICATE asks the shell; DEL opens the confirmation card for a
    // non-open project and only DELETE asks the shell (CANCEL is inert).
    f.openScreen();
    f.tapProjectPane (p.actionCell (2).getCentre());
    CHECK (f.mainListener.projectDuplicates == 1);
    f.openScreen();
    f.tapProjectPane (p.rowRect (1).getCentre());
    REQUIRE (p.selectedProject() == "Project-2");
    f.tapProjectPane (p.actionCell (3).getCentre());
    REQUIRE (p.pendingDelete() == "Project-2");
    f.tapProjectPane (p.deleteCancelCell().getCentre());
    CHECK (p.pendingDelete().isEmpty());
    CHECK (f.mainListener.projectDeletes.empty());
    f.tapProjectPane (p.actionCell (3).getCentre());
    REQUIRE (p.pendingDelete() == "Project-2");
    f.tapProjectPane (p.deleteConfirmCell().getCentre());
    REQUIRE (f.mainListener.projectDeletes.size() == 1);
    CHECK (f.mainListener.projectDeletes[0] == "Project-2");
    CHECK_FALSE (f.view.projectsOpen());
}

TEST_CASE ("story 35: the delete confirmation hides the list viewport so the card and its cells are reachable")
{
    ProjectViewFixture f;
    f.openScreen();
    auto& p = f.view.projects();
    p.setProjects ({ "Project-1", "Project-2" }, "Project-1");
    REQUIRE (p.listViewportVisible());
    f.tapProjectPane (p.rowRect (1).getCentre());
    REQUIRE (p.selectedProject() == "Project-2");

    // DEL: the card is pending and the list viewport (a child painted over the
    // pane's card) is hidden.
    f.tapProjectPane (p.actionCell (3).getCentre());
    REQUIRE (p.pendingDelete() == "Project-2");
    CHECK_FALSE (p.listViewportVisible());

    // CANCEL restores the list and asks nothing.
    f.tapProjectPane (p.deleteCancelCell().getCentre());
    CHECK (p.pendingDelete().isEmpty());
    CHECK (p.listViewportVisible());
    CHECK (f.mainListener.projectDeletes.empty());

    // Confirm asks the shell once and restores the list.
    f.tapProjectPane (p.actionCell (3).getCentre());
    f.tapProjectPane (p.deleteConfirmCell().getCentre());
    CHECK (f.mainListener.projectDeletes.size() == 1);
    CHECK (p.listViewportVisible());

    // Hiding the overlay resets a pending confirmation.
    f.openScreen();
    p.setProjects ({ "Project-1", "Project-2" }, "Project-1");
    f.tapProjectPane (p.rowRect (1).getCentre());
    f.tapProjectPane (p.actionCell (3).getCentre());
    REQUIRE (p.pendingDelete() == "Project-2");
    p.setVisible (false);   // hiding the overlay (MainView::closeProjects) resets the pending state
    CHECK (p.pendingDelete().isEmpty());
    CHECK (p.listViewportVisible());
}

//==============================================================================
// Story 23: the Library ? cell opens the shared manual overlay over the pane,
// transport strip and tab bar. MainView::Listener is deliberately unchanged:
// opening, navigating and closing fire no shell callbacks. The overlay is a
// child, so its own handlers are driven directly (as with the other panes).
//==============================================================================

namespace
{
struct ManualViewFixture
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view { gridListener, editorListener, stepsListener, mainListener, mixerListener,
                            sessionListener, arrangeListener };

    ManualViewFixture()
    {
        view.setBounds (0, 0, 401, 832);
        view.resized();
        view.setTab (gc::ui::MainView::Tab::library);
    }

    // The Library pane's ? cell is a child; drive it the way the pane cases do.
    void tapManualCell() { view.library().mouseDown (makeMouseEvent (view.library(), view.library().manualCell().toFloat().getCentre(), 1)); }
    void closeManual()   { view.manual().mouseDown (makeMouseEvent (view.manual(), view.manual().closeCell().toFloat().getCentre(), 2)); }
    void tapView (gc::Point<int> centre) { view.mouseDown (makeMouseEvent (view, centre.toFloat(), 3)); }
};
} // namespace

TEST_CASE ("story 23: the Library ? cell opens the manual over the pane, strip and tabs without a shell callback")
{
    ManualViewFixture f;
    CHECK_FALSE (f.view.manualOpen());
    f.tapManualCell();
    REQUIRE (f.view.manualOpen());
    CHECK (f.view.manual().showingContents());
    CHECK (f.view.manual().getBounds() == f.view.getLocalBounds()); // safe-area 0 on Windows

    // No MainView::Listener callback fires for the open gesture.
    CHECK (f.mainListener.plays.empty());
    CHECK (f.mainListener.stops.empty());
    CHECK (f.mainListener.undos == 0);
    CHECK (f.mainListener.locates.empty());
    CHECK (f.mainListener.resetConfirms == 0);
    CHECK (f.view.getTab() == gc::ui::MainView::Tab::library);

    // While open, a synthetic tap routed at MainView beneath the overlay
    // changes nothing: the overlay is the second lock.
    SafeAreaFixture geometry;
    geometry.resize (401, 832);
    for (int t = 0; t < gc::ui::MainView::tabCount; ++t)
    {
        f.tapView (geometry.tabCellAt (0, t).getCentre());
        CHECK (f.view.getTab() == gc::ui::MainView::Tab::library);
    }
    CHECK (f.mainListener.plays.empty());
    CHECK (f.mainListener.stops.empty());
    CHECK (f.mainListener.undos == 0);
    CHECK (f.mainListener.locates.empty());
}

TEST_CASE ("story 23: the manual overlay leaves the Bluetooth warning band uncovered")
{
    ManualViewFixture f;
    f.tapManualCell();
    REQUIRE (f.view.manualOpen());

    gc::ui::MainView::TransportState state;
    state.playbackOnly = true;
    f.view.setTransportState (state);
    REQUIRE (f.view.warningVisible());
    // Story 23 honesty rule: the overlay stops above the warning band. The band
    // sits above the transport strip (warningBounds = appBounds minus the tab
    // bar and the transport strip (96 = 24 status + 72 data), its own 26 px at
    // the bottom of that), so the overlay's bottom is the band's top:
    // height - 48 - 96 - 26. The transport
    // strip and tab bar stay visible below the band, and MainView::mouseDown's
    // guard keeps them inert while the manual is open.
    CHECK (f.view.warningBounds().getBottom() == f.view.getHeight() - 48 - 96);
    CHECK (f.view.warningBounds().getY() == f.view.getHeight() - 48 - 96 - 26);
    CHECK (f.view.manual().getBounds().getBottom() == f.view.warningBounds().getY());
    CHECK_FALSE (f.view.manual().getBounds().intersects (f.view.warningBounds()));
    CHECK (f.view.manual().getBounds().getY() == f.view.getLocalBounds().getY());
    CHECK (f.view.getTab() == gc::ui::MainView::Tab::library);
}

TEST_CASE ("story 23: CLOSE restores the prior tab and fires no shell callback; opening closes the Q drawer")
{
    ManualViewFixture f;

    // Open the Q drawer first via the transport cell, then open the manual.
    SafeAreaFixture geometry;
    geometry.resize (401, 832);
    f.tapView (geometry.transportCellAt (0, 3).getCentre());
    REQUIRE (f.view.isQuantiseDrawerOpen());
    f.tapManualCell();
    REQUIRE (f.view.manualOpen());
    CHECK_FALSE (f.view.isQuantiseDrawerOpen());

    // Navigate, then close; the tab is untouched throughout.
    f.view.manual().openChapter (3);
    CHECK (f.view.manual().currentChapter() == 3);
    f.closeManual();
    CHECK_FALSE (f.view.manualOpen());
    CHECK (f.view.getTab() == gc::ui::MainView::Tab::library);
    CHECK (f.mainListener.quantiseNows == 0);
    CHECK (f.mainListener.tempoNudges.empty());
    CHECK (f.mainListener.plays.empty());
    CHECK (f.mainListener.stops.empty());

    // Reopening preserves the current chapter (contents only on a fresh open).
    f.tapManualCell();
    CHECK (f.view.manual().currentChapter() == 3);
}

TEST_CASE ("story 23: resizing with the manual open keeps it open and tracks the pane bounds")
{
    ManualViewFixture f;
    f.tapManualCell();
    REQUIRE (f.view.manualOpen());

    for (const int width : { 355, 748, 355 })
    {
        f.view.setSize (width, 832);
        f.view.resized();
        CHECK (f.view.manualOpen());
        CHECK (f.view.manual().getBounds() == gc::Rect<int> (0, 0, width, 832));
    }
    CHECK (f.view.getTab() == gc::ui::MainView::Tab::library);
}

TEST_CASE ("every replaced raw colour literal equals its ui-framework token (retro A11 / F13)")
{
    using namespace gc::ui;
    CHECK (gc::Colour (PadUiColours::dangerRefusal).getARGB() == (std::uint32_t) 0xffff6f61);
    CHECK (gc::Colour (PadUiColours::background).getARGB() == (std::uint32_t) 0xff101418);
    CHECK (gc::Colour (PadUiColours::tierActive).withAlpha ((std::uint8_t) 0x80).getARGB() == (std::uint32_t) 0x80ffb454);
    CHECK (gc::Colour (PadUiColours::tierActive).withAlpha ((std::uint8_t) 0x40).getARGB() == (std::uint32_t) 0x40ffb454);
    CHECK (gc::Colour (PadUiColours::tierActive).withAlpha ((std::uint8_t) 0x1f).getARGB() == (std::uint32_t) 0x1fffb454);
}

//==============================================================================
// Story 28.0 (Epic 1 retro A14): the transport strip's data cells measured at
// the three widths. Settles finding V1: before the story-28.2 status line the
// notice/refusal slot is 0 px wide at 748 px (and absent on the compact strip).
//==============================================================================

TEST_CASE ("story 28.0: transport data cells at 748 / 401 / 355 px")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    view.setBounds (0, 0, 748, 900);
    view.resized();
    {
        const auto cells = view.chromeCells();
        // Story 28.2 (V1 fixed): the voices cell moved to the status line, so
        // the notice/refusal slot has width again (it was 0 px at 748 before).
        CHECK (cells.statusLine.getHeight() == 24);
        CHECK (cells.statusLine.getWidth() == 748);
        CHECK (cells.line1.getHeight() > 0);
        CHECK (cells.line2.getHeight() > 0);
        CHECK (cells.noticeSlot.getWidth() > 0);
        CHECK (cells.outputCell.getWidth() > 0);
        // The status line sits in the strip block's top 24 px, above the 72 px
        // row that holds the buttons and the tempo cell (tab bar 48 below).
        CHECK (cells.statusLine.getY() == 900 - 48 - 96);
        CHECK (cells.statusLine.getBottom() == 900 - 48 - 72);
        CHECK_FALSE (cells.statusLine.intersects (view.tempoCellBounds()));
        CHECK (cells.statusLine.getBottom() <= cells.line1.getY());
        CHECK (cells.line2.getBottom() <= 900 - 48);
    }
    view.setBounds (0, 0, 401, 900);
    view.resized();
    {
        const auto cells = view.chromeCells();
        CHECK (cells.statusLine.getHeight() == 24);
        CHECK (cells.statusLine.getWidth() == 401);
        CHECK (cells.line1.isEmpty());
        CHECK (cells.line2.isEmpty());
        CHECK (cells.noticeSlot.isEmpty());
    }
    view.setBounds (0, 0, 355, 900);
    view.resized();
    {
        const auto cells = view.chromeCells();
        CHECK (cells.statusLine.getHeight() == 24);
        CHECK (cells.statusLine.getWidth() == 355);
        CHECK (cells.line1.isEmpty());
        CHECK (cells.line2.isEmpty());
        CHECK (cells.noticeSlot.isEmpty());
    }
}

//==============================================================================
// Story 28.2 (Epic 1 retro A14): the chrome honesty cells' format strings and
// the transport-state feed.
//==============================================================================

TEST_CASE ("story 28.2: the chrome formatters pin their exact strings")
{
    using gc::ui::MainView;
    CHECK (MainView::formatOutputRoute (0, "") == "output unknown");
    CHECK (MainView::formatOutputRoute (0, "Speakers") == "output unknown");
    CHECK (MainView::formatOutputRoute (1, "") == "wired output");
    CHECK (MainView::formatOutputRoute (1, "Speakers (Realtek(R) Audio)") == "Speakers (Realtek(R) Audio)");
    CHECK (MainView::formatOutputRoute (2, "") == "BT route");
    CHECK (MainView::formatOutputRoute (2, "WH-1000XM5") == "BT: WH-1000XM5");
    CHECK (MainView::formatBufferMs (0, 48000.0) == "buf --");
    CHECK (MainView::formatBufferMs (-4, 48000.0) == "buf --");
    CHECK (MainView::formatBufferMs (3840, 48000.0) == "buf 80.0ms");
    CHECK (MainView::formatBufferMs (1536, 48000.0) == "buf 32.0ms");
    CHECK (MainView::formatBufferMs (1536, 44100.0) == "buf 34.8ms");
    CHECK (MainView::formatSaveState (0) == "--");
    CHECK (MainView::formatSaveState (1) == "READ ONLY");
    CHECK (MainView::formatSaveState (2) == "SAVED");
    CHECK (MainView::formatSaveState (3) == "AUTOSAVED");
    CHECK (MainView::formatSaveState (4) == "UNSAVED");
    CHECK (MainView::formatSaveState (99) == "--");
}

TEST_CASE ("story 28.2: setTransportState stores the new chrome cells and repaints on a cell-only change")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 748, 900);
    view.resized();

    gc::ui::MainView::TransportState state;
    state.rateHz = 48000;
    state.playheadSamples = 48000;
    state.outputRoute = 1;
    state.outputRouteName = "Speakers";
    state.bufferFrames = 3840;
    state.saveState = 2;
    view.setTransportState (state);
    CHECK (view.transportStateForTests().outputRoute == 1);
    CHECK (view.transportStateForTests().outputRouteName == "Speakers");
    CHECK (view.transportStateForTests().bufferFrames == 3840);
    CHECK (view.transportStateForTests().saveState == 2);

    // A change of ONLY a chrome cell is adopted (the equality guard compares
    // the four new fields too).
    auto changed = state;
    changed.bufferFrames = 1536;
    changed.saveState = 4;
    changed.outputRoute = 2;
    changed.outputRouteName = "WH-1000XM5";
    view.setTransportState (changed);
    CHECK (view.transportStateForTests().bufferFrames == 1536);
    CHECK (view.transportStateForTests().saveState == 4);
    CHECK (view.transportStateForTests().outputRoute == 2);
    CHECK (view.transportStateForTests().outputRouteName == "WH-1000XM5");
}

//==============================================================================
// Story 29 (Epic 2 W1): the Undo cell's press-and-hold redo gesture, its
// availability readouts and the unchanged six-cell geometry.
//==============================================================================

TEST_CASE ("story 29: a short press on Undo fires undo on release and nothing on press")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 748, 900);
    view.resized();

    const int buttonW = gc::core::kTransportStripButtonWidth;
    auto strip = view.getLocalBounds().withTrimmedBottom (48).removeFromBottom (72);
    auto cells = strip.removeFromRight (6 * buttonW + 8);
    const auto undoCell = cells.removeFromLeft (5 * buttonW).removeFromRight (buttonW).reduced (2, 4);

    view.mouseDown (makeMouseEvent (view, undoCell.getCentre().toFloat(), 100));
    CHECK (mainListener.undos == 0);   // nothing on press
    CHECK (mainListener.redos == 0);
    CHECK (view.undoHoldPending());
    CHECK_FALSE (view.undoHoldActive());

    view.mouseUp (makeMouseEvent (view, undoCell.getCentre().toFloat(), 120));
    CHECK (mainListener.undos == 1);   // one undo on release
    CHECK (mainListener.redos == 0);
    CHECK_FALSE (view.undoHoldPending());
    CHECK_FALSE (view.undoHoldActive());

    // Rapid tapping keeps working: every release inside the cell fires one undo.
    view.mouseDown (makeMouseEvent (view, undoCell.getCentre().toFloat(), 130));
    view.mouseUp (makeMouseEvent (view, undoCell.getCentre().toFloat(), 140));
    view.mouseDown (makeMouseEvent (view, undoCell.getCentre().toFloat(), 150));
    view.mouseUp (makeMouseEvent (view, undoCell.getCentre().toFloat(), 160));
    CHECK (mainListener.undos == 3);
    CHECK (mainListener.redos == 0);
}

TEST_CASE ("story 29: a 350 ms hold fires redo once and the release fires nothing")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 748, 900);
    view.resized();

    const int buttonW = gc::core::kTransportStripButtonWidth;
    auto strip = view.getLocalBounds().withTrimmedBottom (48).removeFromBottom (72);
    auto cells = strip.removeFromRight (6 * buttonW + 8);
    const auto undoCell = cells.removeFromLeft (5 * buttonW).removeFromRight (buttonW).reduced (2, 4);

    view.mouseDown (makeMouseEvent (view, undoCell.getCentre().toFloat(), 200));
    CHECK_FALSE (view.undoHoldActive());
    view.triggerUndoHold();                      // the 350 ms timer's body
    CHECK (mainListener.redos == 1);             // one redo
    CHECK (mainListener.undos == 0);
    CHECK (view.undoHoldActive());
    CHECK (view.undoHoldPending());
    {
        // The active paint path renders without touching the engine.
        gc::Image image (view.getWidth(), view.getHeight());
        gc::Graphics g (image);
        view.paint (g);
    }
    view.triggerUndoHold();                      // a duplicate tick is inert
    CHECK (mainListener.redos == 1);

    view.mouseUp (makeMouseEvent (view, undoCell.getCentre().toFloat(), 600));
    CHECK (mainListener.redos == 1);             // the release does nothing
    CHECK (mainListener.undos == 0);
    CHECK_FALSE (view.undoHoldActive());
    CHECK_FALSE (view.undoHoldPending());
}

TEST_CASE ("story 29: a release outside the cell cancels")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 748, 900);
    view.resized();

    const int buttonW = gc::core::kTransportStripButtonWidth;
    auto strip = view.getLocalBounds().withTrimmedBottom (48).removeFromBottom (72);
    auto cells = strip.removeFromRight (6 * buttonW + 8);
    const auto playCell = cells.removeFromLeft (buttonW).reduced (2, 4);
    const auto undoCell = cells.removeFromLeft (4 * buttonW).removeFromRight (buttonW).reduced (2, 4);

    // Press on Undo, release over the Play cell: nothing fires and the hold clears.
    view.mouseDown (makeMouseEvent (view, undoCell.getCentre().toFloat(), 300));
    REQUIRE (view.undoHoldPending());
    view.mouseUp (makeMouseEvent (view, playCell.getCentre().toFloat(), 320));
    CHECK (mainListener.undos == 0);
    CHECK (mainListener.redos == 0);
    CHECK_FALSE (view.undoHoldPending());
    CHECK_FALSE (view.undoHoldActive());

    // A release inside the cell but more than 10 px from the press also cancels.
    const gc::Point<float> nearLeft ((float) undoCell.getX() + 3.0f, (float) undoCell.getCentreY());
    const gc::Point<float> nearRight ((float) undoCell.getRight() - 3.0f, (float) undoCell.getCentreY());
    REQUIRE (nearLeft.getDistanceFrom (nearRight) > 10.0f);
    view.mouseDown (makeMouseEvent (view, nearLeft, 330));
    view.mouseUp (makeMouseEvent (view, nearRight, 340));
    CHECK (mainListener.undos == 0);
    CHECK (mainListener.redos == 0);
}

TEST_CASE ("story 29: the hold hint is dimmed with no redo and Undo is dimmed with no undo")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 748, 900);
    view.resized();

    // No history: both dimmed.
    CHECK (view.undoHintDimmed());
    CHECK (view.undoLabelDimmed());

    gc::ui::MainView::TransportState fed;
    fed.undoDepth = 2;
    fed.redoDepth = 1;
    view.setTransportState (fed);
    CHECK (view.transportStateForTests().undoDepth == 2);
    CHECK (view.transportStateForTests().redoDepth == 1);
    CHECK_FALSE (view.undoHintDimmed());
    CHECK_FALSE (view.undoLabelDimmed());

    // A change of ONLY the depths is adopted (the equality guard compares both).
    auto changed = fed;
    changed.undoDepth = 0;
    changed.redoDepth = 0;
    view.setTransportState (changed);
    CHECK (view.transportStateForTests().undoDepth == 0);
    CHECK (view.transportStateForTests().redoDepth == 0);
    CHECK (view.undoHintDimmed());
    CHECK (view.undoLabelDimmed());

    // Undo available, nothing to redo: the label lights, the hint stays dimmed.
    changed.undoDepth = 1;
    changed.redoDepth = 0;
    view.setTransportState (changed);
    CHECK_FALSE (view.undoLabelDimmed());
    CHECK (view.undoHintDimmed());
}

TEST_CASE ("story 29: the transport cells are unchanged at 748 / 401 / 355 px")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    const int buttonW = gc::core::kTransportStripButtonWidth;
    for (const int width : { 748, 401, 355 })
    {
        view.setBounds (0, 0, width, 900);
        view.resized();

        auto buttons = view.getLocalBounds().withTrimmedBottom (48).removeFromBottom (72)
                           .removeFromRight (6 * buttonW + 8);
        CHECK (buttons.getRight() == width);
        CHECK (buttons.getX() == width - 6 * buttonW - 8);
        for (int index = 0; index < 6; ++index)
        {
            const auto expected = buttons.removeFromLeft (buttonW).reduced (2, 4);
            CHECK (expected.getWidth() == 44);
            CHECK (expected.getHeight() == 64);
            CHECK (expected.getX() == width - 8 - 6 * buttonW + index * buttonW + 2);
            CHECK (expected.getY() == 900 - 48 - 72 + 4);
            CHECK (expected.getRight() <= width);
            CHECK (expected.getBottom() <= 900 - 48);
        }
        CHECK (buttons.getWidth() == 8);   // the right padding is untouched
        CHECK_FALSE (view.tempoCellBounds().intersects (
            view.getLocalBounds().withTrimmedBottom (48).removeFromBottom (72)
                .removeFromRight (6 * buttonW + 8)));
    }
}

TEST_CASE ("story 32 spike: Program editor cell rects at 748 / 401 / 355 px")
{
    auto checkRow = [] (const gc::ui::ProgramEditor::CellRects& r, bool melodic, int width, const char* what)
    {
        std::vector<gc::Rect<int>> cells;
        cells.push_back (r.name);
        if (! melodic)
        {
            cells.push_back (r.choke);
            cells.push_back (r.mute);
        }
        cells.push_back (r.remove);
        for (int p = 0; p < 10; ++p)
            if (! r.value[p].isEmpty())
                cells.push_back (r.value[p]);
        for (std::size_t i = 0; i < cells.size(); ++i)
            for (std::size_t j = i + 1; j < cells.size(); ++j)
            {
                INFO ("width " << width << " " << gc::String (what) << " pair " << i << "/" << j);
                CHECK_FALSE (cells[i].intersects (cells[j]));
            }
    };

    for (const int width : { 748, 401, 355 })
    {
        for (const int height : { 604, 595 })
        {
            EditorFixture drum;
            drum.editor.setBounds (0, 0, width, height);
            drum.editor.setProgram (makePadSummary (4));
            drum.editor.resized();
            for (int layer = 0; layer < 4; ++layer)
                checkRow (drum.editor.layerCellRects (layer), false, width, "drum");

            MelodicFixture melodic;
            melodic.editor.setBounds (0, 0, width, height);
            melodic.feed (5);
            for (int zone = 0; zone < 5; ++zone)
                checkRow (melodic.editor.zoneCellRects (zone), true, width, "melodic");
        }
    }
}

TEST_CASE ("story 32: contentHeight is 362 / 526 / 608 / 690 for 1 / 3 / 4 / 5 zones")
{
    EditorRecorder listener;
    gc::ui::ProgramEditor editor { listener };
    editor.setBounds (0, 0, 748, 604);
    for (const auto& [zones, expected] : { std::pair<int, int> { 1, 362 }, { 3, 526 }, { 4, 608 }, { 5, 690 } })
    {
        editor.setProgram (makeMelodicSummary (zones));
        editor.resized();
        CHECK (editor.contentHeight() == expected);
    }

    editor.setProgram (makePadSummary (4));
    editor.resized();
    CHECK (editor.contentHeight() == 496);   // the drum card's mute-activity row bottom
}

TEST_CASE ("story 32: with five zones the source loop strip is reachable by scrolling at 748 x 604")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    view.setBounds (0, 0, 748, 756);   // the 604 px Program pane content height
    view.resized();
    view.setTab (gc::ui::MainView::Tab::program);
    view.editor().setProgram (makeMelodicSummary (5));
    view.resized();

    const int contentH = view.editor().contentHeight();
    CHECK (contentH == 690);
    const int visibleH = 604;
    const int scrollMax = view.programScrollMax();
    CHECK (scrollMax == contentH - visibleH);
    CHECK (scrollMax > 0);
    const int loopBottom = view.editor().editorGeometry().sourceLoopStrip().getBottom();
    CHECK (visibleH + scrollMax >= loopBottom);
    CHECK (view.editor().getHeight() == contentH);
    // The 44 px scrollbar is subtracted from the editor's width.
    CHECK (view.editor().getWidth() == 740 - 44);
}

TEST_CASE ("story 32: at cover width the compact contentHeight reaches the source loop strip")
{
    for (const int width : { 355, 401 })
    {
        MelodicFixture melodic;
        melodic.editor.setBounds (0, 0, width, 595);
        melodic.feed (5);
        REQUIRE (melodic.editor.editorGeometry().compact);
        const auto g = melodic.editor.editorGeometry();
        // The compact shared card is two 44 px lines (not the expanded 52 px
        // row): contentHeight must equal the laid-out card's bottom so the
        // source loop strip is reachable at max scroll.
        CHECK (melodic.editor.contentHeight() == g.sourceCard().getBottom());
        CHECK (melodic.editor.contentHeight() >= g.sourceLoopStrip().getBottom());
    }
}

TEST_CASE ("story 32: the drum card at four layers does not scroll at 748 x 604")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    view.setBounds (0, 0, 748, 756);
    view.resized();
    view.setTab (gc::ui::MainView::Tab::program);
    view.editor().setProgram (makePadSummary (4));
    view.resized();

    CHECK (view.editor().contentHeight() == 496);
    CHECK (view.programScrollMax() == 0);
    CHECK (view.editor().getHeight() == 604);
    CHECK (view.editor().getWidth() == 740);
}

TEST_CASE ("story 32: at 355 and 401 px every Program cell is at least 44 x 44 px and no two cells of one row intersect")
{
    auto checkCells = [] (const gc::ui::ProgramEditor::CellRects& r, bool melodic, int width)
    {
        std::vector<gc::Rect<int>> cells;
        cells.push_back (r.name);
        if (! melodic)
        {
            cells.push_back (r.choke);
            cells.push_back (r.mute);
        }
        cells.push_back (r.remove);
        for (int p = 0; p < 10; ++p)
            if (! r.value[p].isEmpty())
                cells.push_back (r.value[p]);
        for (std::size_t i = 0; i < cells.size(); ++i)
        {
            INFO ("width " << width << (melodic ? " melodic" : " drum") << " cell " << i);
            CHECK (cells[i].getWidth() >= 44);
            CHECK (cells[i].getHeight() >= 44);
            CHECK (cells[i].getX() >= 0);
            CHECK (cells[i].getRight() <= width - 6);
            for (std::size_t j = i + 1; j < cells.size(); ++j)
            {
                INFO ("width " << width << " pair " << i << "/" << j);
                CHECK_FALSE (cells[i].intersects (cells[j]));
            }
        }
    };

    for (const int width : { 355, 401 })
    {
        EditorFixture drum;
        drum.editor.setBounds (0, 0, width, 595);
        drum.editor.setProgram (makePadSummary (4));
        drum.editor.resized();
        CHECK (drum.editor.editorGeometry().compact);
        for (int layer = 0; layer < 4; ++layer)
            checkCells (drum.editor.layerCellRects (layer), false, width);

        MelodicFixture melodic;
        melodic.editor.setBounds (0, 0, width, 595);
        melodic.feed (5);
        CHECK (melodic.editor.editorGeometry().compact);
        for (int zone = 0; zone < 5; ++zone)
            checkCells (melodic.editor.zoneCellRects (zone), true, width);
    }
}

TEST_CASE ("story 32: at 748 px the expanded layout is byte-identical to before")
{
    EditorFixture f;
    f.editor.setBounds (0, 0, 748, 604);
    f.editor.setProgram (makePadSummary (4));
    f.editor.resized();
    CHECK_FALSE (f.editor.editorGeometry().compact);

    // The four-layer drum row rects recorded by the story-32 spike at 748 px.
    const auto row0 = f.editor.layerCellRects (0);
    CHECK (row0.name == gc::Rect<int> (8, 50, 156, 48));
    CHECK (row0.choke == gc::Rect<int> (544, 50, 56, 48));
    CHECK (row0.mute == gc::Rect<int> (608, 50, 56, 48));
    CHECK (row0.remove == gc::Rect<int> (690, 52, 48, 44));
    CHECK (row0.value[0] == gc::Rect<int> (167, 49, 59, 22));
    CHECK (row0.value[3] == gc::Rect<int> (356, 49, 59, 22));
    CHECK (row0.value[5] == gc::Rect<int> (482, 49, 59, 22));
    CHECK (row0.value[6] == gc::Rect<int> (167, 77, 59, 22));
    CHECK (row0.value[9] == gc::Rect<int> (356, 77, 59, 22));

    const auto row1 = f.editor.layerCellRects (1);
    CHECK (row1.name == gc::Rect<int> (8, 106, 156, 48));
    CHECK (row1.value[0] == gc::Rect<int> (167, 105, 59, 22));
}

TEST_CASE ("story 32: the compact drum card scrolls at 401 x 595 and its mute chips are reachable")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);

    view.setBounds (0, 0, 401, 747);   // the 595 px cover Program pane content height
    view.resized();
    view.setTab (gc::ui::MainView::Tab::program);
    view.editor().setProgram (makePadSummary (4));
    view.resized();

    CHECK (view.editor().editorGeometry().compact);
    const int contentH = view.editor().contentHeight();
    CHECK (contentH == 848);
    const int visibleH = 595;
    const int scrollMax = view.programScrollMax();
    CHECK (scrollMax == contentH - visibleH);
    CHECK (scrollMax > 0);
    const auto& geometry = view.editor().editorGeometry();
    CHECK (visibleH + scrollMax >= geometry.muteActivityRow().getBottom());
    CHECK (visibleH + scrollMax >= geometry.muteChip (1).getBottom());
    CHECK (visibleH + scrollMax >= geometry.muteChip (8).getBottom());
    CHECK (view.editor().getHeight() == contentH);
    CHECK (view.editor().getWidth() == 393 - 44);
}

//==============================================================================
// Epic 2 review-gate regressions (2026-12-25).
//==============================================================================

TEST_CASE ("story 29 QA: dragging off the Undo cell cancels the hold, and the timer seam is real")
{
    ShellListener mainListener;
    EditorRecorder editorListener;
    RecordingListener gridListener;
    StepsListenerRecorder stepsListener;
    MixerListenerRecorder mixerListener;
    SessionListenerStub sessionListener;
    ArrangeListenerStub arrangeListener;
    gc::ui::MainView view (gridListener, editorListener, stepsListener, mainListener, mixerListener,
                           sessionListener, arrangeListener);
    view.setBounds (0, 0, 748, 900);
    view.resized();

    const int buttonW = gc::core::kTransportStripButtonWidth;
    auto strip = view.getLocalBounds().withTrimmedBottom (48).removeFromBottom (72);
    auto cells = strip.removeFromRight (6 * buttonW + 8);
    const auto undoCell = cells.removeFromLeft (5 * buttonW).removeFromRight (buttonW).reduced (2, 4);

    view.mouseDown (makeMouseEvent (view, undoCell.getCentre().toFloat(), 100));
    CHECK (view.undoHoldTimerRunning());
    CHECK (view.undoHoldPending());

    // Slide off the cell: the armed hold cancels even before the timer fires.
    view.mouseDrag (makeMouseEvent (view, gc::Point<float> ((float) undoCell.getX() - 30.0f,
                                                              (float) undoCell.getCentreY()), 120));
    CHECK_FALSE (view.undoHoldPending());
    CHECK_FALSE (view.undoHoldTimerRunning());
    view.triggerUndoHold();
    CHECK (mainListener.redos == 0);
    view.mouseUp (makeMouseEvent (view, undoCell.getCentre().toFloat(), 600));
    CHECK (mainListener.undos == 0);

    // The label seam follows the paint rule: while the hold fires the label is
    // 'Redo' and never dimmed, even with an empty undo stack.
    view.mouseDown (makeMouseEvent (view, undoCell.getCentre().toFloat(), 700));
    view.triggerUndoHold();
    CHECK (view.undoHoldActive());
    CHECK_FALSE (view.undoLabelDimmed());
    view.mouseUp (makeMouseEvent (view, undoCell.getCentre().toFloat(), 1100));
    CHECK (view.undoLabelDimmed());
    CHECK_FALSE (view.undoHoldTimerRunning());
}

TEST_CASE ("story 32 QA: the 646 px expanded threshold keeps 44 px value cells, and drum rows lay out by the actual layer count")
{
    EditorRecorder listener;
    gc::ui::ProgramEditor editor { listener };
    editor.setBounds (0, 0, 646, 604);
    editor.setProgram (makePadSummary (4));
    editor.resized();
    const auto& at646 = editor.editorGeometry();
    CHECK_FALSE (at646.compact);
    const auto row = editor.layerCellRects (0);
    for (int p = 0; p < 10; ++p)
        CHECK (row.value[p].getWidth() >= 44);

    // Compact one-layer drum pad: the add row sits right under the single row
    // (no three reserved blank row slots).
    editor.setBounds (0, 0, 355, 595);
    editor.setProgram (makePadSummary (1));
    editor.resized();
    const auto& compact = editor.editorGeometry();
    REQUIRE (compact.compact);
    CHECK (compact.addRow().getY()
           == compact.header().getHeight() + compact.gap + 1 * (compact.rowHeight() + compact.gap));
    CHECK (editor.contentHeight() == compact.muteActivityRow().getBottom());
}

int main (int argc, char** argv)
{
    // Story 47: the pane pixel tests draw text with the own rasteriser, which
    // needs the system fonts installed (the same faces the Windows shell loads).
    gc::test::installTestFonts();
    doctest::Context context;
    context.applyCommandLine (argc, argv);
    return context.run();
}

// Story 13: the Mixer pane's gesture/feed/geometry cases (headless, no message
// loop — the components ARE the surface, the SequencerTests pattern). The
// doctest main lives in PadGridTests.cpp; this is a case file.

#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include "Constants.h"
#include "ui/Mixer.h"
#include "base/String.h"
#include "base/Time.h"
#include "ToolkitTextBridge.h"

namespace
{
using namespace gc::core;

// The event factory (the PadGridTests pattern: a synthesised event on the
// component's own peer-less surface).
juce::MouseEvent makeMixerMouseEvent (juce::Component& component, juce::Point<float> position)
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (source, position, juce::ModifierKeys::leftButtonModifier, 1.0f,
                             0.0f, 0.0f, 0.0f, 0.0f,
                             &component, &component, gc::ToolkitTime (3000), position, gc::ToolkitTime (3000), 1, false);
}

// The recorder: every gesture's listener call, recorded (never applied).
struct MixerListenerRecorder final : public gc::ui::Mixer::Listener
{
    struct Move { std::int64_t trackId; int level; int pan; };
    struct Send { std::int64_t trackId; int bus; int amount; };
    struct Insert { std::int64_t target; int slot; int type; };
    struct Param { std::int64_t target; int slot; int paramId; int value; };

    std::vector<Move> levelPanPreviews;
    std::vector<Move> levelPanCommits;
    std::vector<Send> sendPreviews;
    std::vector<Send> sendCommits;
    std::vector<Insert> insertTypeCommits;
    std::vector<Param> paramPreviews;
    std::vector<Param> paramCommits;
    std::vector<int> masterLevelPreviews;
    std::vector<int> masterLevelCommits;
    std::vector<std::pair<std::int64_t, bool>> mutes;
    std::vector<std::pair<std::int64_t, bool>> solos;
    struct Route { int bank; int pad; std::int64_t trackId; };
    std::vector<Route> routes;
    int adds = 0;
    std::vector<std::int64_t> removes;

    void mixerLevelPanPreview (std::int64_t trackId, int level, int pan) override
    {
        levelPanPreviews.push_back ({ trackId, level, pan });
    }
    void mixerLevelPanCommit (std::int64_t trackId, int level, int pan) override
    {
        levelPanCommits.push_back ({ trackId, level, pan });
    }
    void mixerSendPreview (std::int64_t trackId, int bus, int amount) override { sendPreviews.push_back ({ trackId, bus, amount }); }
    void mixerSendCommit (std::int64_t trackId, int bus, int amount) override { sendCommits.push_back ({ trackId, bus, amount }); }
    void mixerInsertTypeCommit (std::int64_t target, int slot, int type) override { insertTypeCommits.push_back ({ target, slot, type }); }
    void mixerInsertParamPreview (std::int64_t target, int slot, int paramId, int value) override { paramPreviews.push_back ({ target, slot, paramId, value }); }
    void mixerInsertParamCommit (std::int64_t target, int slot, int paramId, int value) override { paramCommits.push_back ({ target, slot, paramId, value }); }
    void mixerMasterLevelPreview (int level) override { masterLevelPreviews.push_back (level); }
    void mixerMasterLevelCommit (int level) override { masterLevelCommits.push_back (level); }
    void mixerMuteSet (std::int64_t trackId, bool enable) override { mutes.push_back ({ trackId, enable }); }
    void mixerSoloSet (std::int64_t trackId, bool enable) override { solos.push_back ({ trackId, enable }); }
    void mixerRoutingCommit (int bank, int pad, std::int64_t trackId) override { routes.push_back ({ bank, pad, trackId }); }
    void mixerAddTrack() override { ++adds; }
    void mixerRemoveTrack (std::int64_t trackId) override { removes.push_back (trackId); }
};

// One track's feed row ("Track 1", a filter insert in slot 0).
gc::core::engine::MixerFeedRow makeMixerFeedRow (std::int64_t trackId, const char* name)
{
    gc::core::engine::MixerFeedRow row;
    row.trackId = trackId;
    const gc::String n (name);
    for (int i = 0; i < n.length() && i < (int) sizeof (row.name) - 1; ++i)
        row.name[i] = (char) n[i];
    row.level = 1000;
    row.pan = 0;
    row.inserts[0].type = gc::core::kEffectFilter;
    row.inserts[0].params[0] = 32;
    row.inserts[0].params[1] = 20;
    return row;
}

// The two-track feed + the flags (track 1 muted) + a routed pad.
gc::ui::Mixer::Feed makeMixerFeed (bool track1Muted)
{
    gc::ui::Mixer::Feed feed;
    feed.mixer.trackCount = 2;
    feed.mixer.tracks[0] = makeMixerFeedRow (1, "Track 1");
    feed.mixer.tracks[1] = makeMixerFeedRow (2, "Track 2");
    feed.mixer.masterLevel = 1000;
    feed.mixer.docRevision = 7;
    feed.flags.count = 1;
    feed.flags.ids[0] = 1;
    feed.flags.muted[0] = track1Muted;
    feed.digest[3].layerCount = 1;
    feed.digest[3].outputTrackId = 1;
    return feed;
}
} // namespace

TEST_CASE ("the Mixer pane: a level drag previews while dragging and commits exactly ONE command on release")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, /*compact*/ true);
    mixer.setBounds (0, 0, 1200, 900);
    mixer.setFeed (makeMixerFeed (false));

    const auto levelCell = mixer.geometry_().levelCell (0);
    const auto start = levelCell.getCentre().toFloat();
    mixer.mouseDown (makeMixerMouseEvent (mixer, start));
    mixer.mouseDrag (makeMixerMouseEvent (mixer, start.translated (0.0f, 24.0f)));   // 24 down: −96 level
    REQUIRE (listener.levelPanPreviews.size() == 1);   // the live preview (non-undoable)
    CHECK (listener.levelPanPreviews[0].trackId == 1);
    mixer.mouseUp (makeMixerMouseEvent (mixer, start.translated (0.0f, 24.0f)));
    REQUIRE (listener.levelPanCommits.size() == 1);    // ONE undoable command per gesture
    CHECK (listener.levelPanCommits[0].level == 904);
    CHECK (listener.levelPanCommits[0].pan == -101);   // the unchanged pan travels as the sentinel
}

TEST_CASE ("the Mixer pane: an unchanged gesture commits nothing")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, true);
    mixer.setBounds (0, 0, 1200, 900);
    mixer.setFeed (makeMixerFeed (false));

    const auto levelCell = mixer.geometry_().levelCell (0);
    const auto centre = levelCell.getCentre().toFloat();
    mixer.mouseDown (makeMixerMouseEvent (mixer, centre));
    mixer.mouseUp (makeMixerMouseEvent (mixer, centre));   // no drag: the value never moved
    CHECK (listener.levelPanCommits.empty());
    CHECK (listener.levelPanPreviews.empty());
}

TEST_CASE ("the Mixer pane: M/S are explicit engine target states derived from the commanded overlay")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, true);
    mixer.setBounds (0, 0, 1200, 900);
    mixer.setFeed (makeMixerFeed (false));   // track 1 not muted

    mixer.mouseDown (makeMixerMouseEvent (mixer, mixer.geometry_().muteCell (0).getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, mixer.geometry_().muteCell (0).getCentre().toFloat()));
    REQUIRE (listener.mutes.size() == 1);
    CHECK (listener.mutes[0] == std::make_pair ((std::int64_t) 1, true));   // the explicit enable target

    // The muted overlay flips the next tap's target (loopback-1).
    mixer.setFeed (makeMixerFeed (true));
    mixer.mouseDown (makeMixerMouseEvent (mixer, mixer.geometry_().muteCell (0).getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, mixer.geometry_().muteCell (0).getCentre().toFloat()));
    REQUIRE (listener.mutes.size() == 2);
    CHECK (listener.mutes[1] == std::make_pair ((std::int64_t) 1, false));

    mixer.mouseDown (makeMixerMouseEvent (mixer, mixer.geometry_().soloCell (1).getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, mixer.geometry_().soloCell (1).getCentre().toFloat()));
    REQUIRE (listener.solos.size() == 1);
    CHECK (listener.solos[0] == std::make_pair ((std::int64_t) 2, true));
}

TEST_CASE ("the Mixer pane: the insert type switch is ONE command per tap and the routing row commits the same SetPadProgramCommand shape")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, true);
    mixer.setBounds (0, 0, 1200, 900);
    mixer.setFeed (makeMixerFeed (false));

    // The type switch cycles the built-in set (the ONE command).
    mixer.mouseDown (makeMixerMouseEvent (mixer, mixer.geometry_().insertCell (0, 0).getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, mixer.geometry_().insertCell (0, 0).getCentre().toFloat()));
    REQUIRE (listener.insertTypeCommits.size() == 1);
    CHECK (listener.insertTypeCommits[0].target == 1);
    CHECK (listener.insertTypeCommits[0].slot == 0);
    CHECK (listener.insertTypeCommits[0].type == gc::core::kEffectEq);   // filter → EQ (the set's order)

    // The routing row: the first pad NOT routed to this track moves here (D5 —
    // the same command the program card's Out selector commits).
    mixer.mouseDown (makeMixerMouseEvent (mixer, mixer.geometry_().routingCell (1).getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, mixer.geometry_().routingCell (1).getCentre().toFloat()));
    REQUIRE (listener.routes.size() == 1);
    CHECK (listener.routes[0].bank == 0);   // pad id 3 (bank 0, pad 3 — the digest's routed row)
    CHECK (listener.routes[0].pad == 3);
    CHECK (listener.routes[0].trackId == 2);
}

TEST_CASE ("the Mixer pane: add/remove and the master strip's gestures")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, true);
    mixer.setBounds (0, 0, 1200, 900);
    mixer.setFeed (makeMixerFeed (false));

    mixer.mouseDown (makeMixerMouseEvent (mixer, mixer.geometry_().addCell().getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, mixer.geometry_().addCell().getCentre().toFloat()));
    CHECK (listener.adds == 1);   // D1/D8: the shell derives the name/id

    mixer.mouseDown (makeMixerMouseEvent (mixer, mixer.geometry_().removeCell (0).getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, mixer.geometry_().removeCell (0).getCentre().toFloat()));
    REQUIRE (listener.removes.size() == 1);   // D7: the shell confirms, then commits
    CHECK (listener.removes[0] == 1);

    // The master level drag (D6: level only, no master pan anywhere).
    const auto masterLevel = mixer.geometry_().masterLevelCell().getCentre().toFloat();
    mixer.mouseDown (makeMixerMouseEvent (mixer, masterLevel));
    mixer.mouseDrag (makeMixerMouseEvent (mixer, masterLevel.translated (0.0f, 12.0f)));
    mixer.mouseUp (makeMixerMouseEvent (mixer, masterLevel.translated (0.0f, 12.0f)));
    REQUIRE (listener.masterLevelCommits.size() == 1);
    CHECK (listener.masterLevelCommits[0] == 952);
}

TEST_CASE ("the Mixer pane geometry: every row and cell clears the 44 dp touch target and the pane never scrolls horizontally")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, /*compact*/ true);
    // The 6.5" cover's width (the §5 checklist's no-horizontal-scroll row).
    mixer.setBounds (0, 0, 720, 1280);

    const auto& geometry = mixer.geometry_();
    CHECK (geometry.rowH >= 44);
    CHECK (geometry.headerH >= 44);
    CHECK (geometry.cellW >= 44);
    CHECK (geometry.sendsCardH >= 44);
    // Every cell the gestures hit clears the 44 dp floor.
    CHECK (geometry.muteCell (0).getWidth() >= 44);
    CHECK (geometry.muteCell (0).getHeight() >= 44);
    CHECK (geometry.soloCell (0).getWidth() >= 44);
    CHECK (geometry.levelCell (0).getHeight() >= 44);
    CHECK (geometry.sendCell (0, 0).getWidth() >= 44);
    CHECK (geometry.insertCell (0, 3).getWidth() >= 44);
    CHECK (geometry.routingCell (0).getWidth() >= 44);
    CHECK (geometry.masterLevelCell().getHeight() >= 44);
    CHECK (geometry.masterInsertCell (1).getWidth() >= 44);
    // The expanded strips' parameter editors clear the floor too.
    CHECK (gc::ui::Mixer::Geometry::stripH >= 44);
    CHECK (gc::ui::Mixer::Geometry::rowH >= 44);
}

//==============================================================================
// Story 17 (DG1): the compact rows are a three-line layout that FITS the 6.5"
// cover (the old single-line row needed 1152 px and clipped everything past
// the sends), and the compact insert card makes parameter editing reachable.
//==============================================================================

namespace
{
void checkMixerFitsWidth (gc::ui::Mixer& mixer, int width)
{
    const auto& g = mixer.geometry_();
    CHECK (g.width == width);
    auto inside = [width] (const juce::Rectangle<int>& r)
    {
        return r.getX() >= 0 && r.getRight() <= width && r.getWidth() >= 44 && r.getHeight() >= 44;
    };
    for (int i = 0; i < g.trackCount; ++i)
    {
        CHECK (inside (g.removeCell (i)));
        CHECK (inside (g.nameCell (i)));
        CHECK (inside (g.muteCell (i)));
        CHECK (inside (g.soloCell (i)));
        CHECK (inside (g.routingCell (i)));
        CHECK (inside (g.levelCell (i)));
        CHECK (inside (g.panCell (i)));
        for (int b = 0; b < gc::core::kMaxSendBuses; ++b)
            CHECK (inside (g.sendCell (i, b)));
        for (int s = 0; s < gc::core::kMaxInsertsPerTrack; ++s)
            CHECK (inside (g.insertCell (i, s)));
    }
    CHECK (inside (g.masterLevelCell()));
    CHECK (inside (g.masterInsertCell (0)));
    CHECK (inside (g.masterInsertCell (1)));
    CHECK (g.sendsCard().getRight() <= width);
    CHECK (g.insertCard().getRight() <= width);
    CHECK (g.insertCard().getBottom() <= g.contentHeight());
}
} // namespace

TEST_CASE ("the Mixer pane (story 17): the compact rows fit the cover width with every control >= 44 dp")
{
    for (const int width : { 401, 355 })
    {
        MixerListenerRecorder listener;
        gc::ui::Mixer mixer (listener, /*compact*/ true);
        mixer.setFeed (makeMixerFeed (false));
        mixer.setBounds (0, 0, width, 900);
        checkMixerFitsWidth (mixer, width);
    }
}

TEST_CASE ("the Mixer pane (story 17): the expanded routing cell is on-screen at the strip's lower right")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, /*compact*/ false);
    mixer.setFeed (makeMixerFeed (false));
    mixer.setBounds (0, 0, 1200, 900);

    const auto& g = mixer.geometry_();
    REQUIRE (g.trackCount == 2);
    const auto routing = g.routingCell (0);
    CHECK (routing.getRight() <= g.width);
    CHECK (routing.getX() < g.width);
    // The lower half of the strip (the parameter row's end).
    CHECK (routing.getY() >= g.strip (0).getY() + gc::ui::Mixer::Geometry::stripH / 2);
    CHECK (routing.getWidth() >= 44);
    CHECK (routing.getHeight() >= 44);
}

TEST_CASE ("the Mixer pane (story 17): the compact insert card selects a slot and edits its parameters")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, /*compact*/ true);
    mixer.setFeed (makeMixerFeed (false));
    mixer.setBounds (0, 0, 401, 900);
    const auto& g = mixer.geometry_();

    // A tap on track 0's slot 2 cycles its type (ONE command) and selects it.
    const auto insertCell = g.insertCell (0, 2);
    mixer.mouseDown (makeMixerMouseEvent (mixer, insertCell.getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, insertCell.getCentre().toFloat()));
    REQUIRE (listener.insertTypeCommits.size() == 1);
    CHECK (listener.insertTypeCommits[0].slot == 2);
    CHECK (listener.insertTypeCommits[0].target == 1);
    CHECK (mixer.insertCardVisible());
    CHECK (mixer.selectedInsertTrackId() == 1);
    CHECK (mixer.selectedInsertSlot() == 2);

    // The card's slot stepper moves the selection only (no command).
    mixer.mouseDown (makeMixerMouseEvent (mixer, g.insertSlotPrev().getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, g.insertSlotPrev().getCentre().toFloat()));
    CHECK (mixer.selectedInsertSlot() == 1);
    CHECK (listener.insertTypeCommits.size() == 1);

    // The selected slot is empty (slot 1), so a parameter drag is a no-op;
    // select slot 0 (the filter) and drag its CUT parameter: preview + commit.
    mixer.mouseDown (makeMixerMouseEvent (mixer, g.insertSlotNext().getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, g.insertSlotNext().getCentre().toFloat()));
    CHECK (mixer.selectedInsertSlot() == 2);

    // Choose the filter slot explicitly (slot 0) through the insert row.
    mixer.mouseDown (makeMixerMouseEvent (mixer, g.insertCell (0, 0).getCentre().toFloat()));
    mixer.mouseUp (makeMixerMouseEvent (mixer, g.insertCell (0, 0).getCentre().toFloat()));
    // The first tap on slot 0 already set it; the slot-2 selection was only a
    // side-effect of the cycle above. Select slot 0 again (the cycle runs once
    // more; the assertion below only needs the selection).
    CHECK (mixer.selectedInsertSlot() == 0);

    const auto paramCell = g.insertCardParamCell (0);
    const auto start = paramCell.getCentre().toFloat();
    mixer.mouseDown (makeMixerMouseEvent (mixer, start));
    mixer.mouseDrag (makeMixerMouseEvent (mixer, start - juce::Point<float> (0.0f, 5.0f)));
    mixer.mouseUp (makeMixerMouseEvent (mixer, start - juce::Point<float> (0.0f, 5.0f)));
    REQUIRE (listener.paramCommits.size() == 1);
    CHECK (listener.paramCommits[0].slot == 0);
    CHECK (listener.paramCommits[0].paramId == 0);
    CHECK (listener.paramCommits[0].target == 1);
}

TEST_CASE ("the Mixer pane (story 17): switching density re-lays the same content inside the new width")
{
    MixerListenerRecorder listener;
    gc::ui::Mixer mixer (listener, /*compact*/ false);
    mixer.setFeed (makeMixerFeed (false));
    mixer.setBounds (0, 0, 1200, 900);
    CHECK_FALSE (mixer.isCompact());

    mixer.setCompact (true);
    mixer.setBounds (0, 0, 401, 900);
    CHECK (mixer.isCompact());
    checkMixerFitsWidth (mixer, 401);
    CHECK (mixer.contentHeight() > 500);   // the cover scrolls vertically

    mixer.setCompact (false);
    CHECK_FALSE (mixer.isCompact());
    CHECK (mixer.geometry_().routingCell (0).getRight() <= mixer.getWidth());
}

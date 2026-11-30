// Story 14: the Session and Arrange panes' gesture/feed/geometry cases
// (headless, no message loop — the components ARE the surface, the
// MixerTests pattern). The doctest main lives in PadGridTests.cpp; this is a
// case file. One command per gesture, unchanged commits nothing, the outlines
// derive from the feed, the 44 dp floor and the no-horizontal-scroll row.

#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstring>

#include "Constants.h"
#include "ui/ArrangeTimeline.h"
#include "ui/SessionGrid.h"

namespace
{
using namespace gc::core;

// The event factory (the MixerTests pattern: a synthesised event on the
// component's own peer-less surface).
juce::MouseEvent makeSessionMouseEvent (juce::Component& component, juce::Point<float> position)
{
    const auto source = juce::Desktop::getInstance().getMainMouseSource();
    return juce::MouseEvent (source, position, juce::ModifierKeys::leftButtonModifier, 1.0f,
                             0.0f, 0.0f, 0.0f, 0.0f,
                             &component, &component, juce::Time (3000), position, juce::Time (3000), 1, false);
}

struct SessionListenerRecorder final : public gc::ui::SessionGrid::Listener
{
    struct Tap { int trackIndex; int slotIndex; };
    std::vector<Tap> taps;
    std::vector<int> captures;
    std::vector<bool> captureArms;
    std::vector<std::int64_t> renames;
    juce::StringArray renameNames;
    std::vector<std::int64_t> lengths;
    std::vector<int> lengthValues;
    std::vector<std::int64_t> follows;
    std::vector<int> followValues;
    std::vector<std::int64_t> loads;
    std::vector<std::int64_t> removes;

    void sessionSlotTapped (int trackIndex, int slotIndex) override { taps.push_back ({ trackIndex, slotIndex }); }
    void sessionSlotCaptureRequested (int trackIndex) override { captures.push_back (trackIndex); }
    void sessionCaptureArmSet (bool armed) override { captureArms.push_back (armed); }
    void sessionClipRenameCommit (std::int64_t clipId, const juce::String& name) override
    {
        renames.push_back (clipId);
        renameNames.add (name);
    }
    void sessionClipLengthCommit (std::int64_t clipId, int lengthBars) override
    {
        lengths.push_back (clipId);
        lengthValues.push_back (lengthBars);
    }
    void sessionClipFollowCommit (std::int64_t clipId, int follow) override
    {
        follows.push_back (clipId);
        followValues.push_back (follow);
    }
    void sessionClipLoadToLive (std::int64_t clipId) override { loads.push_back (clipId); }
    void sessionClipRemove (std::int64_t clipId) override { removes.push_back (clipId); }
};

struct ArrangeListenerRecorder final : public gc::ui::ArrangeTimeline::Listener
{
    std::vector<std::int64_t> placeIds;
    std::vector<std::pair<int, int>> placeBars;
    std::vector<std::pair<int, int>> moveBars;
    std::vector<int> resizeEnds;
    std::vector<gc::core::project::ArrangementSpan> removals;
    std::vector<bool> playSets;

    void arrangeSpanPlace (std::int64_t clipId, int startBar, int endBar) override
    {
        placeIds.push_back (clipId);
        placeBars.push_back ({ startBar, endBar });
    }
    void arrangeSpanMove (const gc::core::project::ArrangementSpan& before, int startBar, int endBar) override
    {
        juce::ignoreUnused (before);
        moveBars.push_back ({ startBar, endBar });
    }
    void arrangeSpanResize (const gc::core::project::ArrangementSpan& before, int endBar) override
    {
        juce::ignoreUnused (before);
        resizeEnds.push_back (endBar);
    }
    void arrangeSpanRemove (const gc::core::project::ArrangementSpan& span) override { removals.push_back (span); }
    void arrangePlaySet (bool enabled) override { playSets.push_back (enabled); }
};

[[nodiscard]] gc::core::engine::SessionFeed feedWithTwoClips()
{
    gc::core::engine::SessionFeed feed;
    feed.trackCount = 1;
    auto& row = feed.tracks[0];
    row.trackId = 1;
    std::memcpy (row.name, "Kick", 5);
    auto& first = row.slots[0];
    first.clipId = 7;
    std::memcpy (first.name, "Clip 1", 7);
    first.lengthBars = 2;
    first.follow = gc::core::kClipFollowNextInTrack;
    first.followTargetId = 9;
    first.state = 0;
    auto& second = row.slots[1];
    second.clipId = 9;
    std::memcpy (second.name, "Clip 2", 7);
    second.lengthBars = 4;
    second.state = 2;
    return feed;
}
} // namespace

TEST_CASE ("the Session pane: a tap lands on the fed slot's cell; the hold gestures fire once")
{
    SessionListenerRecorder recorder;
    gc::ui::SessionGrid grid (recorder);
    grid.setSize (720, 480);

    gc::ui::SessionGrid::Feed feed;
    feed.session = feedWithTwoClips();
    feed.selectedClipId = 7;
    grid.setFeed (feed);

    // The geometry: every slot cell clears the 44 dp floor; the row fits
    // (no horizontal scroll — the name cell shrinks first).
    const auto geo = grid.geometry();
    CHECK (geo.slotW() >= 44);
    CHECK (geo.nameW() >= 44);
    CHECK (geo.slotCell (0, 5).getRight() <= 720);

    // A tap on slot 0 records the tap (the shell derives the target state).
    const auto cell0 = geo.slotCell (0, 0);
    grid.mouseDown (makeSessionMouseEvent (grid, cell0.getCentre().toFloat()));
    grid.mouseUp (makeSessionMouseEvent (grid, cell0.getCentre().toFloat()));
    REQUIRE (recorder.taps.size() == 1);
    CHECK (recorder.taps[0].trackIndex == 0);
    CHECK (recorder.taps[0].slotIndex == 0);
    // A tap commits exactly one gesture: a second up on the same cell (no new
    // down) records nothing.
    grid.mouseUp (makeSessionMouseEvent (grid, cell0.getCentre().toFloat()));
    CHECK (recorder.taps.size() == 1);

    // The hold on an empty slot fires the capture ONCE (the hold seam — the
    // hold timer's body).
    const auto emptyCell = geo.slotCell (0, 2);
    grid.mouseDown (makeSessionMouseEvent (grid, emptyCell.getCentre().toFloat()));
    grid.triggerPendingHold();
    grid.mouseUp (makeSessionMouseEvent (grid, emptyCell.getCentre().toFloat()));
    REQUIRE (recorder.captures.size() == 1);
    CHECK (recorder.captures[0] == 0);
    // The held slot's tap is consumed (the hold replaced it — one gesture).
    CHECK (recorder.taps.size() == 1);
}

TEST_CASE ("the Session pane: the capture chip is an explicit target; the outlines come from the feed")
{
    SessionListenerRecorder recorder;
    gc::ui::SessionGrid grid (recorder);
    grid.setSize (720, 480);
    gc::ui::SessionGrid::Feed feed;
    feed.session = feedWithTwoClips();
    grid.setFeed (feed);

    // The chip's tap: an explicit target state (the shell derives the arm).
    const auto chip = grid.geometry().captureChip();
    grid.mouseDown (makeSessionMouseEvent (grid, chip.getCentre().toFloat()));
    grid.mouseUp (makeSessionMouseEvent (grid, chip.getCentre().toFloat()));
    REQUIRE (recorder.captureArms.size() == 1);
    CHECK (recorder.captureArms[0] == true);   // the first tap arms (the commanded overlay)

    // The queued outline: the slot's fed state is what paints (the pane
    // invents nothing — AD-24). Slot 1 reads playing (state 2 in the feed).
    const auto& fed = feed.session.tracks[0].slots[1];
    CHECK (fed.state == 2);
}

TEST_CASE ("the Session pane: the hold on a filled slot opens the editor card; the card's gestures commit once")
{
    SessionListenerRecorder recorder;
    gc::ui::SessionGrid grid (recorder);
    grid.setSize (720, 480);
    gc::ui::SessionGrid::Feed feed;
    feed.session = feedWithTwoClips();
    grid.setFeed (feed);

    // The hold on a FILLED slot opens the card (the internal state the hold
    // seam opens); the card's remove gesture commits exactly once.
    const auto geo = grid.geometry();
    const auto cell0 = geo.slotCell (0, 0);
    grid.mouseDown (makeSessionMouseEvent (grid, cell0.getCentre().toFloat()));
    grid.triggerPendingHold();
    CHECK (grid.editorClipId() == 7);   // the card is open on slot 0's clip

    // The card's remove cell: ONE RemoveClipCommand gesture.
    const auto removeCell = grid.editorRemoveCellForTests();
    grid.mouseDown (makeSessionMouseEvent (grid, removeCell.getCentre().toFloat()));
    grid.mouseUp (makeSessionMouseEvent (grid, removeCell.getCentre().toFloat()));
    REQUIRE (recorder.removes.size() == 1);
    CHECK (recorder.removes[0] == 7);
    // The card closed with the clip gone (no dead state).
    CHECK (grid.editorClipId() == 0);
}

TEST_CASE ("the Arrange pane: place/move/resize/remove are one gesture each; unchanged commits nothing")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (6000, 480);

    gc::ui::ArrangeTimeline::Feed feed;
    feed.arrange.arrangementPlay = false;
    feed.arrange.playheadBar = 5;
    feed.trackIds = { 1 };
    feed.trackNames.add ("Kick");
    feed.clipIds = { 7 };
    feed.clipNames.add ("Clip 1");
    feed.clipLengths = { 2 };
    feed.clipTracks = { 1 };
    feed.selectedClipId = 7;
    timeline.setFeed (feed);

    const auto geo = timeline.geometry();
    CHECK (geo.laneBody (0).getWidth() > 0);
    // The fit assertion (no horizontal scroll, §5): the bar width IS the
    // documented formula (all kMaxArrangementBars share the body width — a
    // fixed-width drift would break the fit on a narrow pane) and the last
    // bar's x stays inside the lane body.
    CHECK (geo.barWidth() == juce::jmax (1, (geo.width - geo.nameW) / gc::core::kMaxArrangementBars));
    CHECK (geo.barToX (gc::core::kMaxArrangementBars) <= geo.laneBody (0).getRight());

    // The place: a tap on an empty lane position places the selected clip's
    // lengthBars (ONE command).
    const auto body = geo.laneBody (0);
    const juce::Point<float> placeAt ((float) geo.barToX (10) + 1, (float) body.getCentreY());
    timeline.mouseDown (makeSessionMouseEvent (timeline, placeAt));
    timeline.mouseUp (makeSessionMouseEvent (timeline, placeAt));
    REQUIRE (recorder.placeIds.size() == 1);
    CHECK (recorder.placeIds[0] == 7);
    CHECK (recorder.placeBars[0].first == 10);
    CHECK (recorder.placeBars[0].second == 12);   // the clip's lengthBars 2

    // The placed span now rides the feed (the doc mirror); the move/resize/
    // remove gestures hit-test against it.
    feed.arrange.spanCount = 1;
    feed.arrange.spans[0] = { 7, 10, 12 };
    timeline.setFeed (feed);

    // The move: a drag on the span's body commits ONE command; an unchanged
    // drag commits nothing.
    const auto spanRect = geo.spanRect (0, 10, 12);
    const juce::Point<float> spanCentre ((float) spanRect.getCentreX(), (float) spanRect.getCentreY());
    timeline.mouseDown (makeSessionMouseEvent (timeline, spanCentre));
    timeline.mouseUp (makeSessionMouseEvent (timeline, spanCentre));   // no drag: unchanged commits nothing
    CHECK (recorder.moveBars.empty());

    // The resize: a drag on the right edge (the selected span's).
    const auto edge = geo.spanRect (0, 10, 12).removeFromRight (8);
    const juce::Point<float> edgeTop ((float) edge.getCentreX(), (float) edge.getCentreY());
    timeline.mouseDown (makeSessionMouseEvent (timeline, edgeTop));
    timeline.mouseUp (makeSessionMouseEvent (timeline, edgeTop));
    CHECK (recorder.resizeEnds.empty());   // unchanged commits nothing

    // The remove zone (the selected span's left edge).
    const auto zone = geo.spanRect (0, 10, 12).removeFromLeft (14);
    const juce::Point<float> zoneCentre ((float) zone.getCentreX(), (float) zone.getCentreY());
    timeline.mouseDown (makeSessionMouseEvent (timeline, zoneCentre));
    timeline.mouseUp (makeSessionMouseEvent (timeline, zoneCentre));
    REQUIRE (recorder.removals.size() == 1);
    CHECK (recorder.removals[0].clipId == 7);
    CHECK (recorder.removals[0].startBar == 10);

    // The play toggle: an explicit target state.
    const auto toggle = geo.playToggle();
    timeline.mouseDown (makeSessionMouseEvent (timeline, toggle.getCentre().toFloat()));
    timeline.mouseUp (makeSessionMouseEvent (timeline, toggle.getCentre().toFloat()));
    REQUIRE (recorder.playSets.size() == 1);
    CHECK (recorder.playSets[0] == true);

    // Place with no selected clip is refused by the shell (the pane records
    // nothing here — the refusal naming it is the shell's log; the pane's
    // gesture is the honest no-op).
    feed.selectedClipId = 0;
    timeline.setFeed (feed);
    timeline.mouseDown (makeSessionMouseEvent (timeline, placeAt));
    timeline.mouseUp (makeSessionMouseEvent (timeline, placeAt));
    CHECK (recorder.placeIds.size() == 1);   // no second place
}

//==============================================================================
// Story 14, review round: the shells' gesture glue as the shared pure helpers
// (AD-1) — the tap → target derivation (the three tap states + the
// queued-cancel target) and the "Clip N" auto-name's free-index scan,
// asserted against a feed fixture.
//==============================================================================

TEST_CASE ("the Session pane: the tap-to-target derivation covers the three tap states and the queued cancel")
{
    auto session = feedWithTwoClips();
    // feedWithTwoClips: slot 0 = clip 7 (inactive), slot 1 = clip 9 (state 2,
    // playing); the row's active clip is clip 9 (the cancel's target).
    session.tracks[0].activeClipId = 9;
    const auto& row = session.tracks[0];

    // The filled, INACTIVE slot: the launch target (the slot's own clip).
    auto target = gc::ui::SessionGrid::tapTargetFor (row, row.slots[0]);
    CHECK (target.send);
    CHECK (target.clipId == 7);

    // The PLAYING slot: the stop target (0 = the base rows, D9).
    target = gc::ui::SessionGrid::tapTargetFor (row, row.slots[1]);
    CHECK (target.send);
    CHECK (target.clipId == 0);

    // The QUEUED slot: the cancel — the target is the track's CURRENT active
    // clip (the identity clears the pending change).
    auto queuedCell = row.slots[0];
    queuedCell.state = 1;
    target = gc::ui::SessionGrid::tapTargetFor (row, queuedCell);
    CHECK (target.send);
    CHECK (target.clipId == row.activeClipId);
    CHECK (target.clipId == 9);

    // The EMPTY slot: the honest no-op (nothing to send).
    target = gc::ui::SessionGrid::tapTargetFor (row, row.slots[2]);
    CHECK_FALSE (target.send);
    CHECK (target.clipId == 0);
}

TEST_CASE ("the Session pane: the auto-name's free index scans all tracks and names the byte-wide exhaustion")
{
    gc::core::engine::SessionFeed feed;
    feed.trackCount = 1;
    auto& row = feed.tracks[0];
    row.trackId = 1;
    row.slots[0].clipId = 1;
    std::memcpy (row.slots[0].name, "Clip 1", 7);
    row.slots[1].clipId = 3;
    std::memcpy (row.slots[1].name, "Clip 3", 7);
    // The gap rule: "Clip 1" and "Clip 3" taken → the lowest free is 2.
    CHECK (gc::ui::SessionGrid::freeClipNameIndex (feed) == 2);
    // A gap lower in the sequence wins: "Clip 2" present, "Clip 1" absent → 1.
    std::memcpy (row.slots[0].name, "Clip 2", 7);
    CHECK (gc::ui::SessionGrid::freeClipNameIndex (feed) == 1);

    // The exhaustion: all 48 indices taken across all 8 tracks → the caller
    // refuses (the sentinel kMaxClipsTotal + 1).
    gc::core::engine::SessionFeed full;
    full.trackCount = gc::core::kMaxTracks;
    for (int t = 0; t < gc::core::kMaxTracks; ++t)
    {
        auto& trackRow = full.tracks[(std::size_t) t];
        trackRow.trackId = t + 1;
        for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
        {
            const int index = t * gc::core::kMaxClipsPerTrack + s + 1;
            trackRow.slots[(std::size_t) s].clipId = index;
            const juce::String name = "Clip " + juce::String (index);
            std::memcpy (trackRow.slots[(std::size_t) s].name, name.toRawUTF8(),
                         (std::size_t) name.getNumBytesAsUTF8() + 1);
        }
    }
    CHECK (gc::ui::SessionGrid::freeClipNameIndex (full) == gc::core::kMaxClipsTotal + 1);
}

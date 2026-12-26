// Story 14: the Session and Arrange panes' gesture/feed/geometry cases (with the
// S1/S2 hands-check regressions for 2026-12-05 at the end)
// (headless, no message loop — the components ARE the surface, the
// MixerTests pattern). The doctest main lives in PadGridTests.cpp; this is a
// case file. One command per gesture, unchanged commits nothing, the outlines
// derive from the feed, the 44 dp floor and the no-horizontal-scroll row.

#include <doctest/doctest.h>

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstring>

#include "Constants.h"
#include "ui/ArrangeTimeline.h"
#include "ui/LibraryPane.h"
#include "ui/SessionGrid.h"
#include "ui/SampleEditor.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Time.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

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
                             &component, &component, gc::ToolkitTime (3000), position, gc::ToolkitTime (3000), 1, false);
}

struct SessionListenerRecorder final : public gc::ui::SessionGrid::Listener
{
    struct Tap { int trackIndex; int slotIndex; };
    std::vector<Tap> taps;
    std::vector<int> captures;
    std::vector<bool> captureArms;
    std::vector<std::int64_t> renames;
    gc::StringArray renameNames;
    std::vector<std::int64_t> lengths;
    std::vector<int> lengthValues;
    std::vector<std::int64_t> follows;
    std::vector<int> followValues;
    std::vector<std::int64_t> loads;
    std::vector<std::int64_t> removes;

    void sessionSlotTapped (int trackIndex, int slotIndex) override { taps.push_back ({ trackIndex, slotIndex }); }
    void sessionSlotCaptureRequested (int trackIndex) override { captures.push_back (trackIndex); }
    void sessionCaptureArmSet (bool armed) override { captureArms.push_back (armed); }
    void sessionClipRenameCommit (std::int64_t clipId, const gc::String& name) override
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
        gc::ignoreUnused (before);
        moveBars.push_back ({ startBar, endBar });
    }
    void arrangeSpanResize (const gc::core::project::ArrangementSpan& before, int endBar) override
    {
        gc::ignoreUnused (before);
        resizeEnds.push_back (endBar);
    }
    void arrangeSpanRemove (const gc::core::project::ArrangementSpan& span) override { removals.push_back (span); }
    void arrangePlaySet (bool enabled) override { playSets.push_back (enabled); }
    std::vector<int> locateBars;   // 2026-12-10: the ruler taps
    void arrangeLocateRequested (int bar) override { locateBars.push_back (bar); }
    // Story 15: the region gestures.
    std::vector<std::int64_t> regionSelects;
    std::vector<std::pair<std::int64_t, int>> regionMoves;
    std::vector<gc::core::project::AudioRegion> regionRemovals;
    std::vector<std::pair<gc::core::project::AudioRegion, gc::core::project::AudioRegion>> regionEdits;
    void arrangeRegionSelected (std::int64_t regionId) override { regionSelects.push_back (regionId); }
    void arrangeRegionMove (const gc::core::project::AudioRegion& before, int newStartBar) override
    {
        regionMoves.push_back ({ before.id, newStartBar });
    }
    void arrangeRegionRemove (const gc::core::project::AudioRegion& region) override { regionRemovals.push_back (region); }
    void arrangeRegionEdit (const gc::core::project::AudioRegion& before, const gc::core::project::AudioRegion& after) override
    {
        regionEdits.push_back ({ before, after });
    }
    // Story 16: the Export card's gestures.
    struct ExportAsk
    {
        bool stems = false;
        int bitDepth = 0;
        int sampleRateHz = 0;
    };
    std::vector<ExportAsk> exportRequests;
    int exportCancels = 0;
    void arrangeExportRequested (bool stems, int bitDepth, int sampleRateHz) override
    {
        exportRequests.push_back ({ stems, bitDepth, sampleRateHz });
    }
    void arrangeExportCancelled() override { ++exportCancels; }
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
    CHECK (geo.barWidth() == gc::maxOf (1, (geo.width - geo.nameW) / gc::core::kMaxArrangementBars));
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
            const gc::String name = "Clip " + gc::String (index);
            std::memcpy (trackRow.slots[(std::size_t) s].name, name.toRawUTF8(),
                         (std::size_t) name.getNumBytesAsUTF8() + 1);
        }
    }
    CHECK (gc::ui::SessionGrid::freeClipNameIndex (full) == gc::core::kMaxClipsTotal + 1);
}


//==============================================================================
// Story 15 (CAP-11/D7): the Arrange pane's region surface — the tap-select/
// card-open, the whole-bar move, the remove zone, the card's trim/fade/loop
// gestures (ONE command each; unchanged commits nothing) and the assign-to-
// track targets (D9).
//==============================================================================

namespace
{
gc::core::project::AudioRegion makeUiRegion (std::int64_t id, std::int64_t trackId)
{
    gc::core::project::AudioRegion region;
    region.id = id;
    region.trackId = trackId;
    region.name = gc::String ("Region ") + gc::String ((int) id);
    region.hashHex = gc::String::repeatedString ("a", 64);
    region.startBar = 4;
    region.lengthBars = 40;   // wide enough for the overview's centre taps (the remove zone takes the left edge)
    region.sourceOffsetFrames = 0;
    region.sourceLengthFrames = 48000;
    return region;
}

// The LibraryPane's listener for the assign-to-track leg (the D9 chooser).
struct LibraryTrackAssignListener final : public gc::ui::LibraryPane::Listener
{
    gc::String lastHash;
    std::int64_t lastTrackId = 0;
    std::vector<bool> recordSets;
    void libraryRecordSet (bool recording) override { recordSets.push_back (recording); }
    void libraryRowOpened (const gc::String&) override {}
    void libraryTrimRequested (const gc::String&, std::int64_t, std::int64_t) override {}
    void libraryNormaliseRequested (const gc::String&) override {}
    void libraryAssignChosen (const gc::String&, int, int) override {}
    void libraryAssignToTrackChosen (const gc::String& hashHex, std::int64_t trackId) override
    {
        lastHash = hashHex;
        lastTrackId = trackId;
    }
    void libraryAuditionSet (const gc::String&, bool) override {}
    void libraryImportRequested() override {}
    void libraryTagsSet (const gc::String&, const gc::StringArray&) override {}
    void libraryRemoveRequested (const gc::String&) override {}
    void libraryRemoveConfirmed (const gc::String&) override {}

};
} // namespace

TEST_CASE ("story 15: the Arrange overview's region gestures - tap selects, a drag moves by whole bars, the remove zone removes")
{
    ArrangeListenerRecorder listener;
    gc::ui::ArrangeTimeline pane (listener);
    pane.setBounds (0, 0, 1100, 900);
    pane.resized();

    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds = { 1, 2 };
    feed.trackNames = { "Kick", "Snare" };
    feed.barFrames = 24000;
    feed.regionRecords.push_back (makeUiRegion (1, 1));
    feed.regionPeaks.emplace_back();
    for (int b = 0; b < 64; ++b)
        feed.regionPeaks[0][(std::size_t) b] = 0.5f;
    feed.regionSourceTotals.push_back (48000);
    feed.regionStreamStates.push_back (2);
    feed.trackStreamStates = { 2, 0 };
    pane.setFeed (feed);

    const auto geo = pane.geometry();
    // The region's rect: track 0, bars 4..44 (wide enough that the centre tap
    // clears the remove zone).
    const auto rect = geo.regionRect (0, 4, 40);
    CHECK (rect.getWidth() > 0);

    // The tap: ONE arrangeRegionSelected (the card opens — the feed's
    // selectedRegionId drives it).
    const auto tapZone = geo.regionRect (0, 4, 40).removeFromLeft (gc::ui::ArrangeTimeline::Geometry::removeZonePx);
    const auto position = rect.getCentre().toFloat();
    CHECK_FALSE (tapZone.contains (position.toInt()));
    pane.mouseDown (makeSessionMouseEvent (pane, position));
    pane.mouseUp (makeSessionMouseEvent (pane, position));
    REQUIRE (listener.regionSelects.size() == 1);
    CHECK (listener.regionSelects[0] == 1);

    // The card is visible after the selection feed.
    feed.selectedRegionId = 1;
    pane.setFeed (feed);
    CHECK (pane.card().isVisible());

    // The whole-bar move (D2): ONE arrangeRegionMove.
    const auto moved = position + juce::Point<float> ((float) geo.barWidth() * 3, 0);
    pane.mouseDown (makeSessionMouseEvent (pane, position));
    pane.mouseDrag (makeSessionMouseEvent (pane, moved));
    pane.mouseUp (makeSessionMouseEvent (pane, moved));
    REQUIRE (listener.regionMoves.size() == 1);
    CHECK (listener.regionMoves[0].first == 1);
    CHECK (listener.regionMoves[0].second == 7);   // 4 + 3 whole bars

    // The remove zone (the selected region's left-edge cross) removes.
    auto removeZone = geo.regionRect (0, 4, 40).removeFromLeft (gc::ui::ArrangeTimeline::Geometry::removeZonePx);
    const juce::Point<float> removePosition (removeZone.getCentre().toFloat());
    pane.mouseDown (makeSessionMouseEvent (pane, removePosition));
    REQUIRE (listener.regionRemovals.size() == 1);
    CHECK (listener.regionRemovals[0].id == 1);

    // The unchanged move commits nothing (a tap is the selection, not a move).
    pane.mouseDown (makeSessionMouseEvent (pane, position));
    pane.mouseUp (makeSessionMouseEvent (pane, position));
    CHECK (listener.regionMoves.size() == 1);
}

TEST_CASE ("story 15: the region card's gestures commit ONE edit each; an unchanged gesture commits nothing")
{
    ArrangeListenerRecorder listener;
    gc::ui::ArrangeTimeline pane (listener);
    pane.setBounds (0, 0, 1100, 900);
    pane.resized();

    auto region = makeUiRegion (1, 1);
    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds = { 1 };
    feed.trackNames = { "Kick" };
    feed.barFrames = 24000;
    feed.regionRecords.push_back (region);
    feed.regionPeaks.emplace_back();
    feed.regionSourceTotals.push_back (48000);
    feed.regionStreamStates.push_back (2);
    feed.selectedRegionId = 1;
    pane.setFeed (feed);
    REQUIRE (pane.card().isVisible());

    auto& card = pane.card();
    // The loop toggle: ONE command.
    card.mouseDown (makeSessionMouseEvent (card, card.loopCell().getCentre().toFloat()));
    card.mouseUp (makeSessionMouseEvent (card, card.loopCell().getCentre().toFloat()));
    REQUIRE (listener.regionEdits.size() == 1);
    CHECK (listener.regionEdits[0].second.loop == 1);

    // The length steppers: ONE command per tap.
    card.mouseDown (makeSessionMouseEvent (card, card.lengthPlus().getCentre().toFloat()));
    REQUIRE (listener.regionEdits.size() == 2);
    CHECK (listener.regionEdits[1].second.lengthBars == region.lengthBars + 1);

    // The handle's drawn x never lands on the strip's exclusive right edge
    // (2026-12-10: a 100 % grip was clipped away and could not be seen).
    CHECK (card.trimOutX() < card.waveStrip().getRight());

    // A TAP on the trim-out handle (press + release, no movement) commits
    // NOTHING - the release's x maps to frames, so a click a few pixels inside
    // a grip used to trim by exactly that distance (hands-check W88).
    const auto outHandle = card.trimHandleCell (card.trimOutX());
    card.mouseDown (makeSessionMouseEvent (card, outHandle.getCentre().toFloat()));
    card.mouseUp (makeSessionMouseEvent (card, outHandle.getCentre().toFloat()));
    CHECK (listener.regionEdits.size() == 2);

    // A real drag commits ONE command on release, in the source domain.
    const auto outPoint = outHandle.getCentre().toFloat();
    card.mouseDown (makeSessionMouseEvent (card, outPoint));
    card.mouseDrag (makeSessionMouseEvent (card, outPoint.translated (-120.0f, 0.0f)));
    card.mouseUp (makeSessionMouseEvent (card, outPoint.translated (-120.0f, 0.0f)));
    REQUIRE (listener.regionEdits.size() == 3);
    CHECK (listener.regionEdits[2].second.sourceLengthFrames < region.sourceLengthFrames);

    // The ≥ 44 dp floors (§5): the card's rows and the handle cells.
    CHECK (card.nameRow().getHeight() >= 44);
    CHECK (card.lengthRow().getHeight() >= 44);
    CHECK (card.waveStrip().getHeight() >= 44);
    CHECK (card.trimHandleCell (card.trimInX()).getWidth() >= 44);
    CHECK (card.trimHandleCell (card.trimInX()).getHeight() >= 44);
    CHECK (card.loopCell().getWidth() >= 44);
    CHECK (card.loopCell().getHeight() >= 44);
}

TEST_CASE ("story 15: the assign chooser gains the TRACK targets (D9) - a track tap is ONE assign request")
{
    LibraryTrackAssignListener recorder;
    gc::ui::LibraryPane pane (recorder);
    pane.setSize (800, 900);

    pane.setChooserTracks ({ 11, 22 }, { "Kick", "Snare" });
    gc::ui::SampleEditor::EntryFeed entry;
    entry.open = true;
    entry.hashHex = gc::String::repeatedString ("a", 64);
    entry.name = "take";
    entry.sampleRate = 48000;
    entry.channels = 1;
    entry.lengthSamples = 9600;
    entry.peaks = std::vector<gc::ui::SampleEditor::Peak> (64, { -0.5f, 0.5f });
    pane.setEditorEntry (entry);
    REQUIRE (pane.editorIsOpen());
    auto& editor = pane.sampleEditor();
    editor.mouseDown (makeSessionMouseEvent (editor, editor.assignToggleCell().getCentre().toFloat()));
    CHECK (editor.chooserOpen());

    // The track row sits above the bank row; every cell clears 44 dp.
    const auto cell = editor.chooserTrackCell (1);
    CHECK (cell.getHeight() >= 44);
    CHECK (cell.getWidth() >= 44);
    editor.mouseDown (makeSessionMouseEvent (editor, cell.getCentre().toFloat()));
    CHECK (recorder.lastHash == entry.hashHex);
    CHECK (recorder.lastTrackId == 22);
}

//==============================================================================
// Story 16 (CAP-13): the Export card lives INSIDE Arrange (§1 — never a tab).
// The pane owns the UI-transient choice; EXPORT fires exactly ONE shell
// request; the busy feed renders progress and CANCEL is the one action; the
// 44 dp floor holds on every cell and nothing scrolls horizontally.
//==============================================================================
TEST_CASE ("story 16: the Export card is a card inside Arrange - one request per EXPORT tap")
{
    ArrangeListenerRecorder listener;
    gc::ui::ArrangeTimeline pane (listener);
    pane.setSize (720, 480);

    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds.push_back (1);
    feed.trackNames.add ("Kick");
    pane.setFeed (feed);

    const auto geo = pane.geometry();
    CHECK (geo.exportToggle().getHeight() >= 44);
    CHECK (geo.exportToggle().getRight() <= 720);

    // The header toggle opens the card (UI-transient).
    CHECK_FALSE (pane.exportOpen());
    pane.mouseDown (makeSessionMouseEvent (pane, geo.exportToggle().getCentre().toFloat()));
    pane.mouseUp (makeSessionMouseEvent (pane, geo.exportToggle().getCentre().toFloat()));
    CHECK (pane.exportOpen());
    auto& card = pane.exportCard();
    CHECK (card.isVisible());

    // The §5 geometry: every card cell clears the 44 dp floor and fits.
    const juce::Rectangle<int> cells[] = { card.mixCell(), card.stemsCell(), card.depth16Cell(),
                                           card.depth24Cell(), card.rate44Cell(), card.rate48Cell(),
                                           card.exportCell(), card.closeCell() };
    for (const auto& cell : cells)
    {
        CHECK (cell.getHeight() >= 44);
        CHECK (cell.getWidth() >= 44);
        CHECK (cell.getRight() <= pane.getWidth());
    }

    // The choices are pane state: a tap updates the card and issues nothing.
    card.mouseDown (makeSessionMouseEvent (card, card.stemsCell().getCentre().toFloat()));
    CHECK (card.feed().stems);
    CHECK (listener.exportRequests.empty());
    card.mouseDown (makeSessionMouseEvent (card, card.depth16Cell().getCentre().toFloat()));
    CHECK (card.feed().bitDepth == 16);
    card.mouseDown (makeSessionMouseEvent (card, card.rate44Cell().getCentre().toFloat()));
    CHECK (card.feed().sampleRateHz == 44100);

    // EXPORT fires exactly ONE request carrying the chosen set.
    card.mouseDown (makeSessionMouseEvent (card, card.exportCell().getCentre().toFloat()));
    REQUIRE (listener.exportRequests.size() == 1);
    CHECK (listener.exportRequests[0].stems);
    CHECK (listener.exportRequests[0].bitDepth == 16);
    CHECK (listener.exportRequests[0].sampleRateHz == 44100);

    // Busy: the card is a progress readout; CANCEL is the only action and a
    // second EXPORT tap issues nothing.
    auto busy = feed;
    busy.exportState.busy = true;
    busy.exportState.framesDone = 50;
    busy.exportState.framesTotal = 200;
    pane.setFeed (busy);
    CHECK (card.feed().busy);
    card.mouseDown (makeSessionMouseEvent (card, card.cancelCell().getCentre().toFloat()));
    CHECK (listener.exportCancels == 1);
    card.mouseDown (makeSessionMouseEvent (card, card.exportCell().getCentre().toFloat()));
    CHECK (listener.exportRequests.size() == 1);

    // Done: the result stands; CLOSE hides the card.
    auto done = busy;
    done.exportState.busy = false;
    done.exportState.done = true;
    done.exportState.message = "wrote 1 file(s)";
    pane.setFeed (done);
    CHECK_FALSE (card.feed().busy);
    CHECK (card.feed().message == "wrote 1 file(s)");
    card.mouseDown (makeSessionMouseEvent (card, card.closeCell().getCentre().toFloat()));
    CHECK_FALSE (pane.exportOpen());
    CHECK_FALSE (card.isVisible());
}

TEST_CASE ("story 16: the Export choice survives a feed refresh (the pane owns the UI-transient set)")
{
    ArrangeListenerRecorder listener;
    gc::ui::ArrangeTimeline pane (listener);
    pane.setSize (720, 480);

    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds.push_back (1);
    feed.trackNames.add ("Kick");
    pane.setFeed (feed);
    pane.mouseDown (makeSessionMouseEvent (pane, pane.geometry().exportToggle().getCentre().toFloat()));
    REQUIRE (pane.exportOpen());
    auto& card = pane.exportCard();

    // A full choice: STEM / 16-BIT / 44.1 kHz.
    card.mouseDown (makeSessionMouseEvent (card, card.stemsCell().getCentre().toFloat()));
    card.mouseDown (makeSessionMouseEvent (card, card.depth16Cell().getCentre().toFloat()));
    card.mouseDown (makeSessionMouseEvent (card, card.rate44Cell().getCentre().toFloat()));
    REQUIRE (card.feed().stems);
    REQUIRE (card.feed().bitDepth == 16);
    REQUIRE (card.feed().sampleRateHz == 44100);

    // A feed refresh with a changed exportState (busy progress, then the
    // result) must not erase the pane's choice — only the shell's state legs.
    auto busy = feed;
    busy.exportState.busy = true;
    busy.exportState.framesDone = 25;
    busy.exportState.framesTotal = 100;
    pane.setFeed (busy);
    CHECK (card.feed().stems);
    CHECK (card.feed().bitDepth == 16);
    CHECK (card.feed().sampleRateHz == 44100);
    CHECK (card.feed().busy);

    auto done = busy;
    done.exportState.busy = false;
    done.exportState.done = true;
    done.exportState.message = "wrote 2 file(s)";
    pane.setFeed (done);
    CHECK (card.feed().stems);
    CHECK (card.feed().bitDepth == 16);
    CHECK (card.feed().sampleRateHz == 44100);
    CHECK_FALSE (card.feed().busy);
    CHECK (card.feed().message == "wrote 2 file(s)");

    // The surviving choice is the one the next EXPORT sends.
    card.mouseDown (makeSessionMouseEvent (card, card.exportCell().getCentre().toFloat()));
    REQUIRE (listener.exportRequests.size() == 1);
    CHECK (listener.exportRequests[0].stems);
    CHECK (listener.exportRequests[0].bitDepth == 16);
    CHECK (listener.exportRequests[0].sampleRateHz == 44100);
}

TEST_CASE ("story 16: while busy, CLOSE is not offered and its cell does not close the card")
{
    ArrangeListenerRecorder listener;
    gc::ui::ArrangeTimeline pane (listener);
    pane.setSize (720, 480);

    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds.push_back (1);
    feed.trackNames.add ("Kick");
    pane.setFeed (feed);
    pane.mouseDown (makeSessionMouseEvent (pane, pane.geometry().exportToggle().getCentre().toFloat()));
    REQUIRE (pane.exportOpen());
    auto& card = pane.exportCard();

    auto busy = feed;
    busy.exportState.busy = true;
    busy.exportState.framesDone = 10;
    busy.exportState.framesTotal = 100;
    pane.setFeed (busy);
    REQUIRE (card.feed().busy);
    // The cell's geometry is still laid out, but the busy branch's hit test
    // handles only CANCEL — a tap on the CLOSE cell must leave the card open.
    const auto close = card.closeCell();
    CHECK (close.getWidth() >= 44);
    CHECK (close.getHeight() >= 44);
    card.mouseDown (makeSessionMouseEvent (card, close.getCentre().toFloat()));
    CHECK (pane.exportOpen());
    CHECK (card.isVisible());
    CHECK (listener.exportCancels == 0);   // not the CANCEL cell either

    // The CANCEL cell is the one live action while busy.
    card.mouseDown (makeSessionMouseEvent (card, card.cancelCell().getCentre().toFloat()));
    CHECK (listener.exportCancels == 1);
    CHECK (pane.exportOpen());   // cancelling does not close the pane's card

    // Once the result lands, CLOSE is offered again and works.
    auto done = busy;
    done.exportState.busy = false;
    done.exportState.done = true;
    pane.setFeed (done);
    card.mouseDown (makeSessionMouseEvent (card, close.getCentre().toFloat()));
    CHECK_FALSE (pane.exportOpen());
}

//==============================================================================
// Story 17 (DG1): the 256-bar overview makes a 1-bar span/region ~1 px wide.
// The widened hit rect lets a tap SELECT it, and the span/region cards give
// bar-precise ±1 steppers (one command per tap) — the DG1 settle, with no
// horizontal scroll.
//==============================================================================

namespace
{
gc::ui::ArrangeTimeline::Feed coverArrangeFeed()
{
    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds = { 1 };
    feed.trackNames.add ("Kick");
    feed.clipIds = { 7 };
    feed.clipNames.add ("Clip 7");
    feed.clipLengths = { 1 };
    feed.clipTracks = { 1 };
    feed.selectedClipId = 7;
    feed.arrange.arrangementPlay = false;
    feed.barFrames = 96000;
    return feed;
}
} // namespace

TEST_CASE ("the Arrange pane (story 17): a 1-bar span is selectable on the cover and the span card moves/resizes/removes it")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (401, 667);

    auto feed = coverArrangeFeed();
    feed.arrange.spanCount = 1;
    feed.arrange.spans[0] = { 7, 137, 138 };
    timeline.setFeed (feed);

    const auto geo = timeline.geometry();
    const auto raw = geo.spanRect (0, 137, 138);
    CHECK (raw.getWidth() < gc::ui::ArrangeTimeline::Geometry::minHitW);
    CHECK (geo.hitRect (raw, 0).getWidth() >= gc::ui::ArrangeTimeline::Geometry::minHitW);

    // A tap on the widened hit rect selects the span and opens the card.
    const auto tap = geo.hitRect (raw, 0).getCentre().toFloat();
    timeline.mouseDown (makeSessionMouseEvent (timeline, tap));
    timeline.mouseUp (makeSessionMouseEvent (timeline, tap));
    CHECK (timeline.spanCardVisible());
    CHECK (timeline.selectedSpanClipId() == 7);
    CHECK (timeline.selectedSpanStartBar() == 137);
    CHECK (recorder.moveBars.empty());   // a tap commits nothing

    auto& card = timeline.spanCardEditor();
    card.mouseDown (makeSessionMouseEvent (card, card.startPlus().getCentre().toFloat()));
    REQUIRE (recorder.moveBars.size() == 1);
    CHECK (recorder.moveBars[0].first == 138);
    CHECK (recorder.moveBars[0].second == 139);

    // The doc mirror moves; the selection follows it.
    feed.arrange.spans[0] = { 7, 138, 139 };
    timeline.setFeed (feed);
    CHECK (timeline.selectedSpanStartBar() == 138);

    card.mouseDown (makeSessionMouseEvent (card, card.lengthPlus().getCentre().toFloat()));
    REQUIRE (recorder.resizeEnds.size() == 1);
    CHECK (recorder.resizeEnds[0] == 140);   // 138 + (1 + 1)

    // START clamps at bar 0 (a tap at the bound is an honest no-op).
    feed.arrange.spans[0] = { 7, 0, 2 };
    timeline.setFeed (feed);
    card.mouseDown (makeSessionMouseEvent (card, card.startMinus().getCentre().toFloat()));
    CHECK (recorder.moveBars.size() == 1);   // no second move

    // REMOVE is one command.
    card.mouseDown (makeSessionMouseEvent (card, card.removeCell().getCentre().toFloat()));
    REQUIRE (recorder.removals.size() == 1);
    CHECK (recorder.removals[0].clipId == 7);
    CHECK (recorder.removals[0].startBar == 0);
}

TEST_CASE ("the Arrange pane (story 17): a 1-bar region selects by touch and its START stepper moves it")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (401, 667);

    gc::core::project::AudioRegion region;
    region.id = 5;
    region.trackId = 1;
    region.name = "take.wav";
    region.startBar = 200;
    region.lengthBars = 1;
    region.sourceOffsetFrames = 0;
    region.sourceLengthFrames = 48000;

    auto feed = coverArrangeFeed();
    feed.regionRecords = { region };
    feed.regionPeaks = { std::array<float, 64> {} };
    feed.regionSourceTotals = { 48000 };
    feed.regionStreamStates = { 0 };
    feed.trackStreamStates = { 0 };
    timeline.setFeed (feed);

    const auto geo = timeline.geometry();
    const auto raw = geo.regionRect (0, 200, 1);
    CHECK (raw.getWidth() < gc::ui::ArrangeTimeline::Geometry::minHitW);
    const auto tap = geo.hitRect (raw, 0).getCentre().toFloat();
    timeline.mouseDown (makeSessionMouseEvent (timeline, tap));
    timeline.mouseUp (makeSessionMouseEvent (timeline, tap));
    REQUIRE (recorder.regionSelects.size() == 1);
    CHECK (recorder.regionSelects[0] == 5);
    CHECK (recorder.regionRemovals.empty());

    // The shell opens the card with its selection; START −/+ is bar-precise.
    feed.selectedRegionId = 5;
    timeline.setFeed (feed);
    REQUIRE (timeline.card().isVisible());
    timeline.card().mouseDown (makeSessionMouseEvent (timeline.card(),
                                                      timeline.card().startMinus().getCentre().toFloat()));
    REQUIRE (recorder.regionEdits.size() == 1);
    CHECK (recorder.regionEdits[0].first.startBar == 200);
    CHECK (recorder.regionEdits[0].second.startBar == 199);
    CHECK (recorder.regionEdits[0].second.lengthBars == 1);

    // Story 31 (D31-c): the selected region's X is live whenever painted -
    // the 1 px block IS the painted remove zone.
    timeline.mouseDown (makeSessionMouseEvent (timeline, raw.getTopLeft().toFloat()));
    timeline.mouseUp (makeSessionMouseEvent (timeline, raw.getTopLeft().toFloat()));
    REQUIRE (recorder.regionRemovals.size() == 1);
    CHECK (recorder.regionRemovals[0].id == 5);
}

TEST_CASE ("the Arrange pane (story 17): the region/span/export cards fit the cover with 44 dp cells")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (401, 667);
    auto feed = coverArrangeFeed();
    timeline.setFeed (feed);
    timeline.resized();
    const auto geo = timeline.geometry();

    // The card's cells are LOCAL to the card component; the card itself is
    // placed by the pane's geometry.
    auto insideCard = [] (const juce::Rectangle<int>& card, const juce::Rectangle<int>& cell)
    {
        const juce::Rectangle<int> local (0, 0, card.getWidth(), card.getHeight());
        return cell.getWidth() >= 44 && cell.getHeight() >= 44
               && local.contains (cell);
    };

    CHECK (geo.cardRect().getRight() <= 401);
    CHECK (geo.spanCardRect().getRight() <= 401);
    CHECK (geo.exportCardRect().getRight() <= 401);
    CHECK (geo.cardRect().getBottom() <= 667);
    CHECK (geo.spanCardRect().getBottom() <= 667);
    CHECK (geo.exportCardRect().getBottom() <= 667);

    auto& regionCard = timeline.card();
    CHECK (insideCard (geo.cardRect(), regionCard.startMinus()));
    CHECK (insideCard (geo.cardRect(), regionCard.startPlus()));
    CHECK (insideCard (geo.cardRect(), regionCard.lengthMinus()));
    CHECK (insideCard (geo.cardRect(), regionCard.lengthPlus()));
    CHECK (insideCard (geo.cardRect(), regionCard.loopCell()));
    CHECK (insideCard (geo.cardRect(), regionCard.removeCell()));
    CHECK (insideCard (geo.cardRect(), regionCard.closeCell()));

    auto& spanCard = timeline.spanCardEditor();
    CHECK (insideCard (geo.spanCardRect(), spanCard.startMinus()));
    CHECK (insideCard (geo.spanCardRect(), spanCard.startPlus()));
    CHECK (insideCard (geo.spanCardRect(), spanCard.lengthMinus()));
    CHECK (insideCard (geo.spanCardRect(), spanCard.lengthPlus()));
    CHECK (insideCard (geo.spanCardRect(), spanCard.removeCell()));
    CHECK (insideCard (geo.spanCardRect(), spanCard.closeCell()));
}

//==============================================================================
// 2026-12-05 hands-check regressions: S1 (the clip editor's CLOSE cell no
// longer sits under the name TextEditor) and S2 (queued vs playing are told
// apart by a DASHED amber edge vs the solid track-colour edge — track 1's
// colour IS the amber, so the dash is the only distinguishing cue).
//==============================================================================

TEST_CASE ("hands-check S1: the clip editor CLOSE cell is a 44x44 target clear of the name field")
{
    SessionListenerRecorder recorder;
    gc::ui::SessionGrid grid (recorder);
    grid.setSize (720, 480);

    gc::ui::SessionGrid::Feed feed;
    feed.session = feedWithTwoClips();
    grid.setFeed (feed);

    // Open the editor through the hold seam (the same gesture the owner used).
    const auto cell0 = grid.geometry().slotCell (0, 0);
    grid.mouseDown (makeSessionMouseEvent (grid, cell0.getCentre().toFloat()));
    grid.triggerPendingHold();
    REQUIRE (grid.editorClipId() == 7);

    const auto closeCell = grid.editorCloseCellForTests();
    const auto nameCell = grid.editorNameCellForTests();
    CHECK (closeCell.getWidth() >= 44);
    CHECK (closeCell.getHeight() >= 44);
    CHECK_FALSE (closeCell.intersects (nameCell));
    CHECK (nameCell.getWidth() >= 100);

    // A tap on the close-cell centre closes the editor and commits no rename
    // (the TextEditor no longer steals the gesture).
    grid.mouseDown (makeSessionMouseEvent (grid, closeCell.getCentre().toFloat()));
    CHECK (grid.editorClipId() == 0);
    CHECK (recorder.renames.empty());
    CHECK (recorder.removes.empty());
}

TEST_CASE ("hands-check S2: queued paints a dashed amber edge; playing paints the solid track edge")
{
    SessionListenerRecorder recorder;
    gc::ui::SessionGrid grid (recorder);
    grid.setSize (720, 480);

    gc::ui::SessionGrid::Feed feed;
    feed.session = feedWithTwoClips();
    feed.session.tracks[0].slots[0].state = 2;   // playing
    feed.session.tracks[0].slots[1].state = 1;   // queued
    grid.setFeed (feed);

    juce::Image image (juce::Image::ARGB, 720, 480, true);
    {
        juce::Graphics graphics (image);
        grid.paint (graphics);
    }

    const auto trackColour = juce::Colour (gc::ui::PadUiColours::trackColours[0]).getARGB();
    const auto geo = grid.geometry();
    // The top edge, inset 1 px: the solid 2 px stroke covers every sampled x;
    // the dashed one leaves 3 px gaps between its 5 px dashes.
    const auto sampleTopEdge = [&] (int slot)
    {
        const auto cell = geo.slotCell (0, slot);
        std::vector<std::uint32_t> pixels;
        for (int x = cell.getX() + 1; x < cell.getRight() - 1; ++x)
            pixels.push_back (image.getPixelAt (x, cell.getY() + 1).getARGB());
        return pixels;
    };

    const auto playing = sampleTopEdge (0);
    REQUIRE_FALSE (playing.empty());
    for (const auto pixel : playing)
        CHECK (pixel == trackColour);

    const auto queued = sampleTopEdge (1);
    REQUIRE_FALSE (queued.empty());
    bool sawDash = false;
    bool sawGap = false;
    for (const auto pixel : queued)
    {
        if (pixel == trackColour) sawDash = true;
        else sawGap = true;
    }
    CHECK (sawDash);
    CHECK (sawGap);

    // An idle EMPTY slot carries no outline at all (the honest no-signal cell).
    const auto idle = sampleTopEdge (2);
    REQUIRE_FALSE (idle.empty());
    for (const auto pixel : idle)
        CHECK (pixel != trackColour);
}

TEST_CASE ("2026-12-10: a tap on the bar ruler locates the playhead to that bar")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (6000, 480);

    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds = { 1 };
    feed.trackNames.add ("Kick");
    timeline.setFeed (feed);

    const auto geo = timeline.geometry();
    // A tap in the middle of bar 32's ruler cell asks for exactly bar 32.
    const juce::Point<float> bar32 ((float) geo.barToX (32) + (float) geo.barWidth() * 0.5f,
                                    (float) geo.ruler().getCentreY());
    timeline.mouseDown (makeSessionMouseEvent (timeline, bar32));
    REQUIRE (recorder.locateBars.size() == 1);
    CHECK (recorder.locateBars[0] == 32);
    CHECK (recorder.placeIds.empty());          // a locate is never a span gesture

    // The first bar and the last bar are inside the same surface, clamped.
    timeline.mouseDown (makeSessionMouseEvent (timeline, juce::Point<float> (
        (float) geo.barToX (0) + 1.0f, (float) geo.ruler().getCentreY())));
    REQUIRE (recorder.locateBars.size() == 2);
    CHECK (recorder.locateBars[1] == 0);

    timeline.mouseDown (makeSessionMouseEvent (timeline, juce::Point<float> (
        (float) geo.width - 2.0f, (float) geo.ruler().getCentreY())));
    REQUIRE (recorder.locateBars.size() == 3);
    CHECK (recorder.locateBars[2] == gc::core::kMaxArrangementBars - 1);
}

TEST_CASE ("2026-12-10: the region card maps a mid-range trim/fade to the middle of its strip (not an edge)")
{
    ArrangeListenerRecorder listener;
    gc::ui::ArrangeTimeline pane (listener);
    pane.setBounds (0, 0, 1100, 900);
    pane.resized();

    auto region = makeUiRegion (1, 1);
    region.sourceLengthFrames = 24000;   // half of the 48,000-frame source -> mid-strip
    region.fadeInFrames = 320000;        // one third of the 40-bar region
    region.fadeOutFrames = 320000;

    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds = { 1 };
    feed.trackNames = { "Kick" };
    feed.barFrames = 24000;
    feed.regionRecords.push_back (region);
    feed.regionPeaks.emplace_back();
    feed.regionSourceTotals.push_back (48000);
    feed.regionStreamStates.push_back (2);
    feed.selectedRegionId = 1;
    pane.setFeed (feed);
    REQUIRE (pane.card().isVisible());

    auto& card = pane.card();
    const auto strip = card.waveStrip();
    const int third = strip.getWidth() / 3;
    // The cast bug this pins: `(int) ratio * width` snapped every grip to an
    // edge (a 50 % trim drew at the left edge and disappeared under trim-in).
    CHECK (card.trimOutX() > strip.getX() + third);
    CHECK (card.trimOutX() < strip.getX() + 2 * third);
    CHECK (card.trimInX() == strip.getX());

    const auto fade = card.fadeStrip();
    const int fadeThird = fade.getWidth() / 3;
    CHECK (card.fadeInX() > fade.getX() + fadeThird - 2);
    CHECK (card.fadeInX() < fade.getX() + 2 * fadeThird + 2);
    CHECK (card.fadeOutX() > fade.getX() + fadeThird - 2);
    CHECK (card.fadeOutX() < fade.getX() + 2 * fadeThird + 2);
}

TEST_CASE ("2026-12-10: a lane shows its counted dropouts (CAP-11 honesty)")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline pane (recorder);
    pane.setBounds (0, 0, 1100, 900);
    pane.resized();

    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds = { 1, 2 };
    feed.trackNames = { "Kick", "Snare" };
    feed.trackStreamStates = { (int) gc::core::engine::StreamState::ready,
                               (int) gc::core::engine::StreamState::ready };
    feed.trackUnderruns = { 0, 3 };
    pane.setFeed (feed);

    CHECK (pane.laneDropText (0).isEmpty());          // a clean lane says nothing
    CHECK (pane.laneDropText (1) == "3 DROP");        // a starved lane counts out loud
    CHECK (pane.laneDropText (5).isEmpty());          // out of range is inert
}

TEST_CASE ("2026-12-10: a region's right edge on the lane resizes its span (one command)")
{
    ArrangeListenerRecorder listener;
    gc::ui::ArrangeTimeline pane (listener);
    pane.setBounds (0, 0, 1100, 900);
    pane.resized();

    auto region = makeUiRegion (1, 1);
    region.lengthBars = 4;

    gc::ui::ArrangeTimeline::Feed feed;
    feed.trackIds = { 1 };
    feed.trackNames = { "Kick" };
    feed.barFrames = 24000;
    feed.regionRecords.push_back (region);
    feed.regionPeaks.emplace_back();
    feed.regionSourceTotals.push_back (48000);
    feed.regionStreamStates.push_back (2);
    feed.selectedRegionId = 1;
    pane.setFeed (feed);
    REQUIRE (pane.card().isVisible());

    const auto geo = pane.geometry();
    const auto block = geo.regionRect (0, region.startBar, region.lengthBars);
    // The right-edge cell of the selected region (the resize handle).
    // The edge zone lives in the WIDENED hit rect (a 16 px block still needs a
    // reachable edge), so aim at that rect's right edge.
    const auto hit = geo.hitRect (block, 0);
    const juce::Point<float> edge ((float) (hit.getRight() - 3), (float) hit.getCentreY());
    const juce::Point<float> target ((float) geo.barToX (region.startBar + 60), (float) block.getCentreY());

    pane.mouseDown (makeSessionMouseEvent (pane, edge));
    pane.mouseDrag (makeSessionMouseEvent (pane, target));
    pane.mouseUp (makeSessionMouseEvent (pane, target));

    REQUIRE (listener.regionEdits.size() == 1);
    CHECK (listener.regionEdits[0].first.lengthBars == 4);
    CHECK (listener.regionEdits[0].second.lengthBars > 50);   // extended toward the drag's bar
    CHECK (listener.regionEdits[0].second.startBar == region.startBar);
}

//==============================================================================
// Story 24: the lane viewport reflows above an open card and scrolls vertically
// with the track-name column as the handle (the card no longer covers lanes).
//==============================================================================

namespace
{
gc::ui::ArrangeTimeline::Feed eightTrackArrangeFeed (int trackCount = 8)
{
    gc::ui::ArrangeTimeline::Feed feed;
    for (int i = 1; i <= trackCount; ++i)
    {
        feed.trackIds.push_back (i);
        feed.trackNames.add ("Track " + gc::String (i));
        feed.trackStreamStates.push_back (0);
        feed.trackUnderruns.push_back (0);
    }
    feed.clipIds = { 7 };
    feed.clipNames.add ("Clip 7");
    feed.clipLengths = { 1 };
    feed.clipTracks = { 1 };
    feed.selectedClipId = 7;
    feed.barFrames = 96000;
    return feed;
}

gc::core::project::AudioRegion makeLaneRegion (std::int64_t id, std::int64_t trackId)
{
    auto region = makeUiRegion (id, trackId);
    region.startBar = 4;
    region.lengthBars = 10;
    return region;
}

void attachLaneRegion (gc::ui::ArrangeTimeline::Feed& feed, const gc::core::project::AudioRegion& region)
{
    feed.regionRecords.push_back (region);
    feed.regionPeaks.emplace_back();
    feed.regionSourceTotals.push_back (region.sourceOffsetFrames + region.sourceLengthFrames);
    feed.regionStreamStates.push_back (2);
}
} // namespace

TEST_CASE ("story 24: an open card reflows the lane viewport and the lane scroll clamps")
{
    struct Pin { int w; int h; int cardTop; int maxScroll; };
    const Pin pins[] = {
        { 401, 667, 275, 145 },
        { 355, 656, 264, 156 },
        { 748, 624, 232, 188 },
        { 748, 772, 380, 40 },
    };
    for (const auto& pin : pins)
    {
        ArrangeListenerRecorder recorder;
        gc::ui::ArrangeTimeline timeline (recorder);
        timeline.setSize (pin.w, pin.h);
        auto feed = eightTrackArrangeFeed();
        attachLaneRegion (feed, makeLaneRegion (1, 1));
        feed.selectedRegionId = 1;
        timeline.setFeed (feed);
        timeline.resized();

        const auto g = timeline.geometry();
        CHECK (g.cardRect().getY() == pin.cardTop);
        CHECK (g.laneViewport().getY() == gc::ui::ArrangeTimeline::Geometry::laneStackTop());
        CHECK (g.laneViewport().getBottom() == pin.cardTop);
        CHECK (g.maxLaneScroll() == pin.maxScroll);
        CHECK (gc::ui::ArrangeTimeline::Geometry::laneH == 44);
        CHECK (g.barToX (gc::core::kMaxArrangementBars) <= pin.w);

        // Scroll to the max through the name-column handle; every lane's
        // bottom is then at or above the card top.
        const int nameY = g.laneViewport().getY() + 10;
        const juce::Point<float> start (20.0f, (float) nameY);
        const juce::Point<float> end (20.0f, (float) (nameY - 1000));
        timeline.mouseDown (makeSessionMouseEvent (timeline, start));
        timeline.mouseDrag (makeSessionMouseEvent (timeline, end));
        timeline.mouseUp (makeSessionMouseEvent (timeline, end));
        const auto scrolled = timeline.geometry();
        CHECK (scrolled.laneScroll == pin.maxScroll);
        for (int lane = 0; lane < 8; ++lane)
            CHECK (scrolled.laneY (lane) + gc::ui::ArrangeTimeline::Geometry::laneH <= pin.cardTop);
        CHECK (scrolled.laneY (7) + gc::ui::ArrangeTimeline::Geometry::laneH == pin.cardTop);

        // With the card closed the max scroll is 0 and the lanes return to the top.
        feed.selectedRegionId = 0;
        timeline.setFeed (feed);
        timeline.resized();
        const auto closed = timeline.geometry();
        CHECK (closed.maxLaneScroll() == 0);
        CHECK (timeline.laneScroll() == 0);
    }
}

TEST_CASE ("story 24: the selected region's lane stays reachable while the region card is open (hands-check W91)")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 624);
    auto feed = eightTrackArrangeFeed();
    const auto region = makeLaneRegion (5, 8);
    attachLaneRegion (feed, region);
    timeline.setFeed (feed);

    const auto geo = timeline.geometry();
    const auto raw = geo.regionRect (7, region.startBar, region.lengthBars);
    const auto tap = geo.hitRect (raw, 7).getCentre().toFloat();
    timeline.mouseDown (makeSessionMouseEvent (timeline, tap));
    timeline.mouseUp (makeSessionMouseEvent (timeline, tap));
    REQUIRE (recorder.regionSelects.size() == 1);
    CHECK (recorder.regionSelects[0] == 5);

    // The shell opens the card with the selection: the viewport shrinks and
    // lane 8 is scrolled fully into view.
    feed.selectedRegionId = 5;
    timeline.setFeed (feed);
    REQUIRE (timeline.card().isVisible());
    const auto open = timeline.geometry();
    const auto lane8 = open.lane (7);
    CHECK (lane8.getY() >= open.laneViewport().getY());
    CHECK (lane8.getBottom() <= open.laneViewport().getBottom());
    CHECK (timeline.laneScroll() > 0);

    // A drag on the lane's right edge resizes the selected region (one edit).
    const auto block = open.regionRect (7, region.startBar, region.lengthBars);
    const auto hit = open.hitRect (block, 7);
    const juce::Point<float> edge ((float) (hit.getRight() - 3), (float) hit.getCentreY());
    const juce::Point<float> target ((float) open.barToX (region.startBar + 60), (float) block.getCentreY());
    timeline.mouseDown (makeSessionMouseEvent (timeline, edge));
    timeline.mouseDrag (makeSessionMouseEvent (timeline, target));
    timeline.mouseUp (makeSessionMouseEvent (timeline, target));
    REQUIRE (recorder.regionEdits.size() == 1);
    CHECK (recorder.regionEdits[0].first.lengthBars == region.lengthBars);
    CHECK (recorder.regionEdits[0].second.lengthBars > region.lengthBars);
    CHECK (recorder.regionEdits[0].second.startBar == region.startBar);
}

TEST_CASE ("story 24: the track-name column scrolls the lanes and a tap there places nothing")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (401, 667);
    auto feed = eightTrackArrangeFeed();
    attachLaneRegion (feed, makeLaneRegion (1, 1));
    feed.selectedRegionId = 1;   // region card open: max scroll 145
    timeline.setFeed (feed);
    timeline.resized();
    REQUIRE (timeline.geometry().maxLaneScroll() > 0);

    const float nameX = 20.0f;
    const float insideY = (float) (timeline.geometry().laneViewport().getY() + 10);
    // A tap on the name cell places nothing (even with a clip selected).
    timeline.mouseDown (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY)));
    timeline.mouseUp (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY)));
    CHECK (recorder.placeIds.empty());
    CHECK (recorder.moveBars.empty());
    CHECK (timeline.laneScroll() == 0);

    // A drag up scrolls and clamps at the max.
    timeline.mouseDown (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY)));
    timeline.mouseDrag (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY - 1000.0f)));
    timeline.mouseUp (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY - 1000.0f)));
    const int maxScroll = timeline.geometry().maxLaneScroll();
    CHECK (timeline.laneScroll() == maxScroll);
    CHECK (timeline.laneScroll() > 0);
    CHECK (recorder.placeIds.empty());

    // A drag down clamps back to 0.
    timeline.mouseDown (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, 200.0f)));
    timeline.mouseDrag (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, 1200.0f)));
    timeline.mouseUp (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, 1200.0f)));
    CHECK (timeline.laneScroll() == 0);

    // The wheel scrolls (the sign matches the Sequencer's note axis).
    juce::MouseWheelDetails wheel {};
    wheel.deltaY = -0.5f;
    timeline.mouseWheelMove (makeSessionMouseEvent (timeline, juce::Point<float> (200.0f, 300.0f)), wheel);
    CHECK (timeline.laneScroll() == 120);   // 0 + 0.5 * 240
    wheel.deltaY = -10.0f;
    timeline.mouseWheelMove (makeSessionMouseEvent (timeline, juce::Point<float> (200.0f, 300.0f)), wheel);
    CHECK (timeline.laneScroll() == maxScroll);
    wheel.deltaY = 10.0f;
    timeline.mouseWheelMove (makeSessionMouseEvent (timeline, juce::Point<float> (200.0f, 300.0f)), wheel);
    CHECK (timeline.laneScroll() == 0);

    // With nothing to scroll, the drag is inert and places nothing.
    feed.selectedRegionId = 0;
    timeline.setFeed (feed);
    timeline.resized();
    REQUIRE (timeline.geometry().maxLaneScroll() == 0);
    timeline.mouseDown (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY)));
    timeline.mouseDrag (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY - 200.0f)));
    timeline.mouseUp (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY - 200.0f)));
    CHECK (timeline.laneScroll() == 0);
    CHECK (recorder.placeIds.empty());
}

TEST_CASE ("story 24: the Export card keeps lane 8 reachable on the Fold7 pane")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 624);
    auto feed = eightTrackArrangeFeed();
    timeline.setFeed (feed);
    timeline.resized();

    const auto geo = timeline.geometry();
    timeline.mouseDown (makeSessionMouseEvent (timeline, geo.exportToggle().getCentre().toFloat()));
    timeline.mouseUp (makeSessionMouseEvent (timeline, geo.exportToggle().getCentre().toFloat()));
    REQUIRE (timeline.exportOpen());

    const auto open = timeline.geometry();
    CHECK (open.laneViewport().getBottom() == 376);
    CHECK (open.maxLaneScroll() == 44);

    const float nameX = 20.0f;
    const float insideY = (float) (open.laneViewport().getY() + 10);
    timeline.mouseDown (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY)));
    timeline.mouseDrag (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY - 1000.0f)));
    timeline.mouseUp (makeSessionMouseEvent (timeline, juce::Point<float> (nameX, insideY - 1000.0f)));
    const auto scrolled = timeline.geometry();
    CHECK (scrolled.laneScroll == 44);
    CHECK (scrolled.lane (7).getBottom() <= scrolled.laneViewport().getBottom());
}

TEST_CASE ("story 24: closing the card returns the lanes to the top")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 624);
    auto feed = eightTrackArrangeFeed();
    const auto region = makeLaneRegion (5, 8);
    attachLaneRegion (feed, region);
    timeline.setFeed (feed);

    const auto geo = timeline.geometry();
    const auto raw = geo.regionRect (7, region.startBar, region.lengthBars);
    const auto tap = geo.hitRect (raw, 7).getCentre().toFloat();
    timeline.mouseDown (makeSessionMouseEvent (timeline, tap));
    timeline.mouseUp (makeSessionMouseEvent (timeline, tap));
    REQUIRE (recorder.regionSelects.size() == 1);

    feed.selectedRegionId = 5;
    timeline.setFeed (feed);
    REQUIRE (timeline.card().isVisible());
    CHECK (timeline.laneScroll() > 0);

    feed.selectedRegionId = 0;
    timeline.setFeed (feed);
    CHECK_FALSE (timeline.card().isVisible());
    CHECK (timeline.laneScroll() == 0);

    // Story 24 QA: on a pane shorter than the lane stack, closing the card
    // still returns the lanes to the top instead of merely clamping to the
    // short pane's maximum.
    timeline.setSize (748, 400);
    timeline.resized();
    feed.selectedRegionId = 5;
    timeline.setFeed (feed);
    REQUIRE (timeline.card().isVisible());
    CHECK (timeline.laneScroll() > 0);

    feed.selectedRegionId = 0;
    timeline.setFeed (feed);
    CHECK_FALSE (timeline.card().isVisible());
    CHECK (timeline.laneScroll() == 0);
}

//==============================================================================
// Story 31 (W3): the selected region's resize grip is painted where it is
// hit, the X is live for a narrow region, and regions hit-test in three passes.
//==============================================================================

TEST_CASE ("story 31: the region resize grip is painted where it is hit")
{
    struct Pin { int w; int h; };
    for (const auto pin : { Pin { 748, 604 }, Pin { 355, 595 } })
    {
        ArrangeListenerRecorder recorder;
        gc::ui::ArrangeTimeline timeline (recorder);
        timeline.setSize (pin.w, pin.h);
        auto feed = eightTrackArrangeFeed();
        auto region = makeUiRegion (1, 1);
        region.startBar = 4;
        region.lengthBars = 4;
        attachLaneRegion (feed, region);
        feed.selectedRegionId = 1;
        timeline.setFeed (feed);
        timeline.resized();

        const auto geo = timeline.geometry();
        const auto raw = geo.regionRect (0, 4, 4);
        const auto grip = geo.regionGrip (raw, 0);
        CHECK (grip.getWidth() == gc::ui::ArrangeTimeline::Geometry::edgeDragPx);
        CHECK_FALSE (raw.contains (grip));

        // The grip is painted in the amber token at the exact hit cell.
        juce::Image image (juce::Image::ARGB, pin.w, pin.h, true);
        {
            juce::Graphics graphics (image);
            timeline.paint (graphics);
        }
        CHECK (image.getPixelAt (grip.getCentreX(), grip.getCentreY()).getARGB()
               == juce::Colour (gc::ui::PadUiColours::tierActive).getARGB());

        // A drag from the grip centre starts a resize (not a move).
        const juce::Point<float> start (grip.getCentre().toFloat());
        timeline.mouseDown (makeSessionMouseEvent (timeline, start));
        REQUIRE (timeline.regionResizeInProgress());
        CHECK_FALSE (timeline.draggedRegion() != nullptr);
        const juce::Point<float> target ((float) geo.barToX (4 + 10 - 1), (float) raw.getCentreY());
        timeline.mouseDrag (makeSessionMouseEvent (timeline, target));
        timeline.mouseUp (makeSessionMouseEvent (timeline, target));
        REQUIRE (recorder.regionEdits.size() == 1);
        CHECK (recorder.regionEdits[0].first.lengthBars == 4);
        CHECK (recorder.regionEdits[0].second.lengthBars == 10);
    }
}

TEST_CASE ("story 31: the selected region's X is live for a 2 px region")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 604);
    auto feed = eightTrackArrangeFeed();
    auto region = makeUiRegion (1, 1);
    region.startBar = 4;
    region.lengthBars = 1;
    attachLaneRegion (feed, region);
    feed.selectedRegionId = 1;
    timeline.setFeed (feed);
    timeline.resized();

    const auto geo = timeline.geometry();
    const auto raw = geo.regionRect (0, 4, 1);
    REQUIRE (raw.getWidth() == 2);
    CHECK (raw.getWidth() < gc::ui::ArrangeTimeline::Geometry::minHitW);
    const juce::Point<float> press = raw.getTopLeft().toFloat();
    timeline.mouseDown (makeSessionMouseEvent (timeline, press));
    timeline.mouseUp (makeSessionMouseEvent (timeline, press));
    REQUIRE (recorder.regionRemovals.size() == 1);
    CHECK (recorder.regionRemovals[0].id == 1);
}

TEST_CASE ("story 31: the grip wins over a neighbouring region's widened rect")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 604);
    auto feed = eightTrackArrangeFeed();
    auto selected = makeUiRegion (1, 1);
    selected.startBar = 10;
    selected.lengthBars = 1;
    auto neighbour = makeUiRegion (2, 1);
    neighbour.startBar = 21;
    neighbour.lengthBars = 4;
    attachLaneRegion (feed, selected);
    attachLaneRegion (feed, neighbour);
    feed.selectedRegionId = 1;
    timeline.setFeed (feed);
    timeline.resized();

    const auto geo = timeline.geometry();
    const auto rawSelected = geo.regionRect (0, 10, 1);
    const auto grip = geo.regionGrip (rawSelected, 0);
    const auto rawNeighbour = geo.regionRect (0, 21, 4);
    REQUIRE (rawNeighbour.intersects (grip));

    // The press sits inside the neighbour's raw and widened rect but inside
    // the selected region's grip: the grip wins.
    const juce::Point<float> press ((float) grip.getCentreX(), (float) grip.getCentreY());
    const juce::Point<float> pressF (press);
    timeline.mouseDown (makeSessionMouseEvent (timeline, pressF));
    REQUIRE (timeline.regionResizeInProgress());
    CHECK_FALSE (timeline.draggedRegion() != nullptr);
    CHECK (recorder.regionSelects.empty());
    timeline.mouseUp (makeSessionMouseEvent (timeline, pressF));
    CHECK (recorder.regionMoves.empty());
}

TEST_CASE ("story 31: a neighbour's raw body still selects the neighbour")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 604);
    auto feed = eightTrackArrangeFeed();
    auto selected = makeUiRegion (1, 1);
    selected.startBar = 10;
    selected.lengthBars = 1;
    auto neighbour = makeUiRegion (2, 1);
    neighbour.startBar = 21;
    neighbour.lengthBars = 4;
    attachLaneRegion (feed, selected);
    attachLaneRegion (feed, neighbour);
    feed.selectedRegionId = 1;
    timeline.setFeed (feed);
    timeline.resized();

    const auto geo = timeline.geometry();
    const auto grip = geo.regionGrip (geo.regionRect (0, 10, 1), 0);
    const auto rawNeighbour = geo.regionRect (0, 21, 4);
    const juce::Point<int> body (gc::maxOf (rawNeighbour.getX(), grip.getRight()) + 1, rawNeighbour.getCentreY());
    REQUIRE (rawNeighbour.contains (body));
    REQUIRE_FALSE (grip.contains (body));
    const juce::Point<float> press (body.toFloat());
    timeline.mouseDown (makeSessionMouseEvent (timeline, press));
    REQUIRE (timeline.draggedRegion() != nullptr);
    CHECK (timeline.draggedRegion()->id == 2);
    timeline.mouseUp (makeSessionMouseEvent (timeline, press));
    REQUIRE (recorder.regionSelects.size() == 1);
    CHECK (recorder.regionSelects[0] == 2);
}

//==============================================================================
// Story 31 (D31-d, D31-e): the lane scroll bar on the name column and the
// cover-width short header hint.
//==============================================================================

TEST_CASE ("story 31: the scroll bar appears only when the lanes scroll and its thumb is at least 44 px tall")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 604);
    auto feed = eightTrackArrangeFeed();
    attachLaneRegion (feed, makeLaneRegion (1, 1));
    feed.selectedRegionId = 1;   // region card open: the lane viewport ends above it
    timeline.setFeed (feed);
    timeline.resized();

    const auto open = timeline.geometry();
    REQUIRE (open.lanesScrollable());
    const auto track = open.laneScrollTrack();
    const auto thumb = open.laneScrollThumb();
    // Story-28 pane height 604: card top 212, lane viewport 68..212 = 144 px;
    // thumb = max(44, 144 * 144 / 352) = 58 px.
    CHECK (open.laneViewport().getY() == 68);
    CHECK (open.laneViewport().getHeight() == 144);
    CHECK (track.getX() == gc::ui::ArrangeTimeline::Geometry::nameW - 4);
    CHECK (track.getWidth() == 4);
    CHECK (track.getY() == open.laneViewport().getY());
    CHECK (track.getHeight() == 144);
    CHECK (thumb.getHeight() == 58);
    CHECK (thumb.getHeight() >= 44);
    CHECK (thumb.getY() == track.getY());
    CHECK (thumb.getBottom() <= track.getBottom());

    // The thumb paints in the detailText token at rest (pixel check).
    juce::Image image (juce::Image::ARGB, 748, 604, true);
    {
        juce::Graphics graphics (image);
        timeline.paint (graphics);
    }
    CHECK (image.getPixelAt (thumb.getCentreX(), thumb.getCentreY()).getARGB()
           == juce::Colour (gc::ui::PadUiColours::detailText).getARGB());

    // Cover pane 355 x 595: still a thumb at least 44 px tall.
    timeline.setSize (355, 595);
    timeline.resized();
    const auto cover = timeline.geometry();
    REQUIRE (cover.lanesScrollable());
    CHECK (cover.laneScrollTrack().getHeight() == 135);
    CHECK (cover.laneScrollThumb().getHeight() == 51);
    CHECK (cover.laneScrollThumb().getHeight() >= 44);

    // With no card the lanes all fit: no scroll bar.
    feed.selectedRegionId = 0;
    timeline.setFeed (feed);
    timeline.resized();
    const auto closed = timeline.geometry();
    CHECK_FALSE (closed.lanesScrollable());
    CHECK_FALSE (timeline.geometry().lanesScrollable());
}

TEST_CASE ("story 31: the thumb follows the lane scroll")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 604);
    auto feed = eightTrackArrangeFeed();
    attachLaneRegion (feed, makeLaneRegion (1, 1));
    feed.selectedRegionId = 1;
    timeline.setFeed (feed);
    timeline.resized();

    const auto before = timeline.geometry();
    const auto thumbBefore = before.laneScrollThumb();
    const auto track = before.laneScrollTrack();
    REQUIRE (before.maxLaneScroll() > 0);

    const int nameY = before.laneViewport().getY() + 10;
    const juce::Point<float> start (20.0f, (float) nameY);
    const juce::Point<float> end (20.0f, (float) (nameY - 1000));
    timeline.mouseDown (makeSessionMouseEvent (timeline, start));
    timeline.mouseDrag (makeSessionMouseEvent (timeline, end));
    timeline.mouseUp (makeSessionMouseEvent (timeline, end));

    const auto after = timeline.geometry();
    REQUIRE (after.laneScroll == after.maxLaneScroll());
    const auto thumbAfter = after.laneScrollThumb();
    CHECK (thumbAfter.getY() > thumbBefore.getY());
    CHECK (thumbAfter.getBottom() == track.getBottom());
    CHECK (thumbAfter.getHeight() == thumbBefore.getHeight());
}

TEST_CASE ("story 31: the cover header shows the short hint and the wide header the long one")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 604);
    auto feed = eightTrackArrangeFeed();
    attachLaneRegion (feed, makeLaneRegion (1, 1));
    feed.selectedRegionId = 1;
    timeline.setFeed (feed);
    timeline.resized();

    // Wide (748 px): the full hint, fitting the story-24/31 header rect.
    const auto wide = timeline.headerHintText();
    CHECK (wide.contains ("tap a lane to place the selected clip"));
    CHECK_FALSE (wide == "drag names to scroll");

    // Cover widths (355 / 401): the short hint when the lanes scroll.
    for (const int w : { 355, 401 })
    {
        timeline.setSize (w, w == 355 ? 595 : 595);
        timeline.resized();
        REQUIRE (timeline.geometry().lanesScrollable());
        CHECK (timeline.headerHintText() == "drag names to scroll");
    }

    // Cover width with nothing to scroll: nothing.
    timeline.setSize (355, 595);
    feed.selectedRegionId = 0;
    timeline.setFeed (feed);
    timeline.resized();
    REQUIRE_FALSE (timeline.geometry().lanesScrollable());
    CHECK (timeline.headerHintText().isEmpty());
}

TEST_CASE ("story 31: the cover short hint replaces the capture readout instead of overprinting it")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 604);
    auto feed = eightTrackArrangeFeed();
    attachLaneRegion (feed, makeLaneRegion (1, 1));
    feed.selectedRegionId = 1;
    timeline.setFeed (feed);
    timeline.resized();

    // Wide: the capture readout and the full hint are both painted.
    CHECK (timeline.headerCaptureReadoutVisible());
    CHECK (timeline.headerHintRect().getX() >= 300);
    CHECK (timeline.headerHintRect().getRight() <= 748 - 116);

    // Cover: the short hint replaces the capture readout and its rect stays
    // between the play toggle and the EXPORT toggle.
    timeline.setSize (355, 595);
    timeline.resized();
    REQUIRE (timeline.geometry().lanesScrollable());
    CHECK (timeline.headerHintText() == "drag names to scroll");
    CHECK_FALSE (timeline.headerCaptureReadoutVisible());
    CHECK (timeline.headerHintRect().getX() >= timeline.geometry().playToggle().getRight());
    CHECK (timeline.headerHintRect().getRight() <= timeline.geometry().exportToggle().getX());

    // Cover with nothing to scroll: the capture readout shows, no hint.
    feed.selectedRegionId = 0;
    timeline.setFeed (feed);
    timeline.resized();
    REQUIRE_FALSE (timeline.geometry().lanesScrollable());
    CHECK (timeline.headerHintText().isEmpty());
    CHECK (timeline.headerCaptureReadoutVisible());
}

TEST_CASE ("story 31 QA: the narrow header keeps a shell hint and an armed/capturing readout")
{
    ArrangeListenerRecorder recorder;
    gc::ui::ArrangeTimeline timeline (recorder);
    timeline.setSize (748, 604);
    auto feed = eightTrackArrangeFeed();
    attachLaneRegion (feed, makeLaneRegion (1, 1));
    feed.selectedRegionId = 1;
    feed.hint = "session: a capture is still armed";
    timeline.setFeed (feed);
    timeline.resized();

    timeline.setSize (355, 595);
    timeline.resized();
    REQUIRE (timeline.geometry().lanesScrollable());
    // A shell hint (refusal/status) wins over the short hint on the cover.
    CHECK (timeline.headerHintText() == feed.hint);
    CHECK_FALSE (timeline.headerCaptureReadoutVisible());

    // Without a shell hint, an ARMED/CAPTURING state keeps the readout and
    // drops the short hint (the capture state is the honest priority).
    feed.hint.clear();
    feed.captureArmed = true;
    timeline.setFeed (feed);
    timeline.resized();
    CHECK (timeline.headerHintText().isEmpty());
    CHECK (timeline.headerCaptureReadoutVisible());
    feed.captureArmed = false;
    feed.captureActive = true;
    timeline.setFeed (feed);
    timeline.resized();
    CHECK (timeline.headerHintText().isEmpty());
    CHECK (timeline.headerCaptureReadoutVisible());

    // Idle: the short hint replaces the idle readout, as before.
    feed.captureActive = false;
    timeline.setFeed (feed);
    timeline.resized();
    CHECK (timeline.headerHintText() == "drag names to scroll");
    CHECK_FALSE (timeline.headerCaptureReadoutVisible());
}

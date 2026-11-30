#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/AssignPane.h"   // PadUiColours — the shared tokens (§2)

namespace gc::ui
{
//==============================================================================
// Story 14 (AD-1/UI-framework §3): the shared ArrangeTimeline — the Arrange
// tab's one pane (no shell fork; both shells host it). The numbered bar
// ruler, the 8 track lanes (track colour + name from the shells' tracks
// mirror), the clip spans coloured by track colour with the clip name, the
// playhead (telemetry — AD-4), the arrangement-play toggle and the capture
// state. No loop brace and no arrangement loop until the transport loops
// (D6); no audio regions (story 15) and no Export card (story 16) here.
//
// Gestures (D6): tap an empty lane position with a selected clip = place (the
// clip's lengthBars); drag a span = move; drag the right edge = resize; the
// selected span's remove zone = remove. Each gesture is exactly ONE undoable
// command (AD-10) with an unchanged gesture committing nothing (the shell
// filters the identity). The timeline fits ALL kMaxArrangementBars across the
// width — no horizontal scroll anywhere (§5; the vertical lane scroll on the
// cover is the pane's own).
//==============================================================================
class ArrangeTimeline final : public juce::Component
{
public:
    class Listener
    {
    public:
        virtual ~Listener() = default;

        // The ONE SetSpanCommand per gesture, before/after span records (the
        // shell builds the command; unchanged gestures commit nothing).
        virtual void arrangeSpanPlace (std::int64_t clipId, int startBar, int endBar) = 0;
        virtual void arrangeSpanMove (const gc::core::project::ArrangementSpan& before, int startBar, int endBar) = 0;
        virtual void arrangeSpanResize (const gc::core::project::ArrangementSpan& before, int endBar) = 0;
        virtual void arrangeSpanRemove (const gc::core::project::ArrangementSpan& span) = 0;
        // The arrangement-play toggle (an explicit target state, D5).
        virtual void arrangePlaySet (bool enabled) = 0;
    };

    // The one-home feed (message thread; guarded repaints).
    struct Feed
    {
        gc::core::engine::ArrangeFeed arrange {};
        // The lanes' order (the tracks mirror — ids + names).
        std::vector<std::int64_t> trackIds;
        juce::StringArray trackNames;
        // The clip list (the selected clip's lengthBars and the span names;
        // clipTracks runs parallel — the clip's trackId is the lane, D6).
        std::vector<std::int64_t> clipIds;
        juce::StringArray clipNames;
        std::vector<int> clipLengths;
        std::vector<std::int64_t> clipTracks;
        std::int64_t selectedClipId = 0;   // the last-touched session slot (UI-transient, AD-24)
        bool captureArmed = false;
        bool captureActive = false;
        juce::String hint;                 // the shell's refusal/hint line (empty = none)
    };

    explicit ArrangeTimeline (Listener& listenerIn)
        : listener (listenerIn)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
    }

    void setFeed (const Feed& newFeed)
    {
        const bool changed = ! (newFeed.arrange == feed.arrange)
                             || newFeed.trackIds != feed.trackIds || newFeed.trackNames != feed.trackNames
                             || newFeed.clipIds != feed.clipIds || newFeed.clipNames != feed.clipNames
                             || newFeed.clipLengths != feed.clipLengths || newFeed.clipTracks != feed.clipTracks
                             || newFeed.selectedClipId != feed.selectedClipId
                             || newFeed.captureArmed != feed.captureArmed
                             || newFeed.captureActive != feed.captureActive
                             || newFeed.hint != feed.hint;
        if (! changed)
            return;
        feed = newFeed;
        // The dragged span follows the doc mirror while the gesture is live
        // (the doc revision moves it; the drag's preview overrides).
        repaint();
    }

    //==========================================================================
    // Layout geometry, computed once per resize — shared with the headless
    // tests (the Mixer::Geometry pattern).
    //==========================================================================
    struct Geometry
    {
        static constexpr int headerH = 44;          // the play toggle row clears 44 dp
        static constexpr int rulerH = 24;           // the numbered bar ruler
        static constexpr int laneH = 44;            // a lane clears the touch target
        static constexpr int nameW = 76;            // the lane's name cell
        static constexpr int edgeDragPx = 8;        // the resize edge's hit width
        static constexpr int removeZonePx = 14;     // the selected span's remove zone

        int trackCount = 0;
        int width = 0;
        int height = 0;

        [[nodiscard]] juce::Rectangle<int> header() const { return { 0, 0, width, headerH }; }
        [[nodiscard]] juce::Rectangle<int> playToggle() const
        {
            return header().removeFromLeft (110).reduced (2, 4);
        }
        [[nodiscard]] juce::Rectangle<int> ruler() const
        {
            return { nameW, headerH, juce::jmax (1, width - nameW), rulerH };
        }
        // The visible lanes (vertical scroll is the pane host's; the geometry
        // lays out all 8 and the parent clips).
        [[nodiscard]] int laneCount() const { return trackCount; }
        [[nodiscard]] juce::Rectangle<int> lane (int index) const
        {
            return { 0, headerH + rulerH + index * laneH, width, laneH };
        }
        [[nodiscard]] juce::Rectangle<int> laneName (int index) const
        {
            return lane (index).removeFromLeft (nameW).reduced (2, 4);
        }
        [[nodiscard]] juce::Rectangle<int> laneBody (int index) const
        {
            return { nameW, headerH + rulerH + index * laneH,
                     juce::jmax (1, width - nameW), laneH };
        }
        // One bar's x span inside the lane body (all kMaxArrangementBars fit —
        // no horizontal scroll, §5).
        [[nodiscard]] int barWidth() const { return juce::jmax (1, (width - nameW) / gc::core::kMaxArrangementBars); }
        [[nodiscard]] int barToX (int bar) const { return nameW + bar * barWidth(); }
        [[nodiscard]] int xToBar (int x) const
        {
            return juce::jlimit (0, gc::core::kMaxArrangementBars - 1, (x - nameW) / barWidth());
        }
        [[nodiscard]] juce::Rectangle<int> spanRect (int trackIndex, int startBar, int endBar) const
        {
            return { barToX (startBar), lane (trackIndex).getY() + 2,
                     juce::jmax (1, (endBar - startBar) * barWidth()), laneH - 4 };
        }
    };

    [[nodiscard]] Geometry geometry() const
    {
        Geometry g;
        g.trackCount = (int) feed.trackIds.size();
        g.width = getWidth();
        g.height = getHeight();
        return g;
    }

    // The span the gestures currently target (the tests' readout; null = none).
    [[nodiscard]] const gc::core::project::ArrangementSpan* draggedSpan() const { return dragActive ? &dragSpan : nullptr; }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override { repaint(); }

    void mouseDown (const juce::MouseEvent& event) override
    {
        const auto position = event.position.toInt();
        const auto g = geometry();

        // The arrangement-play toggle (an explicit target state — the shell
        // derives the target from the FED state (the commanded overlay's one
        // home, AD-24)).
        if (g.playToggle().contains (position))
        {
            listener.arrangePlaySet (! feed.arrange.arrangementPlay);
            return;
        }

        const int laneIndex = laneAt (position);
        if (laneIndex < 0)
            return;

        // A hit test against the spans: the selected span's remove zone, the
        // resize edges, then the move bodies (later spans hit first).
        for (int i = feed.arrange.spanCount - 1; i >= 0; --i)
        {
            const auto span = toProjectSpan (feed.arrange.spans[(std::size_t) i]);
            const int spanTrack = trackIndexOfSpan (span.clipId);
            if (spanTrack != laneIndex)
                continue;
            auto rect = g.spanRect (spanTrack, span.startBar, span.endBar);
            if (span.clipId == feed.selectedClipId)
            {
                // The remove zone (the selected span's left-edge cross).
                if (rect.removeFromLeft (Geometry::removeZonePx).contains (position))
                {
                    listener.arrangeSpanRemove (span);
                    return;
                }
                // The resize edge (the right edge drag).
                if (rect.removeFromRight (Geometry::edgeDragPx).contains (position))
                {
                    dragActive = true;
                    dragSpan = span;
                    dragMode = DragMode::resize;
                    dragAnchorBar = position.x;
                    return;
                }
            }
            if (rect.contains (position))
            {
                dragActive = true;
                dragSpan = span;
                dragMode = DragMode::move;
                dragAnchorBar = g.xToBar (position.x) - span.startBar;
                return;
            }
        }

        // The empty-lane place gesture (D6): a tap needs a selected clip (the
        // last-touched session slot); none = the refusal names it (the shell
        // logs and the hint carries it).
        if (feed.selectedClipId == 0)
            return;
        const int startBar = g.xToBar (position.x);
        const int lengthBars = selectedClipLength();
        dragActive = true;
        dragSpan = gc::core::project::ArrangementSpan {};
        dragSpan.clipId = feed.selectedClipId;
        dragSpan.startBar = startBar;
        dragSpan.endBar = juce::jmin (gc::core::kMaxArrangementBars, startBar + lengthBars);
        dragMode = DragMode::place;
        dragAnchorBar = 0;
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (! dragActive)
            return;
        const auto g = geometry();
        if (dragMode == DragMode::move)
        {
            const int newStart = juce::jlimit (0, gc::core::kMaxArrangementBars - 1, g.xToBar (event.position.toInt().x) - dragAnchorBar);
            const int spanLength = dragSpan.endBar - dragSpan.startBar;
            dragPreviewStart = newStart;
            dragPreviewEnd = juce::jmin (gc::core::kMaxArrangementBars, newStart + spanLength);
        }
        else if (dragMode == DragMode::resize)
        {
            const int newEnd = juce::jlimit (dragSpan.startBar + 1, gc::core::kMaxArrangementBars, g.xToBar (event.position.toInt().x) + 1);
            dragPreviewEnd = newEnd;
        }
        else if (dragMode == DragMode::place)
        {
            // The place's span follows the tap position (the end is the
            // selected clip's length).
            const int startBar = g.xToBar (event.position.toInt().x);
            const int lengthBars = juce::jmax (1, dragSpan.endBar - dragSpan.startBar);
            dragPreviewStart = startBar;
            dragPreviewEnd = juce::jmin (gc::core::kMaxArrangementBars, startBar + lengthBars);
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        if (! dragActive)
            return;
        const auto g = geometry();
        const bool dragged = event.getDistanceFromDragStart() > 2;
        dragActive = false;

        if (dragMode == DragMode::place)
        {
            const bool previewActive = dragPreviewStart > 0 || dragPreviewEnd > 0;
            const int startBar = previewActive ? dragPreviewStart : dragSpan.startBar;
            const int endBar = previewActive ? dragPreviewEnd : dragSpan.endBar;
            dragPreviewStart = 0;
            dragPreviewEnd = 0;
            dragMode = DragMode::none;
            // A tap (not a drag) still places at the tap position (D6).
            const int finalStart = dragged ? startBar : g.xToBar (event.position.toInt().x);
            const int lengthBars = juce::jmax (1, endBar - startBar);
            listener.arrangeSpanPlace (dragSpan.clipId, finalStart,
                                       juce::jmin (gc::core::kMaxArrangementBars, finalStart + lengthBars));
            repaint();
            return;
        }

        if (dragMode == DragMode::move)
        {
            const bool previewActive = dragPreviewStart > 0 || dragPreviewEnd > 0;
            const int newStart = previewActive ? dragPreviewStart : dragSpan.startBar;
            const int newEnd = previewActive ? dragPreviewEnd : dragSpan.endBar;
            dragPreviewStart = 0;
            dragPreviewEnd = 0;
            dragMode = DragMode::none;
            // An unchanged move commits nothing (the shell filters the
            // identity).
            if (newStart == dragSpan.startBar && newEnd == dragSpan.endBar)
            {
                repaint();
                return;
            }
            listener.arrangeSpanMove (dragSpan, newStart, newEnd);
            repaint();
            return;
        }

        if (dragMode == DragMode::resize)
        {
            const int newEnd = dragPreviewEnd > 0 ? dragPreviewEnd : dragSpan.endBar;
            dragPreviewStart = 0;
            dragPreviewEnd = 0;
            dragMode = DragMode::none;
            if (newEnd == dragSpan.endBar)
            {
                repaint();
                return;
            }
            listener.arrangeSpanResize (dragSpan, newEnd);
            repaint();
            return;
        }
        dragMode = DragMode::none;
    }

private:
    enum class DragMode { none, place, move, resize };

    // The feed's span row → the project shape (the listeners' surface).
    [[nodiscard]] static gc::core::project::ArrangementSpan toProjectSpan (const gc::core::engine::ArrangeSpanRow& row)
    {
        gc::core::project::ArrangementSpan span;
        span.clipId = row.clipId;
        span.startBar = row.startBar;
        span.endBar = row.endBar;
        return span;
    }

    [[nodiscard]] int laneAt (juce::Point<int> position) const
    {
        const auto g = geometry();
        for (int i = 0; i < g.laneCount(); ++i)
            if (g.lane (i).contains (position))
                return i;
        return -1;
    }

    [[nodiscard]] int trackIndexOfSpan (std::int64_t clipId) const
    {
        for (std::size_t i = 0; i < feed.clipIds.size(); ++i)
            if (feed.clipIds[i] == clipId)
            {
                for (std::size_t t = 0; t < feed.trackIds.size(); ++t)
                    if (feed.trackIds[t] == feed.clipTracks[i])
                        return (int) t;
                break;
            }
        return -1;
    }

    [[nodiscard]] int selectedClipLength() const
    {
        for (std::size_t i = 0; i < feed.clipIds.size(); ++i)
            if (feed.clipIds[i] == feed.selectedClipId)
                return juce::jmax (1, (int) feed.clipLengths[i]);
        return 1;
    }

    [[nodiscard]] juce::String clipName (std::int64_t clipId) const
    {
        for (std::size_t i = 0; i < feed.clipIds.size(); ++i)
            if (feed.clipIds[i] == clipId)
                return feed.clipNames[(int) i];
        return {};
    }

    Listener& listener;
    Feed feed {};
    bool dragActive = false;
    DragMode dragMode = DragMode::none;
    gc::core::project::ArrangementSpan dragSpan {};
    int dragAnchorBar = 0;
    int dragPreviewStart = 0;
    int dragPreviewEnd = 0;

    [[nodiscard]] std::int64_t dragLaneTrackId() const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ArrangeTimeline)
};
} // namespace gc::ui

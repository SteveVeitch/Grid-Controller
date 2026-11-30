#include "ui/ArrangeTimeline.h"

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
// Painting: the header (the arrangement-play toggle + the capture state), the
// numbered bar ruler, the 8 track lanes (track colour + name) with the clip
// spans (coloured by track colour, the clip name inside), the drag previews
// and the playhead (telemetry — AD-4). Mono numbers; tokens only; no loop
// brace (D6).
//==============================================================================
void ArrangeTimeline::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));

    const auto geo = geometry();

    // ---- the header ----
    {
        const auto toggle = geo.playToggle();
        g.setColour (juce::Colour (feed.arrange.arrangementPlay ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (toggle);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (feed.arrange.arrangementPlay ? "PLAY-ON" : "PLAY-OFF", toggle, juce::Justification::centred);

        auto readout = geo.header().removeFromLeft (280).removeFromRight (160);
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
        juce::String capture = feed.captureActive ? "CAPTURING"
                                                   : feed.captureArmed ? "ARMED" : "CAP idle";
        g.setColour (juce::Colour (feed.captureActive ? Pad::rtTeal : Pad::detailText));
        g.drawText (capture, readout, juce::Justification::centredLeft);

        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (12.0f);
        g.drawText (feed.hint.isNotEmpty() ? feed.hint
                                           : juce::String ("tap a lane to place the selected clip · drag to move · drag the edge to resize · X removes"),
                    geo.header().withTrimmedLeft (300).reduced (4, 0),
                    juce::Justification::centredRight);
    }

    // ---- the ruler (numbered bars — every 16) ----
    {
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (geo.ruler());
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::plain)));
        g.setColour (juce::Colour (Pad::detailText));
        for (int bar = 0; bar < gc::core::kMaxArrangementBars; bar += 16)
        {
            const int x = geo.barToX (bar);
            const juce::Rectangle<int> label (x, geo.ruler().getY(), juce::jmax (16, geo.barWidth() * 16), geo.rulerH);
            g.drawText (juce::String (bar), label, juce::Justification::centredLeft);
        }
    }

    // ---- the lanes ----
    for (int t = 0; t < geo.laneCount(); ++t)
    {
        const juce::uint32 trackColour = Pad::trackColours[(std::size_t) (t % 8)];
        auto nameCell = geo.laneName (t);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (nameCell);
        g.setColour (juce::Colour (trackColour));
        g.fillRect (nameCell.removeFromLeft (4));
        g.setColour (juce::Colour (Pad::text));
        g.setFont (12.0f);
        g.drawText (feed.trackNames[t], nameCell.reduced (4, 0), juce::Justification::centredLeft);

        auto body = geo.laneBody (t);
        g.setColour (juce::Colour (t % 2 == 0 ? Pad::background : Pad::rowStripe));
        g.fillRect (body);

        // The spans (coloured by track colour, the clip name inside). The
        // drag's live shape overrides the fed position with the SAME
        // preview-active disjunction the commit reads (a drag to bar 0 paints
        // the dragged position, never the stale one).
        const bool previewActive = dragPreviewStart > 0 || dragPreviewEnd > 0;
        for (int i = 0; i < feed.arrange.spanCount; ++i)
        {
            const auto span = toProjectSpan (feed.arrange.spans[(std::size_t) i]);
            if (trackIndexOfSpan (span.clipId) != t)
                continue;
            const bool isDragged = dragActive && dragSpan == span;
            const int startBar = isDragged && dragMode != DragMode::resize && previewActive
                                     ? dragPreviewStart : span.startBar;
            const int endBar = isDragged && previewActive ? dragPreviewEnd : span.endBar;
            auto rect = geo.spanRect (t, startBar, endBar);
            g.setColour (juce::Colour (trackColour).withAlpha (0.8f));
            g.fillRect (rect);
            g.setColour (juce::Colour (trackColour));
            g.drawRect (rect, 1);
            g.setColour (juce::Colour (0xff101418));
            g.setFont (11.0f);
            g.drawText (clipName (span.clipId), rect.reduced (3, 0), juce::Justification::centred, 1);

            // The selected span's remove zone + resize edge affordances.
            if (span.clipId == feed.selectedClipId && ! isDragged)
            {
                auto zone = rect.removeFromLeft (Geometry::removeZonePx);
                g.setColour (juce::Colour (Pad::dangerRefusal));
                g.drawText ("X", zone, juce::Justification::centred);
                auto edge = rect.removeFromRight (Geometry::edgeDragPx);
                g.setColour (juce::Colour (Pad::tierActive));
                g.fillRect (edge);
            }
        }

        // The place/move preview (the gesture's live shape).
        if (dragActive && feed.trackIds[(std::size_t) t] == dragLaneTrackId())
        {
            const int startBar = previewActive ? dragPreviewStart : dragSpan.startBar;
            const int endBar = previewActive ? dragPreviewEnd : dragSpan.endBar;
            auto rect = geo.spanRect (t, startBar, endBar);
            g.setColour (juce::Colour (trackColour).withAlpha (0.35f));
            g.fillRect (rect);
            g.setColour (juce::Colour (Pad::tierActive));
            g.drawRect (rect, 1);
        }
    }

    // ---- the playhead (telemetry; never a competing clock — AD-4) ----
    {
        const int x = geo.barToX ((int) feed.arrange.playheadBar);
        const float bottom = (float) (geo.headerH + geo.rulerH + juce::jmax (geo.laneCount(), 0) * geo.laneH);
        g.setColour (juce::Colour (Pad::rtTeal));
        g.drawLine ((float) x, (float) geo.ruler().getY(), (float) x, bottom, 2.0f);
    }
}

std::int64_t ArrangeTimeline::dragLaneTrackId() const
{
    for (std::size_t i = 0; i < feed.clipIds.size(); ++i)
        if (feed.clipIds[i] == dragSpan.clipId)
            return feed.clipTracks[i];
    return 0;
}
} // namespace gc::ui

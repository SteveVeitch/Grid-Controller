#include "ui/ArrangeTimeline.h"
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
// Painting: the header (the arrangement-play toggle + the capture state), the
// numbered bar ruler, the 8 track lanes (track colour + name + the
// stream-state chip, D12) with the clip spans (coloured by track colour, the
// clip name inside) and the audio REGIONS (track-coloured blocks with the
// name and the bounded peak waveform, D7), the drag previews and the playhead
// (telemetry - AD-4). Mono numbers; tokens only; no loop brace (D6).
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
        g.drawText (toolkitText (feed.arrange.arrangementPlay ? "PLAY-ON" : "PLAY-OFF"), toggle, juce::Justification::centred);

        auto readout = geo.header().removeFromLeft (280).removeFromRight (160);
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
        gc::String capture = feed.captureActive ? "CAPTURING"
                                                    : feed.captureArmed ? "ARMED" : "CAP idle";
        // Story 31 follow-up (cover hands-check): at narrow widths the short
        // hint and the capture readout share the same header band and would
        // overprint - the hint replaces the readout while the lanes scroll.
        if (headerCaptureReadoutVisible())
        {
            g.setColour (juce::Colour (feed.captureActive ? Pad::rtTeal : Pad::detailText));
            g.drawText (toolkitText (capture), readout, juce::Justification::centredLeft);
        }

        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (12.0f);
        {
            const auto hintText = headerHintText();
            if (hintText.isNotEmpty())
            {
                const auto hintRect = headerHintRect();
                g.drawFittedText (toolkitText (hintText), hintRect, juce::Justification::centredRight, 1, 0.5f);
            }
        }

        // Story 16: the Export card's toggle (a card inside Arrange - never a
        // tab; §1).
        const auto exportButton = geo.exportToggle();
        g.setColour (juce::Colour (exportOpen_ ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (exportButton);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText ("EXPORT"), exportButton, juce::Justification::centred);
    }

    // ---- the ruler (numbered bars - every 16) ----
    {
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (geo.ruler());
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::plain)));
        g.setColour (juce::Colour (Pad::detailText));
        for (int bar = 0; bar < gc::core::kMaxArrangementBars; bar += 16)
        {
            const int x = geo.barToX (bar);
            const juce::Rectangle<int> label (x, geo.ruler().getY(), gc::maxOf (16, geo.barWidth() * 16), geo.rulerH);
            g.drawText (toolkitText (gc::String (bar)), label, juce::Justification::centredLeft);
        }
    }

    // ---- the lanes (story 24: clipped to the viewport above an open card) ----
    g.saveState();
    g.reduceClipRegion (geo.laneViewport());
    for (int t = 0; t < geo.laneCount(); ++t)
    {
        const std::uint32_t trackColour = Pad::trackColours[(std::size_t) (t % 8)];
        auto nameCell = geo.laneName (t);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (nameCell);
        g.setColour (juce::Colour (trackColour));
        g.fillRect (nameCell.removeFromLeft (4));
        g.setColour (juce::Colour (Pad::text));
        g.setFont (12.0f);
        g.drawText (toolkitText (feed.trackNames[t]), nameCell.reduced (4, 0), juce::Justification::centredLeft);

        // The stream-state chip (D12): idle/preparing/ready/missing - teal is
        // RESERVED for RT playing telemetry (§2), so the chip reads
        // detailText (idle/ready), the amber (preparing) and the refusal
        // colour (missing) only.
        {
            auto chip = geo.laneStreamChip (t);
            const int state = t < (int) feed.trackStreamStates.size() ? feed.trackStreamStates[(std::size_t) t] : 0;
            const char* text = state == (int) gc::core::engine::StreamState::ready ? "RDY"
                                   : state == (int) gc::core::engine::StreamState::preparing ? "PRE"
                                   : state == (int) gc::core::engine::StreamState::missing ? "MISS"
                                   : "IDLE";
            g.setColour (juce::Colour (state == (int) gc::core::engine::StreamState::missing ? Pad::dangerRefusal
                                           : state == (int) gc::core::engine::StreamState::preparing ? Pad::tierActive
                                           : Pad::detailText));
            g.fillRect (chip);
            g.setColour (juce::Colour (Pad::background));
            g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 9.0f, juce::Font::plain)));
            g.drawText (toolkitText (text), chip, juce::Justification::centred);

            // 2026-12-10 (CAP-11 honesty / hands-check W91): the counted
            // underruns are TELEMETRY the lane must show - a dropout is never
            // silent. The engine counts one per contiguous starvation span;
            // the count sits beside the state chip in the refusal colour.
            const auto drops = t < (int) feed.trackUnderruns.size() ? feed.trackUnderruns[(std::size_t) t] : 0;
            if (drops > 0)
            {
                g.setColour (juce::Colour (Pad::dangerRefusal));
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 9.0f, juce::Font::plain)));
                g.drawText (toolkitText (laneDropText (t)),
                            chip.translated (-(chip.getWidth() + 4), 0).withWidth (chip.getWidth() + 2),
                            juce::Justification::centredRight);
            }
        }

        auto body = geo.laneBody (t);
        g.setColour (juce::Colour (t % 2 == 0 ? Pad::background : Pad::rowStripe));
        g.fillRect (body);

        // The audio REGIONS (track-coloured blocks with the name + the
        // bounded peak waveform; the drag's live shape overrides the fed
        // position - the same preview-active disjunction the commit reads).
        for (std::size_t i = 0; i < feed.regionRecords.size(); ++i)
        {
            const auto& region = feed.regionRecords[i];
            if (trackIndexOfRegion (region) != t)
                continue;
            const bool isDragged = regionDragActive && dragRegion.id == region.id;
            const int startBar = isDragged ? dragRegionPreviewBar : region.startBar;
            // 2026-12-10: the right-edge resize previews its new span live.
            const int lengthBars = (regionResizeActive && dragRegion.id == region.id)
                                       ? dragRegionLengthPreview
                                       : region.lengthBars;
            auto rect = geo.regionRect (t, startBar, lengthBars);
            const auto blockRect = rect;
            g.setColour (juce::Colour (trackColour).withAlpha (0.55f));
            g.fillRect (rect);
            g.setColour (juce::Colour (trackColour));
            g.drawRect (rect, 1);
            // The bounded 64-bucket waveform (the shells' cache; no decode).
            if (i < feed.regionPeaks.size())
            {
                g.setColour (juce::Colour (Pad::background).withAlpha (0.8f));
                const int midY = rect.getCentreY();
                const int bucketW = gc::maxOf (1, rect.getWidth() / 64);
                for (int bucket = 0; bucket < 64; ++bucket)
                {
                    const float peak = feed.regionPeaks[i][(std::size_t) bucket];
                    if (peak <= 0.0f)
                        continue;
                    const int h = (int) ((double) (rect.getHeight() / 2 - 2) * (double) gc::clamp (0.0f, 1.0f, peak));
                    g.fillRect (rect.getX() + bucket * bucketW, midY - h, bucketW, h * 2);
                }
            }
            g.setColour (juce::Colour (Pad::background));
            g.setFont (11.0f);
            g.drawText (toolkitText (region.name), rect.reduced (3, 0), juce::Justification::centred, 1);

            // The selected region's remove zone + resize grip affordances
            // (story 31 D31-a: the grip is painted where it is hit - the
            // right edgeDragPx of the widened hit rect - joined to the block
            // by a 1 px line when it sits outside the raw block).
            if (region.id == feed.selectedRegionId && ! isDragged)
            {
                auto zone = rect.removeFromLeft (Geometry::removeZonePx);
                g.setColour (juce::Colour (Pad::dangerRefusal));
                g.drawText (toolkitText ("X"), zone, juce::Justification::centred);
                const auto grip = geo.regionGrip (blockRect, t);
                g.setColour (juce::Colour (Pad::tierActive));
                g.fillRect (grip);
                const bool gripRight = grip.getX() >= blockRect.getRight();
                const bool gripLeft = grip.getRight() <= blockRect.getX();
                if (gripRight || gripLeft)
                {
                    // Strictly outside only: a partly overlapping grip is not
                    // joined by a stray 1 px mark inside the block.
                    const int lineY = blockRect.getCentreY();
                    const int x1 = gripRight ? blockRect.getRight() : grip.getRight();
                    const int x2 = gripRight ? grip.getX() : blockRect.getX();
                    g.fillRect (x1, lineY, gc::maxOf (1, x2 - x1), 1);
                }
            }
        }

        // The clip spans (coloured by track colour, the clip name inside).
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
            // Story 17: the span card's selection is visible (a widened hit
            // rect must not make the target ambiguous).
            if (span.clipId == selectedSpanClipId_ && span.startBar == selectedSpanStart_)
            {
                g.setColour (juce::Colour (Pad::tierActive));
                g.drawRect (rect, 2);
            }
            g.setColour (juce::Colour (Pad::background));
            g.setFont (11.0f);
            g.drawText (toolkitText (clipName (span.clipId)), rect.reduced (3, 0), juce::Justification::centred, 1);

            // The selected span's remove zone + resize edge affordances.
            if (span.clipId == feed.selectedClipId && ! isDragged)
            {
                auto zone = rect.removeFromLeft (Geometry::removeZonePx);
                g.setColour (juce::Colour (Pad::dangerRefusal));
                g.drawText (toolkitText ("X"), zone, juce::Justification::centred);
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
    g.restoreState();

    // ---- story 31 (D31-d): the lane scroll bar (name column's right edge) ----
    if (geo.lanesScrollable())
    {
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (geo.laneScrollTrack());
        g.setColour (juce::Colour (laneScrollDrag_ ? Pad::tierActive : Pad::detailText));
        g.fillRect (geo.laneScrollThumb());
    }

    // ---- the playhead (telemetry; never a competing clock - AD-4) ----
    {
        const int x = geo.barToX ((int) feed.arrange.playheadBar);
        const float bottom = (float) geo.laneViewport().getBottom();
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

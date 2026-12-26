#include "ui/SessionGrid.h"
#include "base/String.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
// Painting: the header (the capture chip - amber armed / teal capturing, the
// capture state readout and the gesture hint), the 8 track rows (the track
// colour + name cell, the 6 slots with their clip names, the playing/queued
// outlines and the follow chips) and the clip editor card while open. Mono
// numbers; tokens only (the §2 palette; teal stays the capture-telemetry
// precedent).
//==============================================================================
void SessionGrid::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));

    const auto g2 = geometry();

    // ---- the header ----
    {
        const auto chip = g2.captureChip();
        const std::uint32_t fill = feed.session.captureActive ? Pad::rtTeal
                                  : feed.session.captureArmed ? Pad::tierActive
                                                              : Pad::buttonIdle;
        g.setColour (juce::Colour (fill));
        g.fillRect (chip);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText ("CAPTURE"), chip, juce::Justification::centred);

        // The capture state readout (mono - the honesty rules).
        auto readout = g2.header().removeFromLeft (260).removeFromRight (150);
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 12.0f, juce::Font::plain)));
        gc::String state = "idle";
        if (feed.session.captureActive)
            state = "capturing";
        else if (feed.session.captureArmed)
            state = "armed";
        if (feed.session.droppedSpanEvents > 0)
            state += gc::String::formatted (" (%d dropped)", feed.session.droppedSpanEvents);
        g.setColour (juce::Colour (Pad::detailText));
        g.drawText (toolkitText (state), readout, juce::Justification::centredLeft);

        // The gesture hint (D2's honest no-op: an empty slot tap does nothing
        // - the hint names why).
        g.setFont (12.0f);
        g.drawText (toolkitText (feed.hint.isNotEmpty() ? feed.hint
                                           : gc::String ("tap a slot: launch/stop/cancel | hold empty: capture | hold filled: edit")),
                    g2.header().withTrimmedLeft (280).reduced (4, 0),
                    juce::Justification::centredRight);
    }

    // ---- the track rows ----
    for (int t = 0; t < g2.trackCount; ++t)
    {
        const auto& row = feed.session.tracks[(std::size_t) t];
        const std::uint32_t trackColour = Pad::trackColours[(std::size_t) (t % 8)];

        // The name cell (the track colour's edge + the name).
        auto nameCell = g2.nameCell (t);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (nameCell);
        g.setColour (juce::Colour (trackColour));
        g.fillRect (nameCell.removeFromLeft (4));
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText (gc::String::fromUTF8 (row.name)), nameCell.reduced (4, 0), juce::Justification::centredLeft);

        // The slots.
        for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
        {
            const auto& cell = row.slots[(std::size_t) s];
            auto cellBounds = g2.slotCell (t, s);
            const bool empty = cell.clipId == 0;
            const std::int8_t state = cell.state;
            const bool selected = cell.clipId != 0 && cell.clipId == feed.selectedClipId;

            g.setColour (juce::Colour (empty ? Pad::padUnassigned : Pad::rowStripe));
            g.fillRect (cellBounds);

            // The outline (the state's owner is the feed - AD-24): playing =
            // the track colour's solid 2 px edge; queued = the amber DASHED
            // edge (D11). The dash is the only cue that survives on track 1,
            // whose colour IS the amber (S2, hands-check 2026-12-05).
            if (state == 2)
            {
                g.setColour (juce::Colour (trackColour));
                g.drawRect (cellBounds, 2);
            }
            else if (state == 1)
            {
                g.setColour (juce::Colour (Pad::tierActive));
                const float dashes[] = { 5.0f, 3.0f };
                const auto r = cellBounds.toFloat().reduced (1.0f);
                g.drawDashedLine (gc::LineSeg<float> (r.getTopLeft(), r.getTopRight()), dashes, 2, 2.0f);
                g.drawDashedLine (gc::LineSeg<float> (r.getTopRight(), r.getBottomRight()), dashes, 2, 2.0f);
                g.drawDashedLine (gc::LineSeg<float> (r.getBottomRight(), r.getBottomLeft()), dashes, 2, 2.0f);
                g.drawDashedLine (gc::LineSeg<float> (r.getBottomLeft(), r.getTopLeft()), dashes, 2, 2.0f);
            }
            else if (selected)
            {
                g.setColour (juce::Colour (Pad::padSelected));
                g.drawRect (cellBounds, 1);
            }
            else if (! empty)
            {
                g.setColour (juce::Colour (trackColour).withAlpha (0.5f));
                g.drawRect (cellBounds, 1);
            }

            if (! empty)
            {
                g.setColour (juce::Colour (Pad::text));
                g.setFont (12.0f);
                auto textArea = cellBounds.reduced (3, 2);
                g.drawText (toolkitText (gc::String::fromUTF8 (cell.name)), textArea.removeFromTop (16),
                            juce::Justification::centred, 1);
                // The follow chip + the mono length (the §5 mono-numbers rule).
                g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 10.0f, juce::Font::plain)));
                g.setColour (juce::Colour (Pad::detailText));
                gc::String bottom = gc::String (cell.lengthBars) + "b";
                if (cell.follow == gc::core::kClipFollowNextInTrack)
                    bottom += gc::String (" ->") + (cell.followTargetId != 0 ? "N" : "X");
                g.drawText (toolkitText (bottom), textArea.removeFromBottom (14), juce::Justification::centred);
            }
        }
    }

    // ---- the clip editor card (a filled slot's hold) ----
    if (editorOpen)
    {
        auto card = editorCardBounds();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (card);
        g.setColour (juce::Colour (Pad::tierActive));
        g.drawRect (card, 1);

        auto title = card.removeFromTop (44).removeFromLeft (120).reduced (6, 8);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (toolkitText ("CLIP EDIT"), title, juce::Justification::centredLeft);

        // The close cell (S1: the paint inset; the hit cell is the full
        // 44 x 44 target and the name field no longer covers it).
        auto closeCell = editorClosePaintCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (closeCell);
        g.setColour (juce::Colour (Pad::detailText));
        g.drawRect (closeCell.reduced (2), 1);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText ("X"), closeCell, juce::Justification::centred);

        // The length band (a drag cell; the preview while dragging - mono).
        auto lengthCell = editorLengthCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (lengthCell);
        g.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
        g.setColour (juce::Colour (Pad::text));
        const int lengthValue = lengthPreview > 0 ? lengthPreview : editorLengthBars;
        g.drawText (toolkitText (gc::String::formatted ("LEN %db", lengthValue)), lengthCell, juce::Justification::centred);

        // The follow chip (tap cycles none/nextInTrack - D12's locked set).
        auto followCell = editorFollowCell();
        g.setColour (juce::Colour (editorFollow == gc::core::kClipFollowNextInTrack ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (followCell);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText (editorFollow == gc::core::kClipFollowNextInTrack ? "FOLLOW ->NEXT" : "FOLLOW none"),
                    followCell, juce::Justification::centred);

        // LOAD-TO-LIVE (the re-capture round-trip's load leg, D10).
        auto loadCell = editorLoadCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (loadCell);
        g.setColour (juce::Colour (Pad::tierActive));
        g.drawText (toolkitText ("LOAD->LIVE"), loadCell, juce::Justification::centred);

        // Remove (cascades the arrangement spans in the SAME command).
        auto removeCell = editorRemoveCell();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (removeCell);
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.drawText (toolkitText ("REMOVE"), removeCell, juce::Justification::centred);
    }
}
} // namespace gc::ui

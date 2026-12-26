#include "ui/SessionGrid.h"
#include "base/String.h"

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
void SessionGrid::paint (gc::Graphics& g)
{
    g.fillAll (gc::Colour (Pad::background));

    const auto g2 = geometry();

    // ---- the header ----
    {
        const auto chip = g2.captureChip();
        const std::uint32_t fill = feed.session.captureActive ? Pad::rtTeal
                                  : feed.session.captureArmed ? Pad::tierActive
                                                              : Pad::buttonIdle;
        g.setColour (gc::Colour (fill));
        g.fillRect (chip);
        g.setColour (gc::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (gc::String ("CAPTURE"), chip, gc::Justification::centred, true);

        // The capture state readout (mono - the honesty rules).
        auto readout = g2.header().removeFromLeft (260).removeFromRight (150);
        g.setFont (gc::Font (gc::Font (gc::Font::getDefaultMonospacedFontName(), 12.0f, gc::Font::plain)));
        gc::String state = "idle";
        if (feed.session.captureActive)
            state = "capturing";
        else if (feed.session.captureArmed)
            state = "armed";
        if (feed.session.droppedSpanEvents > 0)
            state += gc::String::formatted (" (%d dropped)", feed.session.droppedSpanEvents);
        g.setColour (gc::Colour (Pad::detailText));
        g.drawText (gc::String (state), readout, gc::Justification::centredLeft, true);

        // The gesture hint (D2's honest no-op: an empty slot tap does nothing
        // - the hint names why).
        g.setFont (12.0f);
        g.drawText (gc::String (feed.hint.isNotEmpty() ? feed.hint
                                           : gc::String ("tap a slot: launch/stop/cancel | hold empty: capture | hold filled: edit")),
                    g2.header().withTrimmedLeft (280).reduced (4, 0),
                    gc::Justification::centredRight, true);
    }

    // ---- the track rows ----
    for (int t = 0; t < g2.trackCount; ++t)
    {
        const auto& row = feed.session.tracks[(std::size_t) t];
        const std::uint32_t trackColour = Pad::trackColours[(std::size_t) (t % 8)];

        // The name cell (the track colour's edge + the name).
        auto nameCell = g2.nameCell (t);
        g.setColour (gc::Colour (Pad::rowStripe));
        g.fillRect (nameCell);
        g.setColour (gc::Colour (trackColour));
        g.fillRect (nameCell.removeFromLeft (4));
        g.setColour (gc::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (gc::String (gc::String::fromUTF8 (row.name)), nameCell.reduced (4, 0), gc::Justification::centredLeft, true);

        // The slots.
        for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
        {
            const auto& cell = row.slots[(std::size_t) s];
            auto cellBounds = g2.slotCell (t, s);
            const bool empty = cell.clipId == 0;
            const std::int8_t state = cell.state;
            const bool selected = cell.clipId != 0 && cell.clipId == feed.selectedClipId;

            g.setColour (gc::Colour (empty ? Pad::padUnassigned : Pad::rowStripe));
            g.fillRect (cellBounds);

            // The outline (the state's owner is the feed - AD-24): playing =
            // the track colour's solid 2 px edge; queued = the amber DASHED
            // edge (D11). The dash is the only cue that survives on track 1,
            // whose colour IS the amber (S2, hands-check 2026-12-05).
            if (state == 2)
            {
                g.setColour (gc::Colour (trackColour));
                g.drawRect (cellBounds, 2);
            }
            else if (state == 1)
            {
                g.setColour (gc::Colour (Pad::tierActive));
                const float dashes[] = { 5.0f, 3.0f };
                const auto r = cellBounds.toFloat().reduced (1.0f);
                g.drawDashedLine (gc::LineSeg<float> (r.getTopLeft(), r.getTopRight()), dashes, 2, 2.0f);
                g.drawDashedLine (gc::LineSeg<float> (r.getTopRight(), r.getBottomRight()), dashes, 2, 2.0f);
                g.drawDashedLine (gc::LineSeg<float> (r.getBottomRight(), r.getBottomLeft()), dashes, 2, 2.0f);
                g.drawDashedLine (gc::LineSeg<float> (r.getBottomLeft(), r.getTopLeft()), dashes, 2, 2.0f);
            }
            else if (selected)
            {
                g.setColour (gc::Colour (Pad::padSelected));
                g.drawRect (cellBounds, 1);
            }
            else if (! empty)
            {
                g.setColour (gc::Colour (trackColour).withAlpha (0.5f));
                g.drawRect (cellBounds, 1);
            }

            if (! empty)
            {
                g.setColour (gc::Colour (Pad::text));
                g.setFont (12.0f);
                auto textArea = cellBounds.reduced (3, 2);
                g.drawText (gc::String (gc::String::fromUTF8 (cell.name)), textArea.removeFromTop (16),
                            gc::Justification::centred, 1);
                // The follow chip + the mono length (the §5 mono-numbers rule).
                g.setFont (gc::Font (gc::Font (gc::Font::getDefaultMonospacedFontName(), 10.0f, gc::Font::plain)));
                g.setColour (gc::Colour (Pad::detailText));
                gc::String bottom = gc::String (cell.lengthBars) + "b";
                if (cell.follow == gc::core::kClipFollowNextInTrack)
                    bottom += gc::String (" ->") + (cell.followTargetId != 0 ? "N" : "X");
                g.drawText (gc::String (bottom), textArea.removeFromBottom (14), gc::Justification::centred, true);
            }
        }
    }

    // ---- the clip editor card (a filled slot's hold) ----
    if (editorOpen)
    {
        auto card = editorCardBounds();
        g.setColour (gc::Colour (Pad::paneBackground));
        g.fillRect (card);
        g.setColour (gc::Colour (Pad::tierActive));
        g.drawRect (card, 1);

        auto title = card.removeFromTop (44).removeFromLeft (120).reduced (6, 8);
        g.setColour (gc::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (gc::String ("CLIP EDIT"), title, gc::Justification::centredLeft, true);

        // The close cell (S1: the paint inset; the hit cell is the full
        // 44 x 44 target and the name field no longer covers it).
        auto closeCell = editorClosePaintCell();
        g.setColour (gc::Colour (Pad::buttonIdle));
        g.fillRect (closeCell);
        g.setColour (gc::Colour (Pad::detailText));
        g.drawRect (closeCell.reduced (2), 1);
        g.setColour (gc::Colour (Pad::text));
        g.drawText (gc::String ("X"), closeCell, gc::Justification::centred, true);

        // The length band (a drag cell; the preview while dragging - mono).
        auto lengthCell = editorLengthCell();
        g.setColour (gc::Colour (Pad::buttonIdle));
        g.fillRect (lengthCell);
        g.setFont (gc::Font (gc::Font (gc::Font::getDefaultMonospacedFontName(), 13.0f, gc::Font::plain)));
        g.setColour (gc::Colour (Pad::text));
        const int lengthValue = lengthPreview > 0 ? lengthPreview : editorLengthBars;
        g.drawText (gc::String (gc::String::formatted ("LEN %db", lengthValue)), lengthCell, gc::Justification::centred, true);

        // The follow chip (tap cycles none/nextInTrack - D12's locked set).
        auto followCell = editorFollowCell();
        g.setColour (gc::Colour (editorFollow == gc::core::kClipFollowNextInTrack ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (followCell);
        g.setColour (gc::Colour (Pad::text));
        g.drawText (gc::String (editorFollow == gc::core::kClipFollowNextInTrack ? "FOLLOW ->NEXT" : "FOLLOW none"),
                    followCell, gc::Justification::centred, true);

        // LOAD-TO-LIVE (the re-capture round-trip's load leg, D10).
        auto loadCell = editorLoadCell();
        g.setColour (gc::Colour (Pad::buttonIdle));
        g.fillRect (loadCell);
        g.setColour (gc::Colour (Pad::tierActive));
        g.drawText (gc::String ("LOAD->LIVE"), loadCell, gc::Justification::centred, true);

        // Remove (cascades the arrangement spans in the SAME command).
        auto removeCell = editorRemoveCell();
        g.setColour (gc::Colour (Pad::buttonIdle));
        g.fillRect (removeCell);
        g.setColour (gc::Colour (Pad::dangerRefusal));
        g.drawText (gc::String ("REMOVE"), removeCell, gc::Justification::centred, true);
    }
}
} // namespace gc::ui

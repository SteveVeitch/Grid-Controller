#include "ui/PadGrid.h"

#include <algorithm>
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
// Layout: the mode row (Play / Assign / Mute), the bank row (8 banks) and the
// tier strip (story 8: Soft 50 / Medium 90 / Hard 120) sit on top; the 4x4
// grid fills the rest with a small gutter. When the assign pane is visible it
// takes the whole remaining grid area (the pane choreography lives HERE, in
// the shared tree — AD-1).
//
// The pane's bounds are set UNCONDITIONALLY (triage #5/#21/#35): setVisible()
// never re-runs the parent's layout, so a visibility-gated setBounds would show
// the pane 0x0 on its first assign-mode use (unreachable until an unrelated
// resize). Bounds first, visibility whenever assign mode asks.
//==============================================================================
void PadGrid::resized()
{
    auto bounds = getLocalBounds();
    if (bounds.isEmpty())
        return;

    const int rowHeight = gc::minOf (32, bounds.getHeight() / 8);
    // Story 8: the TierRow's fixed height — clears the ≥ 44 dp touch-target
    // constraint (ui-framework §2) at device density on both shells' screens.
    constexpr int tierRowHeight = 44;

    // Each row is ONE strip taken from bounds; the cells advance within it
    // (removeFromLeft per cell, the gap skipped between them). Taking a fresh
    // strip per cell would cascade the buttons diagonally instead of a row.
    auto modeRow = bounds.removeFromTop (rowHeight);
    // Story 12: FOUR segments (Play / Assign / Mute / Note — ui-framework
    // §3's ModeRow), the same strip split four ways.
    const int modeCellWidth = gc::minOf (120, (bounds.getWidth() - 16) / 4);
    for (int m = 0; m < 4; ++m)
    {
        if (m != 0)
            modeRow.removeFromLeft (8);   // the gap between mode cells
        modeCells[(std::size_t) m] = modeRow.removeFromLeft (modeCellWidth);
    }

    bounds.removeFromTop (4);
    const int bankCellWidth = gc::minOf (72, (bounds.getWidth() - 8 * 6) / gc::core::kPadBanks);
    auto bankRow = bounds.removeFromTop (rowHeight);
    for (int b = 0; b < gc::core::kPadBanks; ++b)
    {
        if (b != 0)
            bankRow.removeFromLeft (6);   // the gap between bank cells
        bankCells[(std::size_t) b] = bankRow.removeFromLeft (bankCellWidth);
    }

    // The tier strip: a third row, the same pattern — three segments sharing
    // the width (the values, not the layout, come from the locked constants).
    auto tierRow = bounds.removeFromTop (tierRowHeight);
    const int tierCellWidth = gc::minOf (140, (bounds.getWidth() - 16) / 3);
    for (int t = 0; t < 3; ++t)
    {
        if (t != 0)
            tierRow.removeFromLeft (8);   // the gap between tier segments
        tierCells[(std::size_t) t] = tierRow.removeFromLeft (tierCellWidth);
    }

    bounds.removeFromTop (6);

    // `bounds` is now the whole remaining grid area — the pane's territory
    // while shown (no visibility gate: the bounds are laid out even while the
    // pane is hidden, so its first show is already positioned and sized).
    assignPane.setBounds (bounds);

    const int gutter = 6;
    const int cellWidth = (bounds.getWidth() - 3 * gutter) / 4;
    const int cellHeight = (bounds.getHeight() - 3 * gutter) / 4;

    auto gridArea = bounds;
    for (int row = 0; row < 4; ++row)
    {
        auto rowArea = gridArea.removeFromTop (cellHeight);
        for (int column = 0; column < 4; ++column)
        {
            padCells[(std::size_t) (row * 4 + column)] = rowArea.removeFromLeft (cellWidth);
            rowArea.removeFromLeft (gutter);
        }
        gridArea.removeFromTop (gutter);
    }
}

//==============================================================================
// Painting: every pad draws its four flags from their one homes — assigned
// (body colour, AD-24), playing (bright border, RT mask), muted (veil + tag,
// engine mask), selected (orange border, UI-transient). Unassigned pads render
// visibly as such.
//==============================================================================
void PadGrid::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));

    // Story 18 (AD-12/AD-21): the playback-only performance-disabled outline —
    // a 2 px inner danger frame, no geometry change (the cells and their 44 dp
    // targets stay exactly where they were).
    if (performanceDisabled)
    {
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.drawRect (getLocalBounds().reduced (1), 2);
    }

    // Story 12: the fourth segment's label and its disabled truth — the
    // enable derives from the SELECTED pad's kind (the component's own rule;
    // the disabled tap paints the reason). The segment still renders (never
    // hidden): dimmed while disabled, the active accent while engaged.
    static const char* modeNames[4] = { "Play", "Assign", "Mute", "Note" };
    for (int m = 0; m < 4; ++m)
    {
        const bool active = (int) mode == m;
        const bool disabledSegment = m == 3 && ! isNoteModeAvailable();
        g.setColour (juce::Colour (active ? Pad::buttonActive
                                          : disabledSegment ? Pad::padMutedOverlay : Pad::buttonIdle));
        g.fillRect (modeCells[(std::size_t) m]);
        g.setColour (juce::Colour (disabledSegment && ! active ? Pad::detailText : Pad::text));
        g.setFont (16.0f);
        g.drawText (toolkitText (modeNames[m]), modeCells[(std::size_t) m], juce::Justification::centred);
    }

    // Story 12: the disabled NOTE tap's reason (the honesty rule's visible
    // surface — a disabled tap names why, never a silent no-op). Drawn LAST
    // (an overlay line at the pane's bottom edge, above the pad bodies).
    if (noteDisabledReason.isNotEmpty())
    {
        g.setColour (juce::Colour (Pad::tierActive));
        g.setFont (12.0f);
        g.drawText (toolkitText (noteDisabledReason), getLocalBounds().withTrimmedBottom (6).removeFromBottom (14),
                    juce::Justification::centredLeft);
    }

    for (int b = 0; b < gc::core::kPadBanks; ++b)
    {
        const bool active = b == bank;
        g.setColour (juce::Colour (active ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (bankCells[(std::size_t) b]);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        // Story 16a (D6): the BankRow renders the bank's display name (""
        // renders "Bank N"); the pack import's named banks show their kit
        // names, truncation already applied at the commit.
        const auto& name = bankNames_[(std::size_t) b];
        const auto label = name.isEmpty()
                               ? gc::String ("Bank ") + gc::String (b)
                               : name;
        g.drawText (toolkitText (label), bankCells[(std::size_t) b], juce::Justification::centred);
    }

    // Story 8: the tier strip (the framework's TierRow — ui-framework §3).
    // The labels are BUILT from the LOCKED constants (AD-8: a constants
    // change cannot make a label lie), and the fed tier paints the amber
    // Accent on the active segment. Selecting a tier is a command through the
    // shell — the paint invents nothing and changing the tier never alters
    // recorded notes (velocity-model.md §1).
    const gc::String tierNames[3] { gc::String ("Soft ") + gc::String (gc::core::kCaptureTierSoftVelocity),
                                      gc::String ("Medium ") + gc::String (gc::core::kCaptureTierMediumVelocity),
                                      gc::String ("Hard ") + gc::String (gc::core::kCaptureTierHardVelocity) };
    for (int t = 0; t < 3; ++t)
    {
        const bool active = PadGrid::tierVelocities[(std::size_t) t] == captureTierVelocity;
        g.setColour (juce::Colour (active ? Pad::tierActive : Pad::buttonIdle));
        g.fillRect (tierCells[(std::size_t) t]);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawText (toolkitText (tierNames[t]), tierCells[(std::size_t) t], juce::Justification::centred);
    }

    // Story 12: the disabled NOTE tap's reason (the honesty rule's visible
    // surface — a disabled tap names why, never a silent no-op). Drawn LAST,
    // as an overlay strip above the pad bodies at the pane's bottom edge.
    if (noteDisabledReason.isNotEmpty())
    {
        g.setColour (juce::Colour (Pad::tierActive));
        g.setFont (12.0f);
        g.drawText (toolkitText (noteDisabledReason), getLocalBounds().withTrimmedBottom (6).removeFromBottom (14),
                    juce::Justification::centredLeft);
    }

    for (int p = 0; p < gc::core::kPadsPerBank; ++p)
    {
        const int padId = bank * gc::core::kPadsPerBank + p;
        const auto& cell = padCells[(std::size_t) p];
        const bool assigned = assignedPayloadCount[(std::size_t) padId] > 0;   // layers XOR zones (story 12)
        const bool playing = playingMask.test (padId);
        const bool muted = mutedMask.test (padId);
        const bool selected = padId == selectedPadId;
        const bool notePressed = notePressedMask.test (padId);   // the NOTE-mode touched key (UI-transient)

        g.setColour (juce::Colour (assigned ? Pad::padAssigned : Pad::padUnassigned));
        g.fillRect (cell);

        if (muted)
        {
            g.setColour (juce::Colour (Pad::padMutedOverlay));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText ("MUTED"), cell.reduced (4), juce::Justification::topRight);
        }

        // The playing flag is the brightest border; the selection frame rides
        // just inside it so both stay visible on a playing, selected pad.
        if (playing)
        {
            g.setColour (juce::Colour (Pad::padPlaying));
            g.drawRect (cell.toFloat(), 2.5f);
        }
        if (notePressed)
        {
            // The NOTE-mode touched key's LOCAL pressed echo (UI-transient —
            // the playing mask lights the INSTRUMENT pad, never this one).
            g.setColour (juce::Colour (Pad::tierActive));
            g.drawRect (cell.reduced (3).toFloat(), 1.5f);
        }
        if (selected)
        {
            g.setColour (juce::Colour (Pad::padSelected));
            g.drawRect (cell.reduced (3).toFloat(), 1.5f);
        }

        g.setColour (juce::Colour (Pad::text));
        g.setFont (12.0f);
        g.drawText (toolkitText (gc::String (padId)), cell.reduced (5), juce::Justification::topLeft);

        // The program badge: the layer count and the distinct choke/mute
        // memberships (the program feed's data) — the grid shows what the pad
        // will sound, never just a hash. Story 12: a melodic pad's badge
        // names the kind and its zone count (the NOTE segment's visible why).
        gc::String badge;
        if (assigned)
        {
            if (assignedKind[(std::size_t) padId] == gc::core::kPadProgramKindMelodic)
                badge << "MEL " << assignedPayloadCount[(std::size_t) padId] << "Z";
            else
            {
                badge << gc::String (assignedLayerCount[(std::size_t) padId]) << "L";
                if (assignedChokeGroups[(std::size_t) padId].isNotEmpty())
                    badge << " C" << assignedChokeGroups[(std::size_t) padId];
                if (assignedMuteGroups[(std::size_t) padId].isNotEmpty())
                    badge << " M" << assignedMuteGroups[(std::size_t) padId];
            }
        }

        g.setFont (13.0f);
        g.drawText (toolkitText (assigned ? assignedName[(std::size_t) padId] : gc::String ("unassigned")),
                    cell.reduced (5, 3), juce::Justification::bottomLeft);
        if (badge.isNotEmpty())
        {
            g.setFont (11.0f);
            g.setColour (juce::Colour (Pad::detailText));
            g.drawText (toolkitText (badge), cell.reduced (5, 3), juce::Justification::bottomRight);
        }
    }
}
} // namespace gc::ui

#include "ui/ProgramEditor.h"

#include <algorithm>

namespace gc::ui
{
using Pad = PadUiColours;

//==============================================================================
// Layout: the bounds are laid out UNCONDITIONALLY (the pane choreography
// pattern the pad grid's resized() established — setVisible() never re-runs
// the parent's layout). The shared picker covers the editor's rows area while
// shown; the geometry recomputes with the current layer count.
//==============================================================================
void ProgramEditor::resized()
{
    auto bounds = getLocalBounds();
    if (bounds.isEmpty())
        return;

    geometry = Geometry::compute (bounds.getWidth(), bounds.getHeight(), (int) program.layers.size());

    // The shared picker's territory while shown (laid out even while hidden, so
    // its first show is already positioned and sized).
    picker.setBounds (bounds);
}

//==============================================================================
// Painting: the header (the pad + the master output chip), the layer rows
// (name, ten value cells, the choke/mute membership cells, remove), the
// add-layer row, the band strip (per-layer band rows ARE the band-edge
// editing surface; the marker shows the last hit/audition velocity), and the
// mute-group ACTIVITY chips with their commanded overlay.
//==============================================================================
void ProgramEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));

    // ---- header: the pad + the master output chip (display only — story 13
    // owns routing; the loader/command refuse any non-master value) ----
    {
        auto header = geometry.header();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (header);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (16.0f);
        g.drawText ((int) program.layers.size() == 0
                        ? "Program - no pad selected"
                        : "Program bank " + juce::String (program.bank) + " pad " + juce::String (program.pad),
                    header.removeFromLeft (header.getWidth() / 2).reduced (8, 0),
                    juce::Justification::centredLeft);

        auto chip = header.removeFromRight (110).reduced (4, 6);
        const bool master = program.outputTrackId == gc::core::kNoTrackId;
        g.setColour (juce::Colour (master ? Pad::buttonActive : 0xffff6f61));
        g.fillRect (chip);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        g.drawText (master ? "Master" : juce::String ("track ") + juce::String ((juce::int64) program.outputTrackId),
                    chip, juce::Justification::centred);
    }

    // ---- the layer rows ----
    static const char* valueNames[10] =
    { "LVL", "PAN", "TUNE", "FLT", "CUT", "RES", "ATK", "DEC", "SUS", "REL" };
    for (int layer = 0; layer < (int) program.layers.size(); ++layer)
    {
        const auto& summary = program.layers[(std::size_t) layer];

        auto nameCell = geometry.nameCell (layer);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (nameCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawText ("L" + juce::String (layer + 1), nameCell.removeFromLeft (24), juce::Justification::centredLeft);
        g.setFont (12.0f);
        g.setColour (juce::Colour (Pad::detailText));
        g.drawText (summary.name.isNotEmpty() ? summary.name : summary.hashHex,
                    nameCell.reduced (2, 0), juce::Justification::centredLeft);

        for (int p = 0; p < (int) Param::paramCount; ++p)
        {
            const auto param = (Param) p;
            if (param >= Param::chokeGroup)
                break;   // the membership cells paint below
            auto cell = geometry.paramCell (layer, p);
            const bool draggingHere = dragging && dragKind == GestureKind::value && dragLayer == layer && dragParam == param;
            g.setColour (juce::Colour (draggingHere ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::detailText));
            g.setFont (9.0f);
            g.drawText (valueNames[p], cell.removeFromTop (12), juce::Justification::centred);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (draggingHere ? valueText (param, dragValue) : valueText (param, summary.values[p]),
                        cell, juce::Justification::centred);
        }

        // The choke/mute membership cells (the persisted 0..8 values authored
        // through the same preview/commit path as every other parameter).
        for (const auto membership : { Param::chokeGroup, Param::muteGroup })
        {
            auto cell = membership == Param::chokeGroup ? geometry.chokeCell (layer) : geometry.muteCell (layer);
            const bool draggingHere = dragging && dragKind == GestureKind::membership
                                          && dragLayer == layer && dragParam == membership;
            g.setColour (juce::Colour (draggingHere ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::detailText));
            g.setFont (9.0f);
            g.drawText (membership == Param::chokeGroup ? "CHOKE" : "MUTE",
                        cell.removeFromTop (12), juce::Justification::centred);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (draggingHere ? valueText (membership, dragValue) : valueText (membership, summary.values[membership]),
                        cell, juce::Justification::centred);
        }

        auto removeCell = geometry.removeCell (layer);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (removeCell);
        g.setColour (juce::Colour (0xffff6f61));
        g.setFont (14.0f);
        g.drawText ("x", removeCell, juce::Justification::centred);
    }

    // ---- the add-layer row (the shared picker opens from it) ----
    if ((int) program.layers.size() < gc::core::kMaxLayersPerPad)
    {
        auto addRow = geometry.addRow();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (addRow);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawText ("+ Add layer", addRow.reduced (8, 0), juce::Justification::centredLeft);
    }

    // ---- the band strip: per-layer band rows (the band-edge editing
    // surface), the velocity axis, and the marker ----
    {
        auto strip = geometry.bandStrip();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (strip);

        auto rowsArea = strip.removeFromTop ((int) program.layers.size() * Geometry::bandRowH);
        for (int layer = 0; layer < (int) program.layers.size(); ++layer)
        {
            auto row = geometry.bandRow (layer);
            const int low = program.layers[(std::size_t) layer].values[Param::bandLow];
            const int high = program.layers[(std::size_t) layer].values[Param::bandHigh];
            const int lowX = geometry.velocityToX (layer, low);
            const int highX = geometry.velocityToX (layer, high);
            const auto bandRect = juce::Rectangle<int> (lowX, row.getY(), juce::jmax (1, highX - lowX), row.getHeight());
            g.setColour (juce::Colour (Pad::buttonActive));
            g.fillRect (bandRect);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (10.0f);
            g.drawText (juce::String (low) + "-" + juce::String (high), bandRect.reduced (4, 0),
                        juce::Justification::centredLeft);
        }

        // The axis (mono data face) and the marker: the last hit/audition
        // velocity on this pad — outside every band is the visible band gap.
        auto axis = strip;
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (10.0f);
        g.drawText ("1", axis.removeFromLeft (12), juce::Justification::centredLeft);
        g.drawText ("127", axis.removeFromRight (24), juce::Justification::centredRight);
        if (markerVelocity >= gc::core::kMinBandVelocity && markerVelocity <= gc::core::kMaxBandVelocity)
        {
            const int x = geometry.velocityToX (0, markerVelocity);
            g.setColour (juce::Colour (Pad::padPlaying));
            g.drawLine ((float) x, (float) rowsArea.getY(), (float) x, (float) (rowsArea.getBottom() + 2), 2.0f);
        }
    }

    // ---- the mute-group ACTIVITY chips (engine state + the commanded overlay) ----
    {
        auto row = geometry.muteActivityRow();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (row);
        for (int group = 1; group <= gc::core::kMuteGroups; ++group)
        {
            auto chip = geometry.muteChip (group);
            const bool active = activityMask.test (group);
            const bool commanded = commandedActivity.test (group);
            g.setColour (juce::Colour (active ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (chip);
            if (commanded != active)
            {
                // The commanded overlay rides the display truth until the
                // engine's mask confirms (the same self-healing discipline the
                // pad grid's mute mode documents).
                g.setColour (juce::Colour (0x80ffb454));
                g.drawRect (chip.toFloat(), 2.0f);
            }
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText ("G" + juce::String (group), chip, juce::Justification::centred);
        }
    }
}
} // namespace gc::ui

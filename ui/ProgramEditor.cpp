#include "ui/ProgramEditor.h"

#include <algorithm>
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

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

    const int oldContentHeight = contentHeight();
    geometry = Geometry::compute (bounds.getWidth(), bounds.getHeight(), (int) program.layers.size(), (int) program.zones.size());
    if (contentHeight() != oldContentHeight && onContentHeightChanged != nullptr)
        onContentHeightChanged();

    // The shared picker's territory while shown (laid out even while hidden, so
    // its first show is already positioned and sized): the visible viewport
    // portion when the host reports one.
    layoutPicker();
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

    // Story 12: a melodic summary paints the melodic card (the zone rows, the
    // key-zone strip, the shared card, the source card); the drum surface
    // below is unchanged when kind = drum.
    if (isMelodic())
    {
        paintMelodic (g);
        return;
    }

    // ---- header: the pad + the master output chip (display only — story 13
    // owns routing; the loader/command refuse any non-master value) ----
    {
        auto header = geometry.header();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (header);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (16.0f);
        g.drawText (toolkitText ((int) program.layers.size() == 0
                        ? "Program - no pad selected"
                        : "Program bank " + gc::String (program.bank) + " pad " + gc::String (program.pad)),
                    header.removeFromLeft (header.getWidth() / 2).reduced (8, 0),
                    juce::Justification::centredLeft);

        // Story 12 authoring gap: the kind chip (the explicit conversion).
        {
            const auto kind = geometry.kindCell();
            g.setColour (juce::Colour (program.kind == gc::core::kPadProgramKindMelodic ? Pad::buttonActive
                                                                                       : Pad::buttonIdle));
            g.fillRect (kind);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText (program.kind == gc::core::kPadProgramKindMelodic ? "MELODIC" : "DRUM"),
                        kind, juce::Justification::centred);
        }

        // Story 13 (D5): the Out selector (the same chip the melodic card's
        // header paints — Master + the doc's tracks).
        auto chip = header.removeFromRight (110).reduced (4, 6);
        const bool master = program.outputTrackId == gc::core::kNoTrackId;
        g.setColour (juce::Colour (master ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (chip);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        gc::String label = "Out: Master";
        if (! master)
            for (std::size_t i = 0; i < program.trackIds.size(); ++i)
                if (program.trackIds[i] == program.outputTrackId)
                    label = "Out: " + program.trackNames[i];
        g.drawText (toolkitText (label), chip, juce::Justification::centred);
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
        g.drawFittedText (toolkitText ("L" + gc::String (layer + 1)), nameCell.removeFromLeft (24), juce::Justification::centredLeft, 1, 0.7f);
        g.setFont (12.0f);
        g.setColour (juce::Colour (Pad::detailText));
        g.drawFittedText (toolkitText (summary.name.isNotEmpty() ? summary.name : summary.hashHex),
                          nameCell.reduced (2, 0), juce::Justification::centredLeft, 1, 0.7f);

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
            g.drawFittedText (toolkitText (valueNames[p]), cell.removeFromTop (12), juce::Justification::centred, 1, 0.7f);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawFittedText (toolkitText (draggingHere ? valueText (param, dragValue) : valueText (param, summary.values[p])),
                              cell, juce::Justification::centred, 1, 0.7f);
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
            g.drawFittedText (toolkitText (membership == Param::chokeGroup ? "CHOKE" : "MUTE"),
                              cell.removeFromTop (12), juce::Justification::centred, 1, 0.7f);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawFittedText (toolkitText (draggingHere ? valueText (membership, dragValue) : valueText (membership, summary.values[membership])),
                              cell, juce::Justification::centred, 1, 0.7f);
        }

        auto removeCell = geometry.removeCell (layer);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (removeCell);
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.setFont (14.0f);
        g.drawText (toolkitText ("x"), removeCell, juce::Justification::centred);
    }

    // ---- the add-layer row (the shared picker opens from it) ----
    if ((int) program.layers.size() < gc::core::kMaxLayersPerPad)
    {
        auto addRow = geometry.addRow();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (addRow);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawText (toolkitText ("+ Add layer"), addRow.reduced (8, 0), juce::Justification::centredLeft);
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
            const auto bandRect = juce::Rectangle<int> (lowX, row.getY(), gc::maxOf (1, highX - lowX), row.getHeight());
            g.setColour (juce::Colour (Pad::buttonActive));
            g.fillRect (bandRect);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (10.0f);
            g.drawText (toolkitText (gc::String (low) + "-" + gc::String (high)), bandRect.reduced (4, 0),
                        juce::Justification::centredLeft);
        }

        // The axis (mono data face) and the marker: the last hit/audition
        // velocity on this pad — outside every band is the visible band gap.
        auto axis = strip;
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (10.0f);
        g.drawText (toolkitText ("1"), axis.removeFromLeft (12), juce::Justification::centredLeft);
        g.drawText (toolkitText ("127"), axis.removeFromRight (24), juce::Justification::centredRight);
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
                g.setColour (juce::Colour (Pad::tierActive).withAlpha ((std::uint8_t) 0x80));
                g.drawRect (chip.toFloat(), 2.0f);
            }
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText ("G" + gc::String (group)), chip, juce::Justification::centred);
        }
    }
}

//==============================================================================
// Story 12: the melodic card's paint — the zone rows (name + key/band/tune/
// loop cells + remove), the add-zone row, the key-zone strip (each zone's
// range painted on the 0..127 axis — the mapped extent is visible BEFORE the
// touch, the velocity-model §3 visibility posture), the shared filter/env
// card and the source card (the peaks waveform + the loop handles of the
// selected zone).
//==============================================================================
void ProgramEditor::paintMelodic (juce::Graphics& g)
{
    // ---- header: the pad + the kind badge ----
    {
        auto header = geometry.header();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (header);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (16.0f);
        g.drawText (toolkitText ((int) program.zones.size() == 0
                        ? "Program - no melodic pad selected"
                        : "Program bank " + gc::String (program.bank) + " pad " + gc::String (program.pad)
                              + " - melodic (" + gc::String ((int) program.zones.size()) + " zones)"),
                    header.removeFromLeft (header.getWidth() / 2).reduced (8, 0),
                    juce::Justification::centredLeft);

        // Story 13 (D5): the Out selector — Master + the doc's tracks (the
        // feed's track list); a tap cycles and commits the SAME
        // SetPadProgramCommand the Mixer strip's routing row commits.
        auto chip = header.removeFromRight (110).reduced (4, 6);
        const bool master = program.outputTrackId == gc::core::kNoTrackId;
        g.setColour (juce::Colour (master ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (chip);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (13.0f);
        gc::String label = "Out: Master";
        if (! master)
            for (std::size_t i = 0; i < program.trackIds.size(); ++i)
                if (program.trackIds[i] == program.outputTrackId)
                    label = "Out: " + program.trackNames[i];
        g.drawText (toolkitText (label), chip, juce::Justification::centred);
    }

    static const char* zoneCellNames[7] =
    { "KEY LO", "KEY HI", "BAND LO", "BAND HI", "TUNE", "LOOP IN", "LOOP OUT" };
    for (int zone = 0; zone < (int) program.zones.size(); ++zone)
    {
        const auto& summary = program.zones[(std::size_t) zone];
        const bool selectedRow = zone == selectedZone;

        auto nameCell = geometry.zoneNameCell (zone);
        g.setColour (juce::Colour (selectedRow ? Pad::buttonActive : Pad::rowStripe));
        g.fillRect (nameCell);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawFittedText (toolkitText ("Z" + gc::String (zone + 1)), nameCell.removeFromLeft (24), juce::Justification::centredLeft, 1, 0.7f);
        g.setFont (12.0f);
        g.setColour (juce::Colour (Pad::detailText));
        g.drawFittedText (toolkitText (summary.name.isNotEmpty() ? summary.name : summary.hashHex),
                          nameCell.reduced (2, 0), juce::Justification::centredLeft, 1, 0.7f);

        for (int p = (int) Param::zoneKeyLow; p <= (int) Param::zoneLoopEnd; ++p)
        {
            const auto param = (Param) p;
            auto cell = geometry.zoneValueCell (zone, p);
            const bool draggingHere = dragging && dragLayer == zone && dragParam == param
                                          && (dragKind == GestureKind::value || dragKind == GestureKind::keyRange
                                              || dragKind == GestureKind::loopRange);
            g.setColour (juce::Colour (draggingHere ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::detailText));
            g.setFont (9.0f);
            g.drawFittedText (toolkitText (zoneCellNames[p - (int) Param::zoneKeyLow]), cell.removeFromTop (12), juce::Justification::centred, 1, 0.7f);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawFittedText (toolkitText (draggingHere ? valueText (param, dragValue) : valueText (param, summary.values[p])),
                              cell, juce::Justification::centred, 1, 0.7f);
        }

        auto removeCell = geometry.zoneRemoveCell (zone);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (removeCell);
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.setFont (14.0f);
        g.drawText (toolkitText ("x"), removeCell, juce::Justification::centred);
    }

    // ---- the add-zone row ----
    if ((int) program.zones.size() < gc::core::kMaxInstrumentZones)
    {
        auto addRow = geometry.zoneAddRow();
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (addRow);
        g.setColour (juce::Colour (Pad::text));
        g.setFont (14.0f);
        g.drawText (toolkitText ("+ Add zone (up to " + gc::String (gc::core::kMaxInstrumentZones) + ")"),
                    addRow.reduced (8, 0), juce::Justification::centredLeft);
    }

    // ---- the key-zone strip: each zone's key range on the 0..127 axis ----
    {
        auto strip = geometry.keyStrip();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (strip);

        for (int zone = 0; zone < (int) program.zones.size(); ++zone)
        {
            auto row = geometry.keyRow (zone);
            const int low = program.zones[(std::size_t) zone].values[Param::zoneKeyLow];
            const int high = program.zones[(std::size_t) zone].values[Param::zoneKeyHigh];
            const int lowX = geometry.keyToX (low);
            const int highX = geometry.keyToX (high);
            const auto keyRect = juce::Rectangle<int> (lowX, row.getY(), gc::maxOf (1, highX - lowX), row.getHeight());
            g.setColour (juce::Colour (zone == selectedZone ? Pad::tierActive : Pad::buttonActive));
            g.fillRect (keyRect);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (10.0f);
            g.drawText (toolkitText (gc::String (low) + "-" + gc::String (high)), keyRect.reduced (4, 0),
                        juce::Justification::centredLeft);
        }

        // The key axis (mono numbers): 0 / 127.
        auto axis = strip;
        g.setColour (juce::Colour (Pad::detailText));
        g.setFont (10.0f);
        g.drawText (toolkitText ("0"), axis.removeFromLeft (12), juce::Justification::centredLeft);
        g.drawText (toolkitText ("127"), axis.removeFromRight (24), juce::Justification::centredRight);
    }

    // ---- the shared filter/env card (the ONE filter/env for all zones) ----
    {
        auto card = geometry.sharedCard();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (card);
        static const char* names[7] = { "FLT", "CUT", "RES", "ATK", "DEC", "SUS", "REL" };
        for (int p = (int) Param::sharedFilter; p <= (int) Param::sharedRelease; ++p)
        {
            const auto param = (Param) p;
            auto cell = geometry.sharedCell (p);
            const bool draggingHere = dragging && dragKind == GestureKind::value && dragLayer == -1 && dragParam == param;
            g.setColour (juce::Colour (draggingHere ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::detailText));
            g.setFont (9.0f);
            g.drawFittedText (toolkitText (names[p - (int) Param::sharedFilter]), cell.removeFromTop (12), juce::Justification::centred, 1, 0.7f);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawFittedText (toolkitText (draggingHere ? valueText (param, dragValue)
                                           : valueText (param, program.sharedValue (p))),
                              cell, juce::Justification::centred, 1, 0.7f);
        }
    }

    // ---- the source card: the selected zone's peaks + loop handles ----
    {
        auto wave = geometry.sourceWave();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (wave);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.drawRect (wave);

        if (waveform.empty() || waveDomainLength <= 0)
        {
            g.setColour (juce::Colour (Pad::detailText));
            g.setFont (12.0f);
            g.drawText (toolkitText (selectedZone < 0 ? "Source - select a zone row"
                                         : "Source - no peaks fed (the zone's entry is not hydrated yet)"),
                        wave.reduced (8, 0), juce::Justification::centredLeft);
        }
        else
        {
            // The min/max peaks, drawn as vertical lines over the stored-rate
            // domain (the same display domain the loop points persist in).
            const int innerX = wave.getX() + 2;
            const int innerW = wave.getWidth() - 4;
            const int midY = wave.getY() + wave.getHeight() / 2;
            const int amplitude = wave.getHeight() / 2 - 2;
            for (int x = 0; x < innerW; ++x)
            {
                const std::size_t bin = (std::size_t) ((double) x / (double) innerW * (double) (waveform.size() - 1));
                const float peak = waveform[bin];
                const int extent = (int) (peak * (float) amplitude);
                g.drawVerticalLine (innerX + x, (float) (midY - extent), (float) (midY + extent));
            }
        }

        // The loop strip: the handles (in/out) of the selected zone; loopEnd
        // 0 renders "no loop" honestly.
        auto loopStrip = geometry.sourceLoopStrip();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (loopStrip);
        g.setColour (juce::Colour (Pad::rowStripe));
        g.drawRect (loopStrip);
        if (selectedZone >= 0 && selectedZone < (int) program.zones.size())
        {
            const auto& zone = program.zones[(std::size_t) selectedZone];
            const std::int64_t loopStart = zone.values[Param::zoneLoopStart];
            const std::int64_t loopEnd = zone.values[Param::zoneLoopEnd];
            if (loopEnd > 0)
            {
                const int startX = geometry.loopToX (loopStart, waveDomainLength);
                const int endX = geometry.loopToX (loopEnd, waveDomainLength);
                const bool dragIn = dragging && dragKind == GestureKind::loopRange && dragParam == Param::zoneLoopStart;
                const bool dragOut = dragging && dragKind == GestureKind::loopRange && dragParam == Param::zoneLoopEnd;
                auto region = juce::Rectangle<int> (startX, loopStrip.getY(), gc::maxOf (1, endX - startX), loopStrip.getHeight());
                g.setColour (juce::Colour (Pad::tierActive).withAlpha ((std::uint8_t) 0x40));
                g.fillRect (region);
                g.setColour (juce::Colour (Pad::tierActive));
                g.drawVerticalLine (startX, (float) loopStrip.getY(), (float) loopStrip.getBottom());
                g.drawVerticalLine (endX, (float) loopStrip.getY(), (float) loopStrip.getBottom());
                g.setColour (juce::Colour (dragIn ? Pad::buttonActive : Pad::text));
                g.setFont (10.0f);
                g.drawText (toolkitText ("in"), juce::Rectangle<int> (startX - 8, loopStrip.getY(), 16, 12), juce::Justification::centred);
                g.setColour (juce::Colour (dragOut ? Pad::buttonActive : Pad::text));
                g.drawText (toolkitText ("out"), juce::Rectangle<int> (endX - 10, loopStrip.getBottom() - 12, 20, 12), juce::Justification::centred);
            }
            else
            {
                g.setColour (juce::Colour (Pad::detailText));
                g.setFont (10.0f);
                g.drawText (toolkitText ("no loop (loop end 0 - the one-shot read)"), loopStrip.reduced (8, 0),
                            juce::Justification::centredLeft);
            }
        }
    }
}
} // namespace gc::ui

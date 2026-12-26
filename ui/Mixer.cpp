#include "ui/Mixer.h"

#include "ui/AssignPane.h"   // the shared tokens (the PadUiColours alias below)
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
using Pad = PadUiColours;   // the token alias the components use (MainView's pattern)

//==============================================================================
// Painting (tokens only, mono numbers - UI-framework §2/§5): the header (the
// add/remove controls), the strips (level, pan, sends A–D, the four insert
// slots in chain order, M/S, the routing row), the master strip (level + its
// two insert slots - no pan anywhere, D6) and the Sends summary card.
//==============================================================================
void Mixer::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (Pad::background));
    g.setFont (13.0f);

    // ---- header: the Add track control (D1: up to kMaxTracks) ----
    {
        auto add = geometry.addCell();
        const bool full = feed.mixer.trackCount >= gc::core::kMaxTracks;
        g.setColour (juce::Colour (full ? Pad::buttonIdle : Pad::buttonActive));
        g.fillRect (add);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText (full ? gc::String ("Add (8)") : gc::String ("+ Track")),
                    add, juce::Justification::centred);
    }

    for (int i = 0; i < feed.mixer.trackCount; ++i)
    {
        const auto& row = feed.mixer.tracks[i];
        const auto strip = geometry.strip (i);

        g.setColour (juce::Colour (i % 2 == 0 ? Pad::rowStripe : Pad::paneBackground));
        g.fillRect (strip);

        // Remove (the shell confirms naming the routed pads, D7).
        auto remove = geometry.removeCell (i);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (remove);
        g.setColour (juce::Colour (Pad::dangerRefusal));
        g.drawText (toolkitText ("x"), remove, juce::Justification::centred);

        // M/S (D4: engine state - the flags' reflected overlay).
        const int flagIndex = flagIndexFor (row.trackId);
        const bool muted = flagIndex >= 0 && feed.flags.muted[flagIndex];
        const bool soloed = flagIndex >= 0 && feed.flags.soloed[flagIndex];
        auto mute = geometry.muteCell (i);
        g.setColour (juce::Colour (muted ? Pad::dangerRefusal : Pad::buttonIdle));
        g.fillRect (mute);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText ("M"), mute, juce::Justification::centred);
        auto solo = geometry.soloCell (i);
        g.setColour (juce::Colour (soloed ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (solo);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText ("S"), solo, juce::Justification::centred);

        // The name (the doc's automatic "Track N", D8) + the level/pan.
        g.setColour (juce::Colour (Pad::detailText));
        g.drawText (toolkitText (gc::String::fromUTF8 (row.name)), geometry.nameCell (i), juce::Justification::centredLeft);

        const bool draggingLevel = drag == Drag::level && dragTrackId == row.trackId;
        auto level = geometry.levelCell (i);
        g.setColour (juce::Colour (draggingLevel ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (level);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText (draggingLevel ? gc::String (dragPreview) : gc::String (row.level)),
                    level, juce::Justification::centred);

        const bool draggingPan = drag == Drag::pan && dragTrackId == row.trackId;
        auto pan = geometry.panCell (i);
        g.setColour (juce::Colour (draggingPan ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (pan);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText (draggingPan ? gc::String (dragPreview) : gc::String (row.pan)),
                    pan, juce::Justification::centred);

        // Sends A–D (D2: the amount 0..127 is the only send control).
        for (int b = 0; b < gc::core::kMaxSendBuses; ++b)
        {
            auto cell = geometry.sendCell (i, b);
            const bool draggingHere = drag == Drag::send && dragTrackId == row.trackId && dragBus == b + 1;
            g.setColour (juce::Colour (draggingHere ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::detailText));
            g.setFont (9.0f);
            g.drawText (toolkitText (gc::String::charToString ((char32_t) ('A' + b))), cell.removeFromTop (12), juce::Justification::centred);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (13.0f);
            g.drawText (toolkitText (draggingHere ? gc::String (dragPreview) : gc::String (row.sends[b])),
                        cell, juce::Justification::centred);
        }

        // The four insert slots (chain order - AD-5's Never list: no
        // reordering). The expanded strips show the parameter editors too.
        for (int slot = 0; slot < gc::core::kMaxInsertsPerTrack; ++slot)
        {
            auto cell = geometry.insertCell (i, slot);
            g.setColour (juce::Colour (row.inserts[slot].type != gc::core::kEffectNone ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.drawText (toolkitText (typeName (row.inserts[slot].type)), cell, juce::Justification::centred);
        }
        if (! compact)
            for (int slot = 0; slot < gc::core::kMaxInsertsPerTrack; ++slot)
            {
                const int type = row.inserts[slot].type;
                int paramCount = type >= 1 && type <= gc::core::kEffectTypeCount
                                     ? gc::core::kEffectParamCounts[type - 1]
                                     : 0;
                for (int p = 0; p < gc::core::kInsertParamCount; ++p)
                {
                    auto cell = geometry.insertParamCell (i, slot, p);
                    if (p < paramCount)
                    {
                        g.setColour (juce::Colour (Pad::buttonIdle));
                        g.fillRect (cell);
                        g.setColour (juce::Colour (Pad::detailText));
                        g.setFont (9.0f);
                        g.drawText (toolkitText (paramLabel (type, p)), cell.removeFromTop (12), juce::Justification::centred);
                        g.setColour (juce::Colour (Pad::text));
                        g.setFont (13.0f);
                        g.drawText (toolkitText (gc::String (row.inserts[slot].params[p])), cell, juce::Justification::centred);
                    }
                }
            }

        // The routing row (D5): the pads routed to this track (count); a tap
        // routes the first pad whose Out differs to THIS track.
        auto routing = geometry.routingCell (i);
        g.setColour (juce::Colour (Pad::buttonIdle));
        g.fillRect (routing);
        int routedCount = 0;
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
            if (feed.digest[padId].layerCount > 0 && feed.digest[padId].outputTrackId == row.trackId)
                ++routedCount;
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText (gc::String (routedCount) + " pads"), routing, juce::Justification::centred);
    }

    // ---- the master strip (D6: level + the two insert slots; no pan) ----
    {
        auto master = geometry.master();
        g.setColour (juce::Colour (Pad::paneBackground));
        g.fillRect (master);
        auto level = geometry.masterLevelCell();
        const bool draggingHere = drag == Drag::masterLevel;
        g.setColour (juce::Colour (draggingHere ? Pad::buttonActive : Pad::buttonIdle));
        g.fillRect (level);
        g.setColour (juce::Colour (Pad::text));
        g.drawText (toolkitText (draggingHere ? gc::String (dragPreview) : gc::String (feed.mixer.masterLevel)),
                    level, juce::Justification::centred);
        for (int slot = 0; slot < gc::core::kMaxMasterInserts; ++slot)
        {
            auto cell = geometry.masterInsertCell (slot);
            g.setColour (juce::Colour (feed.mixer.masterInserts[slot].type != gc::core::kEffectNone ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.drawText (toolkitText (typeName (feed.mixer.masterInserts[slot].type)), cell, juce::Justification::centred);
        }
    }

    // ---- the Sends summary card (UI-framework §3) ----
    {
        auto card = geometry.sendsCard();
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (card);
        g.setColour (juce::Colour (Pad::detailText));
        g.drawText (toolkitText ("Sends: A reverb | B delay | C filter | D saturation (post-fader, unity return)"),
                    card.reduced (8, 0), juce::Justification::centredLeft);
    }

    // ---- story 17 (DG1): the compact insert parameter card. Before this,
    // the compact rows showed the insert type labels only, so parameter
    // editing was unreachable on the 6.5" cover. The card follows the
    // editor-card precedent (the RegionCard/ExportCard shape) and stays
    // width-bound (no horizontal scroll). ----
    if (insertCardVisible())
    {
        const auto card = geometry.insertCard();
        g.setColour (juce::Colour (Pad::rowStripe));
        g.fillRect (card);
        g.setColour (juce::Colour (Pad::detailText));
        g.drawRect (card, 1);

        const bool master = insertSelTrackId == -1;
        const int type = master ? feed.mixer.masterInserts[insertSelSlot].type
                                : [&] {
                                      for (int i = 0; i < feed.mixer.trackCount; ++i)
                                          if (feed.mixer.tracks[i].trackId == insertSelTrackId)
                                              return feed.mixer.tracks[i].inserts[insertSelSlot].type;
                                      return gc::core::kEffectNone;
                                  }();

        auto paintCell = [&] (juce::Rectangle<int> cell, const gc::String& text, bool active)
        {
            g.setColour (juce::Colour (active ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            g.setColour (juce::Colour (Pad::text));
            g.setFont (12.0f);
            g.drawText (toolkitText (text), cell, juce::Justification::centred);
        };
        paintCell (geometry.insertTrackPrev(), "< TRK", false);
        paintCell (geometry.insertTrackNext(), "TRK >", false);
        paintCell (geometry.insertSlotPrev(), "< SLOT", false);
        paintCell (geometry.insertSlotNext(), "SLOT >", false);
        paintCell (geometry.insertTypeCell(),
                   gc::String (master ? "MASTER " : "") + typeName (type) + "  (tap = next type)", true);

        const int paramCount = type >= 1 && type <= gc::core::kEffectTypeCount
                                   ? gc::core::kEffectParamCounts[type - 1]
                                   : 0;
        for (int p = 0; p < gc::core::kInsertParamCount; ++p)
        {
            auto cell = geometry.insertCardParamCell (p);
            const bool draggingHere = drag == Drag::insertParam && dragSlot == insertSelSlot && dragParam == p
                                      && dragTarget == (master ? 1 : 0);
            g.setColour (juce::Colour (draggingHere ? Pad::buttonActive : Pad::buttonIdle));
            g.fillRect (cell);
            if (p < paramCount)
            {
                g.setColour (juce::Colour (Pad::detailText));
                g.setFont (9.0f);
                g.drawText (toolkitText (paramLabel (type, p)), cell.removeFromTop (12), juce::Justification::centred);
                g.setColour (juce::Colour (Pad::text));
                g.setFont (13.0f);
                const int value = master ? feed.mixer.masterInserts[insertSelSlot].params[p]
                                         : [&] {
                                               for (int i = 0; i < feed.mixer.trackCount; ++i)
                                                   if (feed.mixer.tracks[i].trackId == insertSelTrackId)
                                                       return feed.mixer.tracks[i].inserts[insertSelSlot].params[p];
                                               return 0;
                                           }();
                g.drawText (toolkitText (draggingHere ? gc::String (dragPreview) : gc::String (value)),
                            cell, juce::Justification::centred);
            }
            else
            {
                g.setColour (juce::Colour (Pad::detailText));
                g.setFont (12.0f);
                g.drawText (toolkitText ("-"), cell, juce::Justification::centred);
            }
        }
    }
}

//==============================================================================
// Gestures (AD-10): one command per gesture; drags preview through the
// listener and commit once on release; an unchanged gesture commits nothing.
// Taps: M/S are explicit engine target states derived from the COMMAND
// overlay (loopback-1 - the same discipline the pad mute follows); the insert
// type switch is ONE undoable command.
//==============================================================================
void Mixer::mouseDown (const juce::MouseEvent& event)
{
    const auto position = event.position.toInt();
    pendingTap = Tap::none;
    tapTrackIndex = -1;
    tapSlot = -1;
    drag = Drag::none;
    dragTarget = 0;

    // Story 17 (DG1): the compact insert parameter card's gestures. The card
    // sits below the strips, so it never conflicts with a row hit. The
    // steppers move the selection only; the type cell cycles (ONE command);
    // a parameter drag reuses the expanded strip's preview/commit path.
    if (insertCardVisible() && geometry.insertCard().contains (position))
    {
        const bool master = insertSelTrackId == -1;
        const int slotCount = master ? gc::core::kMaxMasterInserts : gc::core::kMaxInsertsPerTrack;

        auto moveTrack = [&] (int direction)
        {
            // The order: the doc tracks, then the master.
            int index = feed.mixer.trackCount;   // master
            for (int i = 0; i < feed.mixer.trackCount; ++i)
                if (feed.mixer.tracks[i].trackId == insertSelTrackId)
                    index = i;
            index = gc::clamp (0, feed.mixer.trackCount, index + direction);
            if (index == feed.mixer.trackCount)
                insertSelTrackId = -1;
            else if (index >= 0 && index < feed.mixer.trackCount)
                insertSelTrackId = feed.mixer.tracks[index].trackId;
            insertSelSlot = gc::clamp (0, (insertSelTrackId == -1 ? gc::core::kMaxMasterInserts
                                                                     : gc::core::kMaxInsertsPerTrack) - 1,
                                          insertSelSlot);
            repaint();
        };

        if (geometry.insertTrackPrev().contains (position)) { moveTrack (-1); return; }
        if (geometry.insertTrackNext().contains (position)) { moveTrack (1); return; }
        if (geometry.insertSlotPrev().contains (position))
        {
            insertSelSlot = gc::clamp (0, slotCount - 1, insertSelSlot - 1);
            repaint();
            return;
        }
        if (geometry.insertSlotNext().contains (position))
        {
            insertSelSlot = gc::clamp (0, slotCount - 1, insertSelSlot + 1);
            repaint();
            return;
        }

        const int type = master ? feed.mixer.masterInserts[insertSelSlot].type
                                : [&] {
                                      for (int i = 0; i < feed.mixer.trackCount; ++i)
                                          if (feed.mixer.tracks[i].trackId == insertSelTrackId)
                                              return feed.mixer.tracks[i].inserts[insertSelSlot].type;
                                      return gc::core::kEffectNone;
                                  }();

        if (geometry.insertTypeCell().contains (position))
        {
            pendingTap = Tap::insertType;
            tapTrackIndex = -1;
            if (! master)
                for (int i = 0; i < feed.mixer.trackCount; ++i)
                    if (feed.mixer.tracks[i].trackId == insertSelTrackId)
                        tapTrackIndex = i;
            tapSlot = insertSelSlot;
            dragTarget = master ? 1 : 0;
            return;
        }

        const int paramCount = type >= 1 && type <= gc::core::kEffectTypeCount
                                   ? gc::core::kEffectParamCounts[type - 1]
                                   : 0;
        for (int p = 0; p < gc::core::kInsertParamCount; ++p)
            if (geometry.insertCardParamCell (p).contains (position))
            {
                if (type == gc::core::kEffectNone || p >= paramCount)
                    return;
                const int value = master ? feed.mixer.masterInserts[insertSelSlot].params[p]
                                         : [&] {
                                               for (int i = 0; i < feed.mixer.trackCount; ++i)
                                                   if (feed.mixer.tracks[i].trackId == insertSelTrackId)
                                                       return feed.mixer.tracks[i].inserts[insertSelSlot].params[p];
                                               return 0;
                                           }();
                drag = Drag::insertParam;
                dragTrackId = master ? 0 : insertSelTrackId;
                dragSlot = insertSelSlot;
                tapSlot = insertSelSlot;   // the commit reads tapSlot (the drag path's existing shape)
                dragParam = p;
                dragType = type;
                dragTarget = master ? 1 : 0;
                dragStart = event.position;
                dragStartValue = value;
                dragPreview = value;
                return;
            }
        return;
    }

    // The header's add control (D1: the shell derives the name/id).
    if (geometry.addCell().contains (position))
    {
        pendingTap = Tap::addTrack;
        return;
    }

    for (int i = 0; i < feed.mixer.trackCount; ++i)
    {
        const auto& row = feed.mixer.tracks[i];
        if (geometry.removeCell (i).contains (position))
        {
            pendingTap = Tap::remove;
            tapTrackIndex = i;
            return;
        }
        if (geometry.muteCell (i).contains (position))
        {
            pendingTap = Tap::mute;
            tapTrackIndex = i;
            return;
        }
        if (geometry.soloCell (i).contains (position))
        {
            pendingTap = Tap::solo;
            tapTrackIndex = i;
            return;
        }
        if (geometry.levelCell (i).contains (position))
        {
            drag = Drag::level;
            dragTrackId = row.trackId;
            dragStart = event.position;
            dragStartValue = row.level;
            dragPreview = row.level;
            return;
        }
        if (geometry.panCell (i).contains (position))
        {
            drag = Drag::pan;
            dragTrackId = row.trackId;
            dragStart = event.position;
            dragStartValue = row.pan;
            dragPreview = row.pan;
            return;
        }
        for (int b = 0; b < gc::core::kMaxSendBuses; ++b)
            if (geometry.sendCell (i, b).contains (position))
            {
                drag = Drag::send;
                dragTrackId = row.trackId;
                dragBus = b + 1;
                dragStart = event.position;
                dragStartValue = row.sends[b];
                dragPreview = row.sends[b];
                return;
            }
        for (int slot = 0; slot < gc::core::kMaxInsertsPerTrack; ++slot)
        {
            if (geometry.insertCell (i, slot).contains (position))
            {
                // Story 17: a compact-row insert tap also selects the slot for
                // the parameter card (UI-transient; the type cycle still
                // commits its ONE command).
                if (compact)
                {
                    insertSelTrackId = row.trackId;
                    insertSelSlot = slot;
                }
                pendingTap = Tap::insertType;
                tapTrackIndex = i;
                tapSlot = slot;
                dragTarget = 0;
                return;
            }
            if (! compact)
                for (int p = 0; p < gc::core::kInsertParamCount; ++p)
                    if (geometry.insertParamCell (i, slot, p).contains (position))
                    {
                        const int type = row.inserts[slot].type;
                        if (type == gc::core::kEffectNone
                            || p >= gc::core::kEffectParamCounts[type - 1])
                            return;   // the empty slot / beyond the type's row: not editable
                        drag = Drag::insertParam;
                        dragTrackId = row.trackId;
                        tapSlot = slot;   // the commit's slot (the drag carries it)
                        dragSlot = slot;
                        dragParam = p;
                        dragType = type;
                        dragStart = event.position;
                        dragStartValue = row.inserts[slot].params[p];
                        dragPreview = row.inserts[slot].params[p];
                        return;
                    }
        }
        if (geometry.routingCell (i).contains (position))
        {
            pendingTap = Tap::routing;
            tapTrackIndex = i;
            return;
        }
    }

    // The master strip (D6).
    if (geometry.masterLevelCell().contains (position))
    {
        drag = Drag::masterLevel;
        dragStart = event.position;
        dragStartValue = feed.mixer.masterLevel;
        dragPreview = feed.mixer.masterLevel;
        return;
    }
    for (int slot = 0; slot < gc::core::kMaxMasterInserts; ++slot)
        if (geometry.masterInsertCell (slot).contains (position))
        {
            if (compact)
            {
                insertSelTrackId = -1;
                insertSelSlot = slot;
            }
            pendingTap = Tap::insertType;
            tapTrackIndex = -1;
            tapSlot = slot;
            dragTarget = 1;
            return;
        }
}

void Mixer::mouseDrag (const juce::MouseEvent& event)
{
    if (drag == Drag::none)
        return;
    const int dy = (int) (dragStart.getY() - event.position.getY());   // up increases
    switch (drag)
    {
        case Drag::level:
            dragPreview = gc::clamp (gc::core::kMinLevel, gc::core::kMaxLevel, dragStartValue + dy * 4);
            listener.mixerLevelPanPreview (dragTrackId, dragPreview, -101);   // -101 = "pan unchanged" (the preview path's unchanged fields)
            break;
        case Drag::pan:
            dragPreview = gc::clamp (gc::core::kMinPan, gc::core::kMaxPan, dragStartValue + dy);
            listener.mixerLevelPanPreview (dragTrackId, -1, dragPreview);     // -1 = "level unchanged"
            break;
        case Drag::send:
            dragPreview = gc::clamp (0, 127, dragStartValue + dy);
            listener.mixerSendPreview (dragTrackId, dragBus, dragPreview);
            break;
        case Drag::masterLevel:
            dragPreview = gc::clamp (gc::core::kMinLevel, gc::core::kMaxLevel, dragStartValue + dy * 4);
            listener.mixerMasterLevelPreview (dragPreview);
            break;
        case Drag::insertParam:
        {
            // The parameter's range through the ONE validator's table (the
            // preview carries the persisted integer value).
            int min = 0, max = 0;
            if (dragType >= 1 && dragType <= gc::core::kEffectTypeCount)
            {
                const auto& range = gc::core::kEffectParamRanges[dragType - 1][dragParam];
                min = range.min;
                max = range.max;
            }
            dragPreview = gc::clamp (min, max, dragStartValue + dy);
            const std::int64_t target = dragTarget == 1 ? gc::core::kNoTrackId : dragTrackId;
            listener.mixerInsertParamPreview (target, dragSlot, dragParam, dragPreview);
            break;
        }
        case Drag::none:
            break;
    }
    repaint();
}

void Mixer::mouseUp (const juce::MouseEvent& event)
{
    gc::ignoreUnused (event);   // the release reads the committed drag state (the preview's final value)
    const Drag dragKind = drag;
    const Tap tap = pendingTap;
    const int trackIndex = tapTrackIndex;
    const int slot = tapSlot;
    const int target = dragTarget;
    const int value = dragPreview;
    const int startValue = dragStartValue;
    const std::int64_t trackId = dragTrackId;
    const int bus = dragBus;
    const int param = dragParam;

    drag = Drag::none;
    pendingTap = Tap::none;
    tapTrackIndex = -1;
    tapSlot = -1;
    dragTarget = 0;

    // The commit (ONE command; an unchanged gesture commits nothing, AD-10).
    switch (dragKind)
    {
        case Drag::level:
            if (value != startValue)
                listener.mixerLevelPanCommit (trackId, value, -101);
            break;
        case Drag::pan:
            if (value != startValue)
                listener.mixerLevelPanCommit (trackId, -1, value);
            break;
        case Drag::send:
            if (value != startValue)
                listener.mixerSendCommit (trackId, bus, value);
            break;
        case Drag::masterLevel:
            if (value != startValue)
                listener.mixerMasterLevelCommit (value);
            break;
        case Drag::insertParam:
            if (value != startValue)
            {
                const std::int64_t commitTarget = target == 1 ? gc::core::kNoTrackId : trackId;
                listener.mixerInsertParamCommit (commitTarget, slot, param, value);
            }
            break;
        case Drag::none:
            break;
    }

    // The taps.
    switch (tap)
    {
        case Tap::addTrack:
            listener.mixerAddTrack();
            break;
        case Tap::remove:
            if (trackIndex >= 0 && trackIndex < feed.mixer.trackCount)
                listener.mixerRemoveTrack (feed.mixer.tracks[trackIndex].trackId);
            break;
        case Tap::mute:
        {
            if (trackIndex < 0 || trackIndex >= feed.mixer.trackCount)
                break;
            const auto id = feed.mixer.tracks[trackIndex].trackId;
            const int flagIndex = flagIndexFor (id);
            // The explicit target derives from the COMMANDED overlay
            // (loopback-1 - the same discipline the pad mute follows).
            const bool enable = ! (flagIndex >= 0 && feed.flags.muted[flagIndex]);
            listener.mixerMuteSet (id, enable);
            break;
        }
        case Tap::solo:
        {
            if (trackIndex < 0 || trackIndex >= feed.mixer.trackCount)
                break;
            const auto id = feed.mixer.tracks[trackIndex].trackId;
            const int flagIndex = flagIndexFor (id);
            const bool enable = ! (flagIndex >= 0 && feed.flags.soloed[flagIndex]);
            listener.mixerSoloSet (id, enable);
            break;
        }
        case Tap::insertType:
        {
            // The type switch: cycle through the built-in set (the ONE
            // command; the shell builds SetInsertCommand). The same bounds
            // guard mute/solo/remove have.
            if (target != 1 && (trackIndex < 0 || trackIndex >= feed.mixer.trackCount))
                break;
            if (target != 1 && (slot < 0 || slot >= gc::core::kMaxInsertsPerTrack))
                break;
            if (target == 1 && (slot < 0 || slot >= gc::core::kMaxMasterInserts))
                break;
            const int currentType = target == 1
                                        ? feed.mixer.masterInserts[slot].type
                                        : feed.mixer.tracks[trackIndex].inserts[slot].type;
            const int nextType = (currentType + 1) % (gc::core::kEffectTypeCount + 1);
            const std::int64_t commitTarget = target == 1 ? gc::core::kNoTrackId : feed.mixer.tracks[trackIndex].trackId;
            listener.mixerInsertTypeCommit (commitTarget, slot, nextType);
            break;
        }
        case Tap::routing:
        {
            // Route the FIRST pad whose Out differs to THIS track (D5 - the
            // same SetPadProgramCommand either surface commits).
            if (trackIndex < 0 || trackIndex >= feed.mixer.trackCount)
                break;
            const auto targetId = feed.mixer.tracks[trackIndex].trackId;
            for (int padId = 0; padId < gc::core::kPadCount; ++padId)
                if (feed.digest[padId].layerCount > 0 && feed.digest[padId].outputTrackId != targetId)
                {
                    listener.mixerRoutingCommit (padId / gc::core::kPadsPerBank, padId % gc::core::kPadsPerBank, targetId);
                    break;
                }
            break;
        }
        case Tap::none:
            break;
    }
    repaint();
}

} // namespace gc::ui

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Constants.h"
#include "engine/Telemetry.h"

namespace gc::ui
{
//==============================================================================
// Story 13 (AD-1/UI-framework §3): the shared Mixer component — the Mix tab's
// one pane (no shell fork; both shells host it). The strips' level/pan/sends/
// inserts/M/S and the strip routing row, the master strip (level + its two
// insert slots, no pan anywhere — D6), the add/remove controls (D1/D8: the
// shell derives the "Track N" name and the once-only id; removal confirms
// through the shell, D7) and the Sends summary card.
//
// Everything is fed from TELEMETRY (the engine's MixerFeed + the mute/solo
// flags + the program digests' routing) — never a second owner of state
// (AD-24). Every gesture is exactly ONE command (AD-10): a level/pan/send/
// parameter drag previews through the listener (the engine's non-undoable
// previews) and commits once on release; an unchanged gesture commits nothing.
// M/S are ENGINE target states (D4 — never persisted, never undoable).
//
// Layout: compact rows (44 dp, the folded cover) or expanded strips (the
// unfolded/Windows form — the same cells at strip height with the insert
// parameter editors). Tokens only; mono numbers; no horizontal scroll.
//==============================================================================
class Mixer final : public juce::Component
{
public:
    class Listener
    {
    public:
        virtual ~Listener() = default;

        // A level/pan drag: the live preview (non-undoable, AD-10), then the
        // gesture's ONE undoable command on release (the SetTrackMixerCommand).
        virtual void mixerLevelPanPreview (std::int64_t trackId, int level, int pan) = 0;
        virtual void mixerLevelPanCommit (std::int64_t trackId, int level, int pan) = 0;
        // A send drag (D2: the amount 0..127 is the only send control).
        virtual void mixerSendPreview (std::int64_t trackId, int bus, int amount) = 0;
        virtual void mixerSendCommit (std::int64_t trackId, int bus, int amount) = 0;
        // An insert type switch (the slot's typed row; ONE command —
        // SetInsertCommand; target kNoTrackId = the master's slots, D6).
        virtual void mixerInsertTypeCommit (std::int64_t target, int slot, int type) = 0;
        // An insert parameter drag (the ONE validator's ranges).
        virtual void mixerInsertParamPreview (std::int64_t target, int slot, int paramId, int value) = 0;
        virtual void mixerInsertParamCommit (std::int64_t target, int slot, int paramId, int value) = 0;
        // The master level drag (D6: level only).
        virtual void mixerMasterLevelPreview (int level) = 0;
        virtual void mixerMasterLevelCommit (int level) = 0;
        // M/S: ENGINE target states (D4 — explicit, never toggles on stale
        // telemetry; the listener derives the target from the commanded
        // overlay).
        virtual void mixerMuteSet (std::int64_t trackId, bool enable) = 0;
        virtual void mixerSoloSet (std::int64_t trackId, bool enable) = 0;
        // The strip routing row: a pad program's Out assigned to THIS track
        // (the same SetPadProgramCommand the program card's Out selector
        // commits — D5's two surfaces, one command).
        virtual void mixerRoutingCommit (int bank, int pad, std::int64_t trackId) = 0;
        // Add/remove (D1/D7/D8): the shell derives the name/id, confirms the
        // removal naming the routed pads, and commits the ONE undoable command.
        virtual void mixerAddTrack() = 0;
        virtual void mixerRemoveTrack (std::int64_t trackId) = 0;
    };

    // The one-home feed (message thread; guarded repaints).
    struct Feed
    {
        gc::core::engine::MixerFeed mixer {};
        gc::core::engine::TrackEngineFlags flags {};
        // The pads' routing (the program digests' outputTrackId — the strip
        // routing rows' and the routing summary's data, D5).
        gc::core::engine::ProgramDigestRow digest[gc::core::kPadCount] {};
    };

    // compact = the folded cover's 44 dp rows; expanded = the strips with the
    // insert parameter editors (UI-framework §3).
    Mixer (Listener& listenerIn, bool compactIn)
        : listener (listenerIn), compact (compactIn)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
    }

    void setFeed (const Feed& newFeed)
    {
        // The doc revision gates the mirror re-seed (the story-10 pattern):
        // the feed's values move ONLY with a revision (the committed commands)
        // or the engine flags (mute/solo — engine state, any tick).
        const bool flagsChanged = ! (newFeed.flags == feed.flags);
        if (newFeed.mixer.docRevision == feed.mixer.docRevision && ! flagsChanged
            && newFeed.mixer.trackCount == feed.mixer.trackCount
            && newFeed.mixer.masterLevel == feed.mixer.masterLevel
            && routingEquals (newFeed))
            return;
        feed = newFeed;
        layoutStrips();
        repaint();
    }

    //==========================================================================
    // Layout geometry, computed once per resize — shared with the headless
    // tests (the PadGrid::GridGeometry pattern).
    //==========================================================================
    struct Geometry
    {
        static constexpr int headerH = 44;         // the add/remove header clears 44 dp
        static constexpr int rowH = 48;            // a compact row clears 44 dp
        static constexpr int stripH = 172;         // an expanded strip (rows + inserts)
        static constexpr int masterH = 96;         // the master strip (D6)
        static constexpr int sendsCardH = 44;      // the Sends summary card clears 44 dp
        static constexpr int cellW = 64;           // every cell ≥ 44 dp wide

        int trackCount = 0;
        bool compact = true;

        // The header's add cell (the leftmost 44+ dp) and remove cells per row.
        [[nodiscard]] juce::Rectangle<int> header() const { return { 0, 0, 10000, headerH }; }
        [[nodiscard]] juce::Rectangle<int> addCell() const { return header().removeFromLeft (cellW).reduced (2, 0); }

        [[nodiscard]] juce::Rectangle<int> strip (int index) const
        {
            const int h = compact ? rowH : stripH;
            return { 0, headerH + index * h, 10000, h };
        }

        [[nodiscard]] juce::Rectangle<int> removeCell (int index) const
        {
            return strip (index).removeFromLeft (cellW).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> muteCell (int index) const
        {
            return strip (index).removeFromLeft (cellW * 2).removeFromRight (cellW).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> soloCell (int index) const
        {
            return strip (index).removeFromLeft (cellW * 3).removeFromRight (cellW).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> nameCell (int index) const
        {
            return strip (index).removeFromLeft (cellW * 7).removeFromRight (cellW * 4).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> levelCell (int index) const
        {
            return strip (index).removeFromLeft (cellW * 8).removeFromRight (cellW).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> panCell (int index) const
        {
            return strip (index).removeFromLeft (cellW * 9).removeFromRight (cellW).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> sendCell (int index, int bus) const
        {
            return strip (index).removeFromLeft (cellW * (10 + bus + 1)).removeFromRight (cellW).reduced (2, 0);
        }

        // The insert type cells: slot order IS the chain order (AD-5's Never
        // list: no insert reordering). The four cells sit after the sends.
        [[nodiscard]] juce::Rectangle<int> insertCell (int index, int slot) const
        {
            return strip (index).removeFromLeft (cellW * (14 + slot + 1)).removeFromRight (cellW).reduced (2, 0);
        }

        // The expanded strip's insert parameter editors: one 4-cell param row
        // under the strip's upper half (the dragging surface; the compact rows
        // show the type labels only).
        [[nodiscard]] juce::Rectangle<int> insertParamCell (int index, int slot, int param) const
        {
            const auto upper = strip (index).withTrimmedBottom (stripH / 2);
            return upper.withTrimmedTop (stripH / 2 - rowH)
                        .removeFromLeft (cellW * (4 * slot + param + 1))
                        .removeFromRight (cellW)
                        .reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> routingCell (int index) const
        {
            // The routing row: the pad count routed to this track (a tap
            // routes the first pad whose Out differs to THIS track — the same
            // SetPadProgramCommand the program card's Out selector commits),
            // at the strip's right edge.
            return strip (index).removeFromRight (cellW * 2).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> master() const
        {
            const int h = compact ? masterH : masterH;
            const int y = headerH + trackCount * (compact ? rowH : stripH);
            return { 0, y, 10000, h };
        }

        [[nodiscard]] juce::Rectangle<int> masterLevelCell() const
        {
            return master().removeFromLeft (cellW).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> masterInsertCell (int slot) const
        {
            return master().removeFromLeft (cellW * (3 + slot + 1)).removeFromRight (cellW).reduced (2, 0);
        }

        [[nodiscard]] juce::Rectangle<int> sendsCard() const
        {
            return master().translated (0, master().getHeight() + 4).removeFromTop (sendsCardH);
        }

        [[nodiscard]] int totalHeight() const
        {
            return master().getY() + master().getHeight() + 4 + sendsCardH;
        }
    };

    [[nodiscard]] const Geometry& geometry_() const noexcept { return geometry; }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override { layoutStrips(); }

    void mouseDown (const juce::MouseEvent& event) override;
    void mouseDrag (const juce::MouseEvent& event) override;
    void mouseUp (const juce::MouseEvent& event) override;

private:
    // The drag kinds (the ONE command per gesture discipline, AD-10).
    enum class Drag { none, level, pan, send, masterLevel, insertParam };
    enum class Tap { none, mute, solo, remove, insertType, addTrack, routing };

    void layoutStrips()
    {
        geometry.trackCount = feed.mixer.trackCount;
        geometry.compact = compact;
    }

    [[nodiscard]] int flagIndexFor (std::int64_t trackId) const
    {
        for (int i = 0; i < feed.flags.count; ++i)
            if (feed.flags.ids[i] == trackId)
                return i;
        return -1;
    }

    [[nodiscard]] bool routingEquals (const Feed& other) const
    {
        for (int i = 0; i < gc::core::kPadCount; ++i)
            if (feed.digest[i].outputTrackId != other.digest[i].outputTrackId
                || feed.digest[i].layerCount != other.digest[i].layerCount)
                return false;
        return true;
    }

    [[nodiscard]] static const char* typeName (int type) noexcept
    {
        static const char* names[gc::core::kEffectTypeCount + 1] =
        { "-", "FILT", "EQ", "CMP", "DLY", "REV", "SAT" };
        return type >= 0 && type <= gc::core::kEffectTypeCount ? names[type] : "?";
    }

    [[nodiscard]] static juce::String paramLabel (int type, int paramId)
    {
        static const char* filterNames[2] = { "CUT", "RES" };
        static const char* eqNames[4] = { "LO", "MID", "HI", "F" };
        static const char* compNames[4] = { "THR", "RAT", "ATK", "REL" };
        static const char* delayNames[3] = { "MS", "FB", "MIX" };
        static const char* revNames[3] = { "SIZ", "DMP", "MIX" };
        static const char* satNames[2] = { "DRV", "MIX" };
        const char* const* names = nullptr;
        int count = 0;
        switch (type)
        {
            case gc::core::kEffectFilter:     names = filterNames; count = 2; break;
            case gc::core::kEffectEq:         names = eqNames; count = 4; break;
            case gc::core::kEffectCompressor: names = compNames; count = 4; break;
            case gc::core::kEffectDelay:      names = delayNames; count = 3; break;
            case gc::core::kEffectReverb:     names = revNames; count = 3; break;
            case gc::core::kEffectSaturation: names = satNames; count = 2; break;
            default: break;
        }
        return paramId < count ? juce::String (names[paramId]) : juce::String();
    }

    Listener& listener;
    const bool compact;   // the folded cover's rows vs the strips (UI-framework §3)
    Feed feed {};
    Geometry geometry {};

    // The in-flight drag (the preview travels the listener; the commit is ONE
    // command on release; an unchanged gesture commits nothing, AD-10).
    Drag drag = Drag::none;
    Tap pendingTap = Tap::none;
    std::int64_t dragTrackId = 0;
    int dragBus = 1;
    int dragSlot = 0;
    int dragParam = 0;
    int dragTarget = 0;      // 0 = track, 1 = master (the insert cells' owner)
    int dragType = gc::core::kEffectNone;   // the dragged insert's type (the parameter row's ranges)
    juce::Point<float> dragStart;
    int dragStartValue = 0;
    int dragPreview = 0;
    int tapTrackIndex = -1;
    int tapSlot = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Mixer)
};
} // namespace gc::ui


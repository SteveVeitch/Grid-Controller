#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/AssignPane.h"   // PadUiColours — the shared tokens (§2)
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::ui
{
//==============================================================================
// Story 14 (AD-1/UI-framework §3): the shared SessionGrid — the Session tab's
// one pane (no shell fork; both shells host it). 8 track rows × 6 clip slots
// (the mock's row): the track colour + name cell, the slots' clip names and
// the playing/queued outlines (the outlines derive from the SessionFeed's
// commanded states — AD-24, never stale telemetry), the follow chips, the
// capture chip (amber armed / teal capturing, D4) and the clip editor card.
//
// Every gesture is exactly ONE command or explicit engine target state
// (AD-10/AD-22): a tap = launch/stop/cancel per the slot's state (D2 — the
// shell derives the clipStateSet target); a hold on an empty slot = the
// capture gesture (ONE AddClipCommand); a hold on a filled slot = the clip
// editor card (name/length/follow edits, LOAD-TO-LIVE, remove — one command
// per commit, unchanged commits nothing). Feeds only from the SessionFeed —
// never a second owner of state (AD-24).
//
// Layout: every cell clears the 44 dp touch target (§5); tokens only; mono
// numbers; no horizontal scroll (the row fits 8 × (name + 6 slots) by
// shrinking the name cell first).
//==============================================================================
class SessionGrid final : public juce::Component
                        , private juce::Timer
{
public:
    class Listener
    {
    public:
        virtual ~Listener() = default;

        // A slot tap (D2): the shell derives the target from the slot's fed
        // state — filled inactive = the launch target; playing = the stop
        // target (0, the base rows, D9); queued = the cancel (the current
        // active target — the identity clears the pending).
        virtual void sessionSlotTapped (int trackIndex, int slotIndex) = 0;
        // A hold on an EMPTY slot: the capture gesture (D7 — ONE AddClipCommand;
        // the shell derives the "Clip N" auto-name).
        virtual void sessionSlotCaptureRequested (int trackIndex) = 0;
        // The capture chip's arm/disarm (D4 — an explicit target state).
        virtual void sessionCaptureArmSet (bool armed) = 0;
        // The editor card's edits (one command per commit; unchanged commits
        // nothing — the shell filters the identity).
        virtual void sessionClipRenameCommit (std::int64_t clipId, const gc::String& name) = 0;
        virtual void sessionClipLengthCommit (std::int64_t clipId, int lengthBars) = 0;
        virtual void sessionClipFollowCommit (std::int64_t clipId, int follow) = 0;
        virtual void sessionClipLoadToLive (std::int64_t clipId) = 0;
        virtual void sessionClipRemove (std::int64_t clipId) = 0;
    };

    // The one-home feed (message thread; guarded repaints). `hint` carries the
    // shell's refusal/hint line (the honesty rules — empty = none).
    struct Feed
    {
        gc::core::engine::SessionFeed session {};
        std::int64_t selectedClipId = 0;   // the last-touched slot's clip (UI-transient, AD-24)
        gc::String hint;
    };

    explicit SessionGrid (Listener& listenerIn)
        : listener (listenerIn)
    {
        setOpaque (true);
        setWantsKeyboardFocus (false);
        nameEditor.setColour (juce::TextEditor::backgroundColourId, juce::Colour (PadUiColours::rowStripe));
        nameEditor.setColour (juce::TextEditor::outlineColourId, juce::Colour (PadUiColours::rowStripe));
        nameEditor.setColour (juce::TextEditor::textColourId, juce::Colour (PadUiColours::text));
        nameEditor.setColour (juce::TextEditor::highlightColourId,
                              juce::Colour (PadUiColours::tierActive).withAlpha ((std::uint8_t) 0x1f));
        nameEditor.setFont (juce::Font (juce::FontOptions (14.0f)));
        nameEditor.setIndents (4, 2);
        nameEditor.onReturnKey = [this] { commitEditorName(); };
        nameEditor.onFocusLost = [this] { commitEditorName(); };
        addChildComponent (nameEditor);
    }

    void setFeed (const Feed& newFeed)
    {
        // The doc revision gates the clip mirror; the engine states (the
        // outlines, the capture chip) move on any tick.
        const bool sessionChanged = ! (newFeed.session == feed.session);
        const bool selectionChanged = newFeed.selectedClipId != feed.selectedClipId;
        const bool hintChanged = newFeed.hint != feed.hint;
        if (! sessionChanged && ! selectionChanged && ! hintChanged)
            return;
        feed = newFeed;
        // The editor card follows its slot's clip: an edit of a vanished clip
        // (an undone removal) closes the card (no dead state).
        if (editorOpen && ! clipStillExists (editorClipId()))
            closeEditor (/*commit*/ false);
        layoutRows();
        repaint();
    }

    //==========================================================================
    // Layout geometry, computed once per resize — shared with the headless
    // tests (the Mixer::Geometry pattern).
    //==========================================================================
    struct Geometry
    {
        static constexpr int headerH = 44;          // the capture chip row clears 44 dp
        static constexpr int rowH = 48;             // a track row clears 44 dp
        static constexpr int slotGap = 4;
        static constexpr int minSlotW = 44;         // every slot clears the touch target

        int trackCount = 0;
        int width = 0;
        int height = 0;

        [[nodiscard]] juce::Rectangle<int> header() const { return { 0, 0, width, headerH }; }
        [[nodiscard]] juce::Rectangle<int> captureChip() const
        {
            return header().removeFromLeft (100).reduced (2, 4);
        }
        [[nodiscard]] juce::Rectangle<int> row (int index) const
        {
            return { 0, headerH + index * rowH, width, rowH };
        }
        [[nodiscard]] int nameW() const
        {
            // The name cell shrinks first; the 6 slots keep the 44 dp floor.
            return gc::clamp (minSlotW, 88, width - 6 * minSlotW - 6 * slotGap - 8);
        }
        [[nodiscard]] int slotW() const
        {
            const int remaining = width - nameW() - 8;
            return gc::maxOf (minSlotW, (remaining - (6 - 1) * slotGap) / 6);
        }
        [[nodiscard]] juce::Rectangle<int> nameCell (int index) const
        {
            return row (index).removeFromLeft (nameW()).reduced (2, 4);
        }
        [[nodiscard]] juce::Rectangle<int> slotCell (int trackIndex, int slotIndex) const
        {
            auto r = row (trackIndex);
            r.removeFromLeft (nameW() + 4);
            r.removeFromLeft (slotW() * slotIndex + slotGap * slotIndex);
            return r.removeFromLeft (slotW()).reduced (1, 4);
        }
    };

    [[nodiscard]] Geometry geometry() const
    {
        Geometry g;
        g.trackCount = feed.session.trackCount;
        g.width = getWidth();
        g.height = getHeight();
        return g;
    }

    //==========================================================================
    // The shells' gesture glue as shared pure helpers (AD-1: one home in the
    // shared tree — both shells call these; the tests assert them).
    //==========================================================================
    // The tap → target derivation (D2): the target clip id the shell sends
    // for this slot's fed state. The filled, inactive slot sends the launch
    // target; the playing slot the stop target (0, the base rows, D9); the
    // queued slot the CANCEL (the track's current active clip — the identity
    // clears the pending); the empty slot sends nothing (the honest no-op).
    struct TapTarget
    {
        bool send = false;
        std::int64_t clipId = 0;
    };

    [[nodiscard]] static TapTarget tapTargetFor (const gc::core::engine::SessionTrackRow& row,
                                                 const gc::core::engine::SessionSlotRow& cell)
    {
        if (cell.clipId == 0)
            return {};                                   // the empty slot: nothing to send
        if (cell.state == 1)
            return { true, row.activeClipId };           // the queued slot: the cancel
        if (cell.state == 2)
            return { true, 0 };                          // the playing slot: the stop target
        return { true, cell.clipId };                    // the filled, inactive slot: the launch
    }

    // The "Clip N" auto-name's free index (D7): N = the lowest free index
    // across ALL tracks (1..kMaxClipsTotal), the D8 track-naming precedent.
    // kMaxClipsTotal + 1 = every index is taken (the caller refuses).
    [[nodiscard]] static int freeClipNameIndex (const gc::core::engine::SessionFeed& feed)
    {
        bool seen[gc::core::kMaxClipsTotal + 1] {};
        for (const auto& trackRow : feed.tracks)
            for (const auto& cell : trackRow.slots)
            {
                if (cell.clipId == 0)
                    continue;
                const gc::String name = gc::String::fromUTF8 (cell.name);
                if (name.startsWith ("Clip "))
                {
                    const int index = name.fromFirstOccurrenceOf ("Clip ", false, false).getIntValue();
                    if (index >= 1 && index <= gc::core::kMaxClipsTotal)
                        seen[(std::size_t) index] = true;
                }
            }
        int freeIndex = 1;
        while (freeIndex <= gc::core::kMaxClipsTotal && seen[(std::size_t) freeIndex])
            ++freeIndex;
        return freeIndex;
    }

    // The clip the editor card is open on (the tests' readout; 0 = closed).
    [[nodiscard]] std::int64_t editorClipId() const noexcept { return editorOpen ? editorClipId_ : 0; }

    // The editor card's cells (the tests' readout — the same geometry the
    // paint and the gestures use).
    [[nodiscard]] juce::Rectangle<int> editorRemoveCellForTests() const { return editorRemoveCell(); }
    [[nodiscard]] juce::Rectangle<int> editorFollowCellForTests() const { return editorFollowCell(); }
    [[nodiscard]] juce::Rectangle<int> editorLoadCellForTests() const { return editorLoadCell(); }
    [[nodiscard]] juce::Rectangle<int> editorLengthCellForTests() const { return editorLengthCell(); }
    [[nodiscard]] juce::Rectangle<int> editorCloseCellForTests() const { return editorCloseCell(); }
    [[nodiscard]] juce::Rectangle<int> editorNameCellForTests() const { return editorNameCell(); }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override { layoutRows(); }

    void mouseDown (const juce::MouseEvent& event) override
    {
        const auto position = event.position.toInt();
        const auto g = geometry();

        // The capture chip (an explicit target state — the shell derives the
        // arm from the FED state (the commanded overlay's one home, AD-24)).
        if (g.captureChip().contains (position))
        {
            listener.sessionCaptureArmSet (! feed.session.captureArmed);
            return;
        }

        // The editor card's cells (name is the TextEditor child; the rest tap).
        if (editorOpen)
        {
            if (editorLengthCell().contains (position))
            {
                // The length band arms a vertical drag (preview, one command
                // on release). A consumed card cell marks the hold as fired so
                // the mouseUp never re-taps the row underneath.
                holdFired = true;
                lengthDragArmed = true;
                lengthDragStartY = (int) event.position.getY();
                lengthDragStartValue = editorLengthBars;
                return;
            }
            if (editorFollowCell().contains (position))
            {
                holdFired = true;
                const int next = editorFollow == gc::core::kClipFollowNone
                                     ? gc::core::kClipFollowNextInTrack
                                     : gc::core::kClipFollowNone;
                editorFollow = next;
                listener.sessionClipFollowCommit (editorClipId_, next);
                repaint();
                return;
            }
            if (editorLoadCell().contains (position))
            {
                holdFired = true;
                listener.sessionClipLoadToLive (editorClipId_);
                return;
            }
            if (editorRemoveCell().contains (position))
            {
                holdFired = true;
                const std::int64_t removedClipId = editorClipId_;
                closeEditor (/*commit*/ false);
                listener.sessionClipRemove (removedClipId);
                return;
            }
            if (editorCloseCell().contains (position))
            {
                holdFired = true;
                closeEditor (/*commit*/ true);
                return;
            }
            if (editorCardBounds().contains (position))
            {
                holdFired = true;
                return;   // inside the card but on no cell: nothing
            }
        }

        // The rows: the slot hit test (the hold timer arms on the down; the
        // down cell is the tap's too — the up must land in the SAME cell).
        for (int t = 0; t < g.trackCount; ++t)
            for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
                if (g.slotCell (t, s).contains (position))
                {
                    holdTrackIndex = t;
                    holdSlotIndex = s;
                    holdFired = false;
                    startTimer (clipHoldMs);   // the hold gestures (D7)
                    return;
                }
    }

    void mouseDrag (const juce::MouseEvent& event) override
    {
        if (lengthDragArmed)
        {
            const int dy = lengthDragStartY - (int) event.position.getY();   // up increases
            lengthPreview = gc::clamp (gc::core::kMinClipLengthBars, gc::core::kMaxArrangementBars,
                                          lengthDragStartValue + (int) (dy / 8.0f + 0.5f));
            repaint();
        }
    }

    void mouseUp (const juce::MouseEvent& event) override
    {
        stopTimer();

        if (lengthDragArmed)
        {
            lengthDragArmed = false;
            const int value = lengthPreview;
            lengthPreview = 0;
            // A tap with no drag previews nothing (lengthPreview 0): never
            // committed, never shown — the card keeps its fed length.
            if (value > 0 && value != editorLengthBars && editorOpen)
            {
                editorLengthBars = value;
                listener.sessionClipLengthCommit (editorClipId_, value);
            }
            repaint();
            return;
        }

        if (holdFired)
        {
            holdFired = false;
            holdTrackIndex = -1;
            holdSlotIndex = -1;
            return;
        }

        // The tap (D2): fires only when the release lands in the SAME cell
        // the press armed (and no drag happened) — a cross-cell release (a
        // swipe) fires nothing (no phantom launches). The gesture is consumed
        // either way.
        const auto position = event.position.toInt();
        const auto g = geometry();
        for (int t = 0; t < g.trackCount; ++t)
            for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
                if (g.slotCell (t, s).contains (position))
                {
                    if (t == holdTrackIndex && s == holdSlotIndex
                        && event.getDistanceFromDragStart() <= 2)
                        listener.sessionSlotTapped (t, s);
                    holdTrackIndex = -1;
                    holdSlotIndex = -1;
                    return;
                }
        holdTrackIndex = -1;
        holdSlotIndex = -1;
    }

    // The hold gestures' fire (the hold timer's body and the tests' seam): an
    // empty slot = the capture gesture; a filled slot = the editor card (D7).
    // Called when the hold interval elapses over the armed (down) slot.
    void triggerPendingHold()
    {
        if (holdTrackIndex < 0 || holdSlotIndex < 0)
            return;
        const auto& row = feed.session.tracks[(std::size_t) gc::clamp (0, gc::core::kMaxTracks - 1, holdTrackIndex)];
        const auto& cell = row.slots[(std::size_t) gc::clamp (0, gc::core::kMaxClipsPerTrack - 1, holdSlotIndex)];
        if (cell.clipId == 0)
        {
            holdFired = true;
            listener.sessionSlotCaptureRequested (holdTrackIndex);
        }
        else
        {
            holdFired = true;
            openEditor (holdTrackIndex, holdSlotIndex);
        }
        holdTrackIndex = -1;
        holdSlotIndex = -1;
    }

private:
    // Story 29 (Epic 2 W1): the clip hold keeps its own 350 ms value and is
    // pinned equal to the app's one hold interval (kHoldGestureMs); no
    // behaviour change.
    static constexpr int clipHoldMs = 350;
    static_assert (clipHoldMs == gc::core::kHoldGestureMs,
                   "the Session clip hold shares the app's hold gesture interval");

    // The hold timer: the fire delegates to triggerPendingHold().
    void timerCallback() override
    {
        stopTimer();
        triggerPendingHold();
    }

    void openEditor (int trackIndex, int slotIndex)
    {
        const auto& row = feed.session.tracks[(std::size_t) gc::clamp (0, gc::core::kMaxTracks - 1, trackIndex)];
        const auto& cell = row.slots[(std::size_t) gc::clamp (0, gc::core::kMaxClipsPerTrack - 1, slotIndex)];
        editorOpen = true;
        editorClipId_ = cell.clipId;
        editorTrackIndex = trackIndex;
        editorSlotIndex = slotIndex;
        editorNameDraft = gc::String::fromUTF8 (cell.name);
        editorLengthBars = cell.lengthBars;
        editorFollow = cell.follow;
        lengthPreview = 0;
        layoutRows();
        nameEditor.setVisible (true);
        nameEditor.setText (toolkitText (editorNameDraft), juce::dontSendNotification);
        nameEditor.selectAll();
        nameEditor.grabKeyboardFocus();
        repaint();
    }

    void closeEditor (bool commit)
    {
        if (commit)
            commitEditorName();
        else
            nameEditor.setVisible (false);
        editorOpen = false;
        editorClipId_ = 0;
        lengthPreview = 0;
        layoutRows();
        repaint();
    }

    void commitEditorName()
    {
        if (! editorOpen)
            return;
        const gc::String typed = fromToolkitText (nameEditor.getText()).trim();
        if (typed.isNotEmpty() && typed != editorNameDraft)
        {
            editorNameDraft = typed;
            listener.sessionClipRenameCommit (editorClipId_, typed);
        }
        nameEditor.setVisible (false);
    }

    [[nodiscard]] bool clipStillExists (std::int64_t clipId) const
    {
        for (int t = 0; t < feed.session.trackCount; ++t)
            for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
                if (feed.session.tracks[(std::size_t) t].slots[(std::size_t) s].clipId == clipId)
                    return true;
        return false;
    }

    void layoutRows()
    {
        if (! editorOpen)
        {
            nameEditor.setVisible (false);
            return;
        }
        nameEditor.setBounds (editorNameCell());
    }

    [[nodiscard]] juce::Rectangle<int> editorCardBounds() const
    {
        const auto g = geometry();
        const int cardW = gc::minOf (320, g.width - 16);
        const int cardH = 220;
        const int x = gc::clamp (8, gc::maxOf (8, g.width - cardW - 8), g.width - cardW - 8);
        const int y = gc::clamp (8, gc::maxOf (8, g.height - cardH - 8), g.height - cardH - 8);
        return { x, y, cardW, cardH };
    }
    [[nodiscard]] juce::Rectangle<int> editorNameCell() const
    {
        // S1 (hands-check 2026-12-05): the name field leaves the top-right
        // 44 px to the CLOSE cell - the two used to overlap and the child
        // TextEditor stole the close cell's clicks.
        return editorCardBounds().removeFromTop (44).withTrimmedLeft (120)
            .withTrimmedRight (44).reduced (4, 6);
    }
    [[nodiscard]] juce::Rectangle<int> editorLengthCell() const
    {
        auto body = editorCardBounds().withTrimmedTop (48);
        return body.removeFromTop (40).removeFromLeft (100).reduced (4, 4);
    }
    [[nodiscard]] juce::Rectangle<int> editorFollowCell() const
    {
        auto body = editorCardBounds().withTrimmedTop (48);
        body.removeFromTop (40);
        return body.removeFromTop (40).removeFromLeft (140).reduced (4, 4);
    }
    [[nodiscard]] juce::Rectangle<int> editorLoadCell() const
    {
        auto body = editorCardBounds().withTrimmedTop (128);
        return body.removeFromTop (40).removeFromLeft (130).reduced (4, 4);
    }
    [[nodiscard]] juce::Rectangle<int> editorRemoveCell() const
    {
        auto body = editorCardBounds().withTrimmedTop (128);
        body.removeFromTop (40);
        body.removeFromLeft (130);
        return body.removeFromTop (40).removeFromLeft (100).reduced (4, 4);
    }
    [[nodiscard]] juce::Rectangle<int> editorCloseCell() const
    {
        // S1: the HIT cell is the full 44 x 44 touch target (the paint inset
        // is editorClosePaintCell()) - never under the name field.
        return editorCardBounds().removeFromTop (44).removeFromRight (44);
    }
    [[nodiscard]] juce::Rectangle<int> editorClosePaintCell() const
    {
        return editorCloseCell().reduced (4, 6);
    }

    Listener& listener;
    Feed feed {};
    bool editorOpen = false;
    int editorTrackIndex = -1;
    int editorSlotIndex = -1;
    std::int64_t editorClipId_ = 0;
    gc::String editorNameDraft;
    int editorLengthBars = 1;
    int editorFollow = gc::core::kClipFollowNone;
    bool lengthDragArmed = false;
    int lengthDragStartY = 0;
    int lengthDragStartValue = 1;
    int lengthPreview = 0;
    int holdTrackIndex = -1;
    int holdSlotIndex = -1;
    bool holdFired = false;
    juce::TextEditor nameEditor;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SessionGrid)
};
} // namespace gc::ui

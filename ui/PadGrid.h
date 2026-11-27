#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/AssignPane.h"

namespace gc::ui
{
// CAP-4's pad grid (story 6): the shared JUCE component tree's first member
// (AD-1) — one component painting the 4x4 grid internally (rect hit-testing,
// no child pad components: the software renderer's budget is frame time), a
// bank row (8 banks) and a play/assign/mute mode row. Both shells host it.
//
// The four pad flags each render from their ONE named home (AD-24) — no flag
// has a second home anywhere:
//
//   assigned = project doc    (the shell pushes it via setAssignments; the
//                              mutations are SetPadAssignmentCommands, AD-10)
//   playing  = RT telemetry   (the shell pushes the frame's mask each poll)
//   muted    = engine state   (the shell pushes the engine frame's mask)
//   selected = UI-transient   (owned here; the last-touched pad becomes
//                              selected — owner decision, 2026-11-27)
//
// Bank and mode are UI-transient too: never persisted, never engine state.
//
// Touches: mouseDown routes through touchDown() — THE one touch entry point.
// The shells' automated latency legs drive exactly this method (never a bypass
// of the component), and every pad hit leaves through the listener's
// padGridPlayHit carrying the event's own juce::Time stamp (the OS event
// timestamp JUCE hands over) for the shell to convert with the one
// input-latency model (AD-4). The UI never synthesises musical time.
class PadGrid final : public juce::Component
                       , private AssignPane::Listener
{
public:
    enum class Mode { play, assign, mute };
    class Listener
    {
    public:
        virtual ~Listener() = default;

        // Play mode: a touch-down on a pad. `eventWallMs` is the event's own
        // juce::Time stamp in wall ms — the shell converts it into the
        // monotonic anchor timebase and through the model (AD-4).
        virtual void padGridPlayHit (int bank, int pad, juce::int64 eventWallMs) = 0;
        // Mute mode: the explicit target end-state (AD-22, never a bare
        // toggle) derived from the currently rendered mute flag.
        virtual void padGridMuteSet (int padId, bool enable) = 0;
        // Assign mode: the owner picked a library entry for the pad. The shell
        // applies the command and feeds the doc's state back via
        // setAssignments.
        virtual void padGridAssignChosen (int bank, int pad, const juce::String& hashHex) = 0;
    };

    // The doc's assignment state with its display name (the index's name —
    // AD-26: the name lives in the index, the assignment in the doc).
    struct Assignment
    {
        int bank = 0;
        int pad = 0;
        juce::String hashHex;
        juce::String name;
    };

    explicit PadGrid (Listener& listenerIn)
        : listener (listenerIn),
          assignPane (*this)
    {
        setOpaque (true);
        addAndMakeVisible (assignPane);
        assignPane.setVisible (false);
    }

    //==========================================================================
    // One-home feeds (all message-thread; each repaints only on real change).
    //==========================================================================

    // From the project doc: clears every pad, then applies each assignment.
    void setAssignments (const std::vector<Assignment>& assignments)
    {
        assignedHash.fill ({});
        assignedName.fill ({});
        for (const auto& assignment : assignments)
        {
            if (assignment.bank < 0 || assignment.bank >= gc::core::kPadBanks || assignment.pad < 0 || assignment.pad >= gc::core::kPadsPerBank)
                continue;
            const int padId = assignment.bank * gc::core::kPadsPerBank + assignment.pad;
            assignedHash[(std::size_t) padId] = assignment.hashHex;
            assignedName[(std::size_t) padId] = assignment.name;
        }
        repaint();
    }

    void setLibraryEntries (const std::vector<AssignPane::Entry>& entries)
    {
        assignPane.setEntries (entries);
    }

    void setPlayingMask (const gc::core::engine::PadMask& mask)
    {
        if (mask == playingMask)
            return;
        playingMask = mask;
        repaint();
    }

    void setMutedMask (const gc::core::engine::PadMask& mask)
    {
        if (mask == mutedMask)
            return;
        mutedMask = mask;
        repaint();
    }

    //==========================================================================
    // The one touch entry point (mouseDown routes here; the shells' automated
    // latency legs drive exactly this — never a bypass of the component).
    //==========================================================================
    void touchDown (int bankIn, int padIn, juce::int64 eventWallMs)
    {
        if (bankIn < 0 || bankIn >= gc::core::kPadBanks || padIn < 0 || padIn >= gc::core::kPadsPerBank)
            return;

        const int padId = bankIn * gc::core::kPadsPerBank + padIn;
        selectedPadId = padId;   // the last-touched pad becomes selected (owner decision, 2026-11-27)

        switch (mode)
        {
            case Mode::play:
                // Matrix row: an unassigned pad is silent by design — no
                // ingress event, no sound. The component owns the rule (its
                // assignment copy is the one the rule reads); the shells keep
                // their own hash guard as defence in depth.
                if (assignedHash[(std::size_t) padId].isNotEmpty())
                    listener.padGridPlayHit (bankIn, padIn, eventWallMs);
                break;

            case Mode::mute:
                // The explicit target end-state, from the rendered mute flag —
                // the command carries the state, never a toggle (AD-22).
                listener.padGridMuteSet (padId, ! mutedMask.test (padId));
                break;

            case Mode::assign:
                assignPane.setCaption ("Assign bank " + juce::String (bankIn) + " pad " + juce::String (padIn)
                                           + (assignedHash[(std::size_t) padId].isNotEmpty()
                                                  ? " (now: " + assignedName[(std::size_t) padId] + ")"
                                                  : " (unassigned)"));
                assignPane.setVisible (true);
                assignPane.toFront (false);
                break;
        }

        repaint();
    }

    //==========================================================================
    // juce::Component
    //==========================================================================
    void paint (juce::Graphics& g) override;
    void resized() override;

    void mouseDown (const juce::MouseEvent& event) override
    {
        const auto position = event.position.toInt();

        for (int m = 0; m < 3; ++m)
            if (modeCells[(std::size_t) m].contains (position))
            {
                setMode ((Mode) m);
                return;
            }

        for (int b = 0; b < gc::core::kPadBanks; ++b)
            if (bankCells[(std::size_t) b].contains (position))
            {
                bank = b;   // UI-transient: never persisted, never engine state (AD-24)
                repaint();
                return;
            }

        for (int p = 0; p < gc::core::kPadsPerBank; ++p)
            if (padCells[(std::size_t) p].contains (position))
            {
                touchDown (bank, p, event.eventTime.toMilliseconds());
                return;
            }
    }

    //==========================================================================
    Mode getMode() const noexcept { return mode; }

private:
    void setMode (Mode newMode)
    {
        if (mode == newMode)
            return;
        mode = newMode;
        if (mode != Mode::assign)
            assignPane.setVisible (false);
        repaint();
    }

    // AssignPane::Listener (the pane lives inside the grid — AD-1: the shared
    // component tree owns all pane choreography).
    void assignPaneChosen (const juce::String& hashHex) override
    {
        assignPane.setVisible (false);
        if (selectedPadId < 0)
            return;
        listener.padGridAssignChosen (selectedPadId / gc::core::kPadsPerBank, selectedPadId % gc::core::kPadsPerBank, hashHex);
    }

    void assignPaneCancelled() override
    {
        assignPane.setVisible (false);
    }

    Listener& listener;

    // ---- UI-transient state (AD-24) ----
    Mode mode = Mode::play;
    int bank = 0;
    int selectedPadId = -1;   // -1: nothing touched yet

    // ---- the flags' one homes ----
    std::array<juce::String, gc::core::kPadCount> assignedHash {};   // empty = unassigned (doc)
    std::array<juce::String, gc::core::kPadCount> assignedName {};
    gc::core::engine::PadMask playingMask;   // RT telemetry
    gc::core::engine::PadMask mutedMask;     // engine state

    // Geometry, computed once per resize (paint and hit-testing share it).
    juce::Rectangle<int> modeCells[3] {};
    juce::Rectangle<int> bankCells[gc::core::kPadBanks] {};
    juce::Rectangle<int> padCells[gc::core::kPadsPerBank] {};

    AssignPane assignPane;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PadGrid)
};
} // namespace gc::ui

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/AssignPane.h"
#include "base/String.h"
#include "base/Time.h"
#include "base/Math.h"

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
//   assigned = project doc    (the shell pushes it via setPrograms; the
//                              mutations are SetPadProgramCommands, AD-10)
//   playing  = RT telemetry   (the shell pushes the frame's mask each poll)
//   muted    = engine state   (the shell pushes the engine frame's mask)
//   selected = UI-transient   (owned here; the last-touched pad becomes
//                              selected — owner decision, 2026-11-27)
//
// Bank and mode are UI-transient too: never persisted, never engine state.
//
// Story 8 (AD-24): the capture tier is PROJECT state, so the grid renders it
// from a one-home feed — the shells push the doc-mirror tier (seeded before
// engine.start(), updated only from accepted SetCaptureTierCommands) — and a
// tier tap leaves through the listener (padGridTierChosen) for the shell to
// apply the ONE undoable command. The strip is the framework's TierRow
// (ui-framework §3): three segments labelled Soft 50 / Medium 90 / Hard 120,
// amber on the active one, reachable in Perform without leaving it
// (velocity-model.md §1). Changing the tier never alters recorded notes.
//
// Story 7: the assignment feed is now a PROGRAM feed (layer count + the
// choke/mute group memberships — the badge's data), so the grid shows what a
// pad will sound: how many layers stack and which groups they belong to. The
// single touch entry and the last-touched selection are unchanged.
//
// Story 12 (CAP-7): the ModeRow's FOURTH segment — NOTE mode (ui-framework
// §3). The segment is enabled only against a MELODIC pad's selection (a
// non-melodic selection renders it disabled and a tap names why — honesty
// rule, never a silent no-op). NOTE mode plays the SELECTED pad's instrument
// polyphonically: the touched pad is the KEY surface (its note =
// keyBase + bank×16 + padIndex, the chromatic mapping across banks — the
// owner decision, no scale quantisation), the INSTRUMENT pad owns the
// voice's mute/mask/recording identity (AD-18/AD-23). The touched pad's
// pressed state is local/UI-transient (the four-owners rule); the playing
// mask lights the INSTRUMENT pad (RT telemetry, unchanged). PLAY mode on a
// melodic pad sounds the same chromatic mapping (the touched pad is then
// also the instrument pad). Touches leave through the listener's
// note-qualified hit/hold pair — the shell applies the ONE ingress port.
//
// Touches: mouseDown routes through touchDown() — THE one touch entry point.
// The shells' automated latency legs drive exactly this method (never a bypass
// of the component), and every pad hit leaves through the listener's
// padGridPlayHit carrying the event's own gc::Time stamp (the OS event
// timestamp JUCE hands over) for the shell to convert with the one
// input-latency model (AD-4). The UI never synthesises musical time.
//
// Multitouch (the real mechanism, triage #7/#31): JUCE delivers ONE INDEPENDENT
// mouse event stream per touch source, so each mouseDown IS one finger —
// sixteen simultaneous touches arrive as sixteen independent mouseDowns, in
// order, none merged or dropped. No code reads a source index; per-source
// handling needs none. (The story's Implementation Notes once claimed
// event.source.getIndex(); that was wrong — this comment is the correction of
// record, matching the engine-ordered ring behind the shells' listener.)
class PadGrid final : public juce::Component
                       , private AssignPane::Listener
{
public:
    enum class Mode { play, assign, mute, note };   // story 12: the ModeRow's fourth segment (ui-framework §3)

    // Story 8: the TierRow's three segments, their values the LOCKED tier
    // constants (AD-8 — the component invents no numbers; the loader and the
    // command read the same values).
    static constexpr int tierVelocities[3] { gc::core::kCaptureTierSoftVelocity,
                                             gc::core::kCaptureTierMediumVelocity,
                                             gc::core::kCaptureTierHardVelocity };

    [[nodiscard]] static bool isTierVelocity (int velocity) noexcept
    {
        return velocity == tierVelocities[0] || velocity == tierVelocities[1] || velocity == tierVelocities[2];
    }

    class Listener
    {
    public:
        virtual ~Listener() = default;

        // Play mode: a touch-down on a pad. `eventWallMs` is the event's own
        // gc::Time stamp in wall ms — the shell converts it into the
        // monotonic anchor timebase and through the model (AD-4).
        virtual void padGridPlayHit (int bank, int pad, std::int64_t eventWallMs) = 0;
        // Mute mode: the explicit target end-state (AD-22, never a bare
        // toggle) derived from the commanded-overlay mask (the loopback-1
        // mute design — see the comment at touchDown's mute branch).
        virtual void padGridMuteSet (int padId, bool enable) = 0;
        // Assign mode: the owner picked a library entry for the pad. The shell
        // applies the SetPadProgramCommand (one layer with the documented
        // defaults) and feeds the doc's state back via setPrograms.
        virtual void padGridAssignChosen (int bank, int pad, const gc::String& hashHex) = 0;
        // Story 8: the owner tapped a tier segment. `velocity` is that
        // segment's LOCKED tier value (Constants.h — the component invents no
        // numbers); the shell applies the one undoable SetCaptureTierCommand
        // and feeds the doc's state back via setCaptureTier.
        virtual void padGridTierChosen (int velocity) = 0;
        // Story 10 (note repeat): the pad's HOLD state — a play-mode
        // touch-down on an assigned pad marks it held and its release marks
        // it released (the hit itself rides the ONE ingress path; the hold is
        // the note-repeat scheduler's input, an engine command of the
        // padMuteSet pattern). The shell fills the refire velocity.
        virtual void padGridPadHeld (int padId, bool held, std::int64_t eventWallMs) = 0;
        // Story 12: the note-qualified hit — PLAY mode on a melodic pad (the
        // touched pad is its own instrument) and NOTE mode's every touch (the
        // SELECTED pad is the instrument; the touched pad only the key
        // surface). `instrumentPadId` owns the voice's mute/mask/recording
        // identity; `note` is the chromatic key the touch maps to. The shell
        // converts the stamp with the ONE input-latency model (AD-4) and
        // enters through the note-qualified ingress (AD-23).
        virtual void padGridNoteHit (int instrumentPadId, int note, std::int64_t eventWallMs) = 0;
        // Story 12: the note hold/release pair — the note-repeat scheduler's
        // note-qualified input, and the release half is the note-off (the
        // loop's sustain ends; the shared amp envelope releases).
        virtual void padGridNoteHeld (int instrumentPadId, int note, bool held, std::int64_t eventWallMs) = 0;
    };

    // The doc's program state for one pad, with its display name (the index's
    // name for the first layer — AD-26: the name lives in the index, the
    // program in the doc).
    struct ProgramInfo
    {
        int bank = 0;
        int pad = 0;
        int layerCount = 0;      // 0 = the pad carries no program (unassigned)
        gc::String name;
        // The distinct choke/mute memberships across the pad's layers (the
        // badge's data; each value is 0..kChokeGroups/kMuteGroups, 0 excluded).
        std::vector<int> chokeGroups;
        std::vector<int> muteGroups;
        // Story 12 (appended: the positional aggregate initialisers above
        // keep their shape) — the kind discriminator + the melodic
        // instrument's facts: the NOTE segment's enable truth, the melodic
        // badge and the chromatic mapping's base (the lowest zone's keyLow;
        // 0 for drums).
        int kind = gc::core::kPadProgramKindDrum;
        int zoneCount = 0;
        int keyBase = 0;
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

    // From the project doc: clears every pad, then applies each program. The
    // copy is guarded: an unchanged feed repaints nothing (the 10 Hz tick
    // pushes the same state).
    void setPrograms (const std::vector<ProgramInfo>& programs)
    {
        // The guarded-repaint contract: compare the incoming shape against a
        // snapshot of the CURRENT arrays BEFORE clearing them - otherwise the
        // one push that actually changes the display (the full clear after the
        // last layer is removed) would compare against cleared arrays, set no
        // `changed`, and leave the grid painting stale state.
        const std::array<int, gc::core::kPadCount> previousLayerCount = assignedLayerCount;
        const std::array<gc::String, gc::core::kPadCount> previousName = assignedName;
        const std::array<gc::String, gc::core::kPadCount> previousChoke = assignedChokeGroups;
        const std::array<gc::String, gc::core::kPadCount> previousMute = assignedMuteGroups;
        const std::array<int, gc::core::kPadCount> previousPayload = assignedPayloadCount;   // layers XOR zones
        const std::array<int, gc::core::kPadCount> previousKeyBase = assignedKeyBase;

        bool changed = false;
        assignedLayerCount.fill (0);
        assignedName.fill ({});
        assignedChokeGroups.fill ({});
        assignedMuteGroups.fill ({});
        assignedPayloadCount.fill (0);
        assignedKeyBase.fill (0);
        assignedKind.fill (gc::core::kPadProgramKindDrum);
        for (const auto& program : programs)
        {
            if (program.bank < 0 || program.bank >= gc::core::kPadBanks || program.pad < 0 || program.pad >= gc::core::kPadsPerBank)
                continue;
            const int padId = program.bank * gc::core::kPadsPerBank + program.pad;
            const gc::String chokeJoined = joinedGroups (program.chokeGroups, gc::core::kChokeGroups);
            const gc::String muteJoined = joinedGroups (program.muteGroups, gc::core::kMuteGroups);
            assignedLayerCount[(std::size_t) padId] = program.layerCount;
            assignedName[(std::size_t) padId] = program.name;
            assignedChokeGroups[(std::size_t) padId] = chokeJoined;
            assignedMuteGroups[(std::size_t) padId] = muteJoined;
            assignedKind[(std::size_t) padId] = program.kind;
            assignedPayloadCount[(std::size_t) padId] = program.kind == gc::core::kPadProgramKindMelodic
                                                            ? program.zoneCount : program.layerCount;
            assignedKeyBase[(std::size_t) padId] = program.keyBase;
        }
        // The repaint decision: EVERY pad's previous shape against its final
        // one (the snapshot taken before the clear) — a pad that persisted,
        // appeared or vanished all read as changes here, so a full clear
        // repaints too.
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
            if (previousLayerCount[(std::size_t) padId] != assignedLayerCount[(std::size_t) padId]
                || previousName[(std::size_t) padId] != assignedName[(std::size_t) padId]
                || previousChoke[(std::size_t) padId] != assignedChokeGroups[(std::size_t) padId]
                || previousMute[(std::size_t) padId] != assignedMuteGroups[(std::size_t) padId]
                || previousPayload[(std::size_t) padId] != assignedPayloadCount[(std::size_t) padId]
                || previousKeyBase[(std::size_t) padId] != assignedKeyBase[(std::size_t) padId])
                changed = true;
        if (changed)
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

    // The engine's mute mask: the DISPLAY truth (the MUTED rendering) and the
    // confirmation of the commanded-overlay mask below — never the derivation
    // source (loopback-1, triage #26).
    void setMutedMask (const gc::core::engine::PadMask& mask)
    {
        if (mask == mutedMask)
            return;
        mutedMask = mask;
        repaint();
    }

    // Story 18 (AD-12/AD-21): the playback-only performance-disabled outline —
    // the grid is still shown (playback review) but live hits are refused by
    // the engine; this is the visible surface, not the enforcement. Changes no
    // geometry (the cell rects and touch targets stay identical).
    void setPerformanceDisabled (bool disabled)
    {
        if (disabled == performanceDisabled)
            return;
        performanceDisabled = disabled;
        repaint();
    }
    [[nodiscard]] bool isPerformanceDisabled() const noexcept { return performanceDisabled; }

    // Story 8: the capture tier's one-home feed (AD-24) — the shells push the
    // doc-mirror tier. Guarded like the other feeds: an unchanged or
    // out-of-set value repaints nothing (the shells only feed accepted
    // SetCaptureTierCommand values; the set rule is the loader's).
    void setCaptureTier (int velocity)
    {
        if (velocity == captureTierVelocity || ! isTierVelocity (velocity))
            return;
        captureTierVelocity = velocity;
        repaint();
    }

    // Story 16a (D6): the banks' display names — PROJECT state fed by the
    // shells (the doc-mirror; the pack import's ImportPadKitCommand wrote
    // them). An empty name renders "Bank N" (the BankRow's rule); a guarded
    // feed repaints only on a real change.
    void setBankNames (const std::array<gc::String, gc::core::kPadBanks>& names)
    {
        if (names == bankNames_)
            return;
        bankNames_ = names;
        repaint();
    }

    //==========================================================================
    // The one touch entry point (mouseDown routes here; the shells' automated
    // latency legs drive exactly this — never a bypass of the component).
    //==========================================================================
    void touchDown (int bankIn, int padIn, std::int64_t eventWallMs)
    {
        if (bankIn < 0 || bankIn >= gc::core::kPadBanks || padIn < 0 || padIn >= gc::core::kPadsPerBank)
            return;

        const int padId = bankIn * gc::core::kPadsPerBank + padIn;
        // The last-touched pad becomes selected (owner decision, 2026-11-27)
        // — EXCEPT a NOTE-mode key touch: the touched pad there is the KEY
        // surface, never a selection (the story-12 touch identity — the
        // instrument pad owns the hit; the selection must keep pointing at
        // the instrument or the second key touch would play a different,
        // unassigned pad). Restored before the note branch's gate reads it.
        const int selectedBefore = selectedPadId;
        selectedPadId = padId;

        switch (mode)
        {
            case Mode::play:
                // Matrix row: an unassigned pad is silent by design — no
                // ingress event, no sound. The component owns the rule (its
                // program copy is the one the rule reads); the shells keep
                // their own layer-count guard as defence in depth.
                if (isMelodicPad (padId))
                {
                    // Story 12: a melodic pad's play hit is NOTE-QUALIFIED —
                    // the touched pad is its own instrument, the note is the
                    // pad's chromatic key (keyBase + padId — the same mapping
                    // NOTE mode plays). The hold rides the note (the repeat's
                    // pitch identity + the note-off release).
                    const int note = mappedNote (bankIn, padIn);
                    listener.padGridNoteHit (padId, note, eventWallMs);
                    if (! heldMask.test (padId))
                    {
                        heldMask.set (padId);
                        heldNoteForPad[(std::size_t) padId] = note;
                        heldInstrumentForPad[(std::size_t) padId] = padId;
                        listener.padGridNoteHeld (padId, note, true, eventWallMs);
                    }
                }
                else if (assignedLayerCount[(std::size_t) padId] > 0)
                {
                    listener.padGridPlayHit (bankIn, padIn, eventWallMs);
                    // Story 10: the hold rides the hit (an assigned pad in
                    // play mode) — the release path clears it. A held set is
                    // harmless while note repeat is off (the mask is the
                    // repeat scheduler's input; the repeats consume only
                    // when the transport plays AND note repeat is enabled).
                    // The drum hold's note sentinel: the release reports the
                    // drum pair, never the note-qualified one.
                    if (! heldMask.test (padId))
                    {
                        heldMask.set (padId);
                        heldNoteForPad[(std::size_t) padId] = -1;
                        listener.padGridPadHeld (padId, true, eventWallMs);
                    }
                }
                break;

            case Mode::note:
            {
                // Story 12: NOTE mode plays the SELECTED pad's instrument
                // polyphonically; the touched pad is the KEY surface — the
                // selection RETAINS the instrument pad (the touch identity
                // above). The segment's enable truth is the selected pad's
                // kind — a touch against a non-melodic selection names why
                // (honesty rule), never a silent no-op.
                selectedPadId = selectedBefore;
                if (! isMelodicPad (selectedPadId))
                {
                    noteDisabledReason = noteDisabledReasonFor (selectedPadId);
                    repaint();
                    break;
                }
                noteDisabledReason = {};
                const int note = mappedNote (bankIn, padIn);
                notePressedMask.set (padId);   // the touched pad's pressed state: local/UI-transient
                lastNoteKeyPadId = padId;      // the release's fallback target (the key surface)
                listener.padGridNoteHit (selectedPadId, note, eventWallMs);
                if (! heldMask.test (padId))
                {
                    heldMask.set (padId);
                    heldNoteForPad[(std::size_t) padId] = note;
                    heldInstrumentForPad[(std::size_t) padId] = selectedPadId;
                    listener.padGridNoteHeld (selectedPadId, note, true, eventWallMs);
                }
                break;
            }

            case Mode::mute:
            {
                // Loopback-1 mute design (triage #26): the explicit target
                // derives from the state the component last COMMANDED — this
                // commanded-overlay mask — never from the possibly-stale
                // rendered telemetry mask (the engine applies in ~1-2 ms but
                // the UI sees it at the next ~10 Hz tick; a double-tap inside
                // that window must toggle the intended state, not re-send the
                // first one). The overlay updates with every command issued
                // here. The engine's mask is the display truth and confirms
                // the command when it lands; a command LOST to a port refusal
                // leaves at most one-toggle of overlay desync, and because
                // every command carries an explicit target end-state (AD-22),
                // the next tap's redundant set/clear is a no-op on the engine
                // — it self-heals, never toggles against the user.
                const bool enable = ! commandedMask.test (padId);
                listener.padGridMuteSet (padId, enable);
                if (enable)
                    commandedMask.set (padId);
                else
                    commandedMask.clear (padId);
                break;
            }

            case Mode::assign:
                assignPane.setCaption ("Assign bank " + gc::String (bankIn) + " pad " + gc::String (padIn)
                                           + (assignedLayerCount[(std::size_t) padId] > 0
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
        // Triage #30: only the primary button is a pad touch. A right-click
        // (or any other button) does nothing — on the Windows test bed a
        // non-left mouseDown would otherwise fire an audible hit.
        if (! event.mods.isLeftButtonDown())
            return;

        const auto position = event.position.toInt();

        for (int m = 0; m < 4; ++m)
            if (modeCells[(std::size_t) m].contains (position))
            {
                setMode ((Mode) m);
                return;
            }

        for (int b = 0; b < gc::core::kPadBanks; ++b)
            if (bankCells[(std::size_t) b].contains (position))
            {
                bank = b;   // UI-transient: never persisted, never engine state (AD-24)
                // A bank switch orphans the open assign pane (its caption and
                // selection target a pad of the previously displayed bank):
                // close it, so an assignment can never be confirmed onto an
                // unseen pad. The next assign-mode touch re-opens it over the
                // new bank's grid.
                assignPane.setVisible (false);
                repaint();
                return;
            }

        // Story 8: a tier-segment tap leaves through the listener with the
        // segment's LOCKED value — the shell applies the one undoable command
        // (AD-10) and feeds the accepted tier back. The component never
        // mutates project state itself. A re-tap of the ALREADY-ACTIVE tier is
        // not a selection: it fires nothing (a no-op SetCaptureTierCommand
        // would push a no-op undo entry — the story-7 unchanged-commit
        // discipline).
        for (int t = 0; t < 3; ++t)
            if (tierCells[(std::size_t) t].contains (position))
            {
                if (tierVelocities[(std::size_t) t] != captureTierVelocity)
                    listener.padGridTierChosen (tierVelocities[(std::size_t) t]);
                return;
            }

        for (int p = 0; p < gc::core::kPadsPerBank; ++p)
            if (padCells[(std::size_t) p].contains (position))
            {
                touchDown (bank, p, event.eventTime.toMilliseconds());
                return;
            }
    }

    // Story 10 (note repeat): the touch's release — the pad under the pointer
    // if it is locally held, else the last-touched pad if it is (a release
    // that lands outside the pad grid releases the touched pad, so a hold can
    // never stick). Multi-touch caveat: each mouseUp releases ONE held pad
    // (the one under the pointer, else the most recent touch) — with more
    // fingers than releases a hold waits for its own release tap (re-tapping
    // the pad clears it on the next release — self-healing, never a stuck
    // repeat).
    void mouseUp (const juce::MouseEvent& event) override
    {
        const auto position = event.position.toInt();
        const std::int64_t eventWallMs = event.eventTime.toMilliseconds();
        for (int p = 0; p < gc::core::kPadsPerBank; ++p)
            if (padCells[(std::size_t) p].contains (position))
            {
                releasePadHeld (bank * gc::core::kPadsPerBank + p, eventWallMs);
                return;
            }
        // The release outside the grid releases the LAST-TOUCHED pad. Story
        // 12: in NOTE mode that is the touched KEY pad (the selection
        // retains the instrument — the key surface is not a selection), so
        // the fallback prefers the last note key when the selection itself
        // holds nothing.
        if (! heldMask.test (selectedPadId) && lastNoteKeyPadId >= 0)
        {
            releasePadHeld (lastNoteKeyPadId, eventWallMs);
            return;
        }
        releasePadHeld (selectedPadId, eventWallMs);
    }

    //==========================================================================
    Mode getMode() const noexcept { return mode; }
    // The last-touched pad's id (UI-transient, owner decision 2026-11-27) —
    // the shells' editor feed mirrors it. -1: nothing touched yet.
    [[nodiscard]] int getSelectedPadId() const noexcept { return selectedPadId; }
    // Story 8: the fed capture tier — the ACTIVE segment's value (the
    // doc-mirror tier the shells push; Medium until fed).
    [[nodiscard]] int getCaptureTier() const noexcept { return captureTierVelocity; }
    // Story 12: the NOTE segment's enable truth (the selected pad's kind) —
    // the headless tests pin the gate and the chromatic mapping.
    [[nodiscard]] bool isNoteModeAvailable() const noexcept
    {
        return selectedPadId >= 0 && isMelodicPad (selectedPadId);
    }
    // The chromatic mapping (documented once): the instrument's lowest mapped
    // key sits on bank-0 pad 0, +1 semitone per pad, banks extending upward —
    // no scale quantisation, no root-key dialog (the zone's keyLow is the
    // root; the mapping is derivable from the zones alone). Upper banks'
    // keys clamp into the 0..127 MIDI domain at the mapping (the documented
    // clamp pattern's own class — the zone-select's nearest-boundary clamp
    // composes with it), so a mapped key is never a dead note the port
    // refuses.
    [[nodiscard]] int mappedNote (int bankIn, int padIn) const noexcept
    {
        const int instrument = mode == Mode::note ? selectedPadId : bankIn * gc::core::kPadsPerBank + padIn;
        const int keyBase = instrument >= 0 && instrument < gc::core::kPadCount
                                ? assignedKeyBase[(std::size_t) instrument] : 0;
        return gc::clamp (gc::core::kMinNote, gc::core::kMaxNote,
                             keyBase + bankIn * gc::core::kPadsPerBank + padIn);
    }
    // The disabled tap's reason (the honesty rule's surface; empty when none).
    [[nodiscard]] const gc::String& noteModeDisabledReason() const noexcept { return noteDisabledReason; }
    // Story 12: the touched KEY pad's local pressed echo (the notePressedMask's
    // observer — UI-transient, cleared on the release; the headless tests'
    // seam, the getSelectedPadId precedent).
    [[nodiscard]] bool isNotePressed (int padId) const noexcept { return notePressedMask.test (padId); }

private:
    bool performanceDisabled = false;   // story 18: playback-only outline (never the enforcement)
    void setMode (Mode newMode)
    {
        if (mode == newMode)
            return;
        mode = newMode;
        if (mode != Mode::assign)
            assignPane.setVisible (false);
        // The NOTE segment's tap: entering against a non-melodic selection
        // NAMES why right on the tap (the honesty rule — the disabled
        // segment's tap is never a silent no-op); any other transition clears.
        noteDisabledReason = (mode == Mode::note && ! isNoteModeAvailable())
                                 ? noteDisabledReasonFor (selectedPadId) : gc::String();
        repaint();
    }

    // The disabled NOTE state's reason (built once — the touch path and the
    // mode-entry gate share it).
    [[nodiscard]] gc::String noteDisabledReasonFor (int padId) const
    {
        return gc::String ("NOTE: pad ") + gc::String (padId)
                   + " has no melodic program ("
                   + (padId >= 0 && padId < gc::core::kPadCount
                          && assignedPayloadCount[(std::size_t) padId] > 0
                              ? gc::String ("drum program") : gc::String ("unassigned"))
                   + ") - assign zones in the Program pane first";
    }

    // Story 12: the pad's melodic truth — kind melodic AND a zone payload
    // (the payload counts are the feed's; an empty melodic record never
    // persists, the loader refuses it).
    [[nodiscard]] bool isMelodicPad (int padId) const noexcept
    {
        return padId >= 0 && padId < gc::core::kPadCount
                    && assignedKind[(std::size_t) padId] == gc::core::kPadProgramKindMelodic
                    && assignedPayloadCount[(std::size_t) padId] > 0;
    }

    // Story 12: the NOTE mode's touched key's last pad id — the release's
    // fallback target (the mouseUp outside the grid releases the KEY pad,
    // never the instrument pad the selection retains).
    int lastNoteKeyPadId = -1;

    // Story 12: the NOTE mode's held touch's instrument pad (the release
    // reports the SAME instrument pad the hold reported — the touched pad is
    // only the key surface; -1 = the drum pair).
    std::array<int, gc::core::kPadCount> heldInstrumentForPad {};

    // Story 10: the hold's release half — a locally-held pad's release hands
    // the shell the explicit held=false target (the engine command clears the
    // mask; the repeats stop with it). Story 12: a NOTE hold's release also
    // carries the note + the instrument pad (the shell sends the note-off —
    // the loop's sustain ends and the shared amp envelope releases).
    void releasePadHeld (int padId, std::int64_t eventWallMs = 0)
    {
        if (padId < 0 || padId >= gc::core::kPadCount || ! heldMask.test (padId))
            return;
        heldMask.clear (padId);
        const int note = heldNoteForPad[(std::size_t) padId];
        const int instrumentPadId = heldInstrumentForPad[(std::size_t) padId];
        heldNoteForPad[(std::size_t) padId] = -1;
        heldInstrumentForPad[(std::size_t) padId] = -1;
        if (note >= 0)
            listener.padGridNoteHeld (instrumentPadId, note, false, eventWallMs);
        else
            listener.padGridPadHeld (padId, false, eventWallMs);
        notePressedMask.clear (padId);
        repaint();
    }

    // The badge's group tag: the distinct memberships, comma-joined ("C1,3" /
    // "M2"), reading the persisted range constants (AD-8: no hand-written
    // bound — a value outside 1..kMax can never appear because the loader and
    // the commands enforce the ranges).
    [[nodiscard]] static gc::String joinedGroups (const std::vector<int>& groups, int maxGroup)
    {
        gc::String text;
        for (int group : groups)
        {
            if (group <= 0 || group > maxGroup)   // the persisted 1..kMax range (0 = none)
                continue;
            if (text.isNotEmpty())
                text << ",";
            text << gc::String (group);
        }
        return text;
    }

    // AssignPane::Listener (the pane lives inside the grid — AD-1: the shared
    // component tree owns all pane choreography).
    void assignPaneChosen (const gc::String& hashHex) override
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

    // The loopback-1 mute derivation source: the state this component last
    // COMMANDED, per pad (see the mute branch's comment). UI-held; the engine's
    // telemetry mask confirms it and is the display truth.
    gc::core::engine::PadMask commandedMask;

    // Story 10: the locally-tracked held pads (the release path's source) —
    // the engine's held mask is the repeat scheduler's state; this is the
    // component's own bookkeeping of what it reported. Story 12:
    // heldNoteForPad remembers the held touch's NOTE (-1 = a drum hold — the
    // release reports the drum pair; >= 0 the note-qualified pair).
    gc::core::engine::PadMask heldMask;
    std::array<int, gc::core::kPadCount> heldNoteForPad {};

    // Story 12: the NOTE mode's touched-key pressed state — UI-transient
    // (AD-24: the four-owners rule; the playing mask lights the INSTRUMENT
    // pad from RT telemetry, this mask is the touched KEY pad's local echo).
    gc::core::engine::PadMask notePressedMask;
    // The disabled NOTE segment's tap reason (the honesty rule's visible
    // surface; cleared on a mode change or an enabled entry).
    gc::String noteDisabledReason;

    // The flags' one homes ----
    std::array<int, gc::core::kPadCount> assignedLayerCount {};        // 0 = unassigned (doc)
    std::array<gc::String, gc::core::kPadCount> assignedName {};
    std::array<gc::String, gc::core::kPadCount> assignedChokeGroups {};
    std::array<gc::String, gc::core::kPadCount> assignedMuteGroups {};
    // Story 12: the kind/payload/key-base columns of the program feed — the
    // NOTE segment's enable truth, the melodic badge and the chromatic base.
    std::array<int, gc::core::kPadCount> assignedKind {};
    std::array<int, gc::core::kPadCount> assignedPayloadCount {};
    std::array<int, gc::core::kPadCount> assignedKeyBase {};
    gc::core::engine::PadMask playingMask;   // RT telemetry
    gc::core::engine::PadMask mutedMask;     // engine state

    // Story 8: the capture tier's display mirror (PROJECT state fed by the
    // shells — the grid renders it, never owns it).
    int captureTierVelocity = gc::core::kDefaultCaptureVelocity;

    // Story 16a (D6): the banks' display-name mirror (PROJECT state fed by
    // the shells — the BankRow renders it; empty renders "Bank N").
    std::array<gc::String, gc::core::kPadBanks> bankNames_ {};

    // Geometry, computed once per resize (paint and hit-testing share it).
    juce::Rectangle<int> modeCells[4] {};   // story 12: the ModeRow's four segments
    juce::Rectangle<int> bankCells[gc::core::kPadBanks] {};
    juce::Rectangle<int> tierCells[3] {};
    juce::Rectangle<int> padCells[gc::core::kPadsPerBank] {};

    AssignPane assignPane;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PadGrid)
};
} // namespace gc::ui

#pragma once

#include <juce_core/juce_core.h>

namespace gc::core::undo
{
// AD-17: save, autosave and export begin only at command-quiescent points — no
// command mid-application. A serialization requested while the gate is held is
// deferred at the gate and applied at the next quiescent point (logged with a
// reason by the requester).
//
// Story 3 is single-threaded: plain counters and strings are correct here. The
// engine stories (AD-3) move command traffic onto the SPSC channel; the gate
// discipline itself — hold while applying, evaluate requests at quiescence —
// carries over unchanged.
class QuiescenceGate
{
public:
    void beginCommand() { ++commandsInFlight_; }

    void endCommand()
    {
        jassert (commandsInFlight_ > 0);
        if (commandsInFlight_ > 0)
            --commandsInFlight_;
    }

    [[nodiscard]] bool isQuiescent() const { return commandsInFlight_ == 0 && holdCount_ == 0; }

    //==========================================================================
    // Story 10 (AD-17): an engine-held quiescence hold while a capture session
    // is pending commit — the take must commit (or be cancelled) before any
    // serialization may begin. The hold makes isQuiescent() false, so the
    // autosave skips and retries on a later tick, and a manual save refuses
    // naming the reason (holdReason() below). The reason is a plain enum read
    // cross-thread by the save path — the same ledgered gate-counter class
    // (story-6 ledger: the plain counters are already cross-thread in
    // practice; the hold spans whole takes, so the window is not the issue).
    //==========================================================================
    enum class HoldReason : int { none = 0, capturePending = 1 };

    void beginHold (HoldReason reason)
    {
        ++holdCount_;
        holdReason_ = reason;
    }

    void endHold()
    {
        if (holdCount_ > 0)
            --holdCount_;
        if (holdCount_ == 0)
            holdReason_ = HoldReason::none;
    }

    [[nodiscard]] HoldReason holdReason() const { return holdCount_ > 0 ? holdReason_ : HoldReason::none; }

    // The deferred-request latches: which serializations were deferred mid-command,
    // applied at the next quiescent point (the explicit save before the autosave).
    // Two booleans, so a second deferred request can never silently overwrite the
    // first; close() clears them (a deferred request must not fire against the
    // next open's tick).
    void deferSave() { deferredSave_ = true; }
    void deferAutosave() { deferredAutosave_ = true; }
    [[nodiscard]] bool hasDeferredSave() const { return deferredSave_; }
    [[nodiscard]] bool hasDeferredAutosave() const { return deferredAutosave_; }
    [[nodiscard]] bool hasDeferredRequest() const { return deferredSave_ || deferredAutosave_; }
    [[nodiscard]] bool takeDeferredSave() { const bool was = deferredSave_; deferredSave_ = false; return was; }
    [[nodiscard]] bool takeDeferredAutosave() { const bool was = deferredAutosave_; deferredAutosave_ = false; return was; }
    void clearDeferredRequests() { deferredSave_ = false; deferredAutosave_ = false; }

    // RAII guard: holds the gate for one command application (UndoStack::push).
    class ScopedCommand
    {
    public:
        explicit ScopedCommand (QuiescenceGate& gateIn)
            : gate (gateIn)
        {
            gate.beginCommand();
        }

        ~ScopedCommand() { gate.endCommand(); }

        ScopedCommand (const ScopedCommand&) = delete;
        ScopedCommand& operator= (const ScopedCommand&) = delete;

    private:
        QuiescenceGate& gate;
    };

private:
    int commandsInFlight_ = 0;
    int holdCount_ = 0;
    HoldReason holdReason_ = HoldReason::none;
    bool deferredSave_ = false;
    bool deferredAutosave_ = false;
};
} // namespace gc::core::undo

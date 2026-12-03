#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include <memory>

#include "Constants.h"
#include "dsp/Effects.h"
#include "engine/EngineSnapshot.h"

namespace gc::core::engine
{
// AD-5: the fixed-capacity mixer graph — kMaxTracks strips (gain/pan from the
// doc's values, formulas on SnapshotStrip) → the strip's typed insert chain
// (4 slots, slot order = chain order, after the fader and before the send
// split) → master; the 4 send buses run their FIXED-FUNCTION returns (D2: A
// reverb, B delay, C filter, D saturation — post-fader at kSendReturnGain) and
// the master applies its two insert slots after them. Every accumulator and
// every effect instance is a preallocated member: the render path performs no
// allocation, no locking, no blocking (AD-3), and the per-sub-block
// accumulation order is fixed (AD-7).
//
// Routing: voices render into their PROGRAM's strip (a trigger whose track has
// no strip — over-budget or unknown — routes straight to master, so it is
// still audible and deterministic); the metronome voice renders straight to
// master, outside the user budget (AD-5). Splits are post-fader.
//
// Story 13 (D4): mute/solo are ENGINE state riding the snapshot's strip flags;
// a muted (or non-soloed while any solo) strip's DRY + SEND contributions are
// silenced, but the send-return instances keep their state — the send-to-return
// tail continues after the source is silent (CAP-12's success clause).
//
// Story 13 (AD-5): every insert slot preallocates one instance per built-in
// type (all six live here); the slot's snapshot row selects the variant, a
// type switch (stateStamp change) resets the newly-selected instance at the
// buffer boundary, and a parameter-only edit never resets the DSP tail.
class MixerGraph
{
public:
    MixerGraph();

    // RT (sub-block start): zero every accumulator for `frames` frames.
    void clear (int frames) noexcept;

    // RT (voice render): add one sample into a strip's accumulator; a negative
    // strip index routes straight to master.
    void addToStrip (int stripIndex, int channel, int frame, float sample) noexcept;

    // RT (metronome): add one sample straight to the master accumulator.
    void addToMaster (int channel, int frame, float sample) noexcept;

    // RT (sub-block end): strips → fader gain → the insert chain → send split →
    // master → the send returns' fixed-function effects → the master's insert
    // chain → write every output channel of the buffer's
    // [bufferOffset, bufferOffset + frames) frames.
    void process (juce::AudioBuffer<float>& buffer, const EngineSnapshot& snapshot,
                  int bufferOffset, int frames) noexcept;

    //==========================================================================
    // Story 16 (CAP-13/AD-16): the stem tap — OFF on the live path (the
    // exporter turns it on for its own render pass). When enabled, each
    // strip's post-fader/post-insert contribution (exactly what that strip
    // hands the master bus, BEFORE the send returns and the master inserts) is
    // copied into a preallocated per-strip accumulator inside process(); the
    // reading side copies it straight after (off the accumulation loop).
    // Master-routed voices never enter a strip, so a Master-only pad sounds in
    // the mix and in no stem (the card states it). A disabled tap writes
    // nothing — the live render is untouched (AD-7's golden identity).
    //==========================================================================
    void setStemCapture (bool enabled) noexcept { stemCapture_ = enabled; }

    // RT (sub-block end, after process): copy strip `stripIndex`'s captured
    // contribution for this sub-block. `frames` matches the process() call.
    void readStemBlock (int stripIndex, float* left, float* right, int frames) const noexcept;

private:
    // One slot's preallocated per-type instance table (AD-5: one instance per
    // built-in type per slot; the row's type selects one) plus the slot's
    // fixed-size delay/reverb ring state (the pinned per-slot budget in
    // Constants.h — shared by the slot's variants, reset on a type switch).
    struct SlotInstances
    {
        dsp::Effect variants[gc::core::kEffectTypeCount];
        dsp::DelayState delay;
        dsp::ReverbState reverb;
        std::uint32_t appliedStamp = 0;   // the stateStamp the table was last prepared for
        int appliedType = gc::core::kEffectNone;

        SlotInstances() noexcept;   // zeroed once at construction (out of line — MSVC's
                                    // optimizer exhausts its heap materialising the
                                    // 22 MB aggregate's default member initializers at /O2)
    };

    // The reserved state block (AD-5: reservation happens ONCE at
    // construction — heap, off the RT path; the render path never allocates).
    // Heap rather than a member: the ~22 MB pinned budget must not live on an
    // embedder's stack (the Engine is constructed as a value).
    struct StateBlock
    {
        SlotInstances stripSlots[gc::core::kMaxTracks][gc::core::kMaxInsertsPerTrack];
        SlotInstances masterSlots[gc::core::kMaxMasterInserts];
        SlotInstances returnSlots[gc::core::kMaxSendBuses];

        StateBlock() noexcept;   // the arrays' default construction zeroes each slot
    };

    // RT: prepare one slot's table for its snapshot row (type switches reset
    // the newly-selected variant at this buffer boundary — AD-5).
    void prepareSlot (SlotInstances& slot, const SnapshotInsert& row) noexcept;

    float strips_[gc::core::kMaxTracks][2][gc::core::kEngineSubBlockFrames] {};
    float sends_[gc::core::kMaxSendBuses][2][gc::core::kEngineSubBlockFrames] {};
    float master_[2][gc::core::kEngineSubBlockFrames] {};
    // Story 16: the stem tap's preallocated accumulator (AD-5: fixed capacity,
    // never allocated on the render path; written only while enabled).
    float stems_[gc::core::kMaxTracks][2][gc::core::kEngineSubBlockFrames] {};
    bool stemCapture_ = false;

    std::unique_ptr<StateBlock> state_;   // reserved once (AD-5)
    bool returnsPrepared_ = false;   // the fixed returns prepare once (their rows never change)
};
} // namespace gc::core::engine

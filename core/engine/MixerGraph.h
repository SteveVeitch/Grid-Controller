#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include "Constants.h"
#include "engine/EngineSnapshot.h"

namespace gc::core::engine
{
// AD-5: the fixed-capacity mixer graph — kMaxTracks strips (gain/pan from the
// doc's values, formulas on SnapshotStrip) → the reserved insert slots (pure
// passthrough until story 14 preallocates per-type effect instances) → master;
// the 4 send buses with their returns summed to master. Every accumulator is a
// preallocated member: the render path performs no allocation, no locking, no
// blocking (AD-3), and the per-sub-block accumulation order is fixed (AD-7).
//
// Routing: voices render into their track's strip accumulator (a trigger whose
// track has no strip — over-budget or unknown — routes straight to master, so it
// is still audible and deterministic); the metronome voice renders straight to
// master, outside the user budget (AD-5). Splits are post-fader: strip out goes
// to master and, scaled by each send gain, to its bus; each bus sums to master
// at kSendReturnGain.
class MixerGraph
{
public:
    // RT (sub-block start): zero every accumulator for `frames` frames.
    void clear (int frames) noexcept;

    // RT (voice render): add one sample into a strip's accumulator; a negative
    // strip index routes straight to master.
    void addToStrip (int stripIndex, int channel, int frame, float sample) noexcept;

    // RT (metronome): add one sample straight to the master accumulator.
    void addToMaster (int channel, int frame, float sample) noexcept;

    // RT (sub-block end): strips → insert passthrough → send split → master →
    // send returns → master insert passthrough → write every output channel of
    // the buffer's [bufferOffset, bufferOffset + frames) frames.
    void process (juce::AudioBuffer<float>& buffer, const EngineSnapshot& snapshot,
                  int bufferOffset, int frames) noexcept;

private:
    float strips_[kMaxTracks][2][kEngineSubBlockFrames] {};
    float sends_[kMaxSendBuses][2][kEngineSubBlockFrames] {};
    float master_[2][kEngineSubBlockFrames] {};
};
} // namespace gc::core::engine

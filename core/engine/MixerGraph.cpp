#include "engine/MixerGraph.h"

namespace gc::core::engine
{
void MixerGraph::clear (int frames) noexcept
{
    for (auto& strip : strips_)
        for (auto& channel : strip)
            for (int f = 0; f < frames; ++f)
                channel[f] = 0.0f;

    for (auto& bus : sends_)
        for (auto& channel : bus)
            for (int f = 0; f < frames; ++f)
                channel[f] = 0.0f;

    for (auto& channel : master_)
        for (int f = 0; f < frames; ++f)
            channel[f] = 0.0f;
}

void MixerGraph::addToStrip (int stripIndex, int channel, int frame, float sample) noexcept
{
    if (stripIndex < 0)
    {
        master_[channel][frame] += sample;
        return;
    }
    strips_[stripIndex][channel][frame] += sample;
}

void MixerGraph::addToMaster (int channel, int frame, float sample) noexcept
{
    master_[channel][frame] += sample;
}

void MixerGraph::process (juce::AudioBuffer<float>& buffer, const EngineSnapshot& snapshot,
                          int bufferOffset, int frames) noexcept
{
    // Strips: fader gain → the reserved insert slots (pure passthrough until
    // story 14 — the kMaxInsertsPerTrack slots exist in the graph structure and
    // carry no effect instances yet) → master, split post-fader to the sends.
    for (int s = 0; s < snapshot.stripCount; ++s)
    {
        const auto& strip = snapshot.strips[s];
        for (int f = 0; f < frames; ++f)
        {
            const float outL = strips_[s][0][f] * strip.gainL;
            const float outR = strips_[s][1][f] * strip.gainR;
            master_[0][f] += outL;
            master_[1][f] += outR;
            for (int b = 0; b < kMaxSendBuses; ++b)
            {
                const float gain = strip.sendGain[b];
                if (gain != 0.0f)
                {
                    sends_[b][0][f] += outL * gain;
                    sends_[b][1][f] += outR * gain;
                }
            }
        }
    }

    // Send returns sum to master (kMaxSendBuses buses, unity return gain —
    // the send-return level is a later story's refinement).
    for (int b = 0; b < kMaxSendBuses; ++b)
        for (int f = 0; f < frames; ++f)
        {
            master_[0][f] += sends_[b][0][f] * kSendReturnGain;
            master_[1][f] += sends_[b][1][f] * kSendReturnGain;
        }

    // The kMaxMasterInserts master slots are reserved passthrough (story 14),
    // exactly like the per-strip slots above.

    // Write every channel of every frame (the adapter contract): stereo is the
    // mixer's width; output channels beyond it duplicate the right channel.
    const int outChannels = buffer.getNumChannels();
    for (int ch = 0; ch < outChannels; ++ch)
    {
        const int source = ch < 2 ? ch : 1;
        float* out = buffer.getWritePointer (ch, bufferOffset);
        for (int f = 0; f < frames; ++f)
            out[f] = master_[source][f];
    }
}
} // namespace gc::core::engine

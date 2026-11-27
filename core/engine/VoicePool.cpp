#include "engine/VoicePool.h"

#include <algorithm>

#include "engine/MixerGraph.h"

namespace gc::core::engine
{
bool VoicePool::trigger (const SamplePool::Entry* entry, int velocity, int stripIndex, int padId) noexcept
{
    if (entry == nullptr || entry->lengthSamples <= 0)
        return false;

    for (auto& voice : voices_)
    {
        if (voice.active)
            continue;

        const int clamped = std::clamp (velocity, 1, kMaxVelocity);
        voice.entry = entry;
        voice.channelData[0] = entry->channelData[0];
        voice.channelData[1] = entry->channels > 1 ? entry->channelData[1] : entry->channelData[0];
        voice.position = 0;
        voice.remaining = entry->lengthSamples;
        voice.gain = (float) clamped / (float) kMaxVelocity;   // the documented linear mapping
        voice.stripIndex = stripIndex;
        voice.padId = padId;
        voice.active = true;

        juce::ignoreUnused (SamplePool::acquire (entry));   // AD-19: RT acquire before the first render
        ++activeCount_;
        if (activeCount_ > maxVoicesSeen_)
            maxVoicesSeen_ = activeCount_;
        return true;
    }

    return false;   // budget exhausted — never steal, never drop an active voice
}

void VoicePool::cutPads (const PadMask& muteMask) noexcept
{
    for (auto& voice : voices_)
    {
        if (! voice.active || voice.padId < 0)
            continue;
        if (muteMask.test (voice.padId))
            releaseVoice (voice);
    }
}

void VoicePool::buildActivePadMask (PadMask& out) const noexcept
{
    out.clearAll();
    for (const auto& voice : voices_)
        if (voice.active && voice.padId >= 0)
            out.set (voice.padId);
}

void VoicePool::releaseVoice (Voice& voice) noexcept
{
    voice.active = false;
    --activeCount_;
    SamplePool::release (voice.entry);   // AD-19: the RT release, after the last render
    voice.entry = nullptr;
    voice.channelData[0] = nullptr;
    voice.channelData[1] = nullptr;
    voice.padId = -1;
}

void VoicePool::render (MixerGraph& mixer, const EngineSnapshot& snapshot, int frames) noexcept
{
    for (auto& voice : voices_)
    {
        if (! voice.active)
            continue;

        // Revalidate the trigger-time strip index against the snapshot being
        // rendered: a track undone mid-ring leaves the voice's strip gone, and it
        // routes straight to master instead of into an unsummed accumulator.
        const int stripIndex = voice.stripIndex < snapshot.stripCount ? voice.stripIndex : -1;
        const int framesToPlay = (int) std::min<std::int64_t> ((std::int64_t) frames, voice.remaining);
        const bool mono = voice.entry->channels <= 1;

        for (int f = 0; f < framesToPlay; ++f)
        {
            if (mono)
            {
                // Mono blobs play into both output channels; the sample is read
                // once and multiplied once per channel (fixed order, AD-7).
                const float sample = voice.channelData[0][voice.position] * voice.gain;
                mixer.addToStrip (stripIndex, 0, f, sample);
                mixer.addToStrip (stripIndex, 1, f, sample);
            }
            else
            {
                mixer.addToStrip (stripIndex, 0, f, voice.channelData[0][voice.position] * voice.gain);
                mixer.addToStrip (stripIndex, 1, f, voice.channelData[1][voice.position] * voice.gain);
            }
            ++voice.position;
        }

        voice.remaining -= framesToPlay;
        if (voice.remaining <= 0)
            releaseVoice (voice);
    }
}
} // namespace gc::core::engine

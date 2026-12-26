#include "engine/MixerGraph.h"

#include <cstring>
#include "base/AudioBuffer.h"

namespace gc::core::engine
{
MixerGraph::SlotInstances::SlotInstances() noexcept
{
    // Zeroed ONCE at construction (the AD-5 reservation); the RT path never
    // allocates — and this out-of-line constructor keeps MSVC's optimizer
    // from materialising the 22 MB aggregate's initializers at /O2.
    std::memset (this, 0, sizeof (*this));
}

MixerGraph::StateBlock::StateBlock() noexcept
    // The arrays' default construction runs each slot's own (out-of-line)
    // constructor — no aggregate initializer materialisation.
{
}

void MixerGraph::prepareSlot (SlotInstances& slot, const SnapshotInsert& row) noexcept
{
    // A type switch (stateStamp change) reselects the variant and resets ITS
    // state at this buffer boundary; a parameter-only edit updates the
    // coefficients without touching the tail (AD-5).
    if (slot.appliedStamp == row.stateStamp && slot.appliedType == row.type)
        return;
    dsp::prepareEffect (slot.variants[row.type - 1], slot.delay, slot.reverb,
                        row.type, row.derived);   // the ENGINE-THREAD precomputed coefficients
    slot.appliedStamp = row.stateStamp;
    slot.appliedType = row.type;
}

MixerGraph::MixerGraph()
    : state_ (new StateBlock)   // the AD-5 reservation: one heap block, at construction
{
}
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

void MixerGraph::process (gc::AudioBuffer<float>& buffer, const EngineSnapshot& snapshot,
                          int bufferOffset, int frames) noexcept
{
    // Strips: fader gain → the typed insert chain (slot order = chain order,
    // after the fader, before the send split) → master, split post-fader to
    // the sends. D4: a muted (or non-soloed while any solo) strip's DRY + SEND
    // contributions are silenced here — the send-RETURN instances keep their
    // state, so the tail continues after the source is silent (CAP-12).
    bool anySolo = false;
    for (int s = 0; s < snapshot.stripCount; ++s)
        if (snapshot.strips[s].soloed)
        {
            anySolo = true;
            break;
        }

    for (int s = 0; s < snapshot.stripCount; ++s)
    {
        const auto& strip = snapshot.strips[s];
        const bool silenced = strip.muted || (anySolo && ! strip.soloed);
        const float gainL = silenced ? 0.0f : strip.gainL;
        const float gainR = silenced ? 0.0f : strip.gainR;

        // The insert chain: per slot, prepare (the type-switch boundary), then
        // process in place (the chain order IS the slot order — AD-5/AD-7).
        for (int i = 0; i < kMaxInsertsPerTrack; ++i)
        {
            const auto& row = strip.inserts[i];
            if (row.type == gc::core::kEffectNone)
                continue;   // the empty slot: passthrough (never prepared, never run)
            prepareSlot (state_->stripSlots[s][i], row);
            for (int f = 0; f < frames; ++f)
                dsp::processEffect (state_->stripSlots[s][i].variants[row.type - 1],
                                    state_->stripSlots[s][i].delay, state_->stripSlots[s][i].reverb,
                                    strips_[s][0][f], strips_[s][1][f]);
        }

        for (int f = 0; f < frames; ++f)
        {
            const float outL = strips_[s][0][f] * gainL;
            const float outR = strips_[s][1][f] * gainR;
            if (stemCapture_)
            {
                stems_[s][0][f] = outL;
                stems_[s][1][f] = outR;
            }
            master_[0][f] += outL;
            master_[1][f] += outR;
            for (int b = 0; b < kMaxSendBuses; ++b)
            {
                const float gain = silenced ? 0.0f : strip.sendGain[b];
                if (gain != 0.0f)
                {
                    sends_[b][0][f] += outL * gain;
                    sends_[b][1][f] += outR * gain;
                }
            }
        }
    }

    // The four FIXED-FUNCTION returns (D2): A reverb, B delay, C filter,
    // D saturation — post-fader at kSendReturnGain. The instances keep their
    // state across buffers, so a send's tail outlives its source (CAP-12's
    // success clause). Prepared once: the pinned rows never change. The rate
    // is the SNAPSHOT's stream rate (the same rate the strips derive at) — a
    // non-48 kHz doc tunes the returns identically, never the pinned default.
    if (! returnsPrepared_)
    {
        for (int b = 0; b < kMaxSendBuses; ++b)
        {
            dsp::EffectDerived derived;
            dsp::deriveEffectParams (gc::core::kSendReturnTypes[b], gc::core::kSendReturnParams[b],
                                     snapshot.streamRateHz, derived);
            dsp::prepareEffect (state_->returnSlots[b].variants[gc::core::kSendReturnTypes[b] - 1],
                                state_->returnSlots[b].delay, state_->returnSlots[b].reverb,
                                gc::core::kSendReturnTypes[b], derived);
        }
        returnsPrepared_ = true;
    }
    for (int b = 0; b < kMaxSendBuses; ++b)
    {
        const int type = gc::core::kSendReturnTypes[b];
        for (int f = 0; f < frames; ++f)
        {
            float l = sends_[b][0][f];
            float r = sends_[b][1][f];
            dsp::processEffect (state_->returnSlots[b].variants[type - 1], state_->returnSlots[b].delay, state_->returnSlots[b].reverb, l, r);
            master_[0][f] += l * kSendReturnGain;
            master_[1][f] += r * kSendReturnGain;
        }
    }

    // The master's two insert slots (D6): AFTER the send returns, in slot
    // order — the same prepare/process discipline as the strips.
    for (int i = 0; i < kMaxMasterInserts; ++i)
    {
        const auto& row = snapshot.master.inserts[i];
        if (row.type == gc::core::kEffectNone)
            continue;
        prepareSlot (state_->masterSlots[i], row);
        for (int f = 0; f < frames; ++f)
            dsp::processEffect (state_->masterSlots[i].variants[row.type - 1],
                                state_->masterSlots[i].delay, state_->masterSlots[i].reverb,
                                master_[0][f], master_[1][f]);
    }

    // The master level gain (D6: level only — no master pan anywhere).
    const float masterGain = snapshot.master.gain;
    if (masterGain != 1.0f)
        for (int f = 0; f < frames; ++f)
        {
            master_[0][f] *= masterGain;
            master_[1][f] *= masterGain;
        }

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
void MixerGraph::readStemBlock (int stripIndex, float* left, float* right, int frames) const noexcept
{
    if (stripIndex < 0 || stripIndex >= gc::core::kMaxTracks)
        return;
    const int count = std::min (frames, (int) gc::core::kEngineSubBlockFrames);
    for (int f = 0; f < count; ++f)
    {
        left[f] = stems_[stripIndex][0][f];
        right[f] = stems_[stripIndex][1][f];
    }
}
} // namespace gc::core::engine

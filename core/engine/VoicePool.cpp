#include "engine/VoicePool.h"

#include <algorithm>
#include <cmath>

#include "engine/EngineSnapshot.h"
#include "engine/MixerGraph.h"
#include "engine/Telemetry.h"
#include "base/Math.h"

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
        voice.readPos = 0.0;
        voice.length = entry->lengthSamples;
        // The plain path's IDENTITY parameters (documented once): the velocity
        // mapping only — ratio 1, no filter, no authored envelope, ending
        // exactly at the data's end. This keeps the story-6 render (and the
        // hash-level golden scenario) bit-identical (AD-7).
        const float gain = (float) clamped / (float) kMaxVelocity;
        voice.gainL = gain;
        voice.gainR = gain;
        voice.ratio = 1.0;
        voice.stripIndex = stripIndex;
        voice.padId = padId;
        voice.layerIndex = -1;
        voice.chokeGroup = 0;
        voice.muteGroup = 0;
        voice.filterType = 0;
        voice.filterF1 = 0.0f;
        voice.filterG = 0.0f;
        voice.lp1[0] = 0.0f;
        voice.lp1[1] = 0.0f;
        voice.lp2[0] = 0.0f;
        voice.lp2[1] = 0.0f;
        voice.envStage = kEnvPlain;
        voice.envLevel = 1.0f;
        voice.envAttackInc = 0.0f;
        voice.envDecayInc = 0.0f;
        voice.envSustainLevel = 1.0f;
        voice.releaseFrames = 0;
        voice.releaseRemaining = 0;
        voice.releaseStartLevel = 0.0f;
        voice.cutRemaining = 0;
        voice.startDelay = 0;
        voice.gateRemaining = 0;
        voice.active = true;

        gc::ignoreUnused (SamplePool::acquire (entry));   // AD-19: RT acquire before the first render
        ++activeCount_;
        if (activeCount_ > maxVoicesSeen_)
            maxVoicesSeen_ = activeCount_;
        return true;
    }

    return false;   // budget exhausted — never steal, never drop an active voice
}

bool VoicePool::startLayer (const SamplePool::Entry* entry, int velocity, int stripIndex, int padId,
                            int layerIndex, int chokeGroup, int muteGroup,
                            const SnapshotLayer& layer,
                            int startOffsetSamples, int gateFrames) noexcept
{
    if (entry == nullptr || entry->lengthSamples <= 0)
        return false;

    for (auto& voice : voices_)
    {
        if (voice.active)
            continue;

        const int clamped = std::clamp (velocity, 1, kMaxVelocity);
        const float velocityGain = (float) clamped / (float) kMaxVelocity;   // the documented linear mapping
        voice.entry = entry;
        voice.channelData[0] = entry->channelData[0];
        voice.channelData[1] = entry->channels > 1 ? entry->channelData[1] : entry->channelData[0];
        voice.readPos = 0.0;
        voice.length = entry->lengthSamples;
        voice.gainL = layer.gainL * velocityGain;
        voice.gainR = layer.gainR * velocityGain;
        voice.ratio = layer.ratio;
        voice.stripIndex = stripIndex;
        voice.padId = padId;
        voice.layerIndex = layerIndex;
        voice.chokeGroup = chokeGroup;
        voice.muteGroup = muteGroup;
        voice.filterType = layer.filterType;
        voice.filterF1 = layer.filterF1;
        voice.filterG = layer.filterG;
        voice.lp1[0] = 0.0f;
        voice.lp1[1] = 0.0f;
        voice.lp2[0] = 0.0f;
        voice.lp2[1] = 0.0f;
        // The authored ADSR: attack/decay/sustain advance per OUTPUT frame
        // while the sample plays; the release (entered at the data's end) fades
        // to zero over the authored releaseFrames. Zero attack/decay/sustain
        // steps are collapsed by construction (the increments are 0 when the
        // authored ms is 0 — the engine's derivation): attackMs 0 starts the
        // envelope at full level, decayMs 0 lands ON the sustain level (the
        // render ladder collapses a zero-increment decay), and a sustain of
        // 100 holds full level through the sustain stage.
        voice.envAttackInc = layer.envAttackInc;
        voice.envDecayInc = layer.envDecayInc;
        voice.envSustainLevel = layer.envSustainLevel;
        voice.releaseFrames = layer.releaseFrames;
        voice.releaseRemaining = 0;
        voice.releaseStartLevel = 0.0f;
        if (layer.envAttackInc > 0.0f)
        {
            voice.envStage = kEnvAttack;
            voice.envLevel = 0.0f;
        }
        else if (layer.envDecayInc > 0.0f)
        {
            voice.envStage = kEnvDecay;
            voice.envLevel = 1.0f;
        }
        else
        {
            voice.envStage = kEnvSustain;
            voice.envLevel = layer.envSustainLevel;
        }
        voice.cutRemaining = 0;
        // Story 9: the sequenced hit's sample-exact start (0 = the boundary,
        // the live/identity path) and the step gate (0 = natural decay).
        voice.startDelay = startOffsetSamples > 0 ? startOffsetSamples : 0;
        voice.gateRemaining = gateFrames > 0 ? gateFrames : 0;
        // Story 12: the drum path's melodic extras stay defaulted (the
        // truncated non-interpolated read, no loop, no note identity).
        voice.interpolate = false;
        voice.loopStart = 0;
        voice.loopEnd = 0;
        voice.note = -1;
        voice.active = true;

        gc::ignoreUnused (SamplePool::acquire (entry));   // AD-19: RT acquire before the first render
        ++activeCount_;
        if (activeCount_ > maxVoicesSeen_)
            maxVoicesSeen_ = activeCount_;
        return true;
    }

    return false;
}

bool VoicePool::startZone (const SamplePool::Entry* entry, int velocity, int stripIndex, int padId,
                           int note, int offNote, const SnapshotLayer& zone,
                           int startOffsetSamples, int gateFrames) noexcept
{
    if (entry == nullptr || entry->lengthSamples <= 0)
        return false;

    for (auto& voice : voices_)
    {
        if (voice.active)
            continue;

        const int clamped = std::clamp (velocity, 1, kMaxVelocity);
        const float velocityGain = (float) clamped / (float) kMaxVelocity;   // the documented linear mapping
        voice.entry = entry;
        voice.channelData[0] = entry->channelData[0];
        voice.channelData[1] = entry->channels > 1 ? entry->channelData[1] : entry->channelData[0];
        voice.readPos = 0.0;
        voice.length = entry->lengthSamples;
        // A melodic zone has no level/pan of its own (CAP-7: the shared
        // filter/env is THE one) — the gain is the velocity mapping only.
        voice.gainL = velocityGain;
        voice.gainR = velocityGain;
        // The pitch: TWO pinned-table lookups and one IEEE multiply — the
        // key-distance ratio × the zone's tune ratio (no libm, AD-7). The
        // note is inside the zone's key range here (the enforcement point's
        // containment/clamp decided), so the index is inside the table.
        const int distance = note - zone.keyLow;
        voice.ratio = kKeyRatios[distance + kKeyRatioHalfRange] * zone.ratio;
        voice.stripIndex = stripIndex;
        voice.padId = padId;
        voice.layerIndex = -1;   // a zone voice is not a drum layer
        voice.chokeGroup = 0;    // melodic zones have no groups (drum-only)
        voice.muteGroup = 0;
        voice.filterType = zone.filterType;
        voice.filterF1 = zone.filterF1;
        voice.filterG = zone.filterG;
        voice.lp1[0] = 0.0f;
        voice.lp1[1] = 0.0f;
        voice.lp2[0] = 0.0f;
        voice.lp2[1] = 0.0f;
        // The SHARED amp envelope (the program-level card, precomputed per
        // zone row) — the same ADSR ladder the drum path runs.
        voice.envAttackInc = zone.envAttackInc;
        voice.envDecayInc = zone.envDecayInc;
        voice.envSustainLevel = zone.envSustainLevel;
        voice.releaseFrames = zone.releaseFrames;
        voice.releaseRemaining = 0;
        voice.releaseStartLevel = 0.0f;
        if (zone.envAttackInc > 0.0f)
        {
            voice.envStage = kEnvAttack;
            voice.envLevel = 0.0f;
        }
        else if (zone.envDecayInc > 0.0f)
        {
            voice.envStage = kEnvDecay;
            voice.envLevel = 1.0f;
        }
        else
        {
            voice.envStage = kEnvSustain;
            voice.envLevel = zone.envSustainLevel;
        }
        voice.cutRemaining = 0;
        voice.startDelay = startOffsetSamples > 0 ? startOffsetSamples : 0;
        voice.gateRemaining = gateFrames > 0 ? gateFrames : 0;
        // The melodic read: the pinned linear interpolation + the loop.
        voice.interpolate = true;
        voice.loopStart = zone.loopStartFrames;
        voice.loopEnd = zone.loopEndFrames;
        voice.note = offNote;   // the note-off identity: the ORIGINAL note (the pitch rode the clamped key)
        voice.active = true;

        gc::ignoreUnused (SamplePool::acquire (entry));   // AD-19: RT acquire before the first render
        ++activeCount_;
        if (activeCount_ > maxVoicesSeen_)
            maxVoicesSeen_ = activeCount_;
        return true;
    }

    return false;
}

void VoicePool::releaseNotesOf (int padId, int note) noexcept
{
    for (auto& voice : voices_)
    {
        if (! voice.active || voice.padId != padId || ! voice.interpolate || voice.note != note)
            continue;
        if (voice.envStage == kEnvRelease)
            continue;   // already releasing: never restarted
        if (voice.releaseFrames == 0)
        {
            // A 0 ms authored release is a stop: the shared fast ramp ends
            // the voice within the buffer (the documented 0-release rule).
            beginCut (voice);
        }
        else
        {
            // The authored release: fades to exactly zero over releaseFrames
            // from the CURRENT envelope level (the same ladder the data-end
            // release runs).
            voice.envStage = kEnvRelease;
            voice.releaseRemaining = voice.releaseFrames;
            voice.releaseStartLevel = voice.envLevel;
        }
    }
}

void VoicePool::beginCut (Voice& voice) noexcept
{
    // The one fast cut ramp (AD-18): 64 samples inside the 256-frame
    // sub-block, so the cut is audible and complete within one buffer at every
    // granted rate. A voice already cutting continues its ramp — never
    // restarted, never resurrected.
    if (voice.cutRemaining == 0)
        voice.cutRemaining = kVoiceCutRampSamples;
}

void VoicePool::cutPads (const PadMask& muteMask) noexcept
{
    for (auto& voice : voices_)
    {
        if (! voice.active || voice.padId < 0)
            continue;
        if (muteMask.test (voice.padId))
            beginCut (voice);
    }
}

void VoicePool::cutChokeGroup (int chokeGroup) noexcept
{
    if (chokeGroup < 1 || chokeGroup > kChokeGroups)
        return;
    for (auto& voice : voices_)
        if (voice.active && voice.chokeGroup == chokeGroup)
            beginCut (voice);
}

void VoicePool::cutMuteGroups (const MuteGroupMask& activeMask) noexcept
{
    for (auto& voice : voices_)
        if (voice.active && voice.muteGroup > 0 && activeMask.test (voice.muteGroup))
            beginCut (voice);
}

void VoicePool::cutAll() noexcept
{
    // Story 22: the project reset's voice termination — every active voice
    // through the one fast ramp (pad mute/choke alike).
    for (auto& voice : voices_)
        if (voice.active)
            beginCut (voice);
}

void VoicePool::cutHash (const SamplePool::Entry* entry) noexcept
{
    if (entry == nullptr)
        return;
    for (auto& voice : voices_)
        if (voice.active && voice.entry == entry)
            beginCut (voice);
}

void VoicePool::buildActivePadMask (PadMask& out) const noexcept
{
    out.clearAll();
    for (const auto& voice : voices_)
        if (voice.active && voice.padId >= 0)
            out.set (voice.padId);
}

int VoicePool::padVoiceCount (int padId) const noexcept
{
    int count = 0;
    for (const auto& voice : voices_)
        if (voice.active && voice.padId == padId)
            ++count;
    return count;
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
    voice.layerIndex = -1;
    voice.chokeGroup = 0;
    voice.muteGroup = 0;
    voice.startDelay = 0;
    voice.gateRemaining = 0;
    // Story 12: the melodic extras reset with the slot (the next start writes
    // them; the reset keeps a plain re-use of the slot from inheriting a
    // loop/interpolation).
    voice.interpolate = false;
    voice.loopStart = 0;
    voice.loopEnd = 0;
    voice.note = -1;
}

float VoicePool::filterSample (Voice& voice, float raw, int channel) noexcept
{
    switch (voice.filterType)
    {
        case 1:   // LP: the two-one-pole cascade + the bounded mid-band boost
            voice.lp1[channel] += voice.filterF1 * (raw - voice.lp1[channel]);
            voice.lp2[channel] += voice.filterF1 * (voice.lp1[channel] - voice.lp2[channel]);
            return voice.lp2[channel] + voice.filterG * (voice.lp1[channel] - voice.lp2[channel]);
        case 2:   // HP: the same cascade's low band, complemented
            voice.lp1[channel] += voice.filterF1 * (raw - voice.lp1[channel]);
            voice.lp2[channel] += voice.filterF1 * (voice.lp1[channel] - voice.lp2[channel]);
            return raw - (voice.lp2[channel] + voice.filterG * (voice.lp1[channel] - voice.lp2[channel]));
        default:  // OFF: pass-through (the plain path's identity, bit-exact)
            return raw;
    }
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
        const bool mono = voice.entry->channels <= 1;
        const float* data0 = voice.channelData[0];
        const float* data1 = voice.channelData[1];
        const std::int64_t length = voice.length;
        const double ratio = voice.ratio;
        const float gainL = voice.gainL;
        const float gainR = voice.gainR;

        for (int f = 0; f < frames; ++f)
        {
            // 1. The one fast cut ramp: the frame's scale descends 63/64 … 1/64, 0 —
            //    the cut's last rendered frame lands at exactly zero, then the voice
            //    releases (its slot is simply free again; unmute never resurrects).
            float cutScale = 1.0f;
            bool cutComplete = false;
            if (voice.cutRemaining > 0)
            {
                --voice.cutRemaining;
                cutScale = (float) voice.cutRemaining / (float) kVoiceCutRampSamples;
                cutComplete = voice.cutRemaining == 0;
            }

            // 2. Story 9: the sequenced hit's sample-exact start — silence for
            //    exactly `startDelay` frames, so the attack lands on the
            //    resolved transport time (the live/identity path is 0 and takes
            //    no branch, keeping the pre-story-9 render bit-identical, AD-7).
            //    The read/envelope do not advance during the delay. A cut that
            //    completed during the delay still ends the voice here.
            if (voice.startDelay > 0)
            {
                --voice.startDelay;
                if (cutComplete)
                {
                    releaseVoice (voice);
                    break;
                }
                continue;
            }

            // 3. The step gate's scheduled cut (beside the choke/mute cut paths,
            //    the ONE fast ramp): the voice sounds exactly `gateFrames` full
            //    frames, then the cut ramp starts — the gate end is the last
            //    full-scale frame (AD-18: the cut is a voice-lifetime decision
            //    made only here, on the RT side).
            if (voice.gateRemaining > 0)
            {
                --voice.gateRemaining;
                if (voice.gateRemaining == 0)
                    beginCut (voice);
            }

            // 4. The read position / the authored release.
            //    Story 12: the MELODIC path branches here (the voice's
            //    interpolate flag, decided at trigger time) — the loop wraps
            //    the read while the voice is active and the read is the
            //    pinned linear interpolation. The drum/plain path below is
            //    byte-identical to the pre-story-12 render (the golden).
            int index = 0;
            float melodicFrac = 0.0f;   // the interpolated read's fraction (the melodic path only)
            if (voice.interpolate)
            {
                if (voice.envStage != kEnvRelease)
                {
                    // The loop wrap (first): a marked loop keeps the read
                    // inside [loopStart, loopEnd) while the note sustains —
                    // the loop IS the sustain. The wrap is the exact
                    // floor-remainder into the loop span (pure +−×÷ with
                    // std::floor, an exactly-rounded IEEE operation like the
                    // pan sqrt — bit-identical on every target).
                    if (voice.loopEnd > 0 && voice.readPos >= (double) voice.loopEnd)
                    {
                        const double span = (double) (voice.loopEnd - voice.loopStart);
                        if (span > 0.0)
                        {
                            const double rel = voice.readPos - (double) voice.loopStart;
                            voice.readPos = (double) voice.loopStart + (rel - span * std::floor (rel / span));
                        }
                        else
                            voice.readPos = (double) voice.loopStart;
                    }
                    if (voice.readPos >= (double) length)
                    {
                        // No loop (or the data's end reached): the same
                        // release semantics as the drum path — releaseMs 0
                        // ends the voice, otherwise the release holds the
                        // FINAL frame.
                        if (voice.releaseFrames == 0)
                        {
                            releaseVoice (voice);
                            break;
                        }
                        voice.envStage = kEnvRelease;
                        voice.releaseRemaining = voice.releaseFrames;
                        voice.releaseStartLevel = voice.envLevel;
                        index = (int) (length - 1);   // the read holds the FINAL frame
                    }
                    else
                    {
                        const double pos = voice.readPos;
                        index = (int) pos;   // the floor read position (pos >= 0 always)
                        melodicFrac = (float) (pos - std::floor (pos));
                        voice.readPos += ratio;
                    }
                }
                else
                {
                    index = (int) (length - 1);   // the release holds the FINAL frame
                }
            }
            else
            {
                // The drum/plain read — UNCHANGED (the golden).
            if (voice.envStage != kEnvRelease)
            {
                index = (int) voice.readPos;
                if (index >= length)
                {
                    // The sample's data is exhausted (a one-shot has no more data
                    // to play): releaseMs == 0 ends the voice at the data's end;
                    // otherwise the authored release fades to zero over
                    // releaseFrames while the read holds the sample's FINAL frame.
                    if (voice.releaseFrames == 0)
                    {
                        releaseVoice (voice);
                        break;
                    }
                    voice.envStage = kEnvRelease;
                    voice.releaseRemaining = voice.releaseFrames;
                    voice.releaseStartLevel = voice.envLevel;
                    index = (int) (length - 1);   // the read holds the FINAL frame from the first release frame on
                }
                else
                {
                    voice.readPos += ratio;   // the tuning ratio advances the read (the envelope stays real-time)
                }
            }
            else
            {
                index = (int) (length - 1);   // the read holds the sample's FINAL frame
            }
            }   // end the drum/plain read branch

            // 5. The envelope multiplier for this frame (per-output-frame advances;
            //    a tuned layer's envelope stays real-time). The authored release
            //    fades to zero over exactly releaseFrames frames — the fade's last
            //    rendered multiplier is exactly 0.0 — and the voice releases after
            //    it.
            float env = voice.envLevel;
            bool releaseAfterFrame = false;
            if (voice.envStage == kEnvRelease)
            {
                --voice.releaseRemaining;
                env = voice.releaseStartLevel * ((float) voice.releaseRemaining / (float) voice.releaseFrames);
                releaseAfterFrame = (voice.releaseRemaining == 0);
            }
            else if (voice.envStage == kEnvAttack)
            {
                voice.envLevel += voice.envAttackInc;
                if (voice.envLevel >= 1.0f)
                {
                    voice.envLevel = 1.0f;
                    voice.envStage = kEnvDecay;
                }
            }
            else if (voice.envStage == kEnvDecay)
            {
                // A zero decay increment cannot descend: the authored "decay 0
                // jumps to sustain" collapse — hold-at-full would ignore the
                // sustain level entirely (attack > 0, decay 0, sustain < 100
                // must land ON the sustain).
                if (voice.envDecayInc == 0.0f || voice.envLevel <= voice.envSustainLevel)
                {
                    voice.envLevel = voice.envSustainLevel;
                    voice.envStage = kEnvSustain;
                }
            }
            // kEnvSustain and kEnvPlain hold their level.

            // 6. Read → filter (one filter state per output channel, the same
            //    fixed per-frame order) → envelope → cut ramp → pan/level gains:
            //    one documented accumulation order (AD-7). A mono blob reads its
            //    one channel once; both accumulators receive the identical value.
            //    Story 12: the melodic path's read is the pinned linear
            //    interpolation — floor/ceil lerp of the fractional read position
            //    (pure +−×÷; the final frame clamps the ceil index). The
            //    drum/plain path's truncated read is unchanged.
            float raw0 = 0.0f;
            float raw1 = 0.0f;
            if (voice.interpolate)
            {
                const std::int64_t i0 = index;
                const std::int64_t i1 = i0 + 1 < length ? i0 + 1 : length - 1;   // the final frame clamps the ceil index
                const float s0 = data0[i0];
                const float s1 = data0[i1];
                raw0 = s0 + (s1 - s0) * melodicFrac;
                if (mono)
                    raw1 = raw0;
                else
                {
                    const float t0 = data1[i0];
                    const float t1 = data1[i1];
                    raw1 = t0 + (t1 - t0) * melodicFrac;
                }
            }
            else
            {
                raw0 = data0[index];
                raw1 = raw0;
                if (! mono)
                    raw1 = data1[index];
            }

            const float out0 = filterSample (voice, raw0, 0) * env * cutScale;
            float out1 = out0;
            if (! mono)
                out1 = filterSample (voice, raw1, 1) * env * cutScale;

            mixer.addToStrip (stripIndex, 0, f, out0 * gainL);
            mixer.addToStrip (stripIndex, 1, f, out1 * gainR);

            // 7. Post-frame lifecycle: the authored release's final (exactly zero)
            //    frame ends the voice; the cut ramp's completion does too.
            if (releaseAfterFrame || cutComplete)
            {
                releaseVoice (voice);
                break;
            }
        }
    }
}
} // namespace gc::core::engine

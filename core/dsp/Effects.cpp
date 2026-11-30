#include "dsp/Effects.h"

namespace gc::core::dsp
{
float fixedSin (float x) noexcept
{
    // The fixed polynomial sine (pure +−×÷ — no libm near the audio path, AD-7).
    // Domain: [0, π/4] — every call passes ω/2 where ω ≤ π/2 at the quarter-rate
    // cutoff; the Taylor series through x^9 is the one fixed evaluation,
    // identical on every target.
    const float x2 = x * x;
    return x * (1.0f
                + x2 * (-0.16666666666666666f          // -1/6
                        + x2 * (0.008333333333333333f  // +1/120
                                + x2 * (-0.0001984126984126984f   // -1/5040
                                        + x2 * 2.7557319223985893e-6f))));   // +1/362880
}

namespace
{
// The f1 derivation the voice filter documents (Engine's comment, story 7):
// f1 = 2·fixedSin(ω/2) with the cutoff clamped to the quarter rate, then the
// 1.4 stability clamp. ONE implementation for the whole filter family.
float deriveF1 (float cutoffHz, int rateHz) noexcept
{
    const float quarter = 0.25f * (float) rateHz;
    const float clamped = cutoffHz < quarter ? cutoffHz : quarter;
    const float omega = 3.14159265358979323846f * clamped / (float) rateHz;
    float f1 = 2.0f * fixedSin (omega * 0.5f);
    if (f1 > gc::core::kFilterF1Clamp)
        f1 = gc::core::kFilterF1Clamp;
    return f1;
}

// The cutoff-table lookup (ONE authority — the same kFilterCutoffHz the voice
// filter reads).
float cutoffTableHz (int step) noexcept
{
    return step >= 0 && step < gc::core::kFilterCutoffStepCount
               ? gc::core::kFilterCutoffHz[step]
               : gc::core::kFilterCutoffHz[0];
}

int clampInt (int value, int min, int max) noexcept
{
    return value < min ? min : value > max ? max : value;
}

float unitPercent (int value, int max) noexcept
{
    return 0.01f * (float) clampInt (value, 0, max);
}
} // namespace

void deriveEffectParams (int type, const int* params, int rateHz, EffectDerived& out) noexcept
{
    out = EffectDerived {};
    if (rateHz <= 0)
        return;

    switch (type)
    {
        case gc::core::kEffectFilter:
        {
            out.f1 = deriveF1 (cutoffTableHz (params[0]), rateHz);
            // The resonance 0..100 maps into the SVF's stable damping window
            // (0.05 floors the pure resonator; the window span reaches EXACTLY
            // 1.0 at resonance 100 — the pinned self-oscillation cap,
            // Constants.h's static_assert).
            const int res = clampInt (params[1], 0, 100);
            out.g = 0.05f + gc::core::kFilterResonanceMaxGain * (float) res / 100.0f
                          * gc::core::kSvfDampingWindowSpan;
            break;
        }

        case gc::core::kEffectEq:
        {
            const auto factor = [] (int gain) -> float
            {
                const int idx = clampInt (gain, -12, 12) + 12;
                return gc::core::kEqGainFactors[idx];
            };
            out.lowGain = factor (params[0]);
            out.midGain = factor (params[1]);
            out.highGain = factor (params[2]);
            // The pinned shelf crossovers: 300 Hz low shelf, 4 kHz high shelf
            // (one-pole coefficients; pure arithmetic — no libm, AD-7).
            out.eqLowA = deriveF1 (300.0f, rateHz) * 0.5f;
            out.eqHighA = deriveF1 (4000.0f, rateHz) * 0.5f;
            out.midF1 = deriveF1 (cutoffTableHz (params[3]), rateHz);
            break;
        }

        case gc::core::kEffectCompressor:
        {
            out.threshold = 0.01f * (float) clampInt (params[0], 0, 100);
            out.ratioInv = 1.0f / (float) clampInt (params[1], 1, 20);
            const float attackSamples = (float) clampInt (params[2], 0, 100) * (float) rateHz / 1000.0f;
            const float releaseSamples = (float) clampInt (params[3], 10, 1000) * (float) rateHz / 1000.0f;
            out.attack = attackSamples > 1.0f ? 1.0f / attackSamples : 1.0f;
            out.release = releaseSamples > 1.0f ? 1.0f / releaseSamples : 1.0f;
            break;
        }

        case gc::core::kEffectDelay:
        {
            const int step = clampInt (params[0], 0, gc::core::kDelayTimeStepCount - 1);
            int frames = (int) (gc::core::kDelayTimeMs[step] * (float) rateHz / 1000.0f + 0.5f);   // round-nearest, pure arithmetic
            if (frames < 1)
                frames = 1;
            if (frames > gc::core::kEffectDelayBufferFrames)
                frames = gc::core::kEffectDelayBufferFrames;   // the pinned ring (never grows)
            out.delayFrames = frames;
            out.feedback = unitPercent (params[1], 90);
            out.mix = unitPercent (params[2], 100);
            break;
        }

        case gc::core::kEffectReverb:
        {
            int frames = (int) ((float) gc::core::kEffectReverbBufferFrames
                                * (float) clampInt (params[0], 1, 100) / 100.0f + 0.5f);
            if (frames < gc::core::kEngineSubBlockFrames)
                frames = gc::core::kEngineSubBlockFrames;   // never shorter than one sub-block
            if (frames > gc::core::kEffectReverbBufferFrames)
                frames = gc::core::kEffectReverbBufferFrames;
            out.sizeFrames = frames;
            out.damp = unitPercent (params[1], 100);
            out.feedback = 0.6f;   // the pinned comb decay (documented once — the fixed-function tail shape)
            out.mix = unitPercent (params[2], 100);
            break;
        }

        case gc::core::kEffectSaturation:
        {
            out.drive = 1.0f + 3.0f * (float) clampInt (params[0], 0, 100) / 100.0f;   // 1..4 × input gain (pure)
            out.mix = unitPercent (params[1], 100);
            break;
        }

        default:
            break;   // kEffectNone (or a refused type): the empty variant
    }
}

void prepareEffect (Effect& effect, DelayState& delay, ReverbState& reverb,
                    int type, const EffectDerived& derived) noexcept
{
    // A type switch resets the NEWLY-SELECTED variant's state at the buffer
    // boundary (including the slot's delay/reverb rings); a parameter-only
    // edit (same type) updates the coefficients and never touches the state
    // (AD-5's tail rule).
    if (effect.type != type)
    {
        effect.type = type;
        for (int c = 0; c < 2; ++c)
        {
            effect.svfLow[c] = 0.0f;
            effect.svfBand[c] = 0.0f;
            effect.eqLow[c] = 0.0f;
            effect.eqHigh[c] = 0.0f;
            effect.peak[c] = 0.0f;
            reverb.damp[c] = 0.0f;
        }
        delay.pos = 0;
        reverb.pos = 0;
        for (auto& channel : delay.buf)
            for (auto& sample : channel)
                sample = 0.0f;
        for (auto& channel : reverb.buf)
            for (auto& sample : channel)
                sample = 0.0f;
    }
    effect.d = derived;
}

void processEffect (Effect& effect, DelayState& delay, ReverbState& reverb,
                    float& left, float& right) noexcept
{
    float channels[2] { left, right };
    const auto* d = &effect.d;

    switch (effect.type)
    {
        case gc::core::kEffectFilter:
        {
            // The state-variable low-pass (pure +−×÷): low += f1·band;
            // high = in − low − g·band; band += f1·high; out = low.
            for (int c = 0; c < 2; ++c)
            {
                effect.svfLow[c] += d->f1 * effect.svfBand[c];
                const float high = channels[c] - effect.svfLow[c] - d->g * effect.svfBand[c];
                effect.svfBand[c] += d->f1 * high;
                channels[c] = effect.svfLow[c];
            }
            break;
        }

        case gc::core::kEffectEq:
        {
            // Three fixed bands: the low shelf (one-pole LP), the high shelf
            // (one-pole HP), the mid (the SVF low band at the mid-frequency
            // step, damping 1.0). out = low·lowGain + mid·midGain + high·highGain.
            for (int c = 0; c < 2; ++c)
            {
                effect.eqLow[c] += d->eqLowA * (channels[c] - effect.eqLow[c]);
                effect.eqHigh[c] += d->eqHighA * (channels[c] - effect.eqHigh[c]);
                const float high = channels[c] - effect.eqHigh[c];
                const float mid = channels[c] - effect.eqLow[c] - high;
                channels[c] = effect.eqLow[c] * d->lowGain
                            + mid * d->midGain
                            + high * d->highGain;
            }
            break;
        }

        case gc::core::kEffectCompressor:
        {
            // The peak follower + the static curve: above the threshold the
            // gain factor is 1 − ratioInv·(1 − threshold/peak) (ratio ∞:1 →
            // threshold/peak; ratio 1:1 → unity — pure arithmetic, no pow).
            for (int c = 0; c < 2; ++c)
            {
                const float abs = channels[c] < 0.0f ? -channels[c] : channels[c];
                if (abs > effect.peak[c])
                    effect.peak[c] += d->attack * (abs - effect.peak[c]);
                else
                    effect.peak[c] += d->release * (abs - effect.peak[c]);
                float gain = 1.0f;
                if (effect.peak[c] > d->threshold && effect.peak[c] > 0.0f)
                    gain = 1.0f - d->ratioInv * (1.0f - d->threshold / effect.peak[c]);
                if (gain < 0.0f)
                    gain = 0.0f;
                channels[c] *= gain;
            }
            break;
        }

        case gc::core::kEffectDelay:
        {
            // The zero-latency dry/wet read: out = dry·(1−mix) + wet·mix, the
            // wet read from the ring, the write in + feedback·wet (the ring
            // never grows; the length is the derived frame count).
            const int frames = d->delayFrames;
            for (int c = 0; c < 2; ++c)
            {
                const float wet = delay.buf[c][delay.pos];
                delay.buf[c][delay.pos] = channels[c] + wet * d->feedback;
                channels[c] = channels[c] * (1.0f - d->mix) + wet * d->mix;
            }
            ++delay.pos;
            if (delay.pos >= frames)
                delay.pos = 0;
            break;
        }

        case gc::core::kEffectReverb:
        {
            // The damped comb: the wet is the ring's read (the damping one-pole
            // inside the feedback loop); out = dry·(1−mix) + wet·mix. Zero
            // added latency — the read is the current cell (no lookahead).
            const int frames = d->sizeFrames;
            for (int c = 0; c < 2; ++c)
            {
                const float cell = reverb.buf[c][reverb.pos];
                reverb.damp[c] = cell * (1.0f - d->damp) + reverb.damp[c] * d->damp;
                reverb.buf[c][reverb.pos] = channels[c] + reverb.damp[c] * d->feedback;
                channels[c] = channels[c] * (1.0f - d->mix) + reverb.damp[c] * d->mix;
            }
            ++reverb.pos;
            if (reverb.pos >= frames)
                reverb.pos = 0;
            break;
        }

        case gc::core::kEffectSaturation:
        {
            // The driven soft clip: x' = in·drive; y = x'/(1+|x'|) — bounded
            // ±1 with pure arithmetic; out = dry·(1−mix) + y·mix.
            for (int c = 0; c < 2; ++c)
            {
                const float driven = channels[c] * d->drive;
                const float shaped = driven / (1.0f + (driven < 0.0f ? -driven : driven));
                channels[c] = channels[c] * (1.0f - d->mix) + shaped * d->mix;
            }
            break;
        }

        default:
            break;   // the empty slot: passthrough (never allocates, AD-5)
    }

    left = channels[0];
    right = channels[1];
}

} // namespace gc::core::dsp

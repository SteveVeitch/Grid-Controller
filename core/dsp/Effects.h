#pragma once

#include <cstdint>

#include "Constants.h"

namespace gc::core::dsp
{
//==============================================================================
// Story 13 (AD-5/AD-7): the six built-in CAP-12 effects — fixed-state,
// deterministic, ZERO added latency (no lookahead, no oversampling, no PDC).
// Every instance's state is a fixed preallocated member (the delay/reverb
// rings are kEffectDelayBufferFrames/kEffectReverbBufferFrames frames per
// channel — the pinned worst-case budget in Constants.h); the process path is
// pure +-×÷ over table-derived coefficients (no libm anywhere — AD-7).
//
// One instance per built-in type lives in every insert slot (the mixer graph
// owns them, AD-5); a slot's persisted type selects which variant runs. A type
// switch resets the newly-selected instance's state AT A BUFFER BOUNDARY (the
// graph's prepare call); a parameter-only edit re-derives the coefficients and
// NEVER resets the state (AD-5's tail rule).
//
// The four fixed-function send returns (D2) are four more preallocated
// instances (reverb, delay, filter, saturation) with the pinned
// kSendReturnParams rows and no parameter surface.
//==============================================================================

// The fixed polynomial sine — the ONE authority (pure +−×÷, no libm; the
// argument domain is [0, π/4]). The voice filter's Engine::fixedSin delegates
// here, so the filter family shares one evaluation (AD-7).
[[nodiscard]] float fixedSin (float x) noexcept;

// The derived parameters: everything the RT path reads, precomputed by the
// ENGINE thread (the one derivation — the RT only multiplies/adds, AD-3).
// Trivially copyable: it travels inside the snapshot's insert rows.
//
//   filter:   the SVF's f1 (2·fixedSin(ω/2), clamped to kFilterF1Clamp — the
//             voice filter's stability clamp) and the damping g (the
//             resonance 0..100 mapped into the SVF's stable window 0.05..1.0).
//   EQ:       the three band factors (kEqGainFactors, gain+12), the low/high
//             shelf one-pole coefficients (pinned 300 Hz / 4 kHz crossovers)
//             and the mid SVF's f1 (the mid-frequency step through the SAME
//             cutoff table + clamp).
//   comp:     the threshold as a linear scale, the peak follower's per-sample
//             attack/release coefficients and 1/ratio (the static curve —
//             no soft knee, no RMS, pure arithmetic).
//   delay:    the ring length in frames (the time step at the project rate,
//             round-nearest, inside the pinned ring) and feedback/mix.
//   reverb:   the buffer span in frames (size scales the pinned ring down;
//             the state never grows), the damping factor and mix. The comb
//             feedback is pinned 0.6 (documented once, in the derivation).
//   saturate: the drive factor (1..4 × input) and the mix factor.
struct EffectDerived
{
    float f1 = 0.0f;
    float g = 0.0f;
    float lowGain = 1.0f;
    float midGain = 1.0f;
    float highGain = 1.0f;
    float eqLowA = 0.0f;
    float eqHighA = 0.0f;
    float midF1 = 0.0f;
    float threshold = 1.0f;
    float attack = 0.0f;
    float release = 0.0f;
    float ratioInv = 1.0f;
    int delayFrames = 0;
    float feedback = 0.0f;
    float mix = 0.0f;
    int sizeFrames = 0;
    float damp = 0.0f;
    float drive = 0.0f;
};

// One preallocated effect instance: the type tag, the derived coefficients and
// the SMALL variant state (per channel — the instance never allocates, AD-5).
// The delay/reverb ring state is fixed-size PER SLOT (the pinned worst-case
// budget in Constants.h) and travels beside the instances — see DelayState /
// ReverbState; the mixer graph owns one of each per slot and passes them to
// processEffect. Owned by the mixer graph; reset in place.
struct Effect
{
    int type = gc::core::kEffectNone;
    EffectDerived d {};

    // filter: the per-channel SVF state (low/band).
    float svfLow[2] {};
    float svfBand[2] {};
    // EQ: the low/high shelf one-poles, per channel.
    float eqLow[2] {};
    float eqHigh[2] {};
    // compressor: the per-channel peak follower.
    float peak[2] {};
};

// The delay's fixed-size per-slot ring (AD-5): two channels ×
// kEffectDelayBufferFrames frames. The ring never grows — the derived frame
// count selects the read span.
struct DelayState
{
    float buf[2][gc::core::kEffectDelayBufferFrames] {};
    int pos = 0;
};

// The reverb's fixed-size per-slot ring + the dampers' state (AD-5).
struct ReverbState
{
    float buf[2][gc::core::kEffectReverbBufferFrames] {};
    int pos = 0;
    float damp[2] {};
};

// The one engine-thread derivation: the persisted integer row → the derived
// coefficients (table lookups + pure arithmetic only, AD-7/AD-8). The rate is
// the project rate. An unknown type derives the empty variant (never run).
void deriveEffectParams (int type, const int* params, int rateHz, EffectDerived& out) noexcept;

// RT (buffer boundary): select the variant and reset ITS state (a type switch
// resets the newly-selected instance — including the slot's delay/reverb
// rings; a parameter-only edit with the same type only updates the
// coefficients — AD-5's tail rule).
void prepareEffect (Effect& effect, DelayState& delay, ReverbState& reverb,
                    int type, const EffectDerived& derived) noexcept;

// RT (one stereo frame, in place). The caller chains slots in slot order.
void processEffect (Effect& effect, DelayState& delay, ReverbState& reverb,
                    float& left, float& right) noexcept;

} // namespace gc::core::dsp

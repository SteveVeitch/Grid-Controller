#include "TestToneSource.h"

#include <cmath>
#include <numbers>
#include "base/AudioBuffer.h"

namespace gc::core::io
{
void TestToneSource::prepare (double sampleRate, float amplitude)
{
    // Guard the RT contract: a rate below 1.0 would truncate the phase wrap to
    // zero (n % 0), and a non-finite or out-of-range amplitude would poison
    // every converted sample. Anything invalid falls back to the defaults.
    const bool rateOk = sampleRate >= 1.0;
    const bool amplitudeOk = std::isfinite (amplitude) && amplitude >= -1.0f && amplitude <= 1.0f;
    sampleRate_ = rateOk ? sampleRate : kDefaultSampleRateHz;
    amplitude_  = amplitudeOk ? amplitude : kTestToneAmplitude;
}

void TestToneSource::processAudio (gc::AudioBuffer<float>& buffer, std::int64_t samplePosition)
{
    const int channels = buffer.getNumChannels();
    const int frames = buffer.getNumSamples();
    if (channels <= 0 || frames <= 0)
        return;

    // Wrap the phase argument at exactly one second of samples: identical integer
    // inputs always reach std::sin bit-identically (AD-7), and keeping the argument
    // small avoids any variation in large-argument range reduction.
    const auto wrap = static_cast<std::int64_t> (sampleRate_);

    for (int ch = 0; ch < channels; ++ch)
    {
        // Write pointer hoisted once per channel — no per-sample lookups on the RT path.
        auto* dst = buffer.getWritePointer (ch);

        for (int i = 0; i < frames; ++i)
        {
            const auto n = samplePosition + static_cast<std::int64_t> (i);
            const auto wrapped = static_cast<double> (n % wrap);
            const auto theta = std::numbers::pi_v<double> * 2.0 * (kTestToneFrequencyHz * wrapped) / sampleRate_;
            dst[i] = amplitude_ * static_cast<float> (std::sin (theta));
        }
    }
}
} // namespace gc::core::io

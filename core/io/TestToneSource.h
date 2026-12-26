#pragma once

#include "IAudioIoPort.h"
#include "base/AudioBuffer.h"

namespace gc::core::io
{
// Story 1 test tone: a deterministic 440 Hz sine. Synthesis is a pure function of
// the stream sample position, so (a) repeated runs are bit-identical (AD-7) and
// (b) tone phase and the sample counter continue across stream reopens — the
// shell adapter supplies the continuous position when the device changes.
class TestToneSource final : public AudioClientCallback
{
public:
    void prepare (double sampleRate = kDefaultSampleRateHz,
                  float amplitude = kTestToneAmplitude);

    // RT: no allocation, no locking, no file I/O, no blocking wait (AD-3).
    void processAudio (gc::AudioBuffer<float>& buffer, std::int64_t samplePosition) override;

    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] float  amplitude()  const noexcept { return amplitude_; }

private:
    double sampleRate_ = kDefaultSampleRateHz;
    float  amplitude_ = kTestToneAmplitude;
};
} // namespace gc::core::io

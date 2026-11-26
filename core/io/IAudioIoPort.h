#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include <cstdint>

#include "Constants.h"
#include "PortStatus.h"

namespace gc::core::io
{
//==============================================================================
// Request for a new stream. The adapter reports what the device actually granted
// — rate and buffer size are never silently different from the request (AD-13).
struct AudioStreamConfig
{
    double sampleRate = kDefaultSampleRateHz;
    int requestedBufferFrames = 0;   // 0 = adapter default (kMaxBufferFrames); device may adjust
    int outputChannels = 2;
};

// What is actually running, or the zeros of a closed stream. `modeReason` always
// says how this mode/rate/buffer came about; a shared fallback must name its
// reason and latency impact — never silent.
struct AudioStreamInfo
{
    bool   exclusiveMode = false;
    double sampleRate = 0.0;         // actual device rate
    int    bufferFrames = 0;         // actual device buffer size in frames (budget: kMinBufferFrames..kMaxBufferFrames)
    int    outputChannels = 0;
    juce::String modeReason;
};

// Result of an open attempt: a visible status plus the live stream's info.
struct StreamOpenResult
{
    PortStatus status;
    AudioStreamInfo info;
};

//==============================================================================
// Client side of the audio I/O port — implemented by the core (story 1:
// TestToneSource), invoked by the shell's RT audio thread.
//
// AD-3: processAudio runs on the RT audio callback thread and must perform no
// allocation, no locking, no file I/O and no blocking wait.
class AudioClientCallback
{
public:
    virtual ~AudioClientCallback() = default;

    // Must fill every channel of every frame of `buffer`. `samplePosition` is the
    // continuous stream sample position — it keeps counting across device-change
    // reopens, so tone phase and sample counters continue (AD-4 time authority).
    virtual void processAudio (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition) = 0;
};

//==============================================================================
// Audio I/O port — implemented by each shell (Windows: WASAPI adapter). The
// adapter owns the device; the core only ever sees this contract (AD-1).
class IAudioIoPort
{
public:
    virtual ~IAudioIoPort() = default;

    // Non-RT (UI thread). Exclusive-first with a visible shared fallback (Windows
    // platform obligation): an exclusive failure is reported with its reason and
    // the shared fallback names its latency impact. Refusals return a failure
    // status with a visible reason — no exception crosses the boundary.
    [[nodiscard]] virtual StreamOpenResult open (const AudioStreamConfig& config, AudioClientCallback& client) = 0;

    // Non-RT (UI thread).
    virtual void close() = 0;

    // Info of the live session; zeros while no stream is open.
    [[nodiscard]] virtual AudioStreamInfo currentInfo() const = 0;

    // Non-RT (UI thread). Device-change detection is shell-owned and
    // polling-based (AD-12 — never a single framework notification). If the
    // default output device changed, the stream reopens with the same client;
    // the continuous sample position (and therefore the tone phase) continues.
    // Returns ok with a reason string describing what happened (log line on
    // reopen), or a failure status with a visible reason.
    virtual PortStatus pollDeviceChange() = 0;

    // Non-RT. Total samples handed to the client across all stream sessions —
    // this counter continues across device-change reopens (never resets).
    [[nodiscard]] virtual std::int64_t renderedSamplePosition() const = 0;
};
} // namespace gc::core::io

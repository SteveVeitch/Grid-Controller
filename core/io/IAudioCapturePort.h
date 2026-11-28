#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>

#include "Constants.h"
#include "PortStatus.h"

namespace gc::core::io
{
//==============================================================================
// Story 11 (CAP-3) — the capture port, mirroring the output port's shape
// (IAudioIoPort.h): the adapter owns the device; the core only ever sees this
// contract (AD-1). All platform API use lives in the shells' adapters
// (Windows: WASAPI capture; Android: AAudio input) — never inside core/.
//
// Request for a new input stream. The adapter reports what the device actually
// granted — rate and buffer size are never silently different from the request
// (AD-13; the output port's honesty rules held to the capture side).
struct AudioCaptureConfig
{
    double sampleRate = kDefaultSampleRateHz;
    int requestedBufferFrames = 0;   // 0 = adapter default (kMaxBufferFrames); device may adjust
    int inputChannels = 1;           // the app is mono/stereo end to end (kMaxImportChannels)
};

// What is actually running, or the zeros of a closed stream. `modeReason` always
// says how this mode/rate/buffer came about; a shared fallback must name its
// reason and latency impact — never silent (the output port's language).
struct AudioCaptureInfo
{
    bool   exclusiveMode = false;
    double sampleRate = 0.0;         // actual granted rate
    int    bufferFrames = 0;         // actual device buffer size in frames
    int    inputChannels = 0;
    juce::String modeReason;
};

// Result of an open attempt: a visible status plus the live stream's info.
struct CaptureStreamOpenResult
{
    PortStatus status;
    AudioCaptureInfo info;
};

//==============================================================================
// Client side of the capture port — implemented by the core (story 11:
// CaptureRecorder, the ONE capture accumulator), invoked by the shell's RT
// input thread.
//
// AD-3: processInput runs on the RT audio-callback thread and must perform no
// allocation, no locking, no file I/O and no blocking wait. `planar` holds
// `frames` samples per channel for the granted input channel count;
// `streamPosition` is the continuous input stream sample position — it keeps
// counting across device-change reopens (AD-4's one time authority, capture
// side).
class AudioCaptureClientCallback
{
public:
    virtual ~AudioCaptureClientCallback() = default;

    virtual void processInput (const float* const* planar, int frames, std::int64_t streamPosition) = 0;
};

//==============================================================================
// The audio capture port — implemented by each shell (Windows: WASAPI capture
// adapter; Android: AAudio input adapter). Exclusive-first with a visible
// shared fallback, the poll/reopen discipline, and the continuous captured
// position (the output port's shape, mirrored — AD-1/AD-12).
class IAudioCapturePort
{
public:
    virtual ~IAudioCapturePort() = default;

    // Non-RT (UI thread). Exclusive-first with a visible shared fallback: an
    // exclusive failure is reported with its reason and the shared fallback
    // names its latency impact. Refusals return a failure status with a
    // visible reason naming the stage — no exception crosses the boundary.
    [[nodiscard]] virtual CaptureStreamOpenResult open (const AudioCaptureConfig& config,
                                                        AudioCaptureClientCallback& client) = 0;

    // Non-RT (UI thread).
    virtual void close() = 0;

    // Info of the live session; zeros while no stream is open.
    [[nodiscard]] virtual AudioCaptureInfo currentInfo() const = 0;

    // Non-RT (UI thread). Device-change detection is shell-owned and
    // polling-based (AD-12 — never a single framework notification). If the
    // default capture device changed (or the stream died), the stream reopens
    // with the same client; the continuous captured position continues.
    virtual PortStatus pollDeviceChange() = 0;

    // Non-RT. Total input samples accepted across all stream sessions — this
    // counter continues across device-change reopens (never resets).
    [[nodiscard]] virtual std::int64_t capturedSamplePosition() const = 0;
};
} // namespace gc::core::io

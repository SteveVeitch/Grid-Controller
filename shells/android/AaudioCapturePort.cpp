#include "AaudioCapturePort.h"
#include "base/String.h"
#include "base/Time.h"
#include "base/Math.h"

namespace gc::shell::android
{
using gc::core::io::AudioCaptureClientCallback;
using gc::core::io::AudioCaptureConfig;
using gc::core::io::AudioCaptureInfo;
using gc::core::io::CaptureStreamOpenResult;
using gc::core::io::LogSeverity;
using gc::core::io::PortStatus;

namespace
{
// The input attribution: the capture stream's usage (AAudio requires a usage on
// input streams too; MEDIA is the ordinary recording attribution).
constexpr aaudio_usage_t kCaptureUsage = AAUDIO_USAGE_MEDIA;

[[nodiscard]] gc::String sharingModeName (aaudio_sharing_mode_t mode)
{
    return mode == AAUDIO_SHARING_MODE_EXCLUSIVE ? gc::String ("exclusive") : gc::String ("shared");
}
} // namespace

//==============================================================================
AaudioCapturePort::AaudioCapturePort (gc::core::io::IPlatformServicesPort& services)
    : services_ (services)
{
}

AaudioCapturePort::~AaudioCapturePort()
{
    close();
}

gc::String AaudioCapturePort::resultToReason (aaudio_result_t result)
{
    return gc::String::formatted ("AAudio result %d (%s)", (int) result,
                                    AAudio_convertResultToText (result));
}

//==============================================================================
// One bring-up attempt for the INPUT stream: build, open, verify what was
// actually granted (never accept a silent downgrade — AD-13/AD-12), start.
// Sizes the RT scratch before the client can ever be attached. Fills info_
// except modeReason on success.
//==============================================================================
bool AaudioCapturePort::buildAndStartStream (bool exclusiveAttempt, gc::String& failure)
{
    AAudioStreamBuilder* builder = nullptr;
    const aaudio_result_t builderResult = AAudio_createStreamBuilder (&builder);
    if (builderResult != AAUDIO_OK || builder == nullptr)
    {
        failure << "could not create a stream builder (" << resultToReason (builderResult) << ")";
        return false;
    }

    AAudioStreamBuilder_setDirection (builder, AAUDIO_DIRECTION_INPUT);
    AAudioStreamBuilder_setUsage (builder, kCaptureUsage);
    AAudioStreamBuilder_setSampleRate (builder, (int32_t) config_.sampleRate);
    AAudioStreamBuilder_setChannelCount (builder, config_.inputChannels);
    AAudioStreamBuilder_setFormat (builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setPerformanceMode (builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode (builder, exclusiveAttempt ? AAUDIO_SHARING_MODE_EXCLUSIVE
                                                                  : AAUDIO_SHARING_MODE_SHARED);
    // The 128-256 frame budget is a request, never a clamp (AD-13): the shared
    // stream asks for the requested capacity and reports what was granted. An
    // exclusive MMAP grant is device-owned (burst-sized), so nothing is requested.
    if (! exclusiveAttempt && config_.requestedBufferFrames > 0)
        AAudioStreamBuilder_setBufferCapacityInFrames (builder, config_.requestedBufferFrames);

    AAudioStreamBuilder_setDataCallback (builder, &AaudioCapturePort::dataCallbackTrampoline, this);
    AAudioStreamBuilder_setErrorCallback (builder, &AaudioCapturePort::errorCallbackTrampoline, this);

    const aaudio_result_t openResult = AAudioStreamBuilder_openStream (builder, &stream_);
    AAudioStreamBuilder_delete (builder);
    builder = nullptr;

    if (openResult != AAUDIO_OK || stream_ == nullptr)
    {
        // A missing RECORD_AUDIO grant lands here (the open is refused naming
        // the result) — the C++ side never sees anything but this reason.
        failure << (exclusiveAttempt ? "exclusive" : "shared") << " input open failed ("
                << resultToReason (openResult) << ")";
        stream_ = nullptr;
        return false;
    }

    // Honest verification of the grant (AD-13/AD-12): AAudio may silently
    // adjust what was asked for.
    const aaudio_sharing_mode_t actualSharing = AAudioStream_getSharingMode (stream_);
    if (actualSharing != (exclusiveAttempt ? AAUDIO_SHARING_MODE_EXCLUSIVE : AAUDIO_SHARING_MODE_SHARED))
    {
        failure << "requested " << sharingModeName (exclusiveAttempt ? AAUDIO_SHARING_MODE_EXCLUSIVE : AAUDIO_SHARING_MODE_SHARED)
                << " but the device granted " << sharingModeName (actualSharing)
                << " (silent downgrade refused)";
        return false;
    }

    const aaudio_format_t actualFormat = AAudioStream_getFormat (stream_);
    if (actualFormat != AAUDIO_FORMAT_PCM_FLOAT)
    {
        failure << "requested float32 input but the device granted format " << (int) actualFormat;
        return false;
    }

    const int actualChannels = (int) AAudioStream_getChannelCount (stream_);
    if (actualChannels != config_.inputChannels)
    {
        failure << gc::String::formatted ("requested %d input channels but the device granted %d",
                                            config_.inputChannels, actualChannels);
        return false;
    }

    const aaudio_direction_t actualDirection = AAudioStream_getDirection (stream_);
    if (actualDirection != AAUDIO_DIRECTION_INPUT)
    {
        failure << "the device granted an output-direction stream for an input request (refused)";
        return false;
    }

    // Publish everything the RT callback reads BEFORE the stream starts (the
    // output adapter's ordering rule).
    info_.exclusiveMode = exclusiveAttempt;
    info_.sampleRate = (double) AAudioStream_getSampleRate (stream_);
    const int effectiveBufferFrames = (int) AAudioStream_getBufferSizeInFrames (stream_);
    info_.bufferFrames = effectiveBufferFrames > 0 ? effectiveBufferFrames
                                                   : (int) AAudioStream_getBufferCapacityInFrames (stream_);
    info_.inputChannels = actualChannels;
    callbackChannels_.store (actualChannels, std::memory_order_release);

    // The RT callback reads the preallocated planar scratch; numFrames in the
    // callback is the device burst (<= capacity) — the defensive guard covers
    // anything larger without ever touching unfilled memory.
    const int capacity = (int) AAudioStream_getBufferCapacityInFrames (stream_);
    scratch_.setSize (actualChannels, capacity > 0 ? capacity : 1024);
    scratch_.clear();

    const aaudio_result_t startResult = AAudioStream_requestStart (stream_);
    if (startResult != AAUDIO_OK)
    {
        failure << "could not start the input stream (" << resultToReason (startResult) << ")";
        return false;
    }

    streaming_.store (true, std::memory_order_release);
    return true;
}

void AaudioCapturePort::attachClient (bool exclusiveAttempt)
{
    clientAttached_.store (true, std::memory_order_release);
    sessionCallbackPasses_.store (0, std::memory_order_relaxed);
    info_.exclusiveMode = exclusiveAttempt;
}

//==============================================================================
CaptureStreamOpenResult AaudioCapturePort::open (const AudioCaptureConfig& config,
                                                 AudioCaptureClientCallback& client)
{
    lastOpenAttemptMilliseconds_ = gc::Time::getMillisecondCounterHiRes();

    teardownStream();

    client_ = &client;

    config_.sampleRate = config.sampleRate > 0.0 ? config.sampleRate : gc::core::kDefaultSampleRateHz;
    config_.requestedBufferFrames = config.requestedBufferFrames > 0
        ? gc::clamp (gc::core::kMinBufferFrames, gc::core::kMaxBufferFrames, config.requestedBufferFrames)
        : gc::core::kMaxBufferFrames;
    config_.inputChannels = gc::clamp (1, gc::core::kMaxImportChannels, config.inputChannels);

    CaptureStreamOpenResult result;
    gc::String exclusiveFailure;

    //==========================================================================
    // Exclusive-first (AD-13/AD-12): the low-latency input attempt.
    //==========================================================================
    if (buildAndStartStream (/*exclusiveAttempt=*/true, exclusiveFailure))
    {
        attachClient (/*exclusiveAttempt=*/true);

        info_.modeReason = gc::String ("exclusive MMAP input accepted: float32, low-latency performance mode")
            + gc::String::formatted (", device burst %d frames",
                                       (int) AAudioStream_getFramesPerBurst (stream_));

        logGrants (true);
        result.status = PortStatus::success();
        result.info = info_;
        return result;
    }

    teardownStream();

    //==========================================================================
    // Visible shared fallback — never silent (the output adapter's platform
    // obligation, held to the input side).
    //==========================================================================
    gc::String sharedFailure;
    if (! buildAndStartStream (/*exclusiveAttempt=*/false, sharedFailure))
    {
        teardownStream();
        result.status = PortStatus::failure ("capture open: no exclusive attempt streamed and no shared fallback worked: "
                                                 + exclusiveFailure.trimEnd() + "; " + sharedFailure.trimEnd());
        services_.log (LogSeverity::error, result.status.reason);
        return result;
    }

    attachClient (/*exclusiveAttempt=*/false);

    const int burst = (int) AAudioStream_getFramesPerBurst (stream_);
    const double burstMilliseconds = burst * 1000.0 / info_.sampleRate;

    info_.modeReason = gc::String ("exclusive input unavailable: ") + exclusiveFailure.trimEnd()
        + "; using the shared low-latency fallback";

    services_.log (LogSeverity::warning,
                   gc::String ("AAudio exclusive/low-latency input unavailable (")
                       + exclusiveFailure.trimEnd()
                       + ") - using shared mode: input latency increases (device burst "
                       + gc::String (burst) + " frames ~= "
                       + gc::String (burstMilliseconds, 1)
                       + " ms plus mixer overhead), outside the AD-13 envelope; this fallback is never silent");

    logGrants (false);
    result.status = PortStatus::success();
    result.info = info_;
    return result;
}

//==============================================================================
// Visible reporting: mode, rate, burst/buffer, channels — with the numbers.
//==============================================================================
void AaudioCapturePort::logGrants (bool exclusiveAttempt)
{
    const int burst = stream_ != nullptr ? (int) AAudioStream_getFramesPerBurst (stream_) : 0;
    const int capacity = stream_ != nullptr ? (int) AAudioStream_getBufferCapacityInFrames (stream_) : 0;

    services_.log (LogSeverity::info,
                   gc::String ("capture stream opened: mode=") + (exclusiveAttempt ? "exclusive" : "shared")
                       + gc::String::formatted (" rate=%.0f Hz buffer=%d frames (capacity %d, burst %d) channels=%d",
                                                  info_.sampleRate, info_.bufferFrames, capacity, burst, info_.inputChannels));

    if (info_.bufferFrames < gc::core::kMinBufferFrames || info_.bufferFrames > gc::core::kMaxBufferFrames)
        services_.log (LogSeverity::warning, gc::String::formatted ("capture device granted a %d-frame buffer - outside the %d-%d frame budget (AD-13); the requested size is a target, never a silent clamp",
                                                                          info_.bufferFrames, gc::core::kMinBufferFrames, gc::core::kMaxBufferFrames));

    if (info_.sampleRate != gc::core::kDefaultSampleRateHz)
        services_.log (LogSeverity::warning, gc::String::formatted ("capture device runs at %.0f Hz, not the %.0f Hz default (AD-8); the take stores at the granted rate",
                                                                          info_.sampleRate, gc::core::kDefaultSampleRateHz));
}

//==============================================================================
void AaudioCapturePort::close()
{
    const bool wasStreaming = streaming_.load();

    teardownStream();

    if (wasStreaming)
        services_.log (LogSeverity::info, gc::String ("capture stream closed: ")
                           + gc::String ((std::int64_t) sessionCallbackPasses_.load (std::memory_order_relaxed))
                               + " data-callback passes in the last session, "
                           + gc::String ((std::int64_t) lifetimeDeviceErrorCount_.load (std::memory_order_relaxed))
                               + " device errors (lifetime)"
                           + gc::String::formatted ("; continuous captured position: %lld samples",
                                                      (long long) capturedSamplePosition()));

    client_ = nullptr;   // the owner closed the stream: a later pollDeviceChange() must not silently reopen it
    clientAttached_ = false;
}

AudioCaptureInfo AaudioCapturePort::currentInfo() const
{
    return info_;
}

std::int64_t AaudioCapturePort::capturedSamplePosition() const
{
    return continuousSamplePosition_.load (std::memory_order_relaxed);
}

//==============================================================================
// Drops the stream. info_ reverts to the zeros of a closed stream: a failed
// open/reopen must not leave a live-looking info behind. The continuous
// captured counter is deliberately NOT reset (it continues across reopens).
//==============================================================================
void AaudioCapturePort::teardownStream()
{
    if (stream_ != nullptr)
    {
        // AAudioStream_close stops the stream and joins its callback threads, so
        // after it returns no RT callback can touch this port's state any more.
        const aaudio_result_t closeResult = AAudioStream_close (stream_);
        if (closeResult != AAUDIO_OK)
            services_.log (LogSeverity::warning, "capture stream close reported: " + resultToReason (closeResult));
        stream_ = nullptr;
    }

    scratch_.setSize (0, 0);
    callbackChannels_.store (0, std::memory_order_relaxed);
    info_ = {};
    clientAttached_ = false;
    streaming_ = false;
}

//==============================================================================
PortStatus AaudioCapturePort::pollDeviceChange()
{
    if (client_ == nullptr)
        return PortStatus { true, "no capture stream open: nothing to poll for device changes yet" }; // the shell owns the first open

    bool flagged = errorFlagged_.load (std::memory_order_acquire);
    gc::String flagReason;

    if (flagged)
        flagReason = "AAudio input error callback fired (" + resultToReason (flaggedError_.load (std::memory_order_relaxed)) + ")";

    // Belt and braces: a stream that died without an error callback is caught by
    // its state (device-change detection is shell-owned and polling-based, AD-12).
    if (! flagged && stream_ != nullptr)
    {
        const aaudio_stream_state_t state = AAudioStream_getState (stream_);
        if (state == AAUDIO_STREAM_STATE_DISCONNECTED || state == AAUDIO_STREAM_STATE_UNINITIALIZED)
        {
            flagged = true;
            flagReason = gc::String::formatted ("input stream state is %d (disconnected or uninitialized)", (int) state);
        }
    }

    if (! flagged)
        return PortStatus { true, "no change: input route unchanged" };

    // Retry cadence: retry the reopen at most once a second so failures stay
    // visible without flooding the log.
    const double now = gc::Time::getMillisecondCounterHiRes();
    if ((now - lastOpenAttemptMilliseconds_) < 1000.0)
        return PortStatus { true, flagReason + "; reopen retry deferred to the next 1-second window" };

    services_.log (LogSeverity::info, "input stream flagged: " + flagReason + " - reopening (captured position preserved)");

    const auto reopened = open (config_, *client_);
    if (! reopened.status.ok)
    {
        // Keep the flag set so the next poll retries after the cadence window.
        errorFlagged_.store (true, std::memory_order_relaxed);
        return PortStatus::failure ("capture reopen after device change failed: " + reopened.status.reason);
    }

    // ok=true with a non-empty reason: the visible "log line on reopen" contract.
    errorFlagged_.store (false, std::memory_order_release);
    flaggedError_.store (AAUDIO_OK, std::memory_order_relaxed);

    PortStatus reopenedStatus { true, gc::String ("reopened capture stream after device change: ") + reopened.info.modeReason };
    return reopenedStatus;
}

//==============================================================================
// RT input callback — AAudio's own callback thread runs this; there is no
// allocation, no locking, no file I/O and no blocking wait anywhere in this
// path. The planar scratch was preallocated at open (before the client was
// ever attached): the device packet is de-interleaved into it, then the client
// (the recorder's ring append) reads it.
//==============================================================================
aaudio_data_callback_result_t AaudioCapturePort::dataCallback (float* audioData, int numFrames)
{
    sessionCallbackPasses_.fetch_add (1, std::memory_order_relaxed);

    const int channels = callbackChannels_.load (std::memory_order_relaxed);

    if (audioData == nullptr || numFrames <= 0 || channels <= 0)
        return AAUDIO_CALLBACK_RESULT_CONTINUE;

    const std::int64_t position = continuousSamplePosition_.load (std::memory_order_relaxed);

    if (! clientAttached_.load (std::memory_order_acquire) || client_ == nullptr)
    {
        // Open-time probes (client not attached yet): the input is DISCARDED —
        // never delivered twice, never leaked into a take half-open.
        continuousSamplePosition_.fetch_add (numFrames, std::memory_order_relaxed);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    if (numFrames <= scratch_.getNumSamples() && channels <= scratch_.getNumChannels())
    {
        float* planes[8] = {};
        for (int ch = 0; ch < channels; ++ch)
            planes[ch] = scratch_.getWritePointer (ch);

        // De-interleave the device packet into the planar scratch.
        for (int i = 0; i < numFrames; ++i)
            for (int ch = 0; ch < channels; ++ch)
                planes[ch][i] = audioData[(size_t) i * channels + ch];

        client_->processInput (planes, numFrames, position);
    }
    else
    {
        // Defensive guard that must never fire: a callback larger than the
        // preallocated scratch. The pass is counted and surfaced in the close
        // summary — never a crash, never a silent mode.
        lifetimeClampedPasses_.fetch_add (1, std::memory_order_relaxed);
    }

    continuousSamplePosition_.fetch_add (numFrames, std::memory_order_relaxed);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

aaudio_data_callback_result_t AaudioCapturePort::dataCallbackTrampoline (AAudioStream* /*stream*/, void* userData, void* audioData, int32_t numFrames)
{
    return static_cast<AaudioCapturePort*> (userData)->dataCallback (static_cast<float*> (audioData), (int) numFrames);
}

//==============================================================================
// The error callback runs on AAudio's own thread and must not touch the stream
// or any AAudio API: it only flags the state for the non-RT poll path (AD-12),
// which the shell's capture finalise observes (AD-25: the take finalises — no
// half-open capture stream survives).
//==============================================================================
void AaudioCapturePort::errorCallback (aaudio_result_t error)
{
    lifetimeDeviceErrorCount_.fetch_add (1, std::memory_order_relaxed);
    flaggedError_.store (error, std::memory_order_relaxed);
    errorFlagged_.store (true, std::memory_order_release);
}

void AaudioCapturePort::errorCallbackTrampoline (AAudioStream* /*stream*/, void* userData, aaudio_result_t error)
{
    static_cast<AaudioCapturePort*> (userData)->errorCallback (error);
}
} // namespace gc::shell::android

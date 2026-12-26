#include "AudioPort.h"
#include <chrono>
#include <thread>
#include "base/String.h"
#include "base/Time.h"
#include "base/AudioBuffer.h"
#include "base/Math.h"

namespace gc::shell::android
{
using gc::core::io::AudioClientCallback;
using gc::core::io::AudioStreamConfig;
using gc::core::io::AudioStreamInfo;
using gc::core::io::LogSeverity;
using gc::core::io::PortStatus;
using gc::core::io::StreamOpenResult;

namespace
{
// The usage hint for the output stream. AAUDIO_USAGE_MEDIA is the ordinary
// media-app usage; low latency comes from the performance mode + exclusive
// attempt, not from special-casing the usage.
constexpr aaudio_usage_t kStreamUsage = AAUDIO_USAGE_MEDIA;

[[nodiscard]] gc::String sharingModeName (aaudio_sharing_mode_t mode)
{
    return mode == AAUDIO_SHARING_MODE_EXCLUSIVE ? gc::String ("exclusive") : gc::String ("shared");
}

[[nodiscard]] gc::String formatName (aaudio_format_t format)
{
    switch (format)
    {
        case AAUDIO_FORMAT_PCM_FLOAT:       return "float32";
        case AAUDIO_FORMAT_PCM_I16:         return "int16";
        case AAUDIO_FORMAT_UNSPECIFIED:     return "unspecified";
        default: break;
    }
    return gc::String::formatted ("format %d", (int) format);
}
} // namespace

//==============================================================================
AaudioAudioPort::AaudioAudioPort (gc::core::io::IPlatformServicesPort& services)
    : services_ (services)
{
}

AaudioAudioPort::~AaudioAudioPort()
{
    close();
}

gc::String AaudioAudioPort::resultToReason (aaudio_result_t result)
{
    return gc::String::formatted ("AAudio result %d (%s)", (int) result,
                                    AAudio_convertResultToText (result));
}

//==============================================================================
// One bring-up attempt: build the stream, open it, verify what was actually
// granted (never accept a silent downgrade — AD-13/AD-12), start it, and (for
// the exclusive attempt) probe that consumption tracks realtime while rendering
// digital silence. Sizes the RT scratch before the client can ever be attached.
// Fills info_ except modeReason on success. On failure the caller tears the
// stream down; the reason strings accumulate in `failure`.
//==============================================================================
bool AaudioAudioPort::buildAndStartStream (bool exclusiveAttempt, gc::String& failure)
{
    AAudioStreamBuilder* builder = nullptr;
    const aaudio_result_t builderResult = AAudio_createStreamBuilder (&builder);
    if (builderResult != AAUDIO_OK || builder == nullptr)
    {
        failure << "could not create a stream builder (" << resultToReason (builderResult) << ")";
        return false;
    }

    AAudioStreamBuilder_setDirection (builder, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setUsage (builder, kStreamUsage);
    AAudioStreamBuilder_setSampleRate (builder, (int32_t) config_.sampleRate);
    AAudioStreamBuilder_setChannelCount (builder, config_.outputChannels);
    AAudioStreamBuilder_setFormat (builder, AAUDIO_FORMAT_PCM_FLOAT);
    AAudioStreamBuilder_setPerformanceMode (builder, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode (builder, exclusiveAttempt ? AAUDIO_SHARING_MODE_EXCLUSIVE
                                                                  : AAUDIO_SHARING_MODE_SHARED);
    // The 128-256 frame budget is a request, never a clamp (AD-13): the shared
    // stream asks for the requested capacity and reports what was granted. An
    // exclusive MMAP grant is device-owned (burst-sized), so nothing is requested.
    if (! exclusiveAttempt && config_.requestedBufferFrames > 0)
        AAudioStreamBuilder_setBufferCapacityInFrames (builder, config_.requestedBufferFrames);

    AAudioStreamBuilder_setDataCallback (builder, &AaudioAudioPort::dataCallbackTrampoline, this);
    AAudioStreamBuilder_setErrorCallback (builder, &AaudioAudioPort::errorCallbackTrampoline, this);

    const aaudio_result_t openResult = AAudioStreamBuilder_openStream (builder, &stream_);
    AAudioStreamBuilder_delete (builder);
    builder = nullptr;

    if (openResult != AAUDIO_OK || stream_ == nullptr)
    {
        failure << (exclusiveAttempt ? "exclusive" : "shared") << " open failed ("
                << resultToReason (openResult) << ")";
        stream_ = nullptr;
        return false;
    }

    // Honest verification of the grant: AAudio may silently adjust what was
    // asked for, and a silent degradation is never accepted (AD-13/AD-12).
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
        failure << "requested float32 but the device granted " << formatName (actualFormat);
        return false;
    }

    const int actualChannels = (int) AAudioStream_getChannelCount (stream_);
    if (actualChannels != config_.outputChannels)
    {
        failure << gc::String::formatted ("requested %d channels but the device granted %d",
                                            config_.outputChannels, actualChannels);
        return false;
    }

    // Publish everything the RT callback reads BEFORE the stream starts: an early
    // data callback sees channels == 0 and would otherwise return without
    // zeroing the device buffer (one buffer of uninitialized garbage).
    info_.exclusiveMode = exclusiveAttempt;
    info_.sampleRate = (double) AAudioStream_getSampleRate (stream_);
    const int effectiveBufferFrames = (int) AAudioStream_getBufferSizeInFrames (stream_);
    info_.bufferFrames = effectiveBufferFrames > 0 ? effectiveBufferFrames
                                                   : (int) AAudioStream_getBufferCapacityInFrames (stream_);
    info_.outputChannels = actualChannels;
    callbackChannels_.store (actualChannels, std::memory_order_release);

    // The RT callback renders digital silence until the client is attached, so
    // the scratch must exist before attachClient() flips that flag. numFrames in
    // the callback is the device burst (<= capacity); the callback's defensive
    // guard covers anything larger without ever touching unfilled memory.
    const int capacity = (int) AAudioStream_getBufferCapacityInFrames (stream_);
    scratch_.setSize (actualChannels, capacity > 0 ? capacity : 1024);
    scratch_.clear();

    // Baseline the new stream's own xrun counter so a mid-session reopen never
    // undercounts lifetime xruns with the old stream's final value (the
    // exclusive probe refines this after its own window).
    xrunBaseline_ = gc::maxOf ((std::int32_t) 0, AAudioStream_getXRunCount (stream_));

    const aaudio_result_t startResult = AAudioStream_requestStart (stream_);
    if (startResult != AAUDIO_OK)
    {
        failure << "could not start the stream (" << resultToReason (startResult) << ")";
        return false;
    }

    streaming_.store (true, std::memory_order_release);

    if (exclusiveAttempt && ! probeTracksRealtime (failure))
        return false; // probe failures keep the visible reason in `failure`

    return true;
}

//==============================================================================
// Probes a just-started stream: does consumption actually track realtime? The
// client is not attached yet (digital silence — no chopped tone bursts leak
// through), the window is 120 ms, and an xrun inside the window fails the
// attempt: a stream that gulps is audibly broken and must never be mistaken for
// a working stream (mirrors the WASAPI adapter's probe).
//==============================================================================
bool AaudioAudioPort::probeTracksRealtime (gc::String& failure)
{
    const std::int32_t xrunsBefore = gc::maxOf ((std::int32_t) 0, AAudioStream_getXRunCount (stream_));

    const std::int64_t framesBefore = AAudioStream_getFramesRead (stream_);
    if (framesBefore < 0)
    {
        failure << "could not query the stream's consumed-frames position ("
                << resultToReason ((aaudio_result_t) framesBefore) << ")";
        return false;
    }

    std::this_thread::sleep_for (std::chrono::milliseconds (120)); // UI thread: the probe window (the WASAPI probe's Sleep (120))

    const std::int64_t framesAfter = AAudioStream_getFramesRead (stream_);
    if (framesAfter < 0)
    {
        failure << "stream died during the realtime probe ("
                << resultToReason ((aaudio_result_t) framesAfter) << ")";
        return false;
    }

    const std::int32_t xrunsAfter = gc::maxOf ((std::int32_t) 0, AAudioStream_getXRunCount (stream_));
    const std::int64_t advanced = framesAfter - framesBefore;
    const std::int64_t expected = (std::int64_t) (config_.sampleRate * 0.120);

    if (advanced < (std::int64_t) ((double) expected * 0.9))
    {
        failure << gc::String::formatted ("the stream consumed %lld frames in the 120 ms probe window"
                                            " (expected at least %lld) - it does not track realtime",
                                            (long long) advanced, (long long) expected);
        return false;
    }

    if (xrunsAfter > xrunsBefore)
    {
        failure << gc::String::formatted ("the stream reported %d xrun(s) during the 120 ms realtime probe - the granted buffer gulps",
                                            xrunsAfter - xrunsBefore);
        return false;
    }

    xrunBaseline_ = xrunsAfter;
    return true;
}

// Flips the RT callback from digital silence to the client. Per-session stats
// restart here; lifetime stats (silent probe passes, clamped passes, device
// errors) keep counting.
void AaudioAudioPort::attachClient (bool exclusiveAttempt)
{
    clientAttached_.store (true, std::memory_order_release);
    sessionCallbackPasses_.store (0, std::memory_order_relaxed);
    info_.exclusiveMode = exclusiveAttempt;
}

//==============================================================================
StreamOpenResult AaudioAudioPort::open (const AudioStreamConfig& config, AudioClientCallback& client)
{
    lastOpenAttemptMilliseconds_ = gc::Time::getMillisecondCounterHiRes();

    teardownStream();

    client_ = &client;

    // Requests outside the budget/contract are clamped for the device, and the
    // clamp is a visible reason like every other narrowing (never silent).
    if (config.requestedBufferFrames > 0
        && (config.requestedBufferFrames < gc::core::kMinBufferFrames
            || config.requestedBufferFrames > gc::core::kMaxBufferFrames))
    {
        services_.log (LogSeverity::warning,
                       gc::String::formatted ("requested %d-frame buffer clamped into the %d-%d AD-13 budget",
                                                config.requestedBufferFrames,
                                                gc::core::kMinBufferFrames, gc::core::kMaxBufferFrames));
    }

    if (config.outputChannels < 1 || config.outputChannels > 8)
    {
        services_.log (LogSeverity::warning,
                       gc::String::formatted ("requested %d output channels clamped to %d (supported range 1-8)",
                                                config.outputChannels, gc::clamp (1, 8, config.outputChannels)));
    }

    config_.sampleRate = config.sampleRate > 0.0 ? config.sampleRate : gc::core::kDefaultSampleRateHz;
    config_.requestedBufferFrames = config.requestedBufferFrames > 0
        ? gc::clamp (gc::core::kMinBufferFrames, gc::core::kMaxBufferFrames, config.requestedBufferFrames)
        : gc::core::kMaxBufferFrames;
    config_.outputChannels = gc::clamp (1, 8, config.outputChannels);

    StreamOpenResult result;
    gc::String exclusiveFailure;

    //==========================================================================
    // Exclusive-first (AD-13/AD-12): the low-latency attempt. Probes render
    // digital silence, so a failed attempt never leaks an audible burst.
    //==========================================================================
    if (buildAndStartStream (/*exclusiveAttempt=*/true, exclusiveFailure))
    {
        attachClient (/*exclusiveAttempt=*/true);

        info_.modeReason = gc::String ("exclusive MMAP accepted: float32, low-latency performance mode")
            + gc::String::formatted (", device burst %d frames",
                                       (int) AAudioStream_getFramesPerBurst (stream_));

        logGrants (true);
        result.status = PortStatus::success();
        result.info = info_;
        return result;
    }

    teardownStream();

    //==========================================================================
    // Visible shared fallback: when the exclusive attempt does not stream, the
    // stream opens SHARED with the low-latency performance mode and the warning
    // names the reason and the latency impact — never silent (platform
    // obligation, mirroring the WASAPI adapter's shared fallback).
    //==========================================================================
    gc::String sharedFailure;
    if (! buildAndStartStream (/*exclusiveAttempt=*/false, sharedFailure))
    {
        teardownStream();
        result.status = PortStatus::failure ("no exclusive attempt streamed and no shared fallback worked: "
                                             + exclusiveFailure.trimEnd() + "; " + sharedFailure.trimEnd());
        services_.log (LogSeverity::error, "audio open failed: " + result.status.reason);
        return result;
    }

    attachClient (/*exclusiveAttempt=*/false);

    const int burst = (int) AAudioStream_getFramesPerBurst (stream_);
    const double burstMilliseconds = burst * 1000.0 / info_.sampleRate;

    info_.modeReason = gc::String ("exclusive mode unavailable: ") + exclusiveFailure.trimEnd()
        + "; using the shared low-latency fallback";

    services_.log (LogSeverity::warning,
                   gc::String ("AAudio exclusive/low-latency mode unavailable (")
                       + exclusiveFailure.trimEnd()
                       + ") - using shared mode: output latency increases (device burst "
                       + gc::String (burst) + " frames ~= "
                       + gc::String (burstMilliseconds, 1)
                       + " ms plus mixer overhead), outside the AD-13 envelope; this fallback is never silent");

    logGrants (false);
    result.status = PortStatus::success();
    result.info = info_;
    return result;
}

//==============================================================================
// Visible reporting: mode, rate, burst/buffer — plus budget warnings (reported
// with the numbers, never degraded silently, AD-13).
//==============================================================================
void AaudioAudioPort::logGrants (bool exclusiveAttempt)
{
    const int burst = stream_ != nullptr ? (int) AAudioStream_getFramesPerBurst (stream_) : 0;
    const int capacity = stream_ != nullptr ? (int) AAudioStream_getBufferCapacityInFrames (stream_) : 0;

    services_.log (LogSeverity::info,
                   gc::String ("audio stream opened: mode=") + (exclusiveAttempt ? "exclusive" : "shared")
                       + gc::String::formatted (" rate=%.0f Hz buffer=%d frames (capacity %d, burst %d) channels=%d",
                                                  info_.sampleRate, info_.bufferFrames, capacity, burst, info_.outputChannels));

    if (info_.bufferFrames < gc::core::kMinBufferFrames || info_.bufferFrames > gc::core::kMaxBufferFrames)
        services_.log (LogSeverity::warning, gc::String::formatted ("device granted a %d-frame buffer - outside the %d-%d frame budget (AD-13); the requested size is a target, never a silent clamp",
            info_.bufferFrames, gc::core::kMinBufferFrames, gc::core::kMaxBufferFrames));

    if (info_.sampleRate != gc::core::kDefaultSampleRateHz)
        services_.log (LogSeverity::warning, gc::String::formatted ("device runs at %.0f Hz, not the %.0f Hz default (AD-8)",
            info_.sampleRate, gc::core::kDefaultSampleRateHz));
}

//==============================================================================
void AaudioAudioPort::close()
{
    const bool wasStreaming = streaming_.load();

    teardownStream();

    if (wasStreaming)
        services_.log (LogSeverity::info, gc::String ("stream closed: ")
                       + gc::String ((std::int64_t) sessionCallbackPasses_.load (std::memory_order_relaxed))
                           + " data-callback passes in the last session, "
                       + gc::String ((std::int64_t) lifetimeSilentPasses_.load (std::memory_order_relaxed))
                           + " silent passes, "
                       + gc::String ((std::int64_t) lifetimeClampedPasses_.load (std::memory_order_relaxed))
                           + " oversized-frame guards, "
                       + gc::String ((std::int64_t) lifetimeDeviceErrorCount_.load (std::memory_order_relaxed))
                           + " device errors, "
                       + gc::String ((std::int64_t) lifetimeXruns_.load (std::memory_order_relaxed))
                           + " xruns (lifetime)"
                       + gc::String::formatted ("; continuous sample counter: %lld rendered samples",
                                                  (long long) renderedSamplePosition()));

    client_ = nullptr;   // the owner closed the stream: a later pollDeviceChange() must not silently reopen it
    clientAttached_ = false;
}

AudioStreamInfo AaudioAudioPort::currentInfo() const
{
    return info_;
}

std::int32_t AaudioAudioPort::currentDeviceId() const
{
    return stream_ != nullptr ? (std::int32_t) AAudioStream_getDeviceId (stream_) : -1;
}

std::int64_t AaudioAudioPort::renderedSamplePosition() const
{
    return continuousSamplePosition_.load (std::memory_order_relaxed);
}

//==============================================================================
// Drops the stream. info_ reverts to the zeros of a closed stream: a failed
// open/reopen must not leave a live-looking info behind. The continuous sample
// counter is deliberately NOT reset (tone phase + counter continue across
// reopens, AD-4/AD-12).
//==============================================================================
void AaudioAudioPort::teardownStream()
{
    if (stream_ != nullptr)
    {
        if (streaming_.load (std::memory_order_relaxed))
        {
            // Fold the session's underruns into the lifetime count before the
            // stream (and its counters) disappears.
            const std::int32_t xruns = AAudioStream_getXRunCount (stream_);
            if (xruns > xrunBaseline_)
                lifetimeXruns_.fetch_add (xruns - xrunBaseline_, std::memory_order_relaxed);
            xrunBaseline_ = xruns > 0 ? xruns : 0;
        }

        // AAudioStream_close stops the stream and joins its callback threads, so
        // after it returns no RT callback can touch this port's state any more.
        const aaudio_result_t closeResult = AAudioStream_close (stream_);
        if (closeResult != AAUDIO_OK)
            services_.log (LogSeverity::warning, "stream close reported: " + resultToReason (closeResult));
        stream_ = nullptr;
    }

    scratch_.setSize (0, 0);
    callbackChannels_.store (0, std::memory_order_relaxed);
    info_ = {};
    clientAttached_ = false;
    streaming_ = false;
}

//==============================================================================
PortStatus AaudioAudioPort::pollDeviceChange()
{
    if (client_ == nullptr)
        return PortStatus { true, "no stream open: nothing to poll for device changes yet" }; // the shell owns the first open

    bool flagged = errorFlagged_.load (std::memory_order_acquire);
    gc::String flagReason;

    if (flagged)
        flagReason = "AAudio error callback fired (" + resultToReason (flaggedError_.load (std::memory_order_relaxed)) + ")";

    // Belt and braces: a stream that died without an error callback is caught by
    // its state (device-change detection is shell-owned and polling-based, AD-12
    // — never a single framework notification).
    if (! flagged && stream_ != nullptr)
    {
        const aaudio_stream_state_t state = AAudioStream_getState (stream_);
        if (state == AAUDIO_STREAM_STATE_DISCONNECTED || state == AAUDIO_STREAM_STATE_UNINITIALIZED)
        {
            flagged = true;
            flagReason = gc::String::formatted ("stream state is %d (disconnected or uninitialized)", (int) state);
        }
    }

    if (! flagged)
        return PortStatus { true, "no change: output route unchanged" };

    // Retry cadence: retry the reopen at most once a second so failures stay
    // visible without flooding the log.
    const double now = gc::Time::getMillisecondCounterHiRes();
    if ((now - lastOpenAttemptMilliseconds_) < 1000.0)
        return PortStatus { true, flagReason + "; reopen retry deferred to the next 1-second window" };

    services_.log (LogSeverity::info, "output stream flagged: " + flagReason + " - reopening (sample position preserved)");

    const auto reopened = open (config_, *client_);
    if (! reopened.status.ok)
    {
        // Keep the flag set so the next poll retries after the cadence window.
        errorFlagged_.store (true, std::memory_order_relaxed);
        return PortStatus::failure ("reopen after device change failed: " + reopened.status.reason);
    }

    // ok=true with a non-empty reason: the visible "log line on reopen" contract.
    // A healthy reopened stream must stop re-triggering the reopen loop: the
    // flag was consumed by this reopen, so clear it and the error payload with
    // it (the error callback and the failed-reopen path are the only writers
    // that set it true).
    errorFlagged_.store (false, std::memory_order_release);
    flaggedError_.store (AAUDIO_OK, std::memory_order_relaxed);

    PortStatus reopenedStatus { true, gc::String ("reopened stream after device change: ") + reopened.info.modeReason };
    return reopenedStatus;
}

//==============================================================================
// RT audio callback — the rtAudioCallback role from the AD-3 inventory. AAudio's
// own callback thread runs this; there is no allocation, no locking, no file
// I/O and no blocking wait anywhere in this path. The planar scratch was
// preallocated at open (before the client was ever attached).
//==============================================================================
void AaudioAudioPort::dataCallback (float* audioData, int numFrames)
{
    sessionCallbackPasses_.fetch_add (1, std::memory_order_relaxed);

    const int channels = callbackChannels_.load (std::memory_order_relaxed);

    if (audioData == nullptr || numFrames <= 0 || channels <= 0)
        return;

    const std::int64_t position = continuousSamplePosition_.load (std::memory_order_relaxed);

    if (! clientAttached_.load (std::memory_order_acquire) || client_ == nullptr)
    {
        // Open-time probes (client not attached yet): render digital silence
        // instead of leaking a chopped tone burst through the client.
        for (int i = 0; i < numFrames * channels; ++i)
            audioData[i] = 0.0f;

        lifetimeSilentPasses_.fetch_add (1, std::memory_order_relaxed);
        continuousSamplePosition_.fetch_add (numFrames, std::memory_order_relaxed);
        return;
    }

    // RT-safe section: the client fills the preallocated planar scratch, then we
    // interleave it into the device buffer. No allocation, no locks, no I/O, no
    // blocking anywhere in this path (AD-3).
    if (numFrames <= scratch_.getNumSamples() && channels <= scratch_.getNumChannels())
    {
        float* planes[8] = {};
        for (int ch = 0; ch < channels; ++ch)
            planes[ch] = scratch_.getWritePointer (ch);

        gc::AudioBuffer<float> view (planes, channels, numFrames);
        client_->processAudio (view, position);

        for (int i = 0; i < numFrames; ++i)
            for (int ch = 0; ch < channels; ++ch)
                audioData[(size_t) i * channels + ch] = planes[ch][i];
    }
    else
    {
        // Defensive guard that must never fire: a callback larger than the
        // preallocated scratch. Fill silence and surface the count in the close
        // summary — never a crash. (A live configuration is never silently
        // degraded: the silent fill is a bring-up bug signal, not a mode.)
        for (int i = 0; i < numFrames * channels; ++i)
            audioData[i] = 0.0f;

        lifetimeClampedPasses_.fetch_add (1, std::memory_order_relaxed);
    }

    continuousSamplePosition_.fetch_add (numFrames, std::memory_order_relaxed);
}

aaudio_data_callback_result_t AaudioAudioPort::dataCallbackTrampoline (AAudioStream* /*stream*/, void* userData, void* audioData, int32_t numFrames)
{
    static_cast<AaudioAudioPort*> (userData)->dataCallback (static_cast<float*> (audioData), (int) numFrames);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}

//==============================================================================
// The error callback runs on AAudio's own thread and must not touch the stream
// or any AAudio API: it only flags the state for the non-RT poll path (AD-12),
// which reopens with the same client and the continuous sample counter intact.
//==============================================================================
void AaudioAudioPort::errorCallback (aaudio_result_t error)
{
    lifetimeDeviceErrorCount_.fetch_add (1, std::memory_order_relaxed);
    flaggedError_.store (error, std::memory_order_relaxed);
    errorFlagged_.store (true, std::memory_order_release);
}

void AaudioAudioPort::errorCallbackTrampoline (AAudioStream* /*stream*/, void* userData, aaudio_result_t error)
{
    static_cast<AaudioAudioPort*> (userData)->errorCallback (error);
}
} // namespace gc::shell::android

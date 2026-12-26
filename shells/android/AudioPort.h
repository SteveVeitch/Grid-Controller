#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

// The only AAudio header in the project — it lives here, never inside core/ (AD-1).
#include <aaudio/AAudio.h>

#include <atomic>
#include <cstdint>

#include "Constants.h"
#include "io/IAudioIoPort.h"
#include "io/IPlatformServicesPort.h"
#include "base/String.h"
#include "base/AudioBuffer.h"

namespace gc::shell::android
{
// AAudio audio adapter — the Android implementation of the core's audio I/O port,
// mirroring the WASAPI adapter's shape (shells/windows/WasapiAudioPort.h: the
// adapter owns the device; TestToneSource is the client; atomic continuous
// position; visible modeReason).
//
//  - Exclusive-first (AD-13/AD-12): the low-latency attempt opens with
//    AAUDIO_SHARING_MODE_EXCLUSIVE + AAUDIO_PERFORMANCE_MODE_LOW_LATENCY. What the
//    device actually granted (sharing mode, rate, burst, capacity) is verified
//    after the open — AAudio may silently downgrade a request, and a silent
//    degradation is never accepted. Every rejection is captured as a reason.
//  - Visible shared fallback: when the exclusive attempt does not stream, the
//    stream opens SHARED with the low-latency performance mode and a warning
//    names the reason and the latency impact — never silent.
//  - Stream error / output-route change: the AAudio error callback only sets a
//    flag (no AAudio call happens on the error thread); the non-RT poll path
//    sees the flagged state and reopens the stream with the same client. The
//    continuous sample counter (and therefore the tone phase) continues.
//  - Granted rate and buffer are reported honestly: a 128–256 frame request may
//    be granted larger (burst multiples) — reported with the numbers (AD-13).
//
// AD-3: the RT role is filled by AAudio's own data-callback thread. Inside the
// client callback there is no allocation, no locking, no file I/O and no blocking
// wait; the planar scratch it fills is preallocated at open.
class AaudioAudioPort final : public gc::core::io::IAudioIoPort
{
public:
    explicit AaudioAudioPort (gc::core::io::IPlatformServicesPort& services);
    ~AaudioAudioPort() override;

    [[nodiscard]] gc::core::io::StreamOpenResult open (const gc::core::io::AudioStreamConfig& config, gc::core::io::AudioClientCallback& client) override;
    void close() override;
    [[nodiscard]] gc::core::io::AudioStreamInfo currentInfo() const override;
    // Story 18 (AD-12): the live stream's device id (the route classifier's
    // primary input), or -1 while no stream is open. Non-RT (message thread).
    [[nodiscard]] std::int32_t currentDeviceId() const;
    gc::core::io::PortStatus pollDeviceChange() override;
    [[nodiscard]] std::int64_t renderedSamplePosition() const override;

private:
    // Brings up one stream (exclusive attempt or shared fallback): build, open,
    // verify the grant, start, and (exclusive only) probe realtime tracking while
    // rendering digital silence. Sizes the RT scratch. Fills info_ except
    // modeReason. Failure reasons accumulate in `failure` — never silent (AD-13).
    [[nodiscard]] bool buildAndStartStream (bool exclusiveAttempt, gc::String& failure);

    // Non-RT (UI thread), 120 ms window against the just-started stream.
    [[nodiscard]] bool probeTracksRealtime (gc::String& failure);

    // Drops the stream and reverts info_ to the zeros of a closed stream; the
    // continuous sample counter is deliberately NOT reset. AAudioStream_close
    // joins the RT callback threads before any state is touched.
    void teardownStream();

    void attachClient (bool exclusiveAttempt);
    void logGrants (bool exclusiveAttempt);
    [[nodiscard]] static gc::String resultToReason (aaudio_result_t result);

    // AAudio callbacks (static trampolines; userData is this port).
    static aaudio_data_callback_result_t dataCallbackTrampoline (AAudioStream* stream, void* userData, void* audioData, int32_t numFrames);
    static void errorCallbackTrampoline (AAudioStream* stream, void* userData, aaudio_result_t error);
    void dataCallback (float* audioData, int numFrames);
    void errorCallback (aaudio_result_t error);

    gc::core::io::IPlatformServicesPort& services_;
    gc::core::io::AudioClientCallback* client_ = nullptr;
    gc::core::io::AudioStreamConfig config_;

    AAudioStream* stream_ = nullptr;
    gc::AudioBuffer<float> scratch_;   // planar staging, allocated at open, touched only on the RT thread
    std::atomic<int> callbackChannels_ { 0 };  // written at open, read on the RT thread
    std::atomic<bool> clientAttached_ { false }; // written on the message thread, read on the RT callback thread

    std::atomic<bool> streaming_ { false };
    std::atomic<bool> errorFlagged_ { false };          // set by the error callback, consumed by pollDeviceChange()
    std::atomic<aaudio_result_t> flaggedError_ { AAUDIO_OK };

    std::atomic<std::int64_t> continuousSamplePosition_ { 0 }; // keeps counting across reopens
    std::atomic<std::int32_t> sessionCallbackPasses_ { 0 };
    std::atomic<std::int32_t> lifetimeSilentPasses_ { 0 };
    std::atomic<std::int32_t> lifetimeClampedPasses_ { 0 };
    std::atomic<std::int32_t> lifetimeDeviceErrorCount_ { 0 };
    std::atomic<std::int32_t> lifetimeXruns_ { 0 };

    gc::core::io::AudioStreamInfo info_;
    double lastOpenAttemptMilliseconds_ = 0.0; // reopen cadence for flagged streams
    std::int32_t xrunBaseline_ = 0;            // xruns observed before the live stream was established (non-RT)
};
} // namespace gc::shell::android

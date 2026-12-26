#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

// The only AAudio header in the shell — it lives here, never inside core/ (AD-1).
#include <aaudio/AAudio.h>

#include <atomic>
#include <cstdint>

#include "Constants.h"
#include "io/IAudioCapturePort.h"
#include "io/IPlatformServicesPort.h"
#include "base/String.h"
#include "base/AudioBuffer.h"

namespace gc::shell::android
{
// AAudio capture adapter — the Android implementation of the core's capture
// port (story 11, CAP-3), mirroring the output adapter's shape
// (shells/android/AudioPort.h — the adapter owns the device; the core
// CaptureRecorder is the client; atomic continuous position; visible
// modeReason).
//
//  - Exclusive-first input (AD-13/AD-12): the low-latency attempt opens with
//    AAUDIO_SHARING_MODE_EXCLUSIVE + AAUDIO_PERFORMANCE_MODE_LOW_LATENCY and
//    direction INPUT. What the device actually granted is verified after the
//    open — a silent downgrade is never accepted; every rejection is a reason.
//  - Visible shared fallback: when the exclusive attempt does not stream, the
//    input stream opens SHARED with the low-latency performance mode and a
//    warning names the reason and the latency impact — never silent.
//  - Stream error / input-route change: the AAudio error callback only sets a
//    flag (no AAudio call happens on the error thread); the non-RT poll path
//    sees the flagged state and reopens the stream with the same client. The
//    continuous captured counter continues (AD-25: an interruption is the
//    SHELL's finalise path, not a silent reopen-continue).
//  - Granted rate and buffer are reported honestly (AD-13).
//
// AD-3: the RT role is filled by AAudio's own data-callback thread. Inside the
// client callback there is no allocation, no locking, no file I/O and no
// blocking wait; the planar scratch it reads from is preallocated at open.
class AaudioCapturePort final : public gc::core::io::IAudioCapturePort
{
public:
    explicit AaudioCapturePort (gc::core::io::IPlatformServicesPort& services);
    ~AaudioCapturePort() override;

    [[nodiscard]] gc::core::io::CaptureStreamOpenResult open (const gc::core::io::AudioCaptureConfig& config,
                                                              gc::core::io::AudioCaptureClientCallback& client) override;
    void close() override;
    [[nodiscard]] gc::core::io::AudioCaptureInfo currentInfo() const override;
    gc::core::io::PortStatus pollDeviceChange() override;
    [[nodiscard]] std::int64_t capturedSamplePosition() const override;

private:
    // Brings up one input stream (exclusive attempt or shared fallback): build,
    // open, verify the grant, start. Sizes the RT scratch. Fills info_ except
    // modeReason. Failure reasons accumulate in `failure` — never silent (AD-13).
    [[nodiscard]] bool buildAndStartStream (bool exclusiveAttempt, gc::String& failure);

    // Drops the stream and reverts info_ to the zeros of a closed stream; the
    // continuous captured counter is deliberately NOT reset. AAudioStream_close
    // joins the RT callback threads before any state is touched.
    void teardownStream();

    void attachClient (bool exclusiveAttempt);
    void logGrants (bool exclusiveAttempt);
    [[nodiscard]] static gc::String resultToReason (aaudio_result_t result);

    // AAudio callbacks (static trampolines; userData is this port).
    static aaudio_data_callback_result_t dataCallbackTrampoline (AAudioStream* stream, void* userData, void* audioData, int32_t numFrames);
    static void errorCallbackTrampoline (AAudioStream* stream, void* userData, aaudio_result_t error);
    aaudio_data_callback_result_t dataCallback (float* audioData, int numFrames);
    void errorCallback (aaudio_result_t error);

    gc::core::io::IPlatformServicesPort& services_;
    gc::core::io::AudioCaptureClientCallback* client_ = nullptr;
    gc::core::io::AudioCaptureConfig config_;

    AAudioStream* stream_ = nullptr;
    gc::AudioBuffer<float> scratch_;   // planar staging, allocated at open, touched only on the RT thread
    std::atomic<int> callbackChannels_ { 0 };      // written at open, read on the RT thread
    std::atomic<bool> clientAttached_ { false };   // written on the message thread, read on the RT callback thread

    std::atomic<bool> streaming_ { false };
    std::atomic<bool> errorFlagged_ { false };          // set by the error callback, consumed by pollDeviceChange()
    std::atomic<aaudio_result_t> flaggedError_ { AAUDIO_OK };

    std::atomic<std::int64_t> continuousSamplePosition_ { 0 }; // keeps counting across reopens
    std::atomic<std::int32_t> sessionCallbackPasses_ { 0 };
    std::atomic<std::int32_t> lifetimeClampedPasses_ { 0 };
    std::atomic<std::int32_t> lifetimeDeviceErrorCount_ { 0 };

    gc::core::io::AudioCaptureInfo info_;
    double lastOpenAttemptMilliseconds_ = 0.0; // reopen cadence for flagged streams
};
} // namespace gc::shell::android

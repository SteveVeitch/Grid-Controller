#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

// JUCE includes windows.h first with the right settings; the WASAPI SDK headers
// follow. These are the only WASAPI headers in the shell, and they live here —
// never inside core/ (AD-1).
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <thread>

#include "Constants.h"
#include "io/IAudioCapturePort.h"
#include "io/IPlatformServicesPort.h"
#include "base/String.h"
#include "base/AudioBuffer.h"

namespace gc::shell::windows
{
// WASAPI capture adapter — the Windows implementation of the core's capture
// port (story 11, CAP-3), mirroring the output adapter's discipline
// (WasapiAudioPort.h):
//
//  - Exclusive-first input on the default eCapture endpoint: the device is
//    opened in exclusive mode when it accepts one of our capture formats
//    (48 kHz float32, then 16-bit PCM); every rejection is captured as a
//    reason string.
//  - Visible shared fallback: when exclusive mode is denied, the input stream
//    opens in shared mode and a warning names the reason and the latency
//    impact — never silent. (The test bed's microphone typically refuses
//    exclusive input; the fallback's warning is the visible contract, and the
//    Fold7's AAudio grant is the acceptance surface.)
//  - Device change / stream error: pollDeviceChange() (UI thread) watches the
//    default capture endpoint and reopens the stream with the same client —
//    the continuous captured position continues across reopens.
//
// AD-3: the only RT-side work is the WASAPI capture pump thread, which
// instantiates the rtAudioCallback role. Inside the client callback there is
// no allocation, no locking, no file I/O and no blocking wait.
class WasapiCapturePort final : public gc::core::io::IAudioCapturePort
{
public:
    explicit WasapiCapturePort (gc::core::io::IPlatformServicesPort& services);
    ~WasapiCapturePort() override;

    [[nodiscard]] gc::core::io::CaptureStreamOpenResult open (const gc::core::io::AudioCaptureConfig& config,
                                                              gc::core::io::AudioCaptureClientCallback& client) override;
    void close() override;
    [[nodiscard]] gc::core::io::AudioCaptureInfo currentInfo() const override;
    gc::core::io::PortStatus pollDeviceChange() override;
    [[nodiscard]] std::int64_t capturedSamplePosition() const override;

private:
    // Per-session values the RT thread reads (borrowed COM pointers — the port
    // owns them and joins the thread before releasing anything).
    struct RtSession
    {
        IAudioCaptureClient* captureClient = nullptr;
        IAudioClient* audioClient = nullptr;
        int channels = 0;
        bool floatFormat = true;
        HANDLE stopEvent = nullptr;
        HANDLE captureEvent = nullptr;
        std::uint32_t waitTimeoutMs = 100;
    };

    void stopRtThread();
    void teardownStream();
    [[nodiscard]] bool ensureEnumerator (gc::String& reason);
    void rtLoop (RtSession session);

    gc::core::io::IPlatformServicesPort& services_;
    gc::core::io::AudioCaptureClientCallback* client_ = nullptr;
    gc::core::io::AudioCaptureConfig config_;

    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator_;
    Microsoft::WRL::ComPtr<IMMDevice> device_;
    Microsoft::WRL::ComPtr<IAudioClient> audioClient_;
    Microsoft::WRL::ComPtr<IAudioCaptureClient> captureClient_;

    HANDLE captureEvent_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    std::thread rtThread_;

    std::atomic<bool> streaming_ { false };
    std::atomic<std::uint32_t> rtErrors_ { 0 };   // reset at every open — the poll's error-flag window
    std::atomic<std::uint64_t> continuousSamplePosition_ { 0 }; // keeps counting across reopens

    gc::AudioBuffer<float> scratch_;   // planar staging, allocated at open, touched only on the RT thread
    bool formatIsFloat_ = true;

    gc::core::io::AudioCaptureInfo info_;
    gc::String defaultEndpointId_;
    gc::String deviceName_;
    double lastOpenAttemptMilliseconds_ = 0.0; // retry cadence for failed opens
};
} // namespace gc::shell::windows

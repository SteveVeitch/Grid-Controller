#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

// JUCE includes windows.h first with the right settings; the WASAPI SDK headers
// follow. These are the only WASAPI headers in the project, and they live here —
// never inside core/ (AD-1).
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

#include <atomic>
#include <cstdint>
#include <thread>

#include "Constants.h"
#include "io/IAudioIoPort.h"
#include "io/IPlatformServicesPort.h"
#include "base/String.h"
#include "base/AudioBuffer.h"

namespace gc::shell::windows
{
// WASAPI audio adapter — the Windows implementation of the core's audio I/O port.
//
//  - Exclusive-first: the device is opened in exclusive mode when it accepts one
//    of our formats (48 kHz stereo float32, then 16-bit PCM); every rejection is
//    captured as a reason string.
//  - Visible shared fallback: when exclusive mode is denied, the stream opens in
//    shared mode and a warning names the reason and the latency impact — never
//    silent (platform obligation, AD-13).
//  - Device change: pollDeviceChange() (UI thread) watches the default render
//    endpoint and reopens the stream with the continuous sample position intact.
//
// AD-3: the only RT-side work is the WASAPI pump thread, which instantiates the
// rtAudioCallback role. Inside the client callback there is no allocation, no
// locking, no file I/O and no blocking wait; the waits in the pump are the OS
// event mechanism itself.
class WasapiAudioPort final : public gc::core::io::IAudioIoPort
{
public:
    explicit WasapiAudioPort (gc::core::io::IPlatformServicesPort& services);
    ~WasapiAudioPort() override;

    [[nodiscard]] gc::core::io::StreamOpenResult open (const gc::core::io::AudioStreamConfig& config, gc::core::io::AudioClientCallback& client) override;
    void close() override;
    [[nodiscard]] gc::core::io::AudioStreamInfo currentInfo() const override;
    gc::core::io::PortStatus pollDeviceChange() override;
    [[nodiscard]] std::int64_t renderedSamplePosition() const override;

private:
    // Per-session values the RT thread reads. Copies of borrowed COM pointers —
    // the port owns them and joins the thread before releasing anything.
    struct RtSession
    {
        IAudioRenderClient* renderClient = nullptr;
        IAudioClient* audioClient = nullptr;
        std::uint32_t totalFrames = 0;
        int channels = 0;
        bool floatFormat = true;
        HANDLE stopEvent = nullptr;
        HANDLE renderEvent = nullptr;
        std::uint32_t waitTimeoutMs = 2;
    };

    void stopRtThread();
    void teardownStream();
    [[nodiscard]] bool ensureEnumerator (gc::String& reason);
    void rtLoop (RtSession session);
    void renderChunk (RtSession& session, std::uint32_t frames);

    gc::core::io::IPlatformServicesPort& services_;
    gc::core::io::AudioClientCallback* client_ = nullptr;
    gc::core::io::AudioStreamConfig config_;

    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator_;
    Microsoft::WRL::ComPtr<IMMDevice> device_;
    Microsoft::WRL::ComPtr<IAudioClient> audioClient_;
    Microsoft::WRL::ComPtr<IAudioRenderClient> renderClient_;

    HANDLE renderEvent_ = nullptr;
    HANDLE stopEvent_ = nullptr;
    std::thread rtThread_;

    std::atomic<bool> streaming_ { false };
    std::atomic<std::uint32_t> rtErrors_ { 0 };
    std::atomic<std::uint32_t> renders_ { 0 };
    std::atomic<std::uint32_t> eventWakes_ { 0 };
    std::atomic<std::uint32_t> timeoutWakes_ { 0 };
    std::atomic<std::int64_t> continuousSamplePosition_ { 0 }; // keeps counting across reopens

    gc::AudioBuffer<float> scratch_;   // planar staging, allocated at open, touched only on the RT thread
    bool formatIsFloat_ = true;          // device buffer format: float32 or 16-bit PCM
    bool clientAttached_ = false;        // false during probe bring-ups: the pump renders digital silence

    gc::core::io::AudioStreamInfo info_;
    gc::String defaultEndpointId_;
    gc::String deviceName_;
    double lastOpenAttemptMilliseconds_ = 0.0; // retry cadence for failed opens
};
} // namespace gc::shell::windows

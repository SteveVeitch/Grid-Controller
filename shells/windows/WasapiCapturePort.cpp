#include "WasapiCapturePort.h"

#include <functiondiscoverykeys_devpkey.h>

namespace gc::shell::windows
{
using gc::core::io::AudioCaptureClientCallback;
using gc::core::io::AudioCaptureConfig;
using gc::core::io::AudioCaptureInfo;
using gc::core::io::CaptureStreamOpenResult;
using gc::core::io::LogSeverity;
using gc::core::io::PortStatus;

namespace
{
// Well-known sub-format GUIDs, defined locally so no extra SDK import lib is
// needed (the output adapter's own local copies).
// {00000003-0000-0010-8000-00aa00389b71}
constexpr GUID kSubFormatIeeeFloat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
// {00000001-0000-0010-8000-00aa00389b71}
constexpr GUID kSubFormatPcm = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

[[nodiscard]] juce::String hresultToReason (HRESULT hr)
{
    switch (hr)
    {
        case AUDCLNT_E_NOT_INITIALIZED:            return "stream was not initialized";
        case AUDCLNT_E_ALREADY_INITIALIZED:        return "stream was already initialized";
        case AUDCLNT_E_WRONG_ENDPOINT_TYPE:        return "wrong endpoint type";
        case AUDCLNT_E_DEVICE_INVALIDATED:        return "audio device was invalidated (unplugged or disabled)";
        case AUDCLNT_E_UNSUPPORTED_FORMAT:         return "device rejected the requested format";
        case AUDCLNT_E_DEVICE_IN_USE:              return "device is in use by another application";
        case AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED: return "exclusive mode is not allowed for this device or session";
        case AUDCLNT_E_ENDPOINT_CREATE_FAILED:     return "audio endpoint creation failed";
        case AUDCLNT_E_SERVICE_NOT_RUNNING:        return "the Windows audio service is not running";
        case AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED:    return "requested buffer size is not aligned";
        case AUDCLNT_E_INVALID_DEVICE_PERIOD:      return "requested device period is invalid";
        case AUDCLNT_E_RESOURCES_INVALIDATED:      return "audio resources were invalidated (device unplugged or disabled)";
        default: break;
    }
    return juce::String::formatted ("HRESULT 0x%08X", (unsigned int) hr);
}

[[nodiscard]] REFERENCE_TIME framesToHns (std::uint32_t frames, double rate)
{
    return (REFERENCE_TIME) ((double) frames * 10000000.0 / rate + 0.5);
}

[[nodiscard]] WAVEFORMATEXTENSIBLE makeExtensible (double rate, int channels, int bits, bool isFloat)
{
    WAVEFORMATEXTENSIBLE f {};
    f.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    f.Format.nChannels = (WORD) channels;
    f.Format.nSamplesPerSec = (DWORD) (rate + 0.5);
    f.Format.wBitsPerSample = (WORD) bits;
    f.Format.nBlockAlign = (WORD) (channels * (bits / 8));
    f.Format.nAvgBytesPerSec = f.Format.nSamplesPerSec * f.Format.nBlockAlign;
    f.Format.cbSize = sizeof (WAVEFORMATEXTENSIBLE) - sizeof (WAVEFORMATEX); // 22
    f.Samples.wValidBitsPerSample = (WORD) bits;
    f.dwChannelMask = channels >= 2 ? (DWORD) (SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT) : (DWORD) SPEAKER_FRONT_CENTER;
    f.SubFormat = isFloat ? kSubFormatIeeeFloat : kSubFormatPcm;
    return f;
}

[[nodiscard]] bool subFormatIs (const WAVEFORMATEX* format, const GUID& guid)
{
    if (format->wFormatTag != WAVE_FORMAT_EXTENSIBLE)
        return false;
    if (format->cbSize < 22)
        return false;
    const auto* ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE*> (format);
    return IsEqualGUID (ext->SubFormat, guid);
}

[[nodiscard]] bool isFloatFormat (const WAVEFORMATEX* format)
{
    return format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT || subFormatIs (format, kSubFormatIeeeFloat);
}

[[nodiscard]] bool isPcm16Format (const WAVEFORMATEX* format)
{
    return (format->wFormatTag == WAVE_FORMAT_PCM && format->wBitsPerSample == 16)
        || subFormatIs (format, kSubFormatPcm);
}

[[nodiscard]] juce::String endpointId (IMMDevice* device)
{
    LPWSTR id = nullptr;
    if (device == nullptr || FAILED (device->GetId (&id)) || id == nullptr)
        return {};
    const juce::String result (id);
    CoTaskMemFree (id);
    return result;
}

[[nodiscard]] juce::String endpointFriendlyName (IMMDevice* device)
{
    if (device == nullptr)
        return {};
    Microsoft::WRL::ComPtr<IPropertyStore> store;
    if (FAILED (device->OpenPropertyStore (STGM_READ, store.GetAddressOf())))
        return {};
    PROPVARIANT value;
    PropVariantInit (&value);
    juce::String name;
    if (SUCCEEDED (store->GetValue (PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR && value.pwszVal != nullptr)
        name = juce::String (value.pwszVal);
    PropVariantClear (&value);
    return name;
}
} // namespace

//==============================================================================
WasapiCapturePort::WasapiCapturePort (gc::core::io::IPlatformServicesPort& services)
    : services_ (services)
{
    stopEvent_ = CreateEventW (nullptr, FALSE, FALSE, nullptr);
    captureEvent_ = CreateEventW (nullptr, FALSE, FALSE, nullptr);
}

WasapiCapturePort::~WasapiCapturePort()
{
    close();

    if (stopEvent_ != nullptr)
        CloseHandle (stopEvent_);
    if (captureEvent_ != nullptr)
        CloseHandle (captureEvent_);

    enumerator_.Reset();
}

//==============================================================================
CaptureStreamOpenResult WasapiCapturePort::open (const AudioCaptureConfig& config,
                                                 AudioCaptureClientCallback& client)
{
    lastOpenAttemptMilliseconds_ = juce::Time::getMillisecondCounterHiRes();

    stopRtThread();
    teardownStream();

    client_ = &client;
    config_.sampleRate = config.sampleRate > 0.0 ? config.sampleRate : gc::core::kDefaultSampleRateHz;
    config_.requestedBufferFrames = config.requestedBufferFrames > 0
        ? juce::jlimit (gc::core::kMinBufferFrames, gc::core::kMaxBufferFrames, config.requestedBufferFrames)
        : gc::core::kMaxBufferFrames;
    config_.inputChannels = juce::jlimit (1, gc::core::kMaxImportChannels, config.inputChannels);

    CaptureStreamOpenResult result;

    juce::String reason;
    if (! ensureEnumerator (reason))
    {
        result.status = PortStatus::failure ("capture open (device stage): " + reason);
        services_.log (LogSeverity::error, result.status.reason);
        return result;
    }

    // Default capture endpoint (the microphone the stream will follow).
    {
        Microsoft::WRL::ComPtr<IMMDevice> device;
        const HRESULT hr = enumerator_->GetDefaultAudioEndpoint (eCapture, eConsole, device.GetAddressOf());
        if (FAILED (hr))
        {
            result.status = PortStatus::failure ("capture open (device stage): could not get the default capture endpoint: "
                                                     + hresultToReason (hr));
            services_.log (LogSeverity::error, result.status.reason);
            return result;
        }
        device_ = device;
        defaultEndpointId_ = endpointId (device_.Get());
        deviceName_ = endpointFriendlyName (device_.Get());
    }

    // An IAudioClient accepts Initialize exactly once per activation — every
    // stream attempt activates a fresh client first (the output adapter's rule).
    const auto activateFreshClient = [&] () -> juce::String
    {
        audioClient_.Reset();
        const HRESULT hr = device_->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) audioClient_.GetAddressOf());
        if (FAILED (hr))
            return "could not activate an audio client on '" + deviceName_ + "': " + hresultToReason (hr);
        return {};
    };

    REFERENCE_TIME deviceDefaultPeriodHns = 0;
    REFERENCE_TIME deviceMinPeriodHns = 0;
    juce::ignoreUnused (audioClient_->GetDevicePeriod (&deviceDefaultPeriodHns, &deviceMinPeriodHns));

    //==========================================================================
    // Bring-up: event handle, buffer size, capture client, scratch, Start, pump
    // thread. Fills info_ minus modeReason. Empty return = success.
    //==========================================================================
    bool exclusiveAttemptActive = false;
    WAVEFORMATEXTENSIBLE chosen {};

    const auto bringUpStream = [&] () -> juce::String
    {
        if (captureEvent_ == nullptr || stopEvent_ == nullptr)
            return "could not create the stream event handles";

        const HRESULT eventHr = audioClient_->SetEventHandle (captureEvent_);
        if (FAILED (eventHr))
            return "could not set the stream event handle: " + hresultToReason (eventHr);

        UINT32 actualFrames = 0;
        {
            const HRESULT hr = audioClient_->GetBufferSize (&actualFrames);
            if (FAILED (hr))
                return "could not query the device buffer size: " + hresultToReason (hr);
        }

        {
            const HRESULT hr = audioClient_->GetService (__uuidof (IAudioCaptureClient), (void**) captureClient_.GetAddressOf());
            if (FAILED (hr))
                return "could not get the capture client service: " + hresultToReason (hr);
        }

        scratch_.setSize (chosen.Format.nChannels, (int) actualFrames);
        scratch_.clear();
        formatIsFloat_ = isFloatFormat (&chosen.Format);

        {
            const HRESULT hr = audioClient_->Start();
            if (FAILED (hr))
                return "could not start the capture stream: " + hresultToReason (hr);
        }

        streaming_ = true;
        rtErrors_.store (0, std::memory_order_relaxed);   // the poll's error window: any count since this open is a flagged stream

        RtSession session;
        session.captureClient = captureClient_.Get();
        session.audioClient = audioClient_.Get();
        session.channels = chosen.Format.nChannels;
        session.floatFormat = formatIsFloat_;
        session.stopEvent = stopEvent_;
        session.captureEvent = captureEvent_;
        session.waitTimeoutMs = 100;   // the event wakes on packets; the timeout poll catches silent death

        try
        {
            rtThread_ = std::thread (&WasapiCapturePort::rtLoop, this, session);
        }
        catch (const std::exception&)
        {
            streaming_ = false;
            audioClient_->Stop();
            return "could not start the RT capture pump thread";
        }

        info_.exclusiveMode = exclusiveAttemptActive;
        info_.sampleRate = (double) chosen.Format.nSamplesPerSec;
        info_.bufferFrames = (int) actualFrames;
        info_.inputChannels = chosen.Format.nChannels;
        return {};
    };

    //==========================================================================
    // Exclusive-first: the requested format at the requested buffer, then at
    // the device period. Every rejection is captured as a visible reason.
    //==========================================================================
    juce::String exclusiveFailure;
    bool exclusiveOk = false;

    for (const bool wantFloat : { true, false })
    {
        if (exclusiveOk)
            break;

        chosen = makeExtensible (config_.sampleRate, config_.inputChannels, wantFloat ? 32 : 16, wantFloat);
        const juce::String formatName = wantFloat ? "32-bit float" : "16-bit PCM";

        const juce::String activationError = activateFreshClient();
        if (activationError.isNotEmpty())
        {
            exclusiveFailure += activationError + "; ";
            break;
        }

        const HRESULT supported = audioClient_->IsFormatSupported (AUDCLNT_SHAREMODE_EXCLUSIVE, &chosen.Format, nullptr);
        if (supported != S_OK)
        {
            exclusiveFailure += juce::String ("exclusive ") + formatName + " rejected (" + hresultToReason (supported) + "); ";
            continue;
        }

        // Event-driven exclusive capture is period-quantised: the device period
        // is the buffer the engine actually delivers on (the output adapter's
        // lesson — a shorter event buffer gulps).
        const REFERENCE_TIME durationHns = juce::jmax (framesToHns ((std::uint32_t) config_.requestedBufferFrames,
                                                                     chosen.Format.nSamplesPerSec),
                                                       deviceDefaultPeriodHns);
        const DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST;
        HRESULT hr = audioClient_->Initialize (AUDCLNT_SHAREMODE_EXCLUSIVE, flags, durationHns, durationHns,
                                               &chosen.Format, nullptr);
        if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED)
        {
            UINT32 alignedFrames = 0;
            if (SUCCEEDED (audioClient_->GetBufferSize (&alignedFrames)))
            {
                hr = audioClient_->Initialize (AUDCLNT_SHAREMODE_EXCLUSIVE, flags,
                                               framesToHns (alignedFrames, chosen.Format.nSamplesPerSec),
                                               framesToHns (alignedFrames, chosen.Format.nSamplesPerSec),
                                               &chosen.Format, nullptr);
            }
        }
        if (FAILED (hr))
        {
            exclusiveFailure += juce::String ("exclusive ") + formatName + " initialize failed (" + hresultToReason (hr) + "); ";
            continue;
        }

        exclusiveAttemptActive = true;
        const juce::String provisionError = bringUpStream();
        if (provisionError.isEmpty())
        {
            exclusiveOk = true;
            break;
        }
        exclusiveFailure += provisionError + "; ";
        teardownStream();
        exclusiveAttemptActive = false;
    }

    //==========================================================================
    // Visible shared fallback — never silent: the input stream opens SHARED and
    // the warning names the reason and the latency impact (the output adapter's
    // platform obligation, held to the capture side).
    //==========================================================================
    if (! exclusiveOk)
    {
        bool got = false;

        const juce::String activationError = activateFreshClient();
        if (activationError.isNotEmpty())
        {
            exclusiveFailure += activationError + "; ";
        }
        else
        {
            WAVEFORMATEX* closest = nullptr;

            chosen = makeExtensible (config_.sampleRate, config_.inputChannels, 32, true);
            HRESULT hr = audioClient_->IsFormatSupported (AUDCLNT_SHAREMODE_SHARED, &chosen.Format, &closest);

            if (hr == S_OK)
            {
                got = true;
            }
            else if (hr == S_FALSE && closest != nullptr)
            {
                if (closest->nChannels > gc::core::kMaxImportChannels)
                {
                    // Only mono/stereo can be adopted: the recorder's planar
                    // staging and the store are written for the app's convention.
                    exclusiveFailure += juce::String::formatted ("shared closest match has %u channels - only mono/stereo can be adopted; ",
                                                                 (unsigned int) closest->nChannels);
                }
                else if (isFloatFormat (closest))
                {
                    chosen = makeExtensible (closest->nSamplesPerSec, closest->nChannels, 32, true);
                    got = true;
                }
                else if (isPcm16Format (closest))
                {
                    chosen = makeExtensible (closest->nSamplesPerSec, closest->nChannels, 16, false);
                    got = true;
                }
                else
                {
                    exclusiveFailure += juce::String::formatted ("shared closest-match format has an unusable container (%u bits); ",
                                                                 (unsigned int) closest->wBitsPerSample);
                }
            }
            else
            {
                exclusiveFailure += "shared format probe failed (" + hresultToReason (hr) + "); ";
            }

            if (closest != nullptr)
                CoTaskMemFree (closest);

            if (got)
            {
                const REFERENCE_TIME durationHns = framesToHns ((std::uint32_t) config_.requestedBufferFrames,
                                                                 chosen.Format.nSamplesPerSec);
                hr = audioClient_->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                               AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST,
                                               durationHns, 0, &chosen.Format, nullptr);
                if (FAILED (hr))
                {
                    got = false;
                    exclusiveFailure += "shared-mode capture initialize failed (" + hresultToReason (hr) + "); ";
                }
            }

            if (got)
            {
                exclusiveAttemptActive = false;
                const juce::String provisionError = bringUpStream();
                if (provisionError.isEmpty())
                {
                    services_.log (LogSeverity::warning,
                                   "WASAPI exclusive capture unavailable (" + exclusiveFailure.trimEnd() + ") - using shared mode: "
                                       "input latency increases (typically 10-30 ms) and timing jitter grows beyond the AD-13 envelope; "
                                       "this fallback is never silent");
                }
                else
                {
                    services_.log (LogSeverity::error, "capture open (stream stage): " + provisionError);
                    teardownStream();
                    got = false;
                }
            }
        }

        if (! got)
        {
            result.status = PortStatus::failure ("capture open: no exclusive strategy streamed and no shared mode worked: "
                                                     + exclusiveFailure);
            services_.log (LogSeverity::error, result.status.reason);
            return result;
        }
    }

    //==========================================================================
    // Visible reporting: mode, rate, buffer, channels — honest, with the
    // numbers (AD-13).
    //==========================================================================
    info_.modeReason = exclusiveOk
        ? juce::String ("exclusive capture accepted ") + (formatIsFloat_ ? "32-bit float" : "16-bit PCM")
            + (exclusiveFailure.isNotEmpty() ? juce::String (" (after: ") + exclusiveFailure.trimEnd() + ")" : juce::String())
        : juce::String ("exclusive capture unavailable: ") + exclusiveFailure;

    services_.log (LogSeverity::info,
                   juce::String ("capture stream opened: mode=") + (exclusiveOk ? "exclusive" : "shared")
                       + juce::String::formatted (" rate=%.0f Hz buffer=%d frames channels=%d",
                                                  info_.sampleRate, info_.bufferFrames, info_.inputChannels)
                       + " device='" + deviceName_ + "'");

    if (info_.sampleRate != gc::core::kDefaultSampleRateHz)
        services_.log (LogSeverity::warning, juce::String::formatted ("capture device runs at %.0f Hz, not the %.0f Hz default (AD-8); the take stores at the granted rate",
                                                                          info_.sampleRate, gc::core::kDefaultSampleRateHz));

    result.status = PortStatus::success();
    result.info = info_;
    return result;
}

void WasapiCapturePort::close()
{
    const bool wasStreaming = streaming_.load();
    stopRtThread();

    if (wasStreaming)
        services_.log (LogSeverity::info, juce::String ("capture stream closed: ")
                           + juce::String ((std::int64_t) rtErrors_.load (std::memory_order_relaxed)) + " device errors"
                           + juce::String::formatted ("; continuous captured position: %lld samples",
                                                      (long long) capturedSamplePosition()));

    if (audioClient_ != nullptr)
        audioClient_->Stop();

    captureClient_.Reset();
    audioClient_.Reset();
    device_.Reset();
    scratch_.setSize (0, 0);
    info_ = {};
    client_ = nullptr;       // the owner closed the stream: a later pollDeviceChange() must not silently reopen it
}

AudioCaptureInfo WasapiCapturePort::currentInfo() const
{
    return info_;
}

std::int64_t WasapiCapturePort::capturedSamplePosition() const
{
    return continuousSamplePosition_.load (std::memory_order_relaxed);
}

//==============================================================================
void WasapiCapturePort::stopRtThread()
{
    if (rtThread_.joinable())
    {
        SetEvent (stopEvent_);
        rtThread_.join();
    }
    streaming_ = false;
}

void WasapiCapturePort::teardownStream()
{
    // Drops the stream objects; the endpoint stays (device_) so the next
    // attempt can activate a fresh client from it. info_ reverts to the zeros
    // of a closed stream.
    if (audioClient_ != nullptr)
        audioClient_->Stop();

    captureClient_.Reset();
    audioClient_.Reset();
    scratch_.setSize (0, 0);
    info_ = {};
    streaming_ = false;
}

bool WasapiCapturePort::ensureEnumerator (juce::String& reason)
{
    if (enumerator_ != nullptr)
        return true;

    const HRESULT hr = CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                         __uuidof (IMMDeviceEnumerator), (void**) enumerator_.GetAddressOf());
    if (FAILED (hr))
    {
        reason = "CoCreateInstance(MMDeviceEnumerator) failed: " + hresultToReason (hr);
        return false;
    }
    return true;
}

//==============================================================================
// RT capture pump — the rtAudioCallback role from the AD-3 inventory. The
// waits below are the WASAPI event pump itself; the client callback performs
// no allocation, no locking, no file I/O and no blocking wait.
//==============================================================================
void WasapiCapturePort::rtLoop (RtSession session)
{
    CoInitializeEx (nullptr, COINIT_MULTITHREADED); // MTA, matching the shell's apartment

    const HANDLE handles[] = { session.stopEvent, session.captureEvent };

    for (;;)
    {
        const DWORD wait = WaitForMultipleObjects (2, handles, FALSE, session.waitTimeoutMs);
        if (wait == WAIT_OBJECT_0)
            break; // stopEvent
        if (wait == WAIT_FAILED)
            break; // broken handle — nothing sane left to wait on

        // Drain every available packet (the event may coalesce several).
        for (;;)
        {
            UINT32 packetFrames = 0;
            if (FAILED (session.captureClient->GetNextPacketSize (&packetFrames)))
            {
                rtErrors_.fetch_add (1, std::memory_order_relaxed);
                break;
            }
            if (packetFrames == 0)
                break;

            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            if (FAILED (session.captureClient->GetBuffer (&data, &frames, &flags, nullptr, nullptr)))
            {
                rtErrors_.fetch_add (1, std::memory_order_relaxed);
                break;
            }

            if (data != nullptr && frames > 0 && client_ != nullptr && session.channels <= scratch_.getNumChannels()
                && (int) frames <= scratch_.getNumSamples())
            {
                // RT-safe section: the device packet is de-interleaved into the
                // preallocated planar scratch, then handed to the client (the
                // recorder's ring append). No allocation, no locks, no I/O, no
                // blocking anywhere in this path (AD-3).
                float* planes[8] = {};
                for (int ch = 0; ch < session.channels; ++ch)
                    planes[ch] = scratch_.getWritePointer (ch);

                if (flags & AUDCLNT_BUFFERFLAGS_SILENT)
                {
                    for (int ch = 0; ch < session.channels; ++ch)
                        juce::FloatVectorOperations::clear (planes[ch], (int) frames);
                }
                else if (session.floatFormat)
                {
                    const auto* src = reinterpret_cast<const float*> (data);
                    for (UINT32 i = 0; i < frames; ++i)
                        for (int ch = 0; ch < session.channels; ++ch)
                            planes[ch][i] = src[i * session.channels + ch];
                }
                else
                {
                    const auto* src = reinterpret_cast<const std::int16_t*> (data);
                    for (UINT32 i = 0; i < frames; ++i)
                        for (int ch = 0; ch < session.channels; ++ch)
                            planes[ch][i] = (float) src[i * session.channels + ch] / 32768.0f;
                }

                client_->processInput (planes, (int) frames, continuousSamplePosition_.load (std::memory_order_relaxed));
            }
            else
            {
                rtErrors_.fetch_add (1, std::memory_order_relaxed);
            }

            session.captureClient->ReleaseBuffer (frames);
            continuousSamplePosition_.fetch_add ((std::int64_t) frames, std::memory_order_relaxed);

            if ((flags & AUDCLNT_BUFFERFLAGS_TIMESTAMP_ERROR) != 0)
                rtErrors_.fetch_add (1, std::memory_order_relaxed);   // counted, visible in the close summary
        }
    }

    CoUninitialize();
}

//==============================================================================
PortStatus WasapiCapturePort::pollDeviceChange()
{
    if (client_ == nullptr)
        return PortStatus { true, "no capture stream open: nothing to poll for device changes yet" }; // the shell owns the first open

    // Stream death flags here (the Android error-flag twin): the pump counts
    // its device errors since the stream opened (the counter resets at every
    // open), so any non-zero count is a dead or erroring stream — a failure
    // naming the number, which the shell's finalise path acts on. Never a
    // frozen take behind a "no change".
    const std::uint32_t errors = rtErrors_.load (std::memory_order_relaxed);
    if (errors != 0)
        return PortStatus::failure (juce::String ("the capture stream flagged ")
                                        + juce::String ((int) errors)
                                        + " device error(s) since it opened - the stream is dead or erroring");

    juce::String reason;
    if (! ensureEnumerator (reason))
        return PortStatus::failure (reason);

    Microsoft::WRL::ComPtr<IMMDevice> device;
    const HRESULT hr = enumerator_->GetDefaultAudioEndpoint (eCapture, eConsole, device.GetAddressOf());
    if (FAILED (hr))
    {
        if (streaming_.load())
        {
            // Internal stream death, not an owner close: the client stays
            // attached and the retry cadence reopens on a later poll.
            stopRtThread();
            teardownStream();
            return PortStatus::failure ("capture stream closed: default device query failed: " + hresultToReason (hr));
        }
        return PortStatus::failure ("default capture device query failed: " + hresultToReason (hr));
    }

    const auto id = endpointId (device.Get());
    if (streaming_.load() && id == defaultEndpointId_)
        return PortStatus { true, "no change: default capture device unchanged" };

    defaultEndpointId_ = id;

    if (streaming_.load())
        services_.log (LogSeverity::info, "default capture device changed - reopening capture stream (captured position preserved)");

    // Retry cadence: when no stream is running, retry the open at most once a
    // second so failures stay visible without flooding the log.
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (! streaming_.load() && (now - lastOpenAttemptMilliseconds_) < 1000.0)
        return PortStatus { true, "no capture stream running: reopen retry deferred to the next 1-second window" };

    const auto reopened = open (config_, *client_);
    if (! reopened.status.ok)
        return PortStatus::failure ("capture reopen after device change failed: " + reopened.status.reason);

    // ok=true with a non-empty reason: the visible "log line on reopen" contract.
    PortStatus reopenedStatus { true, juce::String ("reopened capture stream after device change: ") + reopened.info.modeReason };
    return reopenedStatus;
}
} // namespace gc::shell::windows

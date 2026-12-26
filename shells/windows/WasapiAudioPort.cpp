#include "WasapiAudioPort.h"

#include <functiondiscoverykeys_devpkey.h>
#include "base/String.h"
#include "base/Time.h"
#include "base/AudioBuffer.h"
#include "base/Math.h"

namespace gc::shell::windows
{
using gc::core::io::AudioClientCallback;
using gc::core::io::AudioStreamConfig;
using gc::core::io::AudioStreamInfo;
using gc::core::io::LogSeverity;
using gc::core::io::PortStatus;
using gc::core::io::StreamOpenResult;

namespace
{
// Well-known sub-format GUIDs, defined locally so no extra SDK import lib is needed.
// {00000003-0000-0010-8000-00aa00389b71}
constexpr GUID kSubFormatIeeeFloat = { 0x00000003, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };
// {00000001-0000-0010-8000-00aa00389b71}
constexpr GUID kSubFormatPcm = { 0x00000001, 0x0000, 0x0010, { 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71 } };

[[nodiscard]] gc::String hresultToReason (HRESULT hr)
{
    switch (hr)
    {
        case AUDCLNT_E_NOT_INITIALIZED:          return "stream was not initialized";
        case AUDCLNT_E_ALREADY_INITIALIZED:      return "stream was already initialized";
        case AUDCLNT_E_WRONG_ENDPOINT_TYPE:      return "wrong endpoint type";
        case AUDCLNT_E_DEVICE_INVALIDATED:       return "audio device was invalidated (unplugged or disabled)";
        case AUDCLNT_E_NOT_STOPPED:              return "stream is still running";
        case AUDCLNT_E_BUFFER_TOO_LARGE:         return "requested buffer chunk is too large";
        case AUDCLNT_E_OUT_OF_ORDER:             return "buffer calls were made out of order";
        case AUDCLNT_E_UNSUPPORTED_FORMAT:       return "device rejected the requested format";
        case AUDCLNT_E_INVALID_SIZE:             return "requested buffer size is invalid";
        case AUDCLNT_E_DEVICE_IN_USE:            return "device is in use by another application";
        case AUDCLNT_E_BUFFER_OPERATION_PENDING: return "a buffer operation is still pending";
        case AUDCLNT_E_THREAD_NOT_REGISTERED:    return "thread is not registered with the audio engine";
        case AUDCLNT_E_EXCLUSIVE_MODE_NOT_ALLOWED: return "exclusive mode is not allowed for this device or session";
        case AUDCLNT_E_ENDPOINT_CREATE_FAILED:   return "audio endpoint creation failed";
        case AUDCLNT_E_SERVICE_NOT_RUNNING:      return "the Windows audio service is not running";
        case AUDCLNT_E_EVENTHANDLE_NOT_SET:      return "event handle was not set";
        case AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED:  return "requested buffer size is not aligned";
        case AUDCLNT_E_INVALID_DEVICE_PERIOD:    return "requested device period is invalid";
        case AUDCLNT_E_INVALID_STREAM_FLAG:      return "invalid stream flags";
        case AUDCLNT_E_RESOURCES_INVALIDATED:    return "audio resources were invalidated (device unplugged or disabled)";
        default: break;
    }
    return gc::String::formatted ("HRESULT 0x%08X", (unsigned int) hr);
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

[[nodiscard]] gc::String endpointId (IMMDevice* device)
{
    LPWSTR id = nullptr;
    if (device == nullptr || FAILED (device->GetId (&id)) || id == nullptr)
        return {};
    const gc::String result (id);
    CoTaskMemFree (id);
    return result;
}

[[nodiscard]] gc::String endpointFriendlyName (IMMDevice* device)
{
    if (device == nullptr)
        return {};
    Microsoft::WRL::ComPtr<IPropertyStore> store;
    if (FAILED (device->OpenPropertyStore (STGM_READ, store.GetAddressOf())))
        return {};
    PROPVARIANT value;
    PropVariantInit (&value);
    gc::String name;
    if (SUCCEEDED (store->GetValue (PKEY_Device_FriendlyName, &value)) && value.vt == VT_LPWSTR && value.pwszVal != nullptr)
        name = gc::String (value.pwszVal);
    PropVariantClear (&value);
    return name;
}
} // namespace

//==============================================================================
WasapiAudioPort::WasapiAudioPort (gc::core::io::IPlatformServicesPort& services)
    : services_ (services)
{
    stopEvent_ = CreateEventW (nullptr, FALSE, FALSE, nullptr);
    renderEvent_ = CreateEventW (nullptr, FALSE, FALSE, nullptr);
}

WasapiAudioPort::~WasapiAudioPort()
{
    close();

    if (stopEvent_ != nullptr)
        CloseHandle (stopEvent_);
    if (renderEvent_ != nullptr)
        CloseHandle (renderEvent_);

    enumerator_.Reset();
}

//==============================================================================
StreamOpenResult WasapiAudioPort::open (const AudioStreamConfig& config, AudioClientCallback& client)
{
    lastOpenAttemptMilliseconds_ = gc::Time::getMillisecondCounterHiRes();

    stopRtThread();
    teardownStream();

    client_ = &client;
    config_.sampleRate = config.sampleRate > 0.0 ? config.sampleRate : gc::core::kDefaultSampleRateHz;
    config_.requestedBufferFrames = config.requestedBufferFrames > 0
        ? gc::clamp (gc::core::kMinBufferFrames, gc::core::kMaxBufferFrames, config.requestedBufferFrames)
        : gc::core::kMaxBufferFrames;
    config_.outputChannels = gc::clamp (1, 8, config.outputChannels);

    StreamOpenResult result;

    gc::String reason;
    if (! ensureEnumerator (reason))
    {
        result.status = PortStatus::failure (reason);
        services_.log (LogSeverity::error, "audio open failed: " + reason);
        return result;
    }

    // Default render endpoint (the device the stream will follow).
    {
        Microsoft::WRL::ComPtr<IMMDevice> device;
        const HRESULT hr = enumerator_->GetDefaultAudioEndpoint (eRender, eConsole, device.GetAddressOf());
        if (FAILED (hr))
        {
            result.status = PortStatus::failure ("could not get the default render endpoint: " + hresultToReason (hr));
            services_.log (LogSeverity::error, "audio open failed: " + result.status.reason);
            return result;
        }
        device_ = device;
        defaultEndpointId_ = endpointId (device_.Get());
        deviceName_ = endpointFriendlyName (device_.Get());
    }

    const HRESULT activateHr = device_->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) audioClient_.GetAddressOf());
    if (FAILED (activateHr))
    {
        result.status = PortStatus::failure ("could not activate an audio client on '" + deviceName_ + "': " + hresultToReason (activateHr));
        services_.log (LogSeverity::error, "audio open failed: " + result.status.reason);
        return result;
    }

    //==========================================================================
    // An IAudioClient accepts Initialize exactly once per activation — even
    // after Start/Stop, a second Initialize fails with ALREADY_INITIALIZED.
    // Every stream attempt therefore activates a fresh client first.
    //==========================================================================
    const auto activateFreshClient = [&] () -> gc::String
    {
        audioClient_.Reset();
        const HRESULT hr = device_->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) audioClient_.GetAddressOf());
        if (FAILED (hr))
            return "could not activate an audio client on '" + deviceName_ + "': " + hresultToReason (hr);
        return {};
    };

    REFERENCE_TIME deviceDefaultPeriodHns = 0;
    REFERENCE_TIME deviceMinPeriodHns = 0;
    {
        if (FAILED (audioClient_->GetDevicePeriod (&deviceDefaultPeriodHns, &deviceMinPeriodHns)))
        {
            deviceDefaultPeriodHns = 0;
            deviceMinPeriodHns = 0;
        }
        services_.log (LogSeverity::info, gc::String::formatted ("device periods: default=%.2f ms, exclusive minimum=%.2f ms (requested buffer %d frames)",
            deviceDefaultPeriodHns / 10000.0, deviceMinPeriodHns / 10000.0, config_.requestedBufferFrames));
    }

    //==========================================================================
    // Stream bring-up helpers shared by the exclusive probe loop and the shared
    // fallback.
    //==========================================================================
    bool exclusiveAttemptActive = false; // captured by the bring-up lambda below
    WAVEFORMATEXTENSIBLE chosen {};      // the format of the stream being brought up

    // Brings up everything after a successful Initialize: event handle (when
    // event-driven), buffer size, render client, scratch buffers, Start, pump
    // thread. Fills info_ minus modeReason. Empty return = success.
    // The client callback is attached only for the finally established stream —
    // probe bring-ups render digital silence.
    const auto bringUpStream = [&] (bool eventMode, bool attachClient) -> gc::String
    {
        if (renderEvent_ == nullptr || stopEvent_ == nullptr)
            return "could not create the stream event handles";

        if (eventMode)
        {
            const HRESULT hr = audioClient_->SetEventHandle (renderEvent_);
            if (FAILED (hr))
                return "could not set the stream event handle: " + hresultToReason (hr);
        }

        UINT32 actualFrames = 0;
        {
            const HRESULT hr = audioClient_->GetBufferSize (&actualFrames);
            if (FAILED (hr))
                return "could not query the device buffer size: " + hresultToReason (hr);
        }

        {
            const HRESULT hr = audioClient_->GetService (__uuidof (IAudioRenderClient), (void**) renderClient_.GetAddressOf());
            if (FAILED (hr))
                return "could not get the render client service: " + hresultToReason (hr);
        }

        scratch_.setSize (chosen.Format.nChannels, (int) actualFrames);
        scratch_.clear();
        formatIsFloat_ = isFloatFormat (&chosen.Format);

        {
            const HRESULT hr = audioClient_->Start();
            if (FAILED (hr))
                return "could not start the stream: " + hresultToReason (hr);
        }

        streaming_ = true;
        clientAttached_ = attachClient;
        rtErrors_.store (0, std::memory_order_relaxed);
        renders_.store (0, std::memory_order_relaxed);
        eventWakes_.store (0, std::memory_order_relaxed);
        timeoutWakes_.store (0, std::memory_order_relaxed);

        RtSession session;
        session.renderClient = renderClient_.Get();
        session.audioClient = audioClient_.Get();
        session.totalFrames = actualFrames;
        session.channels = chosen.Format.nChannels;
        session.floatFormat = formatIsFloat_;
        session.stopEvent = stopEvent_;
        session.renderEvent = renderEvent_;
        // Short poll interval in every mode: the event wakes us on the device's
        // own schedule, and the timeout poll tops the buffer up in between, so
        // the pump never depends on event cadence for continuity.
        session.waitTimeoutMs = 2;

        try
        {
            rtThread_ = std::thread (&WasapiAudioPort::rtLoop, this, session);
        }
        catch (const std::exception&)
        {
            streaming_ = false;
            audioClient_->Stop();
            return "could not start the RT audio pump thread";
        }

        info_.exclusiveMode = exclusiveAttemptActive;
        info_.sampleRate = (double) chosen.Format.nSamplesPerSec;
        info_.bufferFrames = (int) actualFrames;
        info_.outputChannels = chosen.Format.nChannels;
        return {};
    };

    // Probes a just-started stream: did the pump actually render realtime?
    // Consumption-quantised drivers (a 256-frame event buffer on a 10 ms-period
    // device) fail this check; realtime-tracking streams pass it comfortably.
    // The threshold is deliberately strict: a stream that only renders ~70-80%
    // of realtime is audibly chopped, and a budget overrun must never be
    // mistaken for a working stream.
    const auto probeTracksRealtime = [this] () -> bool
    {
        const auto position0 = continuousSamplePosition_.load (std::memory_order_relaxed);
        const auto errors0 = rtErrors_.load (std::memory_order_relaxed);
        Sleep (120);
        if (rtErrors_.load (std::memory_order_relaxed) != errors0)
            return false;
        const auto advanced = continuousSamplePosition_.load (std::memory_order_relaxed) - position0;
        return advanced >= (std::int64_t) (config_.sampleRate * 0.120 * 0.9);
    };

    //==========================================================================
    // Exclusive-first: try our formats (float32, then 16-bit PCM) through a
    // ladder of strategies, tightest buffer first. Event-driven exclusive
    // consumption is quantised to the device period, so an event buffer shorter
    // than one period gulps; polling tracks the device's actual consumption.
    // Every candidate is probed for realtime tracking, and the smallest buffer
    // that actually streams wins. Every rejection is captured as a visible
    // reason string.
    //==========================================================================
    struct Winner
    {
        bool valid = false;
        bool eventMode = false;
        REFERENCE_TIME durationHns = 0;
        WAVEFORMATEXTENSIBLE format {};
        int grantedFrames = 0;
        gc::String label;
    };

    Winner winner;
    gc::String exclusiveFailure;

    const bool forceShared = [] () -> bool
    {
        // Story 48: the raw Win32 environment read replaces the toolkit helper.
        wchar_t value[32] = {};
        const DWORD length = GetEnvironmentVariableW (L"GC_FORCE_SHARED", value, 32);
        if (length == 0 || length >= 32)
            return false;
        const bool negative = value[0] == L'-';
        int number = 0;
        for (DWORD index = negative ? 1 : 0; index < length; ++index)
        {
            if (value[index] < L'0' || value[index] > L'9')
                break;
            number = number * 10 + static_cast<int> (value[index] - L'0');
        }
        return number != 0;
    }();
    if (forceShared)
    {
        // Test-bed override: skip the exclusive ladder so the shared fallback and
        // its visible warning can be verified on demand.
        exclusiveFailure = "exclusive mode skipped via GC_FORCE_SHARED=1 (test override); ";
    }
    else
    {
        REFERENCE_TIME alignedHns = 0; // discovered from AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED on demand

        const auto tryInitialize = [&] (bool eventMode, REFERENCE_TIME durationHns) -> HRESULT
        {
            const DWORD flags = eventMode ? (AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST)
                                          : AUDCLNT_STREAMFLAGS_NOPERSIST;
            return audioClient_->Initialize (AUDCLNT_SHAREMODE_EXCLUSIVE, flags,
                                             durationHns, eventMode ? durationHns : 0, &chosen.Format, nullptr);
        };

        const auto tryExclusivePlan = [&] (bool eventMode, REFERENCE_TIME durationHns, bool useAligned, REFERENCE_TIME& outFinalDurationHns) -> bool
        {
            REFERENCE_TIME duration = (useAligned && alignedHns > 0) ? alignedHns : durationHns;
            HRESULT hr = tryInitialize (eventMode, duration);
            if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED)
            {
                // Standard dance: re-request with the aligned buffer size the device demands.
                UINT32 alignedFrames = 0;
                if (SUCCEEDED (audioClient_->GetBufferSize (&alignedFrames)))
                {
                    alignedHns = framesToHns (alignedFrames, config_.sampleRate);
                    duration = alignedHns;
                    hr = tryInitialize (eventMode, duration);
                }
                else
                {
                    exclusiveFailure += "buffer alignment probe failed; ";
                }
            }
            if (FAILED (hr))
            {
                exclusiveFailure += gc::String (eventMode ? "event-driven" : "polling")
                                  + " initialize failed (" + hresultToReason (hr) + "); ";
                return false;
            }
            outFinalDurationHns = duration;
            return true;
        };

        const REFERENCE_TIME requestedHns = framesToHns ((std::uint32_t) config_.requestedBufferFrames, config_.sampleRate);
        const REFERENCE_TIME periodHns = gc::maxOf (deviceDefaultPeriodHns, deviceMinPeriodHns);

        for (const bool wantFloat : { true, false })
        {
            chosen = makeExtensible (config_.sampleRate, config_.outputChannels, wantFloat ? 32 : 16, wantFloat);
            const gc::String formatName = wantFloat ? "32-bit float" : "16-bit PCM";

            const HRESULT hr = audioClient_->IsFormatSupported (AUDCLNT_SHAREMODE_EXCLUSIVE, &chosen.Format, nullptr);
            if (hr != S_OK)
            {
                exclusiveFailure += formatName + " rejected (" + hresultToReason (hr) + "); ";
                continue;
            }

            struct Plan
            {
                bool eventMode;
                REFERENCE_TIME durationHns;
                bool useAligned;
                const char* label;
            };

            const Plan plans[] =
            {
                { false, gc::maxOf (requestedHns, deviceMinPeriodHns), false, "polling at the requested buffer" },
                { true,  periodHns, false, "event-driven at the device period" },
                { false, periodHns, true,  "polling at the device-aligned buffer" },
            };

            for (const auto& plan : plans)
            {
                const gc::String activationError = activateFreshClient();
                if (activationError.isNotEmpty())
                {
                    exclusiveFailure += activationError + "; ";
                    break;
                }

                REFERENCE_TIME finalDurationHns = 0;
                if (! tryExclusivePlan (plan.eventMode, plan.durationHns, plan.useAligned, finalDurationHns))
                    continue;

                const gc::String provisionError = bringUpStream (plan.eventMode, /*attachClient=*/false);
                if (provisionError.isNotEmpty())
                {
                    exclusiveFailure += provisionError + "; ";
                    teardownStream();
                    continue;
                }

                if (probeTracksRealtime())
                {
                    if (! winner.valid || info_.bufferFrames < winner.grantedFrames)
                        winner = { true, plan.eventMode, finalDurationHns, chosen,
                                   info_.bufferFrames, gc::String (plan.label) };
                }
                else
                {
                    exclusiveFailure += gc::String (plan.label) + " granted a " + gc::String (info_.bufferFrames)
                                      + "-frame buffer but consumption does not track realtime (gulping); ";
                }

                // The winner is re-established after the loop; tear the probe down either way.
                stopRtThread();
                teardownStream();

                if (winner.valid && winner.grantedFrames <= gc::core::kMaxBufferFrames)
                    break; // nothing tighter exists than an in-budget buffer
            }

            if (winner.valid && winner.grantedFrames <= gc::core::kMaxBufferFrames)
                break;
        }
    }

    //==========================================================================
    // Shared fallback — visible, never silent: when no exclusive strategy
    // streamed, the stream opens in shared mode and the warning names the
    // reasons and the latency impact.
    //==========================================================================
    bool exclusiveOk = false;
    gc::String exclusiveStrategy;

    if (winner.valid)
    {
        // Re-establish the winning configuration (probes leave the stream down).
        const gc::String activationError = activateFreshClient();
        gc::String provisionError = activationError;

        if (activationError.isEmpty())
        {
            const DWORD flags = winner.eventMode ? (AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST)
                                                 : AUDCLNT_STREAMFLAGS_NOPERSIST;
            const HRESULT hr = audioClient_->Initialize (AUDCLNT_SHAREMODE_EXCLUSIVE, flags,
                                                         winner.durationHns, winner.eventMode ? winner.durationHns : 0,
                                                         &winner.format.Format, nullptr);
            if (SUCCEEDED (hr))
            {
                chosen = winner.format;
                exclusiveAttemptActive = true;
                provisionError = bringUpStream (winner.eventMode, /*attachClient=*/true);
            }
            else
            {
                provisionError = "winning configuration did not re-initialize (" + hresultToReason (hr) + ")";
            }
        }

        if (provisionError.isEmpty())
        {
            exclusiveOk = true;
            exclusiveStrategy = winner.label;
        }
        else
        {
            exclusiveFailure += "winning configuration did not re-establish (" + provisionError + "); ";
            teardownStream();
        }
    }

    if (! exclusiveOk)
    {
        bool got = false;

        const gc::String activationError = activateFreshClient();
        if (activationError.isNotEmpty())
        {
            exclusiveFailure += activationError + "; ";
        }
        else
        {
            WAVEFORMATEX* closest = nullptr;

            chosen = makeExtensible (config_.sampleRate, config_.outputChannels, 32, true);
            HRESULT hr = audioClient_->IsFormatSupported (AUDCLNT_SHAREMODE_SHARED, &chosen.Format, &closest);

            if (hr == S_OK)
            {
                got = true;
            }
            else if (hr == S_FALSE && closest != nullptr)
            {
                if (closest->nChannels > 2)
                {
                    // Only mono/stereo can be adopted: the render path's fixed
                    // planar staging and channel mask are written for 1-2 channels.
                    exclusiveFailure += gc::String::formatted ("shared closest match has %u channels - only mono/stereo can be adopted; ",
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
                    exclusiveFailure += gc::String::formatted ("shared closest-match format has an unusable container (%u bits); ", (unsigned int) closest->wBitsPerSample);
                }
            }
            else
            {
                exclusiveFailure += "shared format probe failed (" + hresultToReason (hr) + "); ";
            }

            if (closest != nullptr)
                CoTaskMemFree (closest);

            if (! got)
            {
                // The engine mix format is always float32 — last, safest shared option.
                WAVEFORMATEX* mix = nullptr;
                if (SUCCEEDED (audioClient_->GetMixFormat (&mix)) && mix != nullptr)
                {
                    if (mix->nChannels > 2)
                    {
                        // Only mono/stereo can be adopted (see the closest-match branch).
                        exclusiveFailure += gc::String::formatted ("device mix format has %u channels - only mono/stereo can be adopted; ",
                                                                     (unsigned int) mix->nChannels);
                    }
                    else if (isFloatFormat (mix))
                    {
                        chosen = makeExtensible (mix->nSamplesPerSec, mix->nChannels, 32, true);
                        got = true;
                    }
                    else
                    {
                        exclusiveFailure += "device mix format is not float32; ";
                    }
                    CoTaskMemFree (mix);
                }
                else
                {
                    exclusiveFailure += "could not get the device mix format; ";
                }
            }

            if (got)
            {
                const REFERENCE_TIME durationHns = framesToHns ((std::uint32_t) config_.requestedBufferFrames, chosen.Format.nSamplesPerSec);
                hr = audioClient_->Initialize (AUDCLNT_SHAREMODE_SHARED,
                                               AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_NOPERSIST,
                                               durationHns, 0, &chosen.Format, nullptr);
                if (FAILED (hr))
                {
                    got = false;
                    exclusiveFailure += "shared-mode stream initialize failed (" + hresultToReason (hr) + "); ";
                }
            }

            if (got)
            {
                exclusiveAttemptActive = false;
                const gc::String provisionError = bringUpStream (true, /*attachClient=*/true);
                if (provisionError.isEmpty())
                {
                    services_.log (LogSeverity::warning,
                                   "WASAPI exclusive mode unavailable (" + exclusiveFailure.trimEnd() + ") - using shared mode: "
                                   "output latency increases (typically 10-30 ms) and timing jitter grows beyond the AD-13 envelope; this fallback is never silent");
                }
                else
                {
                    services_.log (LogSeverity::error, "audio open failed: " + provisionError);
                    teardownStream();
                    got = false;
                }
            }
        }

        if (! got)
        {
            result.status = PortStatus::failure ("no exclusive strategy streamed and no shared mode worked: " + exclusiveFailure);
            services_.log (LogSeverity::error, "audio open failed: " + result.status.reason);
            return result;
        }
    }

    //==========================================================================
    // Visible reporting: mode, rate, buffer — plus budget warnings (reported
    // with the numbers, never degraded silently, AD-13).
    //==========================================================================
    info_.modeReason = exclusiveOk
        ? gc::String ("exclusive mode accepted ") + (formatIsFloat_ ? "32-bit float" : "16-bit PCM")
            + " via " + exclusiveStrategy
            + (exclusiveFailure.isNotEmpty() ? " (after: " + exclusiveFailure.trimEnd() + ")" : "")
        : gc::String ("exclusive mode unavailable: ") + exclusiveFailure;

    services_.log (LogSeverity::info,
                   gc::String ("audio stream opened: mode=") + (exclusiveOk ? "exclusive" : "shared")
                       + (exclusiveOk ? " (" + exclusiveStrategy + ")" : gc::String())
                       + gc::String::formatted (" rate=%.0f Hz buffer=%d frames channels=%d",
                                                  info_.sampleRate, info_.bufferFrames, info_.outputChannels)
                       + " device='" + deviceName_ + "'");

    if (info_.bufferFrames < gc::core::kMinBufferFrames || info_.bufferFrames > gc::core::kMaxBufferFrames)
        services_.log (LogSeverity::warning, gc::String::formatted ("device granted a %d-frame buffer - outside the %d-%d frame budget (AD-13)",
            info_.bufferFrames, gc::core::kMinBufferFrames, gc::core::kMaxBufferFrames));

    if (info_.sampleRate != gc::core::kDefaultSampleRateHz)
        services_.log (LogSeverity::warning, gc::String::formatted ("device runs at %.0f Hz, not the %.0f Hz default (AD-8)", info_.sampleRate, gc::core::kDefaultSampleRateHz));

    result.status = PortStatus::success();
    result.info = info_;
    return result;
}

void WasapiAudioPort::close()
{
    const bool wasStreaming = streaming_.load();
    stopRtThread();

    if (wasStreaming)
        services_.log (LogSeverity::info, gc::String ("stream closed: ")
                       + gc::String ((std::int64_t) renders_.load (std::memory_order_relaxed)) + " render passes, "
                       + gc::String ((std::int64_t) rtErrors_.load (std::memory_order_relaxed)) + " device errors"
                       + gc::String::formatted ("; pump wakes: %u by event, %u by timeout",
                                                  (unsigned int) eventWakes_.load (std::memory_order_relaxed),
                                                  (unsigned int) timeoutWakes_.load (std::memory_order_relaxed)));

    if (audioClient_ != nullptr)
        audioClient_->Stop();

    renderClient_.Reset();
    audioClient_.Reset();
    device_.Reset();
    scratch_.setSize (0, 0);
    info_ = {};
    client_ = nullptr;       // the owner closed the stream: a later pollDeviceChange() must not silently reopen it
    clientAttached_ = false;
}

AudioStreamInfo WasapiAudioPort::currentInfo() const
{
    return info_;
}

std::int64_t WasapiAudioPort::renderedSamplePosition() const
{
    return continuousSamplePosition_.load (std::memory_order_relaxed);
}

//==============================================================================
void WasapiAudioPort::stopRtThread()
{
    if (rtThread_.joinable())
    {
        SetEvent (stopEvent_);
        rtThread_.join();
    }
    streaming_ = false;
}

void WasapiAudioPort::teardownStream()
{
    // Drops the stream objects; the endpoint stays (device_) so the next
    // attempt can activate a fresh client from it. info_ reverts to the zeros
    // of a closed stream: a failed open/reopen must not leave a live-looking
    // info behind.
    if (audioClient_ != nullptr)
        audioClient_->Stop();

    renderClient_.Reset();
    audioClient_.Reset();
    scratch_.setSize (0, 0);
    info_ = {};
    clientAttached_ = false;
    streaming_ = false;
}

bool WasapiAudioPort::ensureEnumerator (gc::String& reason)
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
// RT audio pump — the rtAudioCallback role from the AD-3 inventory. The waits
// below are the WASAPI event pump itself; the client callback performs no
// allocation, no locking, no file I/O and no blocking wait.
//==============================================================================
void WasapiAudioPort::rtLoop (RtSession session)
{
    CoInitializeEx (nullptr, COINIT_MULTITHREADED); // MTA, matching the shell's apartment

    const HANDLE handles[] = { session.stopEvent, session.renderEvent };

    for (;;)
    {
        const DWORD wait = WaitForMultipleObjects (2, handles, FALSE, session.waitTimeoutMs);
        if (wait == WAIT_OBJECT_0)
            break; // stopEvent
        if (wait == WAIT_FAILED)
            break; // broken handle — nothing sane left to wait on
        if (wait == WAIT_OBJECT_0 + 1)
            eventWakes_.fetch_add (1, std::memory_order_relaxed);
        else if (wait == WAIT_TIMEOUT)
            timeoutWakes_.fetch_add (1, std::memory_order_relaxed);

        UINT32 padding = 0;
        if (FAILED (session.audioClient->GetCurrentPadding (&padding)))
        {
            rtErrors_.fetch_add (1, std::memory_order_relaxed);
            continue;
        }
        if (padding >= session.totalFrames)
            continue;

        const std::uint32_t available = session.totalFrames - padding;
        if (available == 0)
            continue;

        // Render whatever the device has room for — full buffer or partial. The
        // event wakes us on the device's own schedule; the timeout poll tops the
        // buffer up in between, so the pump never depends on event cadence for
        // continuity.
        renderChunk (session, available);
    }

    CoUninitialize();
}

void WasapiAudioPort::renderChunk (RtSession& session, std::uint32_t frames)
{
    BYTE* data = nullptr;
    if (FAILED (session.renderClient->GetBuffer (frames, &data)))
    {
        rtErrors_.fetch_add (1, std::memory_order_relaxed);
        return;
    }

    if (clientAttached_ && client_ != nullptr && frames > 0)
    {
        // RT-safe section: the client fills the preallocated planar scratch, then we
        // copy it into the device buffer in the device's format. No allocation, no
        // locks, no I/O, no blocking anywhere in this path (AD-3).
        float* planes[8] = {};
        for (int ch = 0; ch < session.channels; ++ch)
            planes[ch] = scratch_.getWritePointer (ch);

        gc::AudioBuffer<float> view (planes, session.channels, (int) frames);
        client_->processAudio (view, continuousSamplePosition_.load (std::memory_order_relaxed));

        if (session.floatFormat)
        {
            auto* dst = reinterpret_cast<float*> (data);
            for (std::uint32_t i = 0; i < frames; ++i)
                for (int ch = 0; ch < session.channels; ++ch)
                    dst[i * session.channels + ch] = planes[ch][i];
        }
        else
        {
            auto* dst = reinterpret_cast<std::int16_t*> (data);
            for (std::uint32_t i = 0; i < frames; ++i)
                for (int ch = 0; ch < session.channels; ++ch)
                {
                    const auto clipped = gc::clamp (-1.0f, 1.0f, planes[ch][i]);
                    dst[i * session.channels + ch] = static_cast<std::int16_t> (clipped * 32767.0f);
                }
        }

        session.renderClient->ReleaseBuffer (frames, 0);
    }
    else
    {
        // No client attached (open-time probes): render digital silence instead
        // of leaking a chopped tone burst through the client.
        session.renderClient->ReleaseBuffer (frames, AUDCLNT_BUFFERFLAGS_SILENT);
    }

    continuousSamplePosition_.fetch_add ((std::int64_t) frames, std::memory_order_relaxed);
    renders_.fetch_add (1, std::memory_order_relaxed);
}

//==============================================================================
PortStatus WasapiAudioPort::pollDeviceChange()
{
    if (client_ == nullptr)
        return PortStatus { true, "no stream open: nothing to poll for device changes yet" }; // the shell owns the first open

    gc::String reason;
    if (! ensureEnumerator (reason))
        return PortStatus::failure (reason);

    Microsoft::WRL::ComPtr<IMMDevice> device;
    const HRESULT hr = enumerator_->GetDefaultAudioEndpoint (eRender, eConsole, device.GetAddressOf());
    if (FAILED (hr))
    {
        if (streaming_.load())
        {
            // Internal stream death, not an owner close: the client stays attached
            // and the retry cadence below reopens on a later poll.
            stopRtThread();
            teardownStream();
            return PortStatus::failure ("stream closed: default device query failed: " + hresultToReason (hr));
        }
        return PortStatus::failure ("default device query failed: " + hresultToReason (hr));
    }

    const auto id = endpointId (device.Get());
    if (streaming_.load() && id == defaultEndpointId_)
        return PortStatus { true, "no change: default output device unchanged" };

    defaultEndpointId_ = id;

    if (streaming_.load())
        services_.log (LogSeverity::info, "default output device changed - reopening stream (sample position preserved)");

    // Retry cadence: when no stream is running, retry the open at most once a
    // second so failures stay visible without flooding the log.
    const double now = gc::Time::getMillisecondCounterHiRes();
    if (! streaming_.load() && (now - lastOpenAttemptMilliseconds_) < 1000.0)
        return PortStatus { true, "no stream running: reopen retry deferred to the next 1-second window" };

    const auto reopened = open (config_, *client_);
    if (! reopened.status.ok)
        return PortStatus::failure ("reopen after device change failed: " + reopened.status.reason);

    // ok=true with a non-empty reason: the visible "log line on reopen" contract.
    PortStatus reopenedStatus { true, gc::String ("reopened stream after device change: ") + reopened.info.modeReason };
    return reopenedStatus;
}
} // namespace gc::shell::windows

#include "WasapiOutputRouteSource.h"

namespace gc::shell::windows
{
using gc::core::io::LogSeverity;
using gc::core::io::OutputRoute;
using gc::core::io::OutputRouteChange;

namespace
{
[[nodiscard]] juce::String readStringProperty (IPropertyStore* store, const PROPERTYKEY& key)
{
    if (store == nullptr)
        return {};
    PROPVARIANT value;
    PropVariantInit (&value);
    juce::String result;
    if (SUCCEEDED (store->GetValue (key, &value)))
    {
        if (value.vt == VT_LPWSTR && value.pwszVal != nullptr)
            result = juce::String (value.pwszVal);
        else if (value.vt == VT_BSTR && value.bstrVal != nullptr)
            result = juce::String (value.bstrVal);
    }
    PropVariantClear (&value);
    return result;
}

[[nodiscard]] bool containsMarker (const juce::String& text)
{
    const auto lower = text.toLowerCase();
    return lower.contains ("bluetooth") || lower.contains ("bthenum") || lower.contains ("bthle")
           || lower.contains ("bthhfenum") || lower.contains ("bthhfenum");
}
} // namespace

WasapiOutputRouteSource::WasapiOutputRouteSource (gc::core::io::IPlatformServicesPort& services)
    : services_ (services)
{
}

OutputRouteChange WasapiOutputRouteSource::pollOutputRoute()
{
    OutputRouteChange change;

    if (enumerator_ == nullptr)
    {
        const HRESULT hr = CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER,
                                             __uuidof (IMMDeviceEnumerator), (void**) enumerator_.GetAddressOf());
        if (FAILED (hr))
        {
            change.route = OutputRoute::unknown;
            change.reason = juce::String::formatted ("output route: unknown (device enumerator unavailable, HRESULT 0x%08X)",
                                                     (unsigned int) hr);
        }
    }

    if (enumerator_ != nullptr)
    {
        Microsoft::WRL::ComPtr<IMMDevice> device;
        const HRESULT hr = enumerator_->GetDefaultAudioEndpoint (eRender, eConsole, device.GetAddressOf());
        if (FAILED (hr) || device == nullptr)
        {
            change.route = OutputRoute::unknown;
            change.reason = juce::String::formatted ("output route: unknown (no default render endpoint, HRESULT 0x%08X)",
                                                     (unsigned int) hr);
        }
        else
        {
            LPWSTR id = nullptr;
            juce::String endpointId;
            if (SUCCEEDED (device->GetId (&id)) && id != nullptr)
                endpointId = juce::String (id);
            if (id != nullptr)
                CoTaskMemFree (id);

            Microsoft::WRL::ComPtr<IPropertyStore> store;
            juce::String friendlyName;
            juce::String interfaceName;
            juce::String instanceId;
            if (SUCCEEDED (device->OpenPropertyStore (STGM_READ, store.GetAddressOf())))
            {
                friendlyName = readStringProperty (store.Get(), PKEY_Device_FriendlyName);
                interfaceName = readStringProperty (store.Get(), PKEY_DeviceInterface_FriendlyName);
                instanceId = readStringProperty (store.Get(), PKEY_Device_InstanceId);
            }

            const juce::String identity = friendlyName + " " + interfaceName + " " + instanceId + " " + endpointId;
            change.deviceName = friendlyName.isNotEmpty() ? friendlyName : endpointId;
            change.route = containsMarker (identity) ? OutputRoute::bluetooth : OutputRoute::wired;
            change.reason = juce::String ("output route: ")
                                + (change.route == OutputRoute::bluetooth ? "bluetooth (playback only)"
                                                                          : "wired/other")
                                + " - \"" + change.deviceName + "\" (Windows name heuristic; AD-12/AD-21)";
        }
    }

    const juce::String key = juce::String ((int) change.route) + "|" + change.deviceName;
    change.changed = firstPoll_ ? true : key != lastRouteKey_;
    firstPoll_ = false;
    lastRouteKey_ = key;
    return change;
}
} // namespace gc::shell::windows

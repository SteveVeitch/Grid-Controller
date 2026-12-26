#pragma once

#ifndef NOMINMAX
    #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>

// The WASAPI SDK headers follow (the same include discipline as
// WasapiAudioPort.h — no WASAPI header outside shells/). mmdeviceapi must
// precede the PKEY definitions.
#include <mmdeviceapi.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>

#include "io/IOutputRouteSource.h"
#include "io/IPlatformServicesPort.h"
#include "base/String.h"

namespace gc::shell::windows
{
// Story 18 (AD-12/AD-21): the Windows test bed's output-route classifier.
//
// The Windows shell has no Bluetooth capability requirement (CAP-15 binds the
// Fold7), but the framework's warning must be visible "on every device" and
// the plumbing must be identical across shells. This classifier reads the
// default console render endpoint — the endpoint WasapiAudioPort opens — and
// reports Bluetooth only on a POSITIVE name match (the friendly name or the
// device interface/instance id carrying a Bluetooth marker). A failed query
// reports unknown (treated as not-Bluetooth); the heuristic is ledgered.
class WasapiOutputRouteSource final : public gc::core::io::IOutputRouteSource
{
public:
    explicit WasapiOutputRouteSource (gc::core::io::IPlatformServicesPort& services);

    [[nodiscard]] gc::core::io::OutputRouteChange pollOutputRoute() override;

private:
    gc::core::io::IPlatformServicesPort& services_;
    Microsoft::WRL::ComPtr<IMMDeviceEnumerator> enumerator_;
    gc::String lastRouteKey_;   // route + name: `changed` compares against this
    bool firstPoll_ = true;
};
} // namespace gc::shell::windows

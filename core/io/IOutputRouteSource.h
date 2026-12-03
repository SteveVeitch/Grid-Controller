#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>

namespace gc::core::io
{
// Story 18 (AD-12/AD-21): the output route's CLASSIFICATION port — implemented
// by each shell (Windows: the default WASAPI endpoint's friendly name;
// Android: the live AAudio stream's device id through the Java AudioManager).
//
// The port only classifies. It never reopens the stream and never enforces a
// gate: the reopen stays in IAudioIoPort::pollDeviceChange (AD-12), and the
// playback-only gate is ENGINE state (AD-21) — the shell reports, the engine
// owns the truth. Detection is polling-based (never a single framework
// notification). An `unknown` classification is NOT evidence of a wired route:
// the shells keep the last KNOWN gate state (a failed query never re-enables
// performance/mic).
enum class OutputRoute : std::uint8_t
{
    unknown = 0,
    wired = 1,
    bluetooth = 2
};

struct OutputRouteChange
{
    OutputRoute route = OutputRoute::unknown;
    juce::String deviceName;   // the endpoint/device name the classification saw (log honesty)
    bool changed = false;      // true when the route or name differs from the previous poll
    juce::String reason;       // the visible classification line (logged on change; may be empty)
};

class IOutputRouteSource
{
public:
    virtual ~IOutputRouteSource() = default;

    // Non-RT (message thread). Never throws; a failed query reports
    // OutputRoute::unknown with the reason (treated as not-Bluetooth — the
    // honest default, since a wrong "Bluetooth" would disable performance).
    [[nodiscard]] virtual OutputRouteChange pollOutputRoute() = 0;
};
} // namespace gc::core::io

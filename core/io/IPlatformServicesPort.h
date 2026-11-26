#pragma once

#include <juce_core/juce_core.h>

namespace gc::core::io
{
enum class LogSeverity
{
    info,
    warning,
    error
};

// Platform services available to the core — implemented by each shell.
//
// AD-3: diagnostics leave the process off the RT thread. Never call any method
// of this port from the RT audio callback.
class IPlatformServicesPort
{
public:
    virtual ~IPlatformServicesPort() = default;

    // Visible diagnostics: mode/rate/buffer reports, fallback warnings, refusals.
    virtual void log (LogSeverity severity, const juce::String& message) = 0;

    // App-scoped directory for logs and settings, expressed as a logical path
    // usable with IFileAccessPort (AD-11 — no absolute paths inside the core).
    [[nodiscard]] virtual juce::String appDataDirectory() const = 0;
};
} // namespace gc::core::io

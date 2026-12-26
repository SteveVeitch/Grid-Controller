#pragma once

#include <juce_core/juce_core.h>

#include <utility>

namespace gc::core::io
{
// Every refusal surfaces a visible reason string — never a silent fallback
// (spine consistency convention). Port methods return this instead of throwing:
// no exception crosses the core boundary.
struct PortStatus
{
    bool ok = false;
    gc::String reason;

    [[nodiscard]] static PortStatus success() { return { true, {} }; }
    [[nodiscard]] static PortStatus failure (gc::String why) { return { false, std::move (why) }; }
};
} // namespace gc::core::io

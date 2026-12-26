// Story 42 (Epic 3): wall-clock and monotonic time helpers, replacing
// juce::Time. Standard C++ chrono only (AD-11: no platform path APIs in core).
#pragma once

#include <cstdint>

namespace gc
{
class Time
{
public:
    Time() = default;
    explicit Time (std::int64_t millisecondsSinceEpoch) : ms_ (millisecondsSinceEpoch) {}

    // Wall-clock milliseconds since the Unix epoch.
    static std::int64_t currentTimeMillis();

    // Monotonic milliseconds as a double (high resolution).
    static double getMillisecondCounterHiRes();

    // Wrapping millisecond counter.
    static std::uint32_t getMillisecondCounter();

    static Time getCurrentTime() { return Time (currentTimeMillis()); }

    std::int64_t toMilliseconds() const noexcept { return ms_; }

private:
    std::int64_t ms_ = 0;
};
} // namespace gc

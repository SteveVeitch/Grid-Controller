#include "base/Time.h"

#include <chrono>

namespace gc
{
std::int64_t Time::currentTimeMillis()
{
    return std::chrono::duration_cast<std::chrono::milliseconds> (
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

double Time::getMillisecondCounterHiRes()
{
    return std::chrono::duration<double, std::milli> (
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

std::uint32_t Time::getMillisecondCounter()
{
    return static_cast<std::uint32_t> (getMillisecondCounterHiRes());
}
} // namespace gc

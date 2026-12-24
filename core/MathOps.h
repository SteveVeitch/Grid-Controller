#pragma once

#include <cstdint>

namespace gc::core
{
// Floor division (rounds toward negative infinity). The ONE helper for the
// codebase: the transport/sequencer grids and the quantise command all include
// it from here (Epic 1 retro A11 / F13). Exact on the whole int64 domain except
// the saturated INT64_MIN / -1 case, which the callers' domains never reach.
[[nodiscard]] constexpr std::int64_t divFloor (std::int64_t numerator, std::int64_t denominator) noexcept
{
    const std::int64_t quotient = numerator / denominator;
    if ((numerator % denominator) != 0 && ((numerator < 0) != (denominator < 0)))
        return quotient - 1;
    return quotient;
}
} // namespace gc::core

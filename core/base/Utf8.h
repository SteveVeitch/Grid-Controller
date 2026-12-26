// Story 44 (Epic 3): strict UTF-8 validation (overlongs, surrogates and values
// above U+10FFFF refused; the whole buffer is checked, never truncated at a NUL).
#pragma once

#include <cstddef>

namespace gc
{
[[nodiscard]] bool isValidUtf8 (const void* data, std::size_t size) noexcept;
} // namespace gc

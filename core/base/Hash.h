// Story 44 (Epic 3): the project's own SHA-256 (FIPS 180-4). Replaces the
// toolkit's SHA256 for the AD-9 content hash and the story-40 digest fixtures.
#pragma once

#include <cstddef>
#include <cstdint>

#include "base/String.h"

namespace gc
{
class SHA256 final
{
public:
    SHA256() = default;

    // Hashes `size` bytes in one call (the common AD-9 shape).
    explicit SHA256 (const void* data, std::size_t size) { update (data, size); }

    // Streaming update; may be called repeatedly before toHexString().
    void update (const void* data, std::size_t size) noexcept;

    // Finalises a copy of the state and returns 64 lower-case hex characters.
    // The object stays usable for further updates (callable repeatedly).
    [[nodiscard]] String toHexString() const;

private:
    void transform (const std::uint8_t* block) noexcept;
    [[nodiscard]] void finalise (std::uint32_t out[8]) const noexcept;

    std::uint32_t state_[8] {
        0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
        0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u
    };
    std::uint8_t buffer_[64] {};
    std::size_t buffered_ = 0;
    std::uint64_t totalBytes_ = 0;
};
} // namespace gc

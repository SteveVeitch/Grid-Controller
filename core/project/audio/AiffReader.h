#pragma once

#include <cstddef>
#include <memory>

#include "project/audio/AudioReader.h"

namespace gc
{
// Parses an AIFF/AIFF-C byte span. Returns nullptr when the bytes are not an
// AIFF this reader accepts (PCM 8/16/24/32 big- or little-endian, 32/64-bit
// IEEE float through AIFF-C; 80-bit sample rate).
[[nodiscard]] std::unique_ptr<AudioReader> makeAiffReader (const char* bytes, std::size_t size);
} // namespace gc

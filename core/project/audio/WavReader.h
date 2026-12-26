#pragma once

#include <cstddef>
#include <memory>

#include "project/audio/AudioReader.h"

namespace gc
{
// Parses a RIFF/WAVE byte span. Returns nullptr when the bytes are not a WAV
// this reader accepts (PCM 8/16/24/32 or 32-bit IEEE float, WAVE_FORMAT_EXTENSIBLE
// PCM/float; RF64 and 64-bit float are refused).
[[nodiscard]] std::unique_ptr<AudioReader> makeWavReader (const char* bytes, std::size_t size);
} // namespace gc

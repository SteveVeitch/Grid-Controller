#pragma once

#include <cstddef>
#include <memory>

#include "project/audio/AudioReader.h"

namespace gc
{
// Decodes an MP3 byte span through minimp3. Returns nullptr when no MPEG frame
// parses. Reported bitsPerSample is 32 (decoded float output), matching the
// story-40 recording.
[[nodiscard]] std::unique_ptr<AudioReader> makeMp3Reader (const char* bytes, std::size_t size);
} // namespace gc

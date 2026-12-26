// Story 44 (Epic 3): the core's own audio reader base. The WAV / AIFF / MP3
// readers implement this interface; GuardedDecode and AuditionSource keep every
// guard and refusal message unchanged above it.
#pragma once

#include <cstdint>

namespace gc
{
// A reader borrows the caller's byte span: the bytes must stay alive and
// unmodified for the reader's whole lifetime (every caller already keeps the
// byte vector alive while its guarded reader is in use).
class AudioReader
{
public:
    virtual ~AudioReader() = default;

    unsigned int numChannels = 0;
    double sampleRate = 0.0;
    unsigned int bitsPerSample = 0;
    std::int64_t lengthInSamples = 0;

    // Planar float de-interleave. `destChannels` has `numDestChannels` entries;
    // null entries are skipped. Positions before 0 or at/past lengthInSamples
    // read as silence. Returns false only on a hard decode failure (MP3).
    [[nodiscard]] virtual bool read (float* const* destChannels, int numDestChannels,
                                     std::int64_t startSample, int numSamples) = 0;
};
} // namespace gc

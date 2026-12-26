#include "project/GuardedDecode.h"

#include <cstddef>

#include "Constants.h"
#include "base/String.h"
#include "project/audio/AiffReader.h"
#include "project/audio/Mp3Reader.h"
#include "project/audio/WavReader.h"

namespace gc::core::project
{
namespace
{
using ReaderFactory = std::unique_ptr<gc::AudioReader> (*) (const char*, std::size_t);

struct Attempt
{
    const char* name;
    ReaderFactory make;
};

// The pinned probe order: wav, aiff, mp3. Each factory parses the byte span
// freshly (the readers are stateless across attempts).
constexpr Attempt kAttempts[] {
    { "wav", &gc::makeWavReader },
    { "aiff", &gc::makeAiffReader },
    { "mp3", &gc::makeMp3Reader },
};
} // namespace

io::PortStatus openGuardedReader (const std::vector<char>& bytes, std::int64_t maxDecodedSamples,
                                  GuardedReader& out, gc::String& outReason)
{
    gc::String probeReasons;
    for (const auto& attempt : kAttempts)
    {
        std::unique_ptr<gc::AudioReader> reader = attempt.make (bytes.data(), bytes.size());
        if (reader != nullptr)
        {
            const std::int64_t length = reader->lengthInSamples;
            if (length <= 0)
            {
                outReason = gc::String ("the decode stage refused the source: it decodes to no samples (claimed length ")
                                + gc::String ((std::int64_t) length) + ")";
                return io::PortStatus::failure (outReason);
            }
            if (length > maxDecodedSamples)
            {
                outReason = gc::String ("the decode stage refused the source: ") + gc::String ((std::int64_t) length)
                                + " samples is above the " + gc::String ((std::int64_t) maxDecodedSamples)
                                + "-sample decode budget";
                return io::PortStatus::failure (outReason);
            }
            // Checked before any buffer is sized: a hostile channel count must be a
            // visible refusal naming the count, never a gigabyte-scale allocation.
            if (reader->numChannels == 0 || reader->numChannels > (unsigned int) gc::core::kMaxImportChannels)
            {
                outReason = gc::String ("the decode stage refused the source: ")
                                + gc::String ((std::int64_t) reader->numChannels) + " channels is outside 1.."
                                + gc::String (gc::core::kMaxImportChannels)
                                + " (the app is mono/stereo end to end)";
                return io::PortStatus::failure (outReason);
            }
            if (reader->sampleRate <= 0.0)
            {
                outReason = "the decode stage refused the source: non-positive sample rate";
                return io::PortStatus::failure (outReason);
            }
            // Truncation guard: PCM readers zero-fill reads past the end of a
            // truncated stream instead of failing, so a headered-but-truncated
            // file would decode "successfully" to its claimed length with a
            // silent tail. For the uncompressed containers (WAV/AIFF) the payload
            // size is fully determined by the header — a file whose bytes cannot
            // contain the claimed payload is truncated and refused here. MP3 is
            // exempt: its lengthInSamples is derived from the frames actually
            // present in the byte stream (not a header claim), so there is
            // nothing to compare — and its reader reports decoded-output bits
            // (32), not container payload bits.
            if (gc::String (attempt.name) != "mp3")
            {
                const std::int64_t bytesPerFrame = (std::int64_t) reader->numChannels
                                                      * (((std::int64_t) reader->bitsPerSample + 7) / 8);
                const std::int64_t claimedPayloadBytes = length * bytesPerFrame;
                if (claimedPayloadBytes > (std::int64_t) bytes.size())
                {
                    outReason = gc::String ("the decode stage refused the source: truncated — the container claims ")
                                    + gc::String (length) + " samples ("
                                    + gc::String (claimedPayloadBytes)
                                    + " payload bytes) but the file holds only "
                                    + gc::String ((std::int64_t) bytes.size()) + " bytes";
                    return io::PortStatus::failure (outReason);
                }
            }

            // Fill the metadata BEFORE the reader moves into `out`.
            out.formatName = attempt.name;
            out.channels = (int) reader->numChannels;
            out.lengthSamples = length;
            out.sampleRate = reader->sampleRate;
            out.reader = std::move (reader);
            outReason = {};
            return io::PortStatus::success();
        }
        probeReasons += gc::String (probeReasons.isEmpty() ? "" : "; ") + attempt.name + " reader refused the bytes";
    }

    outReason = "the decode stage refused the source (" + probeReasons + ")";
    return io::PortStatus::failure (outReason);
}
} // namespace gc::core::project

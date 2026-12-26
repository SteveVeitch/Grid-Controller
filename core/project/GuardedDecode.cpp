#include "project/GuardedDecode.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include "Constants.h"

namespace gc::core::project
{
GuardedReader::~GuardedReader() = default;
GuardedReader::GuardedReader (GuardedReader&&) noexcept = default;
GuardedReader& GuardedReader::operator= (GuardedReader&&) noexcept = default;

// A fresh memory stream per probe: a failed reader may have consumed or
// overread the stream, so the attempts must not share one. (The same contract
// the importer and the audition source already apply.)
namespace
{
std::unique_ptr<juce::AudioFormatReader> probe (juce::AudioFormat& format, const std::vector<char>& bytes)
{
    auto stream = std::make_unique<juce::MemoryInputStream> (bytes.data(), bytes.size(), false);
    return std::unique_ptr<juce::AudioFormatReader> (format.createReaderFor (stream.release(), true));
}
} // namespace

io::PortStatus openGuardedReader (const std::vector<char>& bytes, std::int64_t maxDecodedSamples,
                                  GuardedReader& out, juce::String& outReason)
{
    juce::WavAudioFormat wav;
    juce::AiffAudioFormat aiff;
    juce::MP3AudioFormat mp3;

    struct Attempt { const char* name; juce::AudioFormat* format; };
    const Attempt attempts[] { { "wav", &wav }, { "aiff", &aiff }, { "mp3", &mp3 } };

    juce::String probeReasons;
    for (const auto& attempt : attempts)
    {
        auto reader = probe (*attempt.format, bytes);
        if (reader != nullptr)
        {
            const std::int64_t length = reader->lengthInSamples;
            if (length <= 0)
            {
                outReason = juce::String ("the decode stage refused the source: it decodes to no samples (claimed length ")
                                + juce::String ((std::int64_t) length) + ")";
                return io::PortStatus::failure (outReason);
            }
            if (length > maxDecodedSamples)
            {
                outReason = juce::String ("the decode stage refused the source: ") + juce::String ((std::int64_t) length)
                                + " samples is above the " + juce::String ((std::int64_t) maxDecodedSamples)
                                + "-sample decode budget";
                return io::PortStatus::failure (outReason);
            }
            // Checked before any buffer is sized: a hostile channel count must be a
            // visible refusal naming the count, never a gigabyte-scale allocation.
            if (reader->numChannels == 0 || reader->numChannels > (unsigned int) gc::core::kMaxImportChannels)
            {
                outReason = juce::String ("the decode stage refused the source: ")
                                + juce::String ((std::int64_t) reader->numChannels) + " channels is outside 1.."
                                + juce::String (gc::core::kMaxImportChannels)
                                + " (the app is mono/stereo end to end)";
                return io::PortStatus::failure (outReason);
            }
            if (reader->sampleRate <= 0.0)
            {
                outReason = "the decode stage refused the source: non-positive sample rate";
                return io::PortStatus::failure (outReason);
            }
            // Truncation guard: JUCE's PCM readers zero-fill reads past the end of
            // a truncated stream instead of failing, so a headered-but-truncated
            // file would decode "successfully" to its claimed length with a silent
            // tail. For the uncompressed containers (WAV/AIFF) the payload size is
            // fully determined by the header — a file whose bytes cannot contain
            // the claimed payload is truncated and refused here. MP3 is exempt:
            // its lengthInSamples is derived from the frames actually present in
            // the byte stream (not a header claim), so there is nothing to
            // compare — and its reader reports decoded-output bits (16), not
            // container payload bits.
            if (juce::String (attempt.name) != "mp3")
            {
                const std::int64_t bytesPerFrame = (std::int64_t) reader->numChannels
                                                      * (((std::int64_t) reader->bitsPerSample + 7) / 8);
                const std::int64_t claimedPayloadBytes = length * bytesPerFrame;
                if (claimedPayloadBytes > (std::int64_t) bytes.size())
                {
                    outReason = juce::String ("the decode stage refused the source: truncated — the container claims ")
                                    + juce::String (length) + " samples ("
                                    + juce::String (claimedPayloadBytes)
                                    + " payload bytes) but the file holds only "
                                    + juce::String ((std::int64_t) bytes.size()) + " bytes";
                    return io::PortStatus::failure (outReason);
                }
            }

            // Fill the metadata BEFORE the reader moves into `out` — reading
            // through a moved-from unique_ptr would be a null dereference.
            out.formatName = attempt.name;
            out.channels = (int) reader->numChannels;
            out.lengthSamples = length;
            out.sampleRate = reader->sampleRate;
            out.reader = std::move (reader);
            outReason = {};
            return io::PortStatus::success();
        }
        probeReasons += juce::String (probeReasons.isEmpty() ? "" : "; ") + attempt.name + " reader refused the bytes";
    }

    outReason = "the decode stage refused the source (" + probeReasons + ")";
    return io::PortStatus::failure (outReason);
}
} // namespace gc::core::project

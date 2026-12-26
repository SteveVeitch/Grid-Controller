#include "io/AuditionSource.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>

#include "Constants.h"
#include "base/String.h"
#include "base/AudioBuffer.h"
#include "base/Math.h"

namespace gc::core::io
{
namespace
{
// A fresh memory stream per probe: a failed reader may have consumed or
// overread the stream, so the attempts must not share one. (The same decode
// contract as the importer's validation pass — import validates and discards;
// audition validates and keeps the PCM.)
std::unique_ptr<juce::AudioFormatReader> probe (juce::AudioFormat& format, const std::vector<char>& bytes)
{
    auto stream = std::make_unique<juce::MemoryInputStream> (bytes.data(), bytes.size(), false);
    return std::unique_ptr<juce::AudioFormatReader> (format.createReaderFor (stream.release(), true));
}
} // namespace

void AuditionSource::stop()
{
    playing_.store (false, std::memory_order_release);
}

PortStatus AuditionSource::load (IFileAccessPort& fs, const gc::String& blobLogicalPath, double streamRate)
{
    if (playing_.load (std::memory_order_acquire))
        return PortStatus::failure ("audition of '" + blobLogicalPath
                                        + "': refused while another audition is still playing (stop it first — one audition voice)");
    if (! (streamRate > 0.0))
        return PortStatus::failure ("audition of '" + blobLogicalPath + "': refused: the stream rate must be positive");

    // Keep the buffer alive until the decode result is ready, then swap — but
    // only ever while the RT side is quiescent (stop() above; the shell has
    // closed or will not open its stream until load() returns).
    playing_.store (false, std::memory_order_release);
    finished_.store (false, std::memory_order_release);
    pcm_.clear();
    readPosition_.store (0, std::memory_order_release);

    if (auto s = decodeInto (fs, blobLogicalPath, streamRate); ! s.ok)
    {
        pcm_.clear();
        return s;
    }

    playing_.store (true, std::memory_order_release);
    return PortStatus::success();
}

PortStatus AuditionSource::decodeInto (IFileAccessPort& fs, const gc::String& blobLogicalPath, double streamRate)
{
    // Bounded read of the blob through the port (the blob was written by the
    // importer from validated bytes; the budget guard is defence in depth).
    std::vector<char> bytes;
    {
        FileHandle handle = kInvalidFileHandle;
        if (auto s = fs.open (blobLogicalPath, FileAccessMode::read, handle); ! s.ok)
            return PortStatus::failure ("audition of '" + blobLogicalPath + "': could not open the blob read-only: " + s.reason);

        char chunk[4096];
        for (;;)
        {
            std::size_t got = 0;
            if (auto s = fs.read (handle, chunk, sizeof (chunk), got); ! s.ok)
            {
                gc::ignoreUnused (fs.close (handle));
                return PortStatus::failure ("audition of '" + blobLogicalPath + "': blob read failed: " + s.reason);
            }
            if (got == 0)
                break;
            bytes.insert (bytes.end(), chunk, chunk + got);
            if (bytes.size() > gc::core::kMaxImportBytes)
            {
                gc::ignoreUnused (fs.close (handle));
                return PortStatus::failure ("audition of '" + blobLogicalPath + "': refused: the blob is "
                                                + gc::String ((std::int64_t) bytes.size()) + " bytes, above the "
                                                + gc::String ((std::int64_t) gc::core::kMaxImportBytes) + "-byte budget");
            }
        }
        if (auto s = fs.close (handle); ! s.ok)
            return PortStatus::failure ("audition of '" + blobLogicalPath + "': blob close failed: " + s.reason);
    }

    if (bytes.empty())
        return PortStatus::failure ("audition of '" + blobLogicalPath + "': refused: the blob is empty");

    juce::WavAudioFormat wav;
    juce::AiffAudioFormat aiff;
    juce::MP3AudioFormat mp3;
    struct Attempt { const char* name; juce::AudioFormat* format; bool compressed; };
    const Attempt attempts[] { { "wav", &wav, false }, { "aiff", &aiff, false }, { "mp3", &mp3, true } };

    std::unique_ptr<juce::AudioFormatReader> reader;
    const Attempt* matched = nullptr;
    for (const auto& attempt : attempts)
    {
        reader = probe (*attempt.format, bytes);
        if (reader != nullptr)
        {
            matched = &attempt;
            break;
        }
    }
    if (reader == nullptr || matched == nullptr)
        return PortStatus::failure ("audition of '" + blobLogicalPath + "': decode refused the bytes (not WAV/AIFF/MP3 audio)");

    const std::int64_t decodedLength = reader->lengthInSamples;
    if (decodedLength <= 0)
        return PortStatus::failure ("audition of '" + blobLogicalPath + "': decode refused: it decodes to no samples");
    if (decodedLength > gc::core::kMaxDecodedSamples)
        return PortStatus::failure ("audition of '" + blobLogicalPath + "': refused: " + gc::String ((std::int64_t) decodedLength)
                                        + " samples is above the " + gc::String ((std::int64_t) gc::core::kMaxDecodedSamples)
                                        + "-sample decode budget");
    // Checked before any buffer is sized: a hostile channel count must be a
    // visible refusal naming the count, never a gigabyte-scale allocation.
    if (reader->numChannels == 0 || reader->numChannels > (unsigned int) gc::core::kMaxImportChannels)
        return PortStatus::failure (gc::String ("audition of '") + blobLogicalPath + "': decode refused: "
                                        + gc::String ((std::int64_t) reader->numChannels) + " channels is outside 1.."
                                        + gc::String (gc::core::kMaxImportChannels)
                                        + " (the app is mono/stereo end to end)");

    // Truncation guard mirroring the importer's (MP3 exempt — its length comes
    // from the frames actually present, not a header claim): JUCE's PCM readers
    // zero-fill reads past the end of a truncated stream instead of failing, so
    // the claimed payload is checked against the bytes actually present.
    if (! matched->compressed)
    {
        const std::int64_t bytesPerFrame = (std::int64_t) reader->numChannels
                                              * (((std::int64_t) reader->bitsPerSample + 7) / 8);
        const std::int64_t claimedPayloadBytes = decodedLength * bytesPerFrame;
        if (claimedPayloadBytes > (std::int64_t) bytes.size())
            return PortStatus::failure (gc::String ("audition of '") + blobLogicalPath
                                            + "': decode refused: truncated — the container claims "
                                            + gc::String (decodedLength) + " samples ("
                                            + gc::String (claimedPayloadBytes)
                                            + " payload bytes) but the file holds only "
                                            + gc::String ((std::int64_t) bytes.size()) + " bytes");
    }

    const int channels = (int) reader->numChannels;

    // Full decode into PCM (off-RT): the audition plays preallocated samples.
    gc::AudioBuffer<float> decoded (channels, (int) decodedLength);
    {
        std::int64_t done = 0;
        while (done < decodedLength)
        {
            const int chunk = (int) std::min<std::int64_t> (4096, decodedLength - done);
            // The reader writes at the destination pointers' index 0, so the
            // pointers advance with `done` (a fixed start pointer would leave
            // all but the first chunk uninitialised - static).
            float* pointers[2] { decoded.getWritePointer (0) + done,
                                 channels > 1 ? decoded.getWritePointer (1) + done : nullptr };
            if (! reader->read (pointers, channels, done, chunk))
                return PortStatus::failure (gc::String ("audition of '") + blobLogicalPath + "': decode failed mid-stream at sample "
                                                + gc::String ((std::int64_t) done));
            done += chunk;
        }
    }

    const double decodedRate = reader->sampleRate;
    if (! (decodedRate > 0.0))
        return PortStatus::failure ("audition of '" + blobLogicalPath + "': decode refused: non-positive sample rate");

    // One-time off-RT linear conversion when the decoded rate differs from the
    // stream rate (audition-grade — never the engine's AD-6 decode-to-project-rate).
    if (std::abs (decodedRate - streamRate) > 0.01)
    {
        const int convertedLength = (int) std::min<std::int64_t> (gc::core::kMaxDecodedSamples,
                                                                  (std::int64_t) std::ceil ((double) decodedLength * streamRate / decodedRate));
        gc::AudioBuffer<float> converted (channels, convertedLength);
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* source = decoded.getReadPointer (ch);
            float* target = converted.getWritePointer (ch);
            for (int i = 0; i < convertedLength; ++i)
            {
                const double sourcePosition = (double) i * decodedRate / streamRate;
                const auto index0 = (int) sourcePosition;
                const int index1 = std::min (index0 + 1, (int) decodedLength - 1);
                const double fraction = sourcePosition - (double) index0;
                target[i] = (float) ((double) source[index0] * (1.0 - fraction) + (double) source[index1] * fraction);
            }
        }
        pcm_ = std::move (converted);
    }
    else
    {
        pcm_ = std::move (decoded);
    }

    return PortStatus::success();
}

void AuditionSource::processAudio (gc::AudioBuffer<float>& buffer, std::int64_t samplePosition)
{
    gc::ignoreUnused (samplePosition); // audition is one-shot, not transport-synced (AD-4 binds the engine, not this)

    // RT: no allocation, no locking, no file I/O (AD-3). Silence when stopped;
    // preallocated PCM otherwise; completion is the atomic flag the shell polls.
    buffer.clear();
    if (! playing_.load (std::memory_order_acquire))
        return;

    const int frames = buffer.getNumSamples();
    const std::int64_t remaining = (std::int64_t) pcm_.getNumSamples() - readPosition_.load (std::memory_order_relaxed);
    const int copyFrames = (int) std::max<std::int64_t> (0, std::min<std::int64_t> (frames, remaining));

    for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
    {
        // Mono blobs play into every output channel; extra output channels
        // beyond the blob's channels duplicate the last one.
        const int sourceChannel = std::min (ch, pcm_.getNumChannels() - 1);
        if (copyFrames > 0)
            buffer.copyFrom (ch, 0, pcm_.getReadPointer (sourceChannel, (int) readPosition_.load (std::memory_order_relaxed)), copyFrames);
    }

    readPosition_.store (readPosition_.load (std::memory_order_relaxed) + copyFrames, std::memory_order_relaxed);
    if (copyFrames < frames)
    {
        // Played to the end (or stopped mid-flight): the one-shot completes via
        // the atomic flag; the stream outputs silence from here on.
        playing_.store (false, std::memory_order_release);
        finished_.store (true, std::memory_order_release);
    }
}
} // namespace gc::core::io

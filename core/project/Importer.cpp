#include "project/Importer.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>

#include "Constants.h"
#include "io/PortStatus.h"
#include "project/AtomicFile.h"
#include "project/ProjectDoc.h" // detail::isHexString

namespace gc::core::project
{
namespace
{
// Read side of the import: chunked reads to EOF through the port (the file port
// has no size/stream method until the audio-track stories, so EOF is a zero-byte
// read). The whole source lands in memory — bounded by the import budget.
io::PortStatus readChunked (io::IFileAccessPort& fs, const juce::String& sourceLogicalPath,
                            std::size_t maxImportBytes, std::vector<char>& outBytes)
{
    io::FileHandle handle = io::kInvalidFileHandle;
    if (auto s = fs.open (sourceLogicalPath, io::FileAccessMode::read, handle); ! s.ok)
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': could not open the source read-only: " + s.reason);

    std::vector<char> bytes;
    char chunk[4096];
    for (;;)
    {
        std::size_t got = 0;
        if (auto s = fs.read (handle, chunk, sizeof (chunk), got); ! s.ok)
        {
            juce::ignoreUnused (fs.close (handle)); // the read refusal carries the reason
            return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': source read failed: " + s.reason);
        }
        if (got == 0)
            break;
        bytes.insert (bytes.end(), chunk, chunk + got);
        if (bytes.size() > maxImportBytes)
        {
            juce::ignoreUnused (fs.close (handle));
            return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': refused: the source is "
                                            + juce::String ((juce::int64) (bytes.size())) + " bytes, above the "
                                            + juce::String ((juce::int64) maxImportBytes) + "-byte import budget");
        }
    }

    if (auto s = fs.close (handle); ! s.ok)
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': source close failed: " + s.reason);

    if (bytes.empty())
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': refused: the source is empty");

    outBytes = std::move (bytes);
    return io::PortStatus::success();
}

// A fresh memory stream per probe: a failed reader may have consumed or
// overread the stream, so the attempts must not share one.
std::unique_ptr<juce::AudioFormatReader> probe (juce::AudioFormat& format, const std::vector<char>& bytes)
{
    auto stream = std::make_unique<juce::MemoryInputStream> (bytes.data(), bytes.size(), false);
    return std::unique_ptr<juce::AudioFormatReader> (format.createReaderFor (stream.release(), true));
}
} // namespace

Importer::Importer (io::IFileAccessPort& sourceFs, io::IFileAccessPort& storeFs, juce::String storeDirectory)
    : Importer (sourceFs, storeFs, std::move (storeDirectory), gc::core::kMaxImportBytes, gc::core::kMaxDecodedSamples) {}

Importer::Importer (io::IFileAccessPort& sourceFs, io::IFileAccessPort& storeFs, juce::String storeDirectory,
                    std::size_t maxImportBytesIn, std::int64_t maxDecodedSamplesIn)
    : sourceFs_ (sourceFs), storeFs_ (storeFs), storeDirectory_ (std::move (storeDirectory)),
      maxImportBytes_ (maxImportBytesIn), maxDecodedSamples_ (maxDecodedSamplesIn) {}

juce::String Importer::blobPathFor (const juce::String& hashHex) const
{
    return juce::File (storeDirectory_).getChildFile (hashHex).getFullPathName();
}

io::PortStatus Importer::decodeBounded (const std::vector<char>& bytes, Meta& outMeta) const
{
    // Bounded defensive decode (spine Deferred: JUCE's built-in MP3 decoder is
    // patent-free but not fully standards-compliant — reject defensively with a
    // visible reason). The reader validates well-formedness; the chunked walk
    // proves the file decodes to its claimed length; the PCM is discarded.
    juce::WavAudioFormat wav;
    juce::AiffAudioFormat aiff;
    juce::MP3AudioFormat mp3;

    struct Attempt { const char* name; juce::AudioFormat* format; };
    const Attempt attempts[] { { "wav", &wav }, { "aiff", &aiff }, { "mp3", &mp3 } };

    juce::String probeReasons;
    std::unique_ptr<juce::AudioFormatReader> reader;
    const char* matchedFormat = nullptr;
    for (const auto& attempt : attempts)
    {
        reader = probe (*attempt.format, bytes);
        if (reader != nullptr)
        {
            matchedFormat = attempt.name;
            break;
        }
        probeReasons += juce::String (probeReasons.isEmpty() ? "" : "; ") + attempt.name + " reader refused the bytes";
    }

    if (reader == nullptr || matchedFormat == nullptr)
        return io::PortStatus::failure ("the decode stage refused the source (" + probeReasons + ")");

    const std::int64_t length = reader->lengthInSamples;
    if (length <= 0)
        return io::PortStatus::failure (juce::String ("the decode stage refused the source: it decodes to no samples (claimed length ")
                                            + juce::String ((juce::int64) length) + ")");
    if (length > maxDecodedSamples_)
        return io::PortStatus::failure ("the decode stage refused the source: " + juce::String ((juce::int64) length)
                                            + " samples is above the " + juce::String ((juce::int64) maxDecodedSamples_)
                                            + "-sample decode budget");
    // Checked before any buffer is sized: a hostile channel count must be a
    // visible refusal naming the count, never a gigabyte-scale allocation.
    if (reader->numChannels == 0 || reader->numChannels > (unsigned int) gc::core::kMaxImportChannels)
        return io::PortStatus::failure (juce::String ("the decode stage refused the source: ")
                                            + juce::String ((juce::int64) reader->numChannels) + " channels is outside 1.."
                                            + juce::String (gc::core::kMaxImportChannels)
                                            + " (the app is mono/stereo end to end)");
    if (reader->sampleRate <= 0.0)
        return io::PortStatus::failure ("the decode stage refused the source: non-positive sample rate");

    // Truncation guard (the matrix's truncated-file row): JUCE's readers
    // zero-fill reads past the end of a truncated stream instead of failing, so
    // a headered-but-truncated file would decode "successfully" to its claimed
    // length with a silent tail. For the uncompressed containers (WAV/AIFF) the
    // payload size is fully determined by the header — a file whose bytes cannot
    // contain the claimed payload is truncated and refused here. MP3 is exempt:
    // its lengthInSamples is derived from the frames actually present in the
    // byte stream (not a header claim), so there is nothing to compare — and its
    // reader reports decoded-output bits (16), not container payload bits.
    if (matchedFormat != nullptr && juce::String (matchedFormat) != "mp3")
    {
        const std::int64_t bytesPerFrame = (std::int64_t) reader->numChannels
                                              * (((std::int64_t) reader->bitsPerSample + 7) / 8);
        const std::int64_t claimedPayloadBytes = length * bytesPerFrame;
        if (claimedPayloadBytes > (std::int64_t) bytes.size())
            return io::PortStatus::failure (juce::String ("the decode stage refused the source: truncated — the container claims ")
                                                + juce::String (length) + " samples ("
                                                + juce::String (claimedPayloadBytes)
                                                + " payload bytes) but the file holds only "
                                                + juce::String ((std::int64_t) bytes.size()) + " bytes");
    }

    // Walk the whole file in bounded windows: a truncated or corrupt stream
    // fails a read mid-way and is refused here, before any blob exists.
    const int channels = (int) reader->numChannels;
    juce::AudioBuffer<float> window (channels, 4096);
    std::int64_t done = 0;
    while (done < length)
    {
        const int chunk = (int) std::min<std::int64_t> (window.getNumSamples(), length - done);
        float* const* pointers = window.getArrayOfWritePointers();
        if (! reader->read (pointers, channels, done, chunk))
            return io::PortStatus::failure (juce::String ("the decode stage failed mid-stream at sample ")
                                                + juce::String ((juce::int64) done) + " of " + juce::String ((juce::int64) length));
        done += chunk;
    }

    outMeta.format = matchedFormat;
    outMeta.sampleRate = (int) (reader->sampleRate + 0.5);
    outMeta.channels = channels;
    outMeta.bits = (int) reader->bitsPerSample;
    outMeta.lengthSamples = length;
    return io::PortStatus::success();
}

io::PortStatus Importer::import (const juce::String& sourceLogicalPath, const juce::String& displayName,
                                 LibraryIndex& index, Result& outResult)
{
    outResult = {};

    // The store lives in an app-scoped directory the shell owns (the file port
    // has no mkdir — AD-11 keeps it minimal); a missing store is a visible
    // refusal naming the directory, never a surprise temp-write failure.
    gc::core::io::EntryType storeType = gc::core::io::EntryType::none;
    if (auto s = storeFs_.entryType (storeDirectory_, storeType); ! s.ok)
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': " + s.reason);
    if (storeType != gc::core::io::EntryType::directory)
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': the blob store directory '" + storeDirectory_
                                            + "' does not exist (the shell owns directory creation)");

    std::vector<char> bytes;
    if (auto s = readChunked (sourceFs_, sourceLogicalPath, maxImportBytes_, bytes); ! s.ok)
        return s;

    // AD-9: the hash is computed only here, over the raw source bytes, in the
    // one canonical form: lowercase hex (64 digits, matching the doc codec).
    const juce::String hashHex = juce::SHA256 (bytes.data(), bytes.size()).toHexString();
    if (! detail::isHexString (hashHex) || hashHex.length() != 64)
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': the digest did not produce a 64-digit hex hash");

    Meta meta;
    if (auto s = decodeBounded (bytes, meta); ! s.ok)
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': " + s.reason
                                            + " — no blob written, no index entry created");

    const juce::String blobPath = blobPathFor (hashHex);

    bool blobExists = false;
    if (auto s = storeFs_.exists (blobPath, blobExists); ! s.ok)
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': " + s.reason);

    if (blobExists)
    {
        // Idempotent re-import: one blob, one entry. The store copy is trusted
        // (it was written atomically from byte-identical source bytes).
        outResult.alreadyInStore = true;
    }
    else
    {
        // Atomic temp + rename (AD-9); byte-identical copy of the source.
        if (auto s = writeAtomically (storeFs_, blobPath, bytes.data(), bytes.size()); ! s.ok)
            return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': " + s.reason);
    }

    outResult.alreadyInIndex = index.lookup (hashHex);
    if (auto s = index.registerImported (hashHex, displayName, meta); ! s.ok)
        return io::PortStatus::failure ("import of '" + sourceLogicalPath + "': " + s.reason);

    outResult.hashHex = hashHex;
    outResult.meta = meta;
    return io::PortStatus::success();
}
} // namespace gc::core::project

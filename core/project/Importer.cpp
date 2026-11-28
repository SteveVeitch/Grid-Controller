#include "project/Importer.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_cryptography/juce_cryptography.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "Constants.h"
#include "io/PortStatus.h"
#include "project/AtomicFile.h"
#include "project/GuardedDecode.h"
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
    // Story 5: the guards themselves (probe order, channel cap, length budget,
    // truncation guard, rate check) are extracted into GuardedDecode so the
    // engine's pool hydration reuses the identical machinery — the extraction is
    // behaviour-preserving for the importer.
    GuardedReader guarded;
    juce::String guardReason;
    if (auto s = openGuardedReader (bytes, maxDecodedSamples_, guarded, guardReason); ! s.ok)
        return io::PortStatus::failure (guardReason);

    auto& reader = guarded.reader;
    const std::int64_t length = guarded.lengthSamples;
    const int channels = guarded.channels;

    // Walk the whole file in bounded windows: a truncated or corrupt stream
    // fails a read mid-way and is refused here, before any blob exists.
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

    outMeta.format = guarded.formatName;
    outMeta.sampleRate = (int) (guarded.sampleRate + 0.5);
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

//==============================================================================
// Story 11 (CAP-3) — the captured-audio entry points (AD-9/AD-19).
//==============================================================================

io::PortStatus Importer::canonicalWavBytes (const float* const* planar, std::int64_t frames,
                                            int channels, int sampleRate, std::vector<char>& outBytes)
{
    // The ONE canonical captured-audio container (AD-9): 32-bit float
    // RIFF/WAVE at the granted rate and the captured channel count, NO
    // metadata chunks — the exact byte layout, written once, here:
    //
    //   "RIFF" <u32 size> "WAVE"
    //   "fmt " <u32 16> <u16 3 = IEEE float> <u16 channels> <u32 rate>
    //         <u32 byteRate> <u16 blockAlign> <u16 32>
    //   "data" <u32 dataBytes> <f32 interleaved frames>
    //
    // Identical PCM → identical bytes → one hash (the idempotency leg pins it).
    if (! (sampleRate > 0))
        return io::PortStatus::failure ("canonical WAV refused: the sample rate must be positive");
    if (channels < 1 || channels > kMaxImportChannels)
        return io::PortStatus::failure (juce::String ("canonical WAV refused: ")
                                            + juce::String (channels) + " channels is outside the app's 1.."
                                            + juce::String (kMaxImportChannels) + " mono/stereo convention");
    if (frames <= 0)
        return io::PortStatus::failure ("canonical WAV refused: a take with no frames has nothing to store");
    if (planar == nullptr)
        return io::PortStatus::failure ("canonical WAV refused: the PCM planar pointers are null");

    const std::uint64_t dataBytesU64 = (std::uint64_t) frames * (std::uint64_t) channels * 4ull;
    if (dataBytesU64 > 0xFFFFFFFFull - 44ull)
        return io::PortStatus::failure ("canonical WAV refused: the container would be "
                                            + juce::String ((juce::int64) dataBytesU64)
                                            + " data bytes, past the RIFF 32-bit reach");

    const std::uint32_t dataBytes = (std::uint32_t) dataBytesU64;
    const std::uint32_t byteRate = (std::uint32_t) ((double) sampleRate * (double) channels * 4.0);
    const std::uint16_t blockAlign = (std::uint16_t) (channels * 4);

    outBytes.clear();
    outBytes.reserve (44 + (std::size_t) dataBytes);

    const auto pushU32 = [&outBytes] (std::uint32_t v)
    {
        for (int shift : { 0, 8, 16, 24 })
            outBytes.push_back ((char) ((v >> shift) & 0xFFu));
    };
    const auto pushU16 = [&outBytes] (std::uint16_t v)
    {
        outBytes.push_back ((char) (v & 0xFFu));
        outBytes.push_back ((char) ((v >> 8) & 0xFFu));
    };

    outBytes.insert (outBytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (36u + dataBytes);
    outBytes.insert (outBytes.end(), { 'W', 'A', 'V', 'E' });
    outBytes.insert (outBytes.end(), { 'f', 'm', 't', ' ' });
    pushU32 (16u);
    pushU16 (3u);                                              // IEEE float
    pushU16 ((std::uint16_t) channels);
    pushU32 ((std::uint32_t) sampleRate);
    pushU32 (byteRate);
    pushU16 (blockAlign);
    pushU16 (32u);
    outBytes.insert (outBytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (dataBytes);

    // Interleave the planar PCM in fixed frame order (the canonical form's
    // only data rule — same frames, same bytes, every target, AD-7).
    for (std::int64_t i = 0; i < frames; ++i)
        for (int ch = 0; ch < channels; ++ch)
        {
            const float sample = planar[ch][i];
            std::uint32_t bits = 0;
            std::memcpy (&bits, &sample, sizeof (bits));
            pushU32 (bits);
        }

    return io::PortStatus::success();
}

io::PortStatus Importer::importCapturedAudio (const float* const* planar, std::int64_t frames,
                                              int channels, int sampleRate,
                                              const juce::String& displayName,
                                              LibraryIndex& index, Result& outResult)
{
    outResult = {};

    // The store lives in an app-scoped directory the shell owns (the same rule
    // import() enforces — the file port has no mkdir, AD-11).
    io::EntryType storeType = io::EntryType::none;
    if (auto s = storeFs_.entryType (storeDirectory_, storeType); ! s.ok)
        return io::PortStatus::failure ("capture commit: " + s.reason);
    if (storeType != io::EntryType::directory)
        return io::PortStatus::failure ("capture commit: the blob store directory '" + storeDirectory_
                                            + "' does not exist (the shell owns directory creation)");

    // Stage 1 — produce the canonical container in the core (AD-9: the
    // captured audio's hash form).
    std::vector<char> bytes;
    if (auto s = canonicalWavBytes (planar, frames, channels, sampleRate, bytes); ! s.ok)
        return io::PortStatus::failure ("capture commit: " + s.reason + " — nothing stored, no entry created");

    // Stage 2 — the hash, over the CORE-PRODUCED container, evaluated BEFORE
    // any trim/normalise (AD-9). The one canonical form: lowercase hex.
    const juce::String hashHex = juce::SHA256 (bytes.data(), bytes.size()).toHexString();
    if (! detail::isHexString (hashHex) || hashHex.length() != 64)
        return io::PortStatus::failure ("capture commit: the digest did not produce a 64-digit hex hash");

    // Stage 3 — the atomic blob (temp + rename, AD-9); idempotent.
    const juce::String blobPath = blobPathFor (hashHex);
    bool blobExists = false;
    if (auto s = storeFs_.exists (blobPath, blobExists); ! s.ok)
        return io::PortStatus::failure ("capture commit: " + s.reason);
    if (blobExists)
        outResult.alreadyInStore = true;
    else if (auto s = writeAtomically (storeFs_, blobPath, bytes.data(), bytes.size()); ! s.ok)
        return io::PortStatus::failure ("capture commit (blob store stage): " + s.reason);

    // Stage 4 — the index registration, origin "capture" (the recorded-source
    // marking's birth record, AD-26).
    Meta meta;
    meta.format = "wav";
    meta.sampleRate = sampleRate;
    meta.channels = channels;
    meta.bits = 32;
    meta.lengthSamples = frames;

    outResult.alreadyInIndex = index.lookup (hashHex);
    if (auto s = index.registerImported (hashHex, displayName, meta, juce::String (LibraryIndex::kOriginCapture)); ! s.ok)
        return io::PortStatus::failure ("capture commit (index stage): " + s.reason);

    outResult.hashHex = hashHex;
    outResult.meta = meta;
    return io::PortStatus::success();
}

io::PortStatus Importer::decodeBlobPcm (const juce::String& sourceHashHex,
                                        std::vector<std::unique_ptr<float[]>>& outBlocks,
                                        std::vector<const float*>& outPlanar,
                                        std::int64_t& outFrames, int& outChannels, int& outRate,
                                        juce::String& outReason) const
{
    // The blob read: bounded like an import read (a stored capture's container
    // is at most the take cap × channels × 4 bytes — inside the import budget).
    const juce::String blobPath = blobPathFor (sourceHashHex);
    std::vector<char> bytes;
    if (auto s = readChunked (storeFs_, blobPath, maxImportBytes_, bytes); ! s.ok)
    {
        outReason = "the source blob could not be read: " + s.reason;
        return s;
    }

    // The guarded decode — the SAME machinery, every guard intact (the
    // decode-reuse discipline the pool hydration set).
    GuardedReader guarded;
    juce::String guardReason;
    if (auto s = openGuardedReader (bytes, maxDecodedSamples_, guarded, guardReason); ! s.ok)
    {
        outReason = "the source blob does not decode: " + guardReason;
        return io::PortStatus::failure (outReason);
    }

    const std::int64_t frames = guarded.lengthSamples;
    const int channels = guarded.channels;
    const int rate = (int) (guarded.sampleRate + 0.5);

    outBlocks.clear();
    outBlocks.reserve ((std::size_t) channels);
    for (int ch = 0; ch < channels; ++ch)
        outBlocks.emplace_back (new float [(std::size_t) frames]);

    // Bounded-window walk into the final planar blocks (no extra allocation).
    constexpr std::int64_t kWindow = 65536;
    for (std::int64_t done = 0; done < frames; done += kWindow)
    {
        const std::int64_t chunk = std::min (kWindow, frames - done);
        std::vector<float*> pointers ((std::size_t) channels);
        for (int ch = 0; ch < channels; ++ch)
            pointers[(std::size_t) ch] = outBlocks[(std::size_t) ch].get() + (std::size_t) done;
        if (! guarded.reader->read (pointers.data(), channels, done, (int) chunk))
        {
            outReason = "the decode stage failed mid-stream at sample " + juce::String ((juce::int64) done)
                            + " of " + juce::String ((juce::int64) frames);
            return io::PortStatus::failure (outReason);
        }
    }

    outPlanar.assign ((std::size_t) channels, nullptr);
    for (int ch = 0; ch < channels; ++ch)
        outPlanar[(std::size_t) ch] = outBlocks[(std::size_t) ch].get();
    outFrames = frames;
    outChannels = channels;
    outRate = rate;
    return io::PortStatus::success();
}

io::PortStatus Importer::commitMint (const std::vector<char>& containerBytes, const Meta& meta,
                                     const juce::String& origin, const juce::String& mintName,
                                     const juce::String& what, LibraryIndex& index, Result& outResult)
{
    // AD-9: the hash over the mint's own container, computed only here.
    const juce::String hashHex = juce::SHA256 (containerBytes.data(), containerBytes.size()).toHexString();
    if (! detail::isHexString (hashHex) || hashHex.length() != 64)
        return io::PortStatus::failure (what + ": the digest did not produce a 64-digit hex hash");

    const juce::String blobPath = blobPathFor (hashHex);
    bool blobExists = false;
    if (auto s = storeFs_.exists (blobPath, blobExists); ! s.ok)
        return io::PortStatus::failure (what + ": " + s.reason);
    if (blobExists)
        outResult.alreadyInStore = true;
    else if (auto s = writeAtomically (storeFs_, blobPath, containerBytes.data(), containerBytes.size()); ! s.ok)
        return io::PortStatus::failure (what + " (blob store stage): " + s.reason);

    outResult.alreadyInIndex = index.lookup (hashHex);
    if (auto s = index.registerImported (hashHex, mintName, meta, origin); ! s.ok)
        return io::PortStatus::failure (what + " (index stage): " + s.reason);

    outResult.hashHex = hashHex;
    outResult.meta = meta;
    return io::PortStatus::success();
}

io::PortStatus Importer::trimMint (const juce::String& sourceHashHex, std::int64_t inFrame,
                                   std::int64_t outFrame, const juce::String& mintName,
                                   LibraryIndex& index, Result& outResult)
{
    outResult = {};
    const juce::String what = "trim of " + sourceHashHex;

    std::vector<std::unique_ptr<float[]>> blocks;
    std::vector<const float*> planar;
    std::int64_t frames = 0;
    int channels = 0, rate = 0;
    juce::String reason;
    if (auto s = decodeBlobPcm (sourceHashHex, blocks, planar, frames, channels, rate, reason); ! s.ok)
        return io::PortStatus::failure (what + ": " + reason + " — no mint created");

    // The ONE bounds check — it needs the decoded frame count (the in/out
    // bounds are validated against the take they will cut).
    if (inFrame < 0 || inFrame >= outFrame || outFrame > frames)
        return io::PortStatus::failure (what + " refused: the in/out bounds are inverted, empty, or past the take's "
                                            + juce::String ((juce::int64) frames) + " frames (in "
                                            + juce::String ((juce::int64) inFrame) + ", out "
                                            + juce::String ((juce::int64) outFrame)
                                            + " — the range must satisfy 0 <= in < out <= frames)");

    // The range honored SAMPLE-EXACT at the stored (granted) rate: the trimmed
    // planar view borrows the decoded blocks at the offsets (no copy, no
    // resample — the canonical container re-encodes exactly these frames).
    std::vector<const float*> trimmedPlanar ((std::size_t) channels, nullptr);
    for (int ch = 0; ch < channels; ++ch)
        trimmedPlanar[(std::size_t) ch] = planar[(std::size_t) ch] + (std::size_t) inFrame;
    const std::int64_t trimmedFrames = outFrame - inFrame;

    std::vector<char> containerBytes;
    if (auto s = canonicalWavBytes (trimmedPlanar.data(), trimmedFrames, channels, rate, containerBytes); ! s.ok)
        return io::PortStatus::failure (what + ": " + s.reason + " — no mint created");

    Meta meta;
    meta.format = "wav";
    meta.sampleRate = rate;
    meta.channels = channels;
    meta.bits = 32;
    meta.lengthSamples = trimmedFrames;

    // A mint inherits its source's recorded-origin marking (the marking is the
    // audio's provenance; editing never re-records it).
    return commitMint (containerBytes, meta, index.originFor (sourceHashHex), mintName, what, index, outResult);
}

io::PortStatus Importer::normaliseMint (const juce::String& sourceHashHex, const juce::String& mintName,
                                        LibraryIndex& index, Result& outResult)
{
    outResult = {};
    const juce::String what = "normalise of " + sourceHashHex;

    std::vector<std::unique_ptr<float[]>> blocks;
    std::vector<const float*> planar;
    std::int64_t frames = 0;
    int channels = 0, rate = 0;
    juce::String reason;
    if (auto s = decodeBlobPcm (sourceHashHex, blocks, planar, frames, channels, rate, reason); ! s.ok)
        return io::PortStatus::failure (what + ": " + reason + " — no mint created");

    // The peak scan (off-RT, bounded by the take cap): the max |sample| across
    // every channel of the take.
    float peak = 0.0f;
    for (int ch = 0; ch < channels; ++ch)
    {
        const float* data = planar[(std::size_t) ch];
        for (std::int64_t i = 0; i < frames; ++i)
        {
            const float magnitude = std::abs (data[i]);
            if (magnitude > peak)
                peak = magnitude;
        }
    }
    if (! (peak > 0.0f))
        return io::PortStatus::failure (what + " refused: the take is silent (peak 0) — no gain exists to compute");
    if (! std::isfinite (peak))
        return io::PortStatus::failure (what + " refused: the peak scan found a non-finite sample — no gain exists to compute");
    if (std::abs (peak - kNormaliseTargetLinear) <= kNormaliseTargetLinear * 1.0e-3f)
        return io::PortStatus::failure (what + " refused: the take is already at the −1 dBFS target — "
                                            "no mint exists (a mint of a no-op edit would be a rename)");

    // ONE straight IEEE multiply of the pinned −1 dBFS target over the peak —
    // no libm, bit-identical on every target (AD-7/AD-8).
    const float gain = kNormaliseTargetLinear / peak;

    // The scaled copy (a mint never mutates the source blob's decoded bytes in
    // place — the blocks die with this call, and the blob on disk was never
    // touched).
    std::vector<std::unique_ptr<float[]>> scaledBlocks ((std::size_t) channels);
    std::vector<const float*> scaledPlanar ((std::size_t) channels, nullptr);
    for (int ch = 0; ch < channels; ++ch)
    {
        scaledBlocks[(std::size_t) ch].reset (new float [(std::size_t) frames]);
        const float* src = planar[(std::size_t) ch];
        float* dest = scaledBlocks[(std::size_t) ch].get();
        for (std::int64_t i = 0; i < frames; ++i)
            dest[i] = src[i] * gain;   // the straight multiply (one per sample)
        scaledPlanar[(std::size_t) ch] = dest;
    }

    std::vector<char> containerBytes;
    if (auto s = canonicalWavBytes (scaledPlanar.data(), frames, channels, rate, containerBytes); ! s.ok)
        return io::PortStatus::failure (what + ": " + s.reason + " — no mint created");

    Meta meta;
    meta.format = "wav";
    meta.sampleRate = rate;
    meta.channels = channels;
    meta.bits = 32;
    meta.lengthSamples = frames;

    return commitMint (containerBytes, meta, index.originFor (sourceHashHex), mintName, what, index, outResult);
}

io::PortStatus Importer::readPeaks (const juce::String& hashHex, int bucketCount,
                                    std::vector<PeakBucket>& outPeaks)
{
    outPeaks.clear();
    if (bucketCount < 1 || bucketCount > kMaxPeaksBuckets)
        return io::PortStatus::failure (juce::String ("peaks read refused: ")
                                            + juce::String (bucketCount) + " buckets is outside 1.."
                                            + juce::String (kMaxPeaksBuckets));

    std::vector<std::unique_ptr<float[]>> blocks;
    std::vector<const float*> planar;
    std::int64_t frames = 0;
    int channels = 0, rate = 0;
    juce::String reason;
    if (auto s = decodeBlobPcm (hashHex, blocks, planar, frames, channels, rate, reason); ! s.ok)
        return io::PortStatus::failure ("peaks of " + hashHex + ": " + reason);

    // Bucketed min/max: equal frame spans (the last bucket takes the
    // remainder); the scan is the bounded decode's shape, off-RT.
    outPeaks.assign ((std::size_t) bucketCount, PeakBucket {});
    for (int bucket = 0; bucket < bucketCount; ++bucket)
    {
        const std::int64_t start = (std::int64_t) ((double) frames * (double) bucket / (double) bucketCount);
        const std::int64_t end = (std::int64_t) ((double) frames * (double) (bucket + 1) / (double) bucketCount);
        float minValue = 0.0f;
        float maxValue = 0.0f;
        for (int ch = 0; ch < channels; ++ch)
        {
            const float* data = planar[(std::size_t) ch];
            for (std::int64_t i = start; i < end; ++i)
            {
                minValue = std::min (minValue, data[i]);
                maxValue = std::max (maxValue, data[i]);
            }
        }
        outPeaks[(std::size_t) bucket] = { minValue, maxValue };
    }
    return io::PortStatus::success();
}
} // namespace gc::core::project

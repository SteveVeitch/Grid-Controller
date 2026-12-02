#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "project/LibraryIndex.h"

namespace gc::core::project
{
// AD-9: the single import path. Every import of every source (plain paths on
// Windows, SAF documents on Android, and every later route — share sheet,
// microphone, export round-trip) routes through this one component: the content
// hash is computed only here, over the raw source bytes, stored as lowercase
// hex; the stored blob is byte-identical to the source; the blob write is
// atomic (temp + rename); the index entry is hash-keyed (AD-26).
//
// The source opens read-only through the file port and is never altered
// (AD-11); all file I/O happens here, off the RT thread (AD-3 — the caller only
// ever invokes import() from the UI thread). The decode is bounded and
// defensive: it validates well-formedness and extracts metadata, then discards
// the PCM — no resampling-for-storage, no waveform analysis (later stories own
// those). Every refusal surfaces a visible reason naming the logical path and
// the stage; the caller logs it.
//
// Story 11 (CAP-3) grows the captured-audio side of the same ONE importer
// (never a second hash computation anywhere, AD-9):
//
//   * canonicalWavBytes — the ONE canonical float32 RIFF/WAVE writer (the
//     CORE-PRODUCED container the captured-audio hash is defined over: 32-bit
//     float PCM, the granted capture rate, the captured channel count, no
//     metadata chunks — byte-deterministic);
//   * importCapturedAudio — the capture commit: container produced HERE, hash
//     over it evaluated BEFORE any trim/normalise, atomic blob, index
//     registration with the recorded-origin marking "capture"; idempotent
//     (identical PCM → identical container → one hash, one entry);
//   * trimMint / normaliseMint — the AD-19 mints: guarded decode of the source
//     blob → transform → encode → a NEW pool entry with a NEW hash (never an
//     in-place edit; the source blob stays intact); mints inherit the source's
//     origin marking;
//   * readPeaks — the guarded-decode + bucketed min/max read path the editor's
//     waveform paints from.
class Importer
{
public:
    // One bucket of the editor's waveform peaks: the min/max pair of the
    // source PCM frames that fell inside it.
    struct PeakBucket
    {
        float minValue = 0.0f;
        float maxValue = 0.0f;
    };

    // Decoded metadata stored in the index (AD-26). The index JSON field names
    // are code-owned; this is the struct they encode. One type for both sides —
    // the importer produces exactly what the index stores.
    using Meta = LibraryIndex::FormatMeta;

    struct Result
    {
        juce::String hashHex;          // lowercase canonical (AD-9)
        Meta meta;
        bool alreadyInStore = false;   // idempotent re-import: the blob existed
        bool alreadyInIndex = false;
    };

    // sourceFs reads the source (read-only, never altered — AD-11); storeFs
    // owns the app-scoped blob store and the index persistence side. Usually
    // the same adapter instance; they differ when the source is a SAF document
    // (the store stays app-scoped).
    Importer (io::IFileAccessPort& sourceFs, io::IFileAccessPort& storeFs, juce::String storeDirectory);

    // The caps default to the core budgets (AD-8 — defined once in
    // Constants.h); the injection points exist only so tests can exercise the
    // oversize matrix rows without a quarter-gigabyte fixture.
    Importer (io::IFileAccessPort& sourceFs, io::IFileAccessPort& storeFs, juce::String storeDirectory,
              std::size_t maxImportBytesIn, std::int64_t maxDecodedSamplesIn);

    // Imports one source file: chunked read to EOF through the port, SHA-256
    // over the raw bytes (lowercase hex, canonicalHash is defined once here),
    // bounded defensive decode (JUCE WAV/AIFF/MP3 readers) validating
    // well-formedness and extracting metadata, atomic byte-identical blob to
    // <storeDirectory>/<hash>, registration in the index (name updated, tags
    // preserved). Idempotent: identical bytes re-imported through any path land
    // on the same blob and the same entry. The caller persists the index.
    [[nodiscard]] io::PortStatus import (const juce::String& sourceLogicalPath, const juce::String& displayName,
                                         LibraryIndex& index, Result& outResult);

    //==========================================================================
    // Story 16a (D2): the ONE importer's in-memory entry — the kit-pack
    // importer composes through it for a .xpa archive's WAV entries, whose
    // bytes exist only inside the port-read zip stream. This is NOT a second
    // importer or a second hash: it is the identical commit path
    // (hash-over-raw-bytes -> bounded defensive decode -> atomic blob -> index
    // registration) with the chunked read already done — the pack importer
    // read those bytes through the file port (AD-11), never a raw path.
    // `sourceDescription` names the source honestly (the archive path + the
    // zip entry) for refusals; everything else matches import() exactly.
    //==========================================================================
    [[nodiscard]] io::PortStatus importBytes (const juce::String& sourceDescription,
                                              const std::vector<char>& sourceBytes,
                                              const juce::String& displayName,
                                              LibraryIndex& index, Result& outResult);

    //==========================================================================
    // Story 11 (CAP-3) — the captured-audio entry points.
    //==========================================================================

    // The canonical float32 RIFF/WAVE container — the ONE writer (AD-9): the
    // captured audio's hash form, produced in the core, byte-deterministic
    // (44-byte header: RIFF/fmt(IEEE float, 32-bit)/data; no metadata chunks).
    // `planar` holds `frames` samples per channel. Refused visibly for a
    // non-positive rate, a channel count outside the app's mono/stereo
    // convention, non-positive frames, and a container past the 32-bit RIFF
    // reach.
    [[nodiscard]] static io::PortStatus canonicalWavBytes (const float* const* planar, std::int64_t frames,
                                                           int channels, int sampleRate,
                                                           std::vector<char>& outBytes);

    // The capture commit (the "stop + commit" matrix row): the canonical
    // container is produced from the planar PCM, hashed BEFORE any
    // trim/normalise (AD-9's captured-audio hash form), stored atomically,
    // and registered in the index with the recorded-origin marking "capture"
    // and the auto-name. Idempotent: a re-commit of byte-identical PCM lands
    // on the same blob and the same entry. The caller persists the index.
    [[nodiscard]] io::PortStatus importCapturedAudio (const float* const* planar, std::int64_t frames,
                                                      int channels, int sampleRate,
                                                      const juce::String& displayName,
                                                      LibraryIndex& index, Result& outResult);

    // The trim mint (AD-19): guarded decode of the source blob → the
    // [inFrame, outFrame) range honored SAMPLE-EXACT at the stored (granted)
    // rate → canonical container → hash → atomic blob → index registration
    // (origin inherited from the source entry). Never in place: the source
    // blob stays byte-identical. `inFrame >= outFrame` is refused naming the
    // bounds.
    [[nodiscard]] io::PortStatus trimMint (const juce::String& sourceHashHex, std::int64_t inFrame,
                                           std::int64_t outFrame, const juce::String& mintName,
                                           LibraryIndex& index, Result& outResult);

    // The normalise mint (AD-19): the peak scanned off-RT, the whole take
    // scaled to the fixed −1 dBFS target (kNormaliseTargetLinear — ONE straight
    // IEEE multiply of a pinned constant, no libm, AD-7/AD-8) → canonical
    // container → hash → atomic blob → index registration (origin inherited).
    // A silent take (peak 0) is refused naming the reason — no gain exists to
    // compute.
    [[nodiscard]] io::PortStatus normaliseMint (const juce::String& sourceHashHex, const juce::String& mintName,
                                                LibraryIndex& index, Result& outResult);

    // The editor's peaks read path: guarded decode of the blob → bucketed
    // min/max over `bucketCount` equal frame spans (1..kMaxPeaksBuckets).
    // Refused visibly for an unreadable/undecodable blob (naming the blob) or
    // a bucket count outside 1..kMaxPeaksBuckets.
    [[nodiscard]] io::PortStatus readPeaks (const juce::String& hashHex, int bucketCount,
                                            std::vector<PeakBucket>& outPeaks);

    static constexpr int kMaxPeaksBuckets = 4096;   // the editor's waveform resolution ceiling

    //==========================================================================
    // Story 15 (CAP-11) — the canonical PCM stream cache (AD-6/AD-9).
    //==========================================================================
    // THE rate-conversion rule (the ONE home, shared with SamplePool::hydrate):
    // speedRatio = srcRate / projectRate (input samples per output sample);
    // outLen = srcLength * projectRate / srcRate, FLOORED (so the interpolator's
    // input request always fits the decoded source); per channel, the
    // juce_audio_basics Catmull-Rom interpolator (pure arithmetic, no lookup
    // tables — AD-7), one interpolator per channel as the module requires. A
    // source already at the project rate decodes directly (no conversion). The
    // mint walks the decode in bounded windows so peak RAM is bounded by the
    // SOURCE FILE, never the decoded length.
    //
    // mintStreamCache (D3): mints the canonical PCM cache for one library asset
    // at the project rate — interleaved little-endian float32, ALWAYS stereo
    // (a mono source duplicates channel 0 at mint time, so the engine's rings
    // are uniformly stereo), NO header, byte-deterministic, written atomically
    // (temp + rename) in bounded kStreamCacheChunkFrames chunks under
    // <storeDirectory>/stream/. Idempotent: an existing cache of the expected
    // byte length (outLen * kStreamChannels * 4) is REUSED — never re-decoded;
    // a missing or wrong-length cache is re-minted (never trusted). The cache
    // is NOT a library asset: it lives in its own subdirectory and never
    // appears in the index or the Library pane (AD-11/AD-26 — derived,
    // deletable, regenerable data, never the source of truth). The stream
    // directory is the shell-owned directory creation (the file port has no
    // mkdir, the blob-store precedent); a missing directory is a visible
    // refusal naming the path. `outLogicalPath` carries the cache's logical
    // path; `outFrames` the minted (or reused) frame count.
    [[nodiscard]] io::PortStatus mintStreamCache (const juce::String& hashHex, int projectRateHz,
                                                  juce::String& outLogicalPath, std::int64_t& outFrames,
                                                  juce::String& outReason);

    // The cache's logical path for a hash at one rate (the story-4 path-form
    // precedent: blobPathFor). Hashes are validated hex so the path cannot
    // traverse.
    [[nodiscard]] static juce::String streamCachePathFor (const juce::String& storeDirectory,
                                                          const juce::String& hashHex, int rateHz);

    static constexpr const char* kStreamCacheDirName = "stream";   // under the store directory

    // The blob's logical path for a hash (the flat content-addressed store —
    // no subdirectories; hashes are validated hex so the path cannot traverse).
    [[nodiscard]] juce::String blobPathFor (const juce::String& hashHex) const;

private:
    [[nodiscard]] io::PortStatus decodeBounded (const std::vector<char>& bytes, Meta& outMeta) const;

    // The mints' shared decode: reads the blob (store-side), decodes it
    // through the SAME guarded machinery (every guard intact), and returns
    // the planar PCM at the stored rate. The planar buffers are owned by the
    // returned blocks (outPlanar holds raw pointers into them).
    [[nodiscard]] io::PortStatus decodeBlobPcm (const juce::String& sourceHashHex,
                                                std::vector<std::unique_ptr<float[]>>& outBlocks,
                                                std::vector<const float*>& outPlanar,
                                                std::int64_t& outFrames, int& outChannels, int& outRate,
                                                juce::String& outReason) const;

    // The mints' shared commit: container bytes → hash → atomic blob → index
    // registration with the inherited origin (the trim/normalise template).
    [[nodiscard]] io::PortStatus commitMint (const std::vector<char>& containerBytes, const Meta& meta,
                                             const juce::String& origin, const juce::String& mintName,
                                             const juce::String& what, LibraryIndex& index, Result& outResult);

    io::IFileAccessPort& sourceFs_;
    io::IFileAccessPort& storeFs_;
    juce::String storeDirectory_;
    std::size_t maxImportBytes_;
    std::int64_t maxDecodedSamples_;
};
} // namespace gc::core::project

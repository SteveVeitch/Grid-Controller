#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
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
class Importer
{
public:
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

    // The blob's logical path for a hash (the flat content-addressed store —
    // no subdirectories; hashes are validated hex so the path cannot traverse).
    [[nodiscard]] juce::String blobPathFor (const juce::String& hashHex) const;

private:
    [[nodiscard]] io::PortStatus decodeBounded (const std::vector<char>& bytes, Meta& outMeta) const;

    io::IFileAccessPort& sourceFs_;
    io::IFileAccessPort& storeFs_;
    juce::String storeDirectory_;
    std::size_t maxImportBytes_;
    std::int64_t maxDecodedSamples_;
};
} // namespace gc::core::project

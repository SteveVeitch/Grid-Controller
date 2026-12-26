// Story 43 (Epic 3): zip archive reading and writing over miniz (MIT,
// third_party/miniz). The reader is the .xpa kit-pack path: entries in
// central-directory order, bounded extraction against a byte budget, and a
// status that never reports a damaged entry as readable. The writer exists for
// the pack smoke and the tests (stored or deflated entries, fixed timestamp).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "base/String.h"

namespace gc
{
struct ZipEntry
{
    gc::String filename;
    std::int64_t uncompressedSize = 0;
    std::int64_t compressedSize = 0;
    std::uint32_t crc32 = 0;
    std::uint32_t externalFileAttributes = 0;
    std::uint16_t compressionMethod = 0;
    bool isSymbolicLink = false;
    bool isDirectory = false;
    std::int64_t fileTimeMs = 0;
};

class ZipReader
{
public:
    enum class ReadStatus
    {
        ok,
        notFound,
        openFailed,
        corrupt,
        tooLarge
    };

    // Borrows the archive bytes for the lifetime of the reader (miniz reads
    // from memory; the buffer must outlive the reader).
    ZipReader (const void* data, std::size_t size);
    ~ZipReader();
    ZipReader (const ZipReader&) = delete;
    ZipReader& operator= (const ZipReader&) = delete;

    int getNumEntries() const noexcept { return static_cast<int> (entries_.size()); }
    const ZipEntry* getEntry (int index) const noexcept;
    const ZipEntry* getEntry (const gc::String& filename) const noexcept;

    // Extracts entry index into outBytes. Refuses (tooLarge) rather than
    // reading more than maxBytes decompressed bytes; an entry that cannot be
    // opened or fails its size/CRC check is never reported as ok.
    ReadStatus readEntry (int index, std::vector<char>& outBytes, std::size_t maxBytes);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::vector<ZipEntry> entries_;
};

class ZipWriter
{
public:
    ZipWriter();
    ~ZipWriter();
    ZipWriter (const ZipWriter&) = delete;
    ZipWriter& operator= (const ZipWriter&) = delete;

    // compressionLevel 0 stores the entry; 1..10 deflates. The entry timestamp
    // is the fixed DOS-safe epoch (1980-01-01 00:00 local), so archives are
    // byte-stable across runs and time zones.
    bool addEntry (const gc::String& archiveName, const void* data, std::size_t size, int compressionLevel);

    bool finish (std::vector<char>& outArchive);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace gc

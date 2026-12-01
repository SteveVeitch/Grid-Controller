#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <vector>

#include "PortStatus.h"

namespace gc::core::io
{
// Opaque logical file token minted by the adapter; the core never derives a
// platform path from it.
using FileHandle = std::uint64_t;

inline constexpr FileHandle kInvalidFileHandle = 0;

enum class FileAccessMode
{
    read,
    write,
    readWrite
};

// Kind of a named directory entry (story 3: entry-type query).
enum class EntryType
{
    none,       // no such entry
    file,
    directory
};

// AD-11: the core operates on logical files only through this port (open/read/
// write/enumerate; streaming arrives with the audio-track stories). Windows
// supplies PlainFsAdapter, Android supplies SAF plus app-scoped directories.
// No core module calls a platform path API.
//
// Methods never throw across the core boundary: every failure comes back as a
// PortStatus whose reason names what went wrong (including the logical path).
class IFileAccessPort
{
public:
    virtual ~IFileAccessPort() = default;

    // Opens a logical file. `write` creates or truncates; `read` requires an
    // existing file.
    [[nodiscard]] virtual PortStatus open (const juce::String& logicalPath, FileAccessMode mode, FileHandle& outHandle) = 0;

    // Reads up to maxBytes; ok with outBytesRead == 0 at end of file.
    [[nodiscard]] virtual PortStatus read (FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead) = 0;

    [[nodiscard]] virtual PortStatus write (FileHandle handle, const void* sourceBytes, std::size_t numBytes) = 0;

    // Closes the handle. The handle becomes invalid for further calls.
    [[nodiscard]] virtual PortStatus close (FileHandle handle) = 0;

    // Lists the entry names (no paths) of a logical directory.
    [[nodiscard]] virtual PortStatus enumerate (const juce::String& logicalDirectory, std::vector<juce::String>& outEntryNames) = 0;

    //==============================================================================
    // Story 3 additions — atomicity primitives (AD-9) and the lock protocol
    // (AD-11). Purely additive: the story-1 surface above is unchanged.

    // Pushes buffered bytes to stable storage and reports the real status.
    // A failed flush that is never surfaced silently loses bytes (the story-1
    // deferred-work ledger item) — close() reports it too, but a checked flush
    // before rename is what makes atomic saves atomic.
    [[nodiscard]] virtual PortStatus flush (FileHandle handle) = 0;

    // Whether any entry (file or directory) exists at the logical path.
    [[nodiscard]] virtual PortStatus exists (const juce::String& logicalPath, bool& outExists) = 0;

    // What kind of entry sits at the logical path (EntryType::none when absent).
    [[nodiscard]] virtual PortStatus entryType (const juce::String& logicalPath, EntryType& outType) = 0;

    // Renames `fromLogicalPath` over `toLogicalPath`, atomically replacing the
    // target when it exists (AD-9 atomic replace). Both paths must be on the
    // same logical volume; a failure leaves the original target intact.
    [[nodiscard]] virtual PortStatus rename (const juce::String& fromLogicalPath, const juce::String& toLogicalPath) = 0;

    // Removes a logical file. Refuses (visibly) when it does not exist.
    [[nodiscard]] virtual PortStatus remove (const juce::String& logicalPath) = 0;

    // AD-11 lock protocol: creates the logical file exclusively, or takes over
    // a stale lock whose previous holder's process died. Refused with a visible
    // reason when another live instance holds it. The handle must stay open for
    // as long as the lock is held; releasing the lock closes the handle (and the
    // holder removes the file through remove() before/after closing).
    [[nodiscard]] virtual PortStatus openExclusiveCreate (const juce::String& logicalPath, FileHandle& outHandle) = 0;

    //==============================================================================
    // Story 15 (CAP-11): arbitrary-offset reads (AD-6 — regions stream from
    // disk). The ABSOLUTE-OFFSET form: repositions a reading handle's stream
    // cursor to `offsetBytes` from the file's start, so an engine-thread
    // streamer can open + seek to a region's source offset and then read
    // sequentially. A write-mode handle refuses visibly (streaming reads are
    // read-side). After a successful seek, read() continues from the new
    // cursor; the port-status contract names the handle and the offset on
    // failure.
    //==============================================================================
    [[nodiscard]] virtual PortStatus seek (FileHandle handle, std::int64_t offsetBytes) = 0;
};
} // namespace gc::core::io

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
};
} // namespace gc::core::io

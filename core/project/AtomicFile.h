#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <string>

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "base/String.h"
#include "base/Math.h"

namespace gc::core::project
{
// AD-9: save and autosave are atomic — the bytes are written to a temp file
// beside the target, flushed with a checked status, then renamed over the target
// in one atomic replace. A failure anywhere leaves the original file intact and
// removes the partial temp; every refusal names the logical path and operation.
//
// The temp lives next to the target so the rename stays on one logical volume.
inline const char* kAtomicTempSuffix = ".tmp";

// Epic-1 retro A5 (F4): the two-phase half of the atomic write — write + flush +
// close <logicalPath>.tmp and LEAVE it staged (commitStagedWrite renames it over
// the target later). The reset uses this to remove the superseded autosave
// BEFORE committing the fresh project, so a failed removal is a refusal that
// changes nothing on disk.
[[nodiscard]] inline io::PortStatus stageAtomicWrite (io::IFileAccessPort& fs,
                                                      const gc::String& logicalPath,
                                                      const void* bytes,
                                                      std::size_t numBytes)
{
    if (logicalPath.endsWith (kAtomicTempSuffix))
        return io::PortStatus::failure ("atomic save to '" + logicalPath + "' refused: the path already ends in the temp suffix '"
                                            + kAtomicTempSuffix + "' (writing would destroy that sibling file)");

    const gc::String tempPath = logicalPath + kAtomicTempSuffix;

    io::FileHandle handle = io::kInvalidFileHandle;
    if (auto s = fs.open (tempPath, io::FileAccessMode::write, handle); ! s.ok)
        return io::PortStatus::failure ("atomic save to '" + logicalPath + "': could not open the temp file: " + s.reason);

    if (auto s = fs.write (handle, bytes, numBytes); ! s.ok)
    {
        gc::ignoreUnused (fs.close (handle));
        gc::ignoreUnused (fs.remove (tempPath)); // best effort: never leave a partial temp behind
        return io::PortStatus::failure ("atomic save to '" + logicalPath + "': temp write failed: " + s.reason);
    }

    if (auto s = fs.flush (handle); ! s.ok)
    {
        gc::ignoreUnused (fs.close (handle));
        gc::ignoreUnused (fs.remove (tempPath));
        return io::PortStatus::failure ("atomic save to '" + logicalPath + "': temp flush failed: " + s.reason);
    }

    if (auto s = fs.close (handle); ! s.ok)
    {
        gc::ignoreUnused (fs.remove (tempPath));
        return io::PortStatus::failure ("atomic save to '" + logicalPath + "': temp close failed: " + s.reason);
    }

    return io::PortStatus::success();
}

// Renames the staged temp over the target; on failure removes the temp and
// reports it (the original target is intact).
[[nodiscard]] inline io::PortStatus commitStagedWrite (io::IFileAccessPort& fs, const gc::String& logicalPath)
{
    const gc::String tempPath = logicalPath + kAtomicTempSuffix;
    if (auto s = fs.rename (tempPath, logicalPath); ! s.ok)
    {
        gc::ignoreUnused (fs.remove (tempPath)); // best effort: never leave a partial temp behind
        return io::PortStatus::failure ("atomic save to '" + logicalPath + "': rename failed, the original file is intact: " + s.reason);
    }
    return io::PortStatus::success();
}

[[nodiscard]] inline io::PortStatus writeAtomically (io::IFileAccessPort& fs,
                                                     const gc::String& logicalPath,
                                                     const void* bytes,
                                                     std::size_t numBytes)
{
    if (auto s = stageAtomicWrite (fs, logicalPath, bytes, numBytes); ! s.ok)
        return s;
    return commitStagedWrite (fs, logicalPath);
}

// Process death mid-save can leave a partial temp behind; a relaunched process
// ignores it and removes it (the stale-temp cleanup is logged by the caller).
// outRemoved says whether a stale temp was found and removed.
[[nodiscard]] inline io::PortStatus removeStaleTemp (io::IFileAccessPort& fs,
                                                     const gc::String& logicalPath,
                                                     bool& outRemoved)
{
    outRemoved = false;
    const gc::String tempPath = logicalPath + kAtomicTempSuffix;

    bool exists = false;
    if (auto s = fs.exists (tempPath, exists); ! s.ok)
        return io::PortStatus::failure ("stale-temp check for '" + logicalPath + "': " + s.reason);
    if (! exists)
        return io::PortStatus::success();

    if (auto s = fs.remove (tempPath); ! s.ok)
        return io::PortStatus::failure ("stale-temp cleanup for '" + tempPath + "': " + s.reason);

    outRemoved = true;
    return io::PortStatus::success();
}

// Reads a UTF-8 text file through the port (the one shared reader for the
// container and the library index). Refuses when the bytes are not valid UTF-8
// (never a silent U+FFFD substitution) or when the file exceeds maxBytes — the
// load guard, defaulting to the core container budget.
[[nodiscard]] inline io::PortStatus readAllUtf8 (io::IFileAccessPort& fs,
                                                 const gc::String& logicalPath,
                                                 gc::String& outText,
                                                 std::size_t maxBytes = gc::core::kMaxContainerBytes)
{
    io::FileHandle handle = io::kInvalidFileHandle;
    if (auto s = fs.open (logicalPath, io::FileAccessMode::read, handle); ! s.ok)
        return io::PortStatus::failure ("could not open: " + s.reason);

    std::string bytes;
    char chunk[4096];
    for (;;)
    {
        std::size_t got = 0;
        if (auto s = fs.read (handle, chunk, sizeof (chunk), got); ! s.ok)
        {
            gc::ignoreUnused (fs.close (handle)); // best effort; the read refusal carries the reason
            return io::PortStatus::failure ("read failed: " + s.reason);
        }
        if (got == 0)
            break;
        bytes.append (chunk, got);
        if (bytes.size() > maxBytes)
        {
            gc::ignoreUnused (fs.close (handle));
            return io::PortStatus::failure ("'" + logicalPath + "' exceeds the " + gc::String ((std::int64_t) maxBytes) + "-byte load guard");
        }
    }

    if (auto s = fs.close (handle); ! s.ok)
        return io::PortStatus::failure ("close failed: " + s.reason);

    if (! juce::CharPointer_UTF8::isValidString (bytes.data(), (int) bytes.size()))
        return io::PortStatus::failure ("'" + logicalPath + "' is not valid UTF-8 (never silently substituted)");

    outText = gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
    return io::PortStatus::success();
}

// Convenience overload: UTF-8 JSON text (the container and index codec output).
[[nodiscard]] inline io::PortStatus writeAtomically (io::IFileAccessPort& fs,
                                                     const gc::String& logicalPath,
                                                     const gc::String& utf8Text)
{
    const std::string bytes (utf8Text.toRawUTF8());
    return writeAtomically (fs, logicalPath, bytes.data(), bytes.size());
}
} // namespace gc::core::project

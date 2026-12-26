#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "base/String.h"

namespace gc::shell::windows
{
// AD-11 Windows adapter: logical paths are plain filesystem paths. File I/O never
// runs on the RT thread (AD-3); methods never throw across the port — failures
// come back as PortStatus with a visible reason. Not internally synchronised: the
// core routes all storage work through the non-RT side (the file port gains its
// concurrency contract with the engine story, not story 1).
//
// Story 48 (Epic 3 P4, D48-d): the toolkit File streams are gone; this adapter
// is std::filesystem for the path checks and raw Win32 handles for the bytes.
// The port contract (exclusive-create lock, rename atomicity, flush status,
// remove) is unchanged.
class PlainFsAdapter final : public gc::core::io::IFileAccessPort
{
public:
    PlainFsAdapter() = default;
    ~PlainFsAdapter() override;

    [[nodiscard]] gc::core::io::PortStatus open (const gc::String& logicalPath, gc::core::io::FileAccessMode mode, gc::core::io::FileHandle& outHandle) override;
    [[nodiscard]] gc::core::io::PortStatus read (gc::core::io::FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead) override;
    [[nodiscard]] gc::core::io::PortStatus write (gc::core::io::FileHandle handle, const void* sourceBytes, std::size_t numBytes) override;
    [[nodiscard]] gc::core::io::PortStatus close (gc::core::io::FileHandle handle) override;
    [[nodiscard]] gc::core::io::PortStatus enumerate (const gc::String& logicalDirectory, std::vector<gc::String>& outEntryNames) override;

    // Story 3 additions (atomicity + lock protocol) — see IFileAccessPort.h.
    [[nodiscard]] gc::core::io::PortStatus flush (gc::core::io::FileHandle handle) override;
    [[nodiscard]] gc::core::io::PortStatus exists (const gc::String& logicalPath, bool& outExists) override;
    [[nodiscard]] gc::core::io::PortStatus entryType (const gc::String& logicalPath, gc::core::io::EntryType& outType) override;
    [[nodiscard]] gc::core::io::PortStatus rename (const gc::String& fromLogicalPath, const gc::String& toLogicalPath) override;
    [[nodiscard]] gc::core::io::PortStatus remove (const gc::String& logicalPath) override;
    [[nodiscard]] gc::core::io::PortStatus openExclusiveCreate (const gc::String& logicalPath, gc::core::io::FileHandle& outHandle) override;

    // Story 15 (CAP-11): arbitrary-offset reads (AD-6 — the streamer's open +
    // seek + sequential reads). Read handles only.
    [[nodiscard]] gc::core::io::PortStatus seek (gc::core::io::FileHandle handle, std::int64_t offsetBytes) override;

private:
    struct OpenFile
    {
        void* osHandle = nullptr;       // Win32 HANDLE (INVALID_HANDLE_VALUE is never stored)
        bool readable = false;
        bool writable = false;
        bool exclusiveLock = false;     // openExclusiveCreate: the AD-11 lock handle (no data I/O)
        std::int64_t position = 0;
    };

    std::map<gc::core::io::FileHandle, OpenFile> files_;
    gc::core::io::FileHandle nextHandle_ = 1;
};
} // namespace gc::shell::windows

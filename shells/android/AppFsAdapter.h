#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <vector>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "base/String.h"

namespace gc::shell::android
{
// Story 3: the app-scoped FS adapter — the Android consume smoke's implementation
// of the core's file-access port over plain app-scoped paths (AD-11; SAF stays
// story 4). Logical paths are absolute app-scoped filesystem paths obtained from
// AndroidPlatformServices::appDataDirectory(); the core never derives a platform
// path from a handle.
//
// Same contract as the Windows PlainFsAdapter: methods never throw across the
// port — failures come back as PortStatus with a visible reason naming the path
// and operation — and it is not internally synchronised (the core routes storage
// work through the non-RT side, AD-3).
//
// Story 49: ported off the toolkit's file classes onto std::filesystem and raw
// POSIX descriptors (same unlock as the Windows PlainFsAdapter in story 48).
class AppFsAdapter final : public gc::core::io::IFileAccessPort
{
public:
    AppFsAdapter() = default;
    ~AppFsAdapter() override;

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
        int readFd = -1;
        int writeFd = -1;
        int lockFd = -1;   // flock-held descriptor for openExclusiveCreate handles
        std::int64_t readPos = 0;
    };

    std::map<gc::core::io::FileHandle, OpenFile> files_;
    gc::core::io::FileHandle nextHandle_ = 1;
};
} // namespace gc::shell::android

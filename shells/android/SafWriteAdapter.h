#pragma once

#include <map>
#include <memory>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "SafBridge.h"
#include "SafUri.h"
#include "base/String.h"

namespace gc::shell::android
{
//==============================================================================
// Story 16 (CAP-13/AD-16): the export's WRITE-side SAF adapter. The shell
// creates the platform documents up front — ACTION_CREATE_DOCUMENT for the mix
// (one document) and DocumentsContract.createDocument inside the picked tree for
// stems (one document per track) — and binds each LOGICAL output path to its
// document. The exporter then writes through this adapter exactly as it writes
// through PlainFsAdapter or AppFsAdapter, so AD-11 holds: no raw platform path
// ever enters the core, and every failure is a visible PortStatus naming the
// path and the operation.
//
// Story 49: the bound handle is a SafUri opened through SafBridge.
//
// Read-only operations and every path operation other than the bound writes
// refuse visibly (this is the deliverable side; it never reads back).
//==============================================================================
class SafWriteAdapter final : public gc::core::io::IFileAccessPort
{
public:
    SafWriteAdapter() = default;
    ~SafWriteAdapter() override;

    // Binds one logical output path to a writable SAF document. Refused
    // (visibly, naming the path) for a non-document or non-writable handle.
    [[nodiscard]] gc::core::io::PortStatus bind (const gc::String& logicalPath, const SafUri& document);

    [[nodiscard]] gc::core::io::PortStatus open (const gc::String& logicalPath, gc::core::io::FileAccessMode mode, gc::core::io::FileHandle& outHandle) override;
    [[nodiscard]] gc::core::io::PortStatus read (gc::core::io::FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead) override;
    [[nodiscard]] gc::core::io::PortStatus write (gc::core::io::FileHandle handle, const void* sourceBytes, std::size_t numBytes) override;
    [[nodiscard]] gc::core::io::PortStatus close (gc::core::io::FileHandle handle) override;
    [[nodiscard]] gc::core::io::PortStatus enumerate (const gc::String& logicalDirectory, std::vector<gc::String>& outEntryNames) override;

    [[nodiscard]] gc::core::io::PortStatus flush (gc::core::io::FileHandle handle) override;
    [[nodiscard]] gc::core::io::PortStatus exists (const gc::String& logicalPath, bool& outExists) override;
    [[nodiscard]] gc::core::io::PortStatus entryType (const gc::String& logicalPath, gc::core::io::EntryType& outType) override;
    [[nodiscard]] gc::core::io::PortStatus rename (const gc::String& fromLogicalPath, const gc::String& toLogicalPath) override;
    [[nodiscard]] gc::core::io::PortStatus remove (const gc::String& logicalPath) override;
    [[nodiscard]] gc::core::io::PortStatus openExclusiveCreate (const gc::String& logicalPath, gc::core::io::FileHandle& outHandle) override;
    [[nodiscard]] gc::core::io::PortStatus seek (gc::core::io::FileHandle handle, std::int64_t offsetBytes) override;

private:
    struct Session
    {
        gc::String path;
        std::unique_ptr<SafOutputStream> stream;
    };

    std::map<gc::String, SafUri> documents_;
    std::map<gc::core::io::FileHandle, Session> streams_;
    gc::core::io::FileHandle nextHandle_ = 1;
};
} // namespace gc::shell::android

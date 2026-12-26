#pragma once

#include <juce_core/juce_core.h>

#include <map>
#include <memory>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "base/String.h"

namespace gc::shell::android
{
// Story 4: a read-only IFileAccessPort view over ONE picked SAF document
// (juce::AndroidDocument). The real picker (and its persisted permissions) lands
// with the first Android UI-shell story; AndroidDocument::fromFile documents —
// which need no SAF permissions — exercise the identical contract in the
// consume smoke, so the core importer already runs behind this adapter.
//
// AD-11: the import source opens read-only and is never altered — every write
// path refuses visibly, naming the document and the operation. Logical paths are
// informational here (the adapter is bound to one document at construction);
// they appear in refusal reasons and are otherwise unused. Not internally
// synchronised (the core routes storage work through the non-RT side, AD-3).
class SafReadAdapter final : public gc::core::io::IFileAccessPort
{
public:
    explicit SafReadAdapter (juce::AndroidDocument documentIn);
    ~SafReadAdapter() override;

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

    // Story 15 (CAP-11): the store adapters must seek; the SAF READ adapter is
    // import-only — its seek is a visible refusal (a source document is never
    // seeked; the streams come from the app-scoped store adapter).
    [[nodiscard]] gc::core::io::PortStatus seek (gc::core::io::FileHandle handle, std::int64_t offsetBytes) override;

private:
    juce::AndroidDocument document_;
    std::map<gc::core::io::FileHandle, std::unique_ptr<juce::InputStream>> streams_;
    gc::core::io::FileHandle nextHandle_ = 1;
};
} // namespace gc::shell::android

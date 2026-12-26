#pragma once

#include <juce_core/juce_core.h>

#include <map>
#include <memory>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "base/String.h"

namespace gc::shell::android
{
// Story 16a (D1): a read-only IFileAccessPort view over ONE picked SAF TREE
// (AndroidDocument::fromTree) — the pack-folder pick's adapter. The logical
// paths are the CHILD NAMES relative to the tree root ("/<name>" and one
// nesting level as the enumeration returns them); the pack importer's
// enumerate/entryType/open walk them through AndroidDocumentIterator (the
// riskiest new glue — if the Fold7's provider proves unreliable, the story's
// fallback is the .xpa single-document pick through SafReadAdapter, stated
// visibly in the pane).
//
// AD-11: SAF sources stay read-only — every write path refuses visibly,
// naming the document and the operation. Not internally synchronised (the
// core routes storage work through the non-RT side, AD-3).
class SafTreeAdapter final : public gc::core::io::IFileAccessPort
{
public:
    explicit SafTreeAdapter (juce::AndroidDocument treeDocumentIn);
    ~SafTreeAdapter() override;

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

    // The store adapters must seek; the SAF TREE adapter is import-only —
    // its seek is a visible refusal (the same posture as SafReadAdapter).
    [[nodiscard]] gc::core::io::PortStatus seek (gc::core::io::FileHandle handle, std::int64_t offsetBytes) override;

private:
    // Resolves a logical path ("/<name>" or "/<dir>/<name>") to its document
    // (a null document when absent).
    [[nodiscard]] juce::AndroidDocument resolve (const gc::String& logicalPath) const;

    juce::AndroidDocument tree_;
    std::map<gc::core::io::FileHandle, std::unique_ptr<juce::InputStream>> streams_;
    gc::core::io::FileHandle nextHandle_ = 1;
};
} // namespace gc::shell::android

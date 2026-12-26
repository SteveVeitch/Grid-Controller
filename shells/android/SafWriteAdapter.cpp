#include "SafWriteAdapter.h"

#include <limits>
#include "base/String.h"
#include "base/Math.h"

namespace gc::shell::android
{
using gc::core::io::EntryType;
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

SafWriteAdapter::~SafWriteAdapter()
{
    streams_.clear(); // stream destructors close their descriptors
}

PortStatus SafWriteAdapter::bind (const gc::String& logicalPath, const juce::URL& documentUrl)
{
    auto document = juce::AndroidDocument::fromDocument (documentUrl);
    if (! document.hasValue() || ! document.getInfo().isFile() || ! document.getInfo().canWrite())
        return PortStatus::failure ("SAF export adapter: '" + logicalPath
                                    + "' could not be bound to a writable destination document");
    documents_[logicalPath] = std::move (document);
    return PortStatus::success();
}

PortStatus SafWriteAdapter::open (const gc::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    if (mode == FileAccessMode::read)
        return PortStatus::failure ("SAF export adapter: read-open of '" + logicalPath
                                    + "' refused — this adapter is the export's write side");

    const auto document = documents_.find (logicalPath);
    if (document == documents_.end())
        return PortStatus::failure ("SAF export adapter: '" + logicalPath
                                    + "' is not bound to a destination document");

    auto stream = document->second.createOutputStream();
    if (stream == nullptr)
        return PortStatus::failure ("SAF export adapter: could not open a write stream for '" + logicalPath + "'");

    const auto handle = nextHandle_++;
    streams_.emplace (handle, Session { logicalPath, std::move (stream) });
    outHandle = handle;
    return PortStatus::success();
}

PortStatus SafWriteAdapter::read (FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead)
{
    gc::ignoreUnused (handle);
    gc::ignoreUnused (destinationBytes);
    gc::ignoreUnused (maxBytes);
    outBytesRead = 0;
    return PortStatus::failure ("SAF export adapter: read refused — this adapter is the export's write side");
}

PortStatus SafWriteAdapter::write (FileHandle handle, const void* sourceBytes, std::size_t numBytes)
{
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF export adapter: write failed: unknown or closed file handle");
    if (numBytes > (std::size_t) std::numeric_limits<int>::max())
        return PortStatus::failure ("SAF export adapter: write of " + gc::String ((std::int64_t) numBytes)
                                    + " bytes exceeds the stream write limit");
    if (! it->second.stream->write (sourceBytes, numBytes))
        return PortStatus::failure ("SAF export adapter: the write to '" + it->second.path + "' failed");
    return PortStatus::success();
}

PortStatus SafWriteAdapter::close (FileHandle handle)
{
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF export adapter: close failed: unknown or already-closed file handle");
    it->second.stream->flush();
    streams_.erase (it);
    return PortStatus::success();
}

PortStatus SafWriteAdapter::enumerate (const gc::String& logicalDirectory, std::vector<gc::String>& outEntryNames)
{
    gc::ignoreUnused (outEntryNames);
    return PortStatus::failure ("SAF export adapter: enumerate refused for '" + logicalDirectory
                                + "' (single-document write view)");
}

PortStatus SafWriteAdapter::flush (FileHandle handle)
{
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF export adapter: flush failed: unknown or closed file handle");
    it->second.stream->flush();
    return PortStatus::success();
}

PortStatus SafWriteAdapter::exists (const gc::String& logicalPath, bool& outExists)
{
    outExists = documents_.find (logicalPath) != documents_.end();
    return PortStatus::success();
}

PortStatus SafWriteAdapter::entryType (const gc::String& logicalPath, EntryType& outType)
{
    outType = documents_.find (logicalPath) != documents_.end() ? EntryType::file : EntryType::none;
    return PortStatus::success();
}

PortStatus SafWriteAdapter::rename (const gc::String& fromLogicalPath, const gc::String& toLogicalPath)
{
    gc::ignoreUnused (toLogicalPath);
    return PortStatus::failure ("SAF export adapter: rename of '" + fromLogicalPath
                                + "' refused — the destination is the document the user chose");
}

PortStatus SafWriteAdapter::remove (const gc::String& logicalPath)
{
    const auto it = documents_.find (logicalPath);
    if (it == documents_.end())
        return PortStatus::failure ("SAF export adapter: remove refused: '" + logicalPath + "' is not bound");
    const bool removed = it->second.deleteDocument();
    documents_.erase (it);
    return removed ? PortStatus::success()
                   : PortStatus::failure ("SAF export adapter: the platform refused to remove '" + logicalPath + "'");
}

PortStatus SafWriteAdapter::openExclusiveCreate (const gc::String& logicalPath, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    return PortStatus::failure ("SAF export adapter: exclusive-create for '" + logicalPath
                                + "' refused — the export's destinations are the documents the user chose");
}

PortStatus SafWriteAdapter::seek (FileHandle handle, std::int64_t offsetBytes)
{
    gc::ignoreUnused (handle);
    gc::ignoreUnused (offsetBytes);
    return PortStatus::failure ("SAF export adapter: seek refused — the export writes sequentially");
}
} // namespace gc::shell::android

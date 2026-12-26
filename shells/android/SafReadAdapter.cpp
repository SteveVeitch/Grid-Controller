#include "SafReadAdapter.h"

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

SafReadAdapter::SafReadAdapter (juce::AndroidDocument documentIn)
    : document_ (std::move (documentIn)) {}

SafReadAdapter::~SafReadAdapter()
{
    streams_.clear(); // stream destructors close their descriptors
}

PortStatus SafReadAdapter::open (const gc::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    if (mode != FileAccessMode::read)
        return PortStatus::failure ("SAF read adapter: '" + logicalPath + "' write-open refused — the import source is read-only and never altered (AD-11)");

    const auto info = document_.getInfo();
    if (! info.canRead() || ! info.isFile())
        return PortStatus::failure ("SAF read adapter: '" + logicalPath + "' cannot be opened for reading (missing or no read permission)");

    auto stream = document_.createInputStream();
    if (stream == nullptr)
        return PortStatus::failure ("SAF read adapter: could not open a read stream for '" + logicalPath + "'");

    const auto handle = nextHandle_++;
    streams_.emplace (handle, std::move (stream));
    outHandle = handle;
    return PortStatus::success();
}

PortStatus SafReadAdapter::read (FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead)
{
    outBytesRead = 0;
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF read adapter: read failed: unknown or closed file handle");
    if (maxBytes > (std::size_t) std::numeric_limits<int>::max())
        return PortStatus::failure ("SAF read adapter: read of " + gc::String ((std::int64_t) maxBytes) + " bytes exceeds the stream read limit");
    if (maxBytes == 0)
        return PortStatus::success();

    const int got = it->second->read (destinationBytes, (int) maxBytes);
    if (got < 0)
    {
        // JUCE's AndroidDocument stream reports -1 at EOF on this platform;
        // the port contract is 0 bytes read at the end of the document, so an
        // exhausted stream is a clean reads-0, never a stream error (a real
        // error leaves the stream unexhausted).
        if (it->second->isExhausted())
        {
            outBytesRead = 0;
            return PortStatus::success();
        }
        return PortStatus::failure ("SAF read adapter: stream error after " + gc::String ((std::int64_t) it->second->getPosition()) + " bytes");
    }
    outBytesRead = (std::size_t) got;
    return PortStatus::success();
}

PortStatus SafReadAdapter::write (FileHandle handle, const void* sourceBytes, std::size_t numBytes)
{
    gc::ignoreUnused (handle);
    gc::ignoreUnused (sourceBytes);
    gc::ignoreUnused (numBytes);
    return PortStatus::failure ("SAF read adapter: write refused — the import source is read-only and never altered (AD-11)");
}

PortStatus SafReadAdapter::close (FileHandle handle)
{
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF read adapter: close failed: unknown or already-closed file handle");
    streams_.erase (it);
    return PortStatus::success();
}

PortStatus SafReadAdapter::enumerate (const gc::String& logicalDirectory, std::vector<gc::String>& outEntryNames)
{
    gc::ignoreUnused (outEntryNames);
    // The adapter is bound to one document; a directory listing (for a library
    // browser) arrives with the UI-shell story that owns the tree picker.
    return PortStatus::failure ("SAF read adapter: enumerate refused for '" + logicalDirectory + "' (single-document view; tree support arrives with the picker story)");
}

PortStatus SafReadAdapter::flush (FileHandle handle)
{
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF read adapter: flush failed: unknown or closed file handle");
    return PortStatus::success(); // read streams have nothing to flush
}

PortStatus SafReadAdapter::exists (const gc::String& logicalPath, bool& outExists)
{
    outExists = document_.hasValue() && document_.getInfo().exists();
    gc::ignoreUnused (logicalPath);
    return PortStatus::success();
}

PortStatus SafReadAdapter::entryType (const gc::String& logicalPath, EntryType& outType)
{
    outType = EntryType::none;
    if (! document_.hasValue())
        return PortStatus::success();
    const auto info = document_.getInfo();
    if (! info.exists())
        return PortStatus::success();
    outType = info.isDirectory() ? EntryType::directory : EntryType::file;
    gc::ignoreUnused (logicalPath);
    return PortStatus::success();
}

PortStatus SafReadAdapter::rename (const gc::String& fromLogicalPath, const gc::String& toLogicalPath)
{
    gc::ignoreUnused (toLogicalPath);
    return PortStatus::failure ("SAF read adapter: rename of '" + fromLogicalPath + "' refused — the import source is read-only and never altered (AD-11)");
}

PortStatus SafReadAdapter::remove (const gc::String& logicalPath)
{
    return PortStatus::failure ("SAF read adapter: remove of '" + logicalPath + "' refused — the import source is read-only and never altered (AD-11)");
}

PortStatus SafReadAdapter::openExclusiveCreate (const gc::String& logicalPath, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    return PortStatus::failure ("SAF read adapter: exclusive-create for '" + logicalPath + "' refused - the adapter is read-only (the app-scoped lock protocol lives in AppFsAdapter)");
}

PortStatus SafReadAdapter::seek (FileHandle handle, std::int64_t offsetBytes)
{
    gc::ignoreUnused (handle);
    gc::ignoreUnused (offsetBytes);
    return PortStatus::failure ("SAF read adapter: seek refused — the adapter is import-only (the streaming reads live in AppFsAdapter, story 15)");
}
} // namespace gc::shell::android

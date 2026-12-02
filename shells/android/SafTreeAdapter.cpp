#include "SafTreeAdapter.h"

#include <limits>

namespace gc::shell::android
{
using gc::core::io::EntryType;
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

namespace
{
// A logical path is "/<name>" or "/<dir>/<name>" (the names the enumeration
// returns, one nesting level). Returns a null document when absent.
juce::AndroidDocument resolveChild (const juce::AndroidDocument& tree, const juce::String& logicalPath)
{
    if (! tree.hasValue() || ! logicalPath.startsWith ("/"))
        return juce::AndroidDocument();
    const juce::String relative = logicalPath.substring (1);
    if (relative.isEmpty() || relative.startsWith ("/"))
        return juce::AndroidDocument();
    for (const auto& child : juce::AndroidDocumentIterator::makeNonRecursive (tree))
        if (! child.hasValue())
            continue;
        else if (child.getInfo().getName() == relative)
            return child;
    // One nesting level: "<dir>/<name>".
    const int slash = relative.indexOfChar ('/');
    if (slash > 0)
    {
        const juce::String dirName = relative.substring (0, slash);
        const juce::String fileName = relative.substring (slash + 1);
        if (fileName.isNotEmpty() && ! fileName.containsChar ('/'))
            for (const auto& child : juce::AndroidDocumentIterator::makeNonRecursive (tree))
            {
                if (! child.hasValue() || ! child.getInfo().isDirectory())
                    continue;
                if (child.getInfo().getName() != dirName)
                    continue;
                for (const auto& grandChild : juce::AndroidDocumentIterator::makeNonRecursive (child))
                    if (grandChild.hasValue() && grandChild.getInfo().getName() == fileName)
                        return grandChild;
            }
    }
    return juce::AndroidDocument();
}
} // namespace

SafTreeAdapter::SafTreeAdapter (juce::AndroidDocument treeDocumentIn)
    : tree_ (std::move (treeDocumentIn)) {}

SafTreeAdapter::~SafTreeAdapter()
{
    streams_.clear(); // stream destructors close their descriptors
}

PortStatus SafTreeAdapter::open (const juce::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    if (mode != FileAccessMode::read)
        return PortStatus::failure ("SAF tree adapter: '" + logicalPath + "' write-open refused — the import source is read-only and never altered (AD-11)");

    const auto doc = resolveChild (tree_, logicalPath);
    if (! doc.hasValue())
        return PortStatus::failure ("SAF tree adapter: '" + logicalPath + "' does not name a tree child");
    const auto info = doc.getInfo();
    if (! info.canRead() || ! info.isFile())
        return PortStatus::failure ("SAF tree adapter: '" + logicalPath + "' cannot be opened for reading (missing or no read permission)");

    auto stream = doc.createInputStream();
    if (stream == nullptr)
        return PortStatus::failure ("SAF tree adapter: could not open a read stream for '" + logicalPath + "'");

    const auto handle = nextHandle_++;
    streams_.emplace (handle, std::move (stream));
    outHandle = handle;
    return PortStatus::success();
}

PortStatus SafTreeAdapter::read (FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead)
{
    outBytesRead = 0;
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF tree adapter: read failed: unknown or closed file handle");
    if (maxBytes > (std::size_t) std::numeric_limits<int>::max())
        return PortStatus::failure ("SAF tree adapter: read of " + juce::String ((juce::int64) maxBytes) + " bytes exceeds the stream read limit");
    if (maxBytes == 0)
        return PortStatus::success();

    const int got = it->second->read (destinationBytes, (int) maxBytes);
    if (got < 0)
        return PortStatus::failure ("SAF tree adapter: stream error after " + juce::String ((juce::int64) it->second->getPosition()) + " bytes");
    outBytesRead = (std::size_t) got;
    return PortStatus::success();
}

PortStatus SafTreeAdapter::write (FileHandle handle, const void* sourceBytes, std::size_t numBytes)
{
    juce::ignoreUnused (handle);
    juce::ignoreUnused (sourceBytes);
    juce::ignoreUnused (numBytes);
    return PortStatus::failure ("SAF tree adapter: write refused — the import source is read-only and never altered (AD-11)");
}

PortStatus SafTreeAdapter::close (FileHandle handle)
{
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF tree adapter: close failed: unknown or already-closed file handle");
    streams_.erase (it);
    return PortStatus::success();
}

PortStatus SafTreeAdapter::enumerate (const juce::String& logicalDirectory, std::vector<juce::String>& outEntryNames)
{
    outEntryNames.clear();
    if (! tree_.hasValue())
        return PortStatus::failure ("SAF tree adapter: enumerate failed: no tree document");
    // The pack layout is flat (the F9 packs carry everything in one folder),
    // so a one-level walk from the tree root covers it; the logical names are
    // the children (the open() path resolves one nesting level too).
    for (const auto& child : juce::AndroidDocumentIterator::makeNonRecursive (tree_))
        if (child.hasValue())
            outEntryNames.push_back (child.getInfo().getName());
    juce::ignoreUnused (logicalDirectory);
    return PortStatus::success();
}

PortStatus SafTreeAdapter::flush (FileHandle handle)
{
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF tree adapter: flush failed: unknown or closed file handle");
    return PortStatus::success(); // read streams have nothing to flush
}

PortStatus SafTreeAdapter::exists (const juce::String& logicalPath, bool& outExists)
{
    outExists = resolveChild (tree_, logicalPath).hasValue();
    return PortStatus::success();
}

PortStatus SafTreeAdapter::entryType (const juce::String& logicalPath, EntryType& outType)
{
    outType = EntryType::none;
    const auto doc = resolveChild (tree_, logicalPath);
    if (! doc.hasValue())
        return PortStatus::success();
    const auto info = doc.getInfo();
    if (! info.exists())
        return PortStatus::success();
    outType = info.isDirectory() ? EntryType::directory : EntryType::file;
    return PortStatus::success();
}

PortStatus SafTreeAdapter::rename (const juce::String& fromLogicalPath, const juce::String& toLogicalPath)
{
    juce::ignoreUnused (toLogicalPath);
    return PortStatus::failure ("SAF tree adapter: rename of '" + fromLogicalPath + "' refused — the import source is read-only and never altered (AD-11)");
}

PortStatus SafTreeAdapter::remove (const juce::String& logicalPath)
{
    return PortStatus::failure ("SAF tree adapter: remove of '" + logicalPath + "' refused — the import source is read-only and never altered (AD-11)");
}

PortStatus SafTreeAdapter::openExclusiveCreate (const juce::String& logicalPath, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    return PortStatus::failure ("SAF tree adapter: exclusive-create for '" + logicalPath + "' refused - the adapter is read-only (the app-scoped lock protocol lives in AppFsAdapter)");
}

PortStatus SafTreeAdapter::seek (FileHandle handle, std::int64_t offsetBytes)
{
    juce::ignoreUnused (handle);
    juce::ignoreUnused (offsetBytes);
    return PortStatus::failure ("SAF tree adapter: seek refused — the adapter is import-only (the streaming reads live in AppFsAdapter, story 15)");
}

juce::AndroidDocument SafTreeAdapter::resolve (const juce::String& logicalPath) const
{
    return resolveChild (tree_, logicalPath);
}
} // namespace gc::shell::android

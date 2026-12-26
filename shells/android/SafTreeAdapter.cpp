#include "SafTreeAdapter.h"

#include <limits>
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::shell::android
{
using gc::core::io::EntryType;
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

namespace
{
// A logical path is the tree ROOT ("/" or "") or a child ("/<name>",
// "/<dir>/<name>") — the names the enumeration returns. Returns a null
// document when absent. Absolute/joined paths (the pack flow's
// File::getChildFile form) resolve tolerantly by their trailing segments,
// because the pack layout is flat.
juce::AndroidDocument resolveChild (const juce::AndroidDocument& tree, const gc::String& logicalPath)
{
    if (! tree.hasValue())
        return juce::AndroidDocument();

    // The ROOT names the tree itself — the pack flow's analyze root.
    if (logicalPath.isEmpty() || logicalPath == "/")
        return tree;

    // Normalise separators and strip any absolute/drive prefix: the tree's
    // logical namespace starts at its root, so only the trailing segments
    // are meaningful.
    gc::String relative = logicalPath.replaceCharacter ('\\', '/');
    while (relative.startsWith ("/"))
        relative = relative.substring (1);
    if (relative.length() > 1 && relative[1] == ':')
        relative = relative.substring (2);
    while (relative.startsWith ("/"))
        relative = relative.substring (1);
    if (relative.isEmpty())
        return tree;

    // Exact child-name match first (the enumeration's own names).
    for (const auto& child : juce::AndroidDocumentIterator::makeNonRecursive (tree))
        if (child.hasValue() && fromToolkitText (child.getInfo().getName()) == relative)
            return child;

    // One nesting level: "<dir>/<name>" (exact).
    {
        const int slash = relative.indexOfChar ('/');
        if (slash > 0)
        {
            const gc::String dirName = relative.substring (0, slash);
            const gc::String fileName = relative.substring (slash + 1);
            if (fileName.isNotEmpty() && ! fileName.containsChar ('/'))
                for (const auto& child : juce::AndroidDocumentIterator::makeNonRecursive (tree))
                {
                    if (! child.hasValue() || ! child.getInfo().isDirectory())
                        continue;
                    if (fromToolkitText (child.getInfo().getName()) != dirName)
                        continue;
                    for (const auto& grandChild : juce::AndroidDocumentIterator::makeNonRecursive (child))
                        if (grandChild.hasValue() && fromToolkitText (grandChild.getInfo().getName()) == fileName)
                            return grandChild;
                }
        }
    }

    // Tolerant fallback (the flat pack layout): match the LAST segment, then
    // the last two segments, against the tree's children — an absolute path
    // whose leading components are not part of the tree still resolves.
    const int lastSlash = relative.lastIndexOfChar ('/');
    const gc::String lastSegment = lastSlash >= 0 ? relative.substring (lastSlash + 1) : relative;
    if (lastSegment.isNotEmpty())
        for (const auto& child : juce::AndroidDocumentIterator::makeNonRecursive (tree))
            if (child.hasValue() && fromToolkitText (child.getInfo().getName()) == lastSegment)
                return child;
    if (lastSlash > 0)
    {
        const int prevSlash = relative.substring (0, lastSlash).lastIndexOfChar ('/');
        const gc::String parentSegment = relative.substring (prevSlash + 1, lastSlash);
        if (parentSegment.isNotEmpty())
            for (const auto& child : juce::AndroidDocumentIterator::makeNonRecursive (tree))
            {
                if (! child.hasValue() || ! child.getInfo().isDirectory())
                    continue;
                if (fromToolkitText (child.getInfo().getName()) != parentSegment)
                    continue;
                for (const auto& grandChild : juce::AndroidDocumentIterator::makeNonRecursive (child))
                    if (grandChild.hasValue() && fromToolkitText (grandChild.getInfo().getName()) == lastSegment)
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

PortStatus SafTreeAdapter::open (const gc::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    if (mode != FileAccessMode::read)
        return PortStatus::failure ("SAF tree adapter: '" + logicalPath + "' write-open refused — the import source is read-only and never altered (AD-11)");
    if (logicalPath.isEmpty() || logicalPath == "/")
        return PortStatus::failure ("SAF tree adapter: '" + logicalPath + "' is the tree root (a directory), not a file");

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
        return PortStatus::failure ("SAF tree adapter: read of " + gc::String ((std::int64_t) maxBytes) + " bytes exceeds the stream read limit");
    if (maxBytes == 0)
        return PortStatus::success();

    const int got = it->second->read (destinationBytes, (int) maxBytes);
    if (got < 0)
        return PortStatus::failure ("SAF tree adapter: stream error after " + gc::String ((std::int64_t) it->second->getPosition()) + " bytes");
    outBytesRead = (std::size_t) got;
    return PortStatus::success();
}

PortStatus SafTreeAdapter::write (FileHandle handle, const void* sourceBytes, std::size_t numBytes)
{
    gc::ignoreUnused (handle);
    gc::ignoreUnused (sourceBytes);
    gc::ignoreUnused (numBytes);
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

PortStatus SafTreeAdapter::enumerate (const gc::String& logicalDirectory, std::vector<gc::String>& outEntryNames)
{
    outEntryNames.clear();
    if (! tree_.hasValue())
        return PortStatus::failure ("SAF tree adapter: enumerate failed: no tree document");
    // The pack layout is flat (the F9 packs carry everything in one folder),
    // so a one-level walk from the tree root covers it; the logical names are
    // the children (the open() path resolves one nesting level too).
    for (const auto& child : juce::AndroidDocumentIterator::makeNonRecursive (tree_))
        if (child.hasValue())
            outEntryNames.push_back (fromToolkitText (child.getInfo().getName()));
    gc::ignoreUnused (logicalDirectory);
    return PortStatus::success();
}

PortStatus SafTreeAdapter::flush (FileHandle handle)
{
    const auto it = streams_.find (handle);
    if (it == streams_.end())
        return PortStatus::failure ("SAF tree adapter: flush failed: unknown or closed file handle");
    return PortStatus::success(); // read streams have nothing to flush
}

PortStatus SafTreeAdapter::exists (const gc::String& logicalPath, bool& outExists)
{
    outExists = resolveChild (tree_, logicalPath).hasValue();
    return PortStatus::success();
}

PortStatus SafTreeAdapter::entryType (const gc::String& logicalPath, EntryType& outType)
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

PortStatus SafTreeAdapter::rename (const gc::String& fromLogicalPath, const gc::String& toLogicalPath)
{
    gc::ignoreUnused (toLogicalPath);
    return PortStatus::failure ("SAF tree adapter: rename of '" + fromLogicalPath + "' refused — the import source is read-only and never altered (AD-11)");
}

PortStatus SafTreeAdapter::remove (const gc::String& logicalPath)
{
    return PortStatus::failure ("SAF tree adapter: remove of '" + logicalPath + "' refused — the import source is read-only and never altered (AD-11)");
}

PortStatus SafTreeAdapter::openExclusiveCreate (const gc::String& logicalPath, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    return PortStatus::failure ("SAF tree adapter: exclusive-create for '" + logicalPath + "' refused - the adapter is read-only (the app-scoped lock protocol lives in AppFsAdapter)");
}

PortStatus SafTreeAdapter::seek (FileHandle handle, std::int64_t offsetBytes)
{
    gc::ignoreUnused (handle);
    gc::ignoreUnused (offsetBytes);
    return PortStatus::failure ("SAF tree adapter: seek refused — the adapter is import-only (the streaming reads live in AppFsAdapter, story 15)");
}

juce::AndroidDocument SafTreeAdapter::resolve (const gc::String& logicalPath) const
{
    return resolveChild (tree_, logicalPath);
}
} // namespace gc::shell::android

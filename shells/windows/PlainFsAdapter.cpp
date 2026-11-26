#include "PlainFsAdapter.h"

namespace gc::shell::windows
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

PlainFsAdapter::~PlainFsAdapter() = default;

PortStatus PlainFsAdapter::open (const juce::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("open failed: logical path is empty");

        const juce::File file (logicalPath);
        OpenFile entry;

        if (mode == FileAccessMode::read)
        {
            if (! file.existsAsFile())
                return PortStatus::failure ("open failed: '" + logicalPath + "' does not exist (read mode)");
            entry.reader = file.createInputStream();
            if (entry.reader == nullptr)
                return PortStatus::failure ("open failed: could not open '" + logicalPath + "' for reading");
        }
        else if (mode == FileAccessMode::write)
        {
            // Write means create-or-replace: a fresh file, never a surprise append.
            if (! file.deleteFile())
            {
                if (file.existsAsFile())
                    return PortStatus::failure ("open failed: could not replace existing '" + logicalPath + "' (write mode)");
            }
            entry.writer = file.createOutputStream();
            if (entry.writer == nullptr)
                return PortStatus::failure ("open failed: could not create '" + logicalPath + "' for writing (missing directory or no permission)");
        }
        else
        {
            return PortStatus::failure ("open failed: readWrite mode is not implemented by PlainFsAdapter yet (path '" + logicalPath + "')");
        }

        const auto handle = nextHandle_++;
        files_.emplace (handle, std::move (entry));
        outHandle = handle;
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (juce::String ("open failed: exception while opening '") + logicalPath + "': " + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("open failed: unknown exception while opening '" + logicalPath + "'");
    }
}

PortStatus PlainFsAdapter::read (FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead)
{
    outBytesRead = 0;
    try
    {
        if (maxBytes > 0 && destinationBytes == nullptr)
            return PortStatus::failure ("read failed: null destination buffer");
        if (maxBytes > (std::size_t) std::numeric_limits<int>::max())
            return PortStatus::failure ("read failed: request of " + juce::String ((std::int64_t) maxBytes) + " bytes exceeds the stream read limit");

        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("read failed: unknown or closed file handle");
        if (it->second.reader == nullptr)
            return PortStatus::failure ("read failed: handle is not open for reading");
        if (maxBytes == 0)
            return PortStatus::success();

        const int got = it->second.reader->read (destinationBytes, (int) maxBytes);
        if (got < 0)
            return PortStatus::failure ("read failed: stream error after " + juce::String ((std::int64_t) it->second.reader->getPosition()) + " bytes");
        outBytesRead = (std::size_t) got;
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (juce::String ("read failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("read failed: unknown exception");
    }
}

PortStatus PlainFsAdapter::write (FileHandle handle, const void* sourceBytes, std::size_t numBytes)
{
    try
    {
        if (numBytes > 0 && sourceBytes == nullptr)
            return PortStatus::failure ("write failed: null source buffer");
        if (numBytes > (std::size_t) std::numeric_limits<int>::max())
            return PortStatus::failure ("write failed: request of " + juce::String ((std::int64_t) numBytes) + " bytes exceeds the stream write limit");

        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("write failed: unknown or closed file handle");
        if (it->second.writer == nullptr)
            return PortStatus::failure ("write failed: handle is not open for writing");
        if (numBytes == 0)
            return PortStatus::success();

        if (! it->second.writer->write (sourceBytes, (int) numBytes))
            return PortStatus::failure ("write failed: could not write " + juce::String ((int) numBytes) + " bytes");
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (juce::String ("write failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("write failed: unknown exception");
    }
}

PortStatus PlainFsAdapter::close (FileHandle handle)
{
    try
    {
        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("close failed: unknown or already-closed file handle");
        files_.erase (it); // stream destructors flush and close
        return PortStatus::success();
    }
    catch (...)
    {
        return PortStatus::failure ("close failed: unknown exception");
    }
}

PortStatus PlainFsAdapter::enumerate (const juce::String& logicalDirectory, std::vector<juce::String>& outEntryNames)
{
    outEntryNames.clear();
    try
    {
        const juce::File dir (logicalDirectory);
        if (! dir.isDirectory())
            return PortStatus::failure ("enumerate failed: '" + logicalDirectory + "' is not a directory");

        juce::Array<juce::File> entries;
        dir.findChildFiles (entries, juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles, false);
        outEntryNames.reserve ((std::size_t) entries.size());
        for (const auto& entry : entries)
            outEntryNames.push_back (entry.getFileName());
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (juce::String ("enumerate failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("enumerate failed: unknown exception");
    }
}
} // namespace gc::shell::windows

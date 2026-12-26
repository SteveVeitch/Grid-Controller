#include "AppFsAdapter.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <limits>
#include <map>
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::shell::android
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

namespace
{
gc::String errnoText (const gc::String& what, const gc::String& path)
{
    return gc::String (what) + " failed for '" + path + "' (errno " + gc::String (errno) + ": "
             + gc::String (std::strerror (errno)) + ")";
}
} // namespace

AppFsAdapter::~AppFsAdapter()
{
    // Handles the owner never closed: the exclusive-lock descriptors must not
    // leak (a leaked flock would refuse every future instance). Writer flushing
    // here is silent by contract — close() is the reported path.
    for (auto& [handle, entry] : files_)
    {
        gc::ignoreUnused (handle);
        if (entry.lockFd >= 0)
            ::close (entry.lockFd);
    }
    files_.clear(); // stream destructors flush and close
}

PortStatus AppFsAdapter::open (const gc::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("open failed: logical path is empty");

        const juce::File file (toolkitText (logicalPath));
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
            return PortStatus::failure ("open failed: readWrite mode is not implemented by AppFsAdapter yet (path '" + logicalPath + "')");
        }

        const auto handle = nextHandle_++;
        files_.emplace (handle, std::move (entry));
        outHandle = handle;
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("open failed: exception while opening '") + logicalPath + "': " + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("open failed: unknown exception while opening '" + logicalPath + "'");
    }
}

PortStatus AppFsAdapter::read (FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead)
{
    outBytesRead = 0;
    try
    {
        if (maxBytes > 0 && destinationBytes == nullptr)
            return PortStatus::failure ("read failed: null destination buffer");
        if (maxBytes > (std::size_t) std::numeric_limits<int>::max())
            return PortStatus::failure ("read failed: request of " + gc::String ((std::int64_t) maxBytes) + " bytes exceeds the stream read limit");

        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("read failed: unknown or closed file handle");
        if (it->second.reader == nullptr)
            return PortStatus::failure ("read failed: handle is not open for reading");
        if (maxBytes == 0)
            return PortStatus::success();

        const int got = it->second.reader->read (destinationBytes, (int) maxBytes);
        if (got < 0)
            return PortStatus::failure ("read failed: stream error after " + gc::String ((std::int64_t) it->second.reader->getPosition()) + " bytes");
        outBytesRead = (std::size_t) got;
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("read failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("read failed: unknown exception");
    }
}

PortStatus AppFsAdapter::write (FileHandle handle, const void* sourceBytes, std::size_t numBytes)
{
    try
    {
        if (numBytes > 0 && sourceBytes == nullptr)
            return PortStatus::failure ("write failed: null source buffer");
        if (numBytes > (std::size_t) std::numeric_limits<int>::max())
            return PortStatus::failure ("write failed: request of " + gc::String ((std::int64_t) numBytes) + " bytes exceeds the stream write limit");

        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("write failed: unknown or closed file handle");
        if (it->second.writer == nullptr)
            return PortStatus::failure ("write failed: handle is not open for writing");
        if (numBytes == 0)
            return PortStatus::success();

        if (! it->second.writer->write (sourceBytes, (int) numBytes))
            return PortStatus::failure ("write failed: could not write " + gc::String ((int) numBytes) + " bytes");
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("write failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("write failed: unknown exception");
    }
}

PortStatus AppFsAdapter::close (FileHandle handle)
{
    try
    {
        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("close failed: unknown or already-closed file handle");

        // Story 3: close must report a failed final flush (silent flush loss is
        // the story-1 ledger defect this surface settles on both platforms).
        PortStatus flushStatus = PortStatus::success();
        if (it->second.writer != nullptr)
        {
            it->second.writer->flush(); // flushes the stream buffer + fsync; sets status on failure
            if (! it->second.writer->getStatus().wasOk())
                flushStatus = PortStatus::failure ("close failed: final flush lost bytes: "
                                                   + fromToolkitText (it->second.writer->getStatus().getErrorMessage()));
        }

        if (it->second.lockFd >= 0)
        {
            ::close (it->second.lockFd); // releases the flock (the AD-11 lock)
            it->second.lockFd = -1;
        }

        files_.erase (it);
        return flushStatus;
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("close failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("close failed: unknown exception");
    }
}

PortStatus AppFsAdapter::enumerate (const gc::String& logicalDirectory, std::vector<gc::String>& outEntryNames)
{
    outEntryNames.clear();
    try
    {
        const juce::File dir (toolkitText (logicalDirectory));
        if (! dir.isDirectory())
            return PortStatus::failure ("enumerate failed: '" + logicalDirectory + "' is not a directory");

        juce::Array<juce::File> entries;
        dir.findChildFiles (entries, juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles, false);
        outEntryNames.reserve ((std::size_t) entries.size());
        for (const auto& entry : entries)
            outEntryNames.push_back (fromToolkitText (entry.getFileName()));
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("enumerate failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("enumerate failed: unknown exception");
    }
}

//==============================================================================
// Story 3 additions — atomicity primitives and the lock protocol.
//==============================================================================

PortStatus AppFsAdapter::flush (FileHandle handle)
{
    try
    {
        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("flush failed: unknown or closed file handle");
        if (it->second.writer == nullptr)
            return PortStatus::success(); // read handles and lock handles have nothing to flush

        it->second.writer->flush(); // sets status when the flush fails (real status)
        if (! it->second.writer->getStatus().wasOk())
            return PortStatus::failure ("flush failed: " + fromToolkitText (it->second.writer->getStatus().getErrorMessage()));
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("flush failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("flush failed: unknown exception");
    }
}

PortStatus AppFsAdapter::exists (const gc::String& logicalPath, bool& outExists)
{
    outExists = false;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("exists failed: logical path is empty");
        outExists = toolkitFile (logicalPath).exists(); // file or directory
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("exists failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("exists failed: unknown exception");
    }
}

PortStatus AppFsAdapter::entryType (const gc::String& logicalPath, gc::core::io::EntryType& outType)
{
    outType = gc::core::io::EntryType::none;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("entryType failed: logical path is empty");

        const juce::File file (toolkitText (logicalPath));
        if (file.isDirectory())
            outType = gc::core::io::EntryType::directory;
        else if (file.existsAsFile())
            outType = gc::core::io::EntryType::file;
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("entryType failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("entryType failed: unknown exception");
    }
}

PortStatus AppFsAdapter::rename (const gc::String& fromLogicalPath, const gc::String& toLogicalPath)
{
    try
    {
        if (fromLogicalPath.isEmpty() || toLogicalPath.isEmpty())
            return PortStatus::failure ("rename failed: logical path is empty");

        // POSIX rename() atomically replaces the target within one filesystem —
        // the app-scoped dir and its autosave live together, so this is atomic.
        if (::rename (fromLogicalPath.toRawUTF8(), toLogicalPath.toRawUTF8()) != 0)
            return PortStatus::failure (errnoText ("rename '" + fromLogicalPath + "' over '" + toLogicalPath + "'", toLogicalPath));

        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("rename failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("rename failed: unknown exception");
    }
}

PortStatus AppFsAdapter::remove (const gc::String& logicalPath)
{
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("remove failed: logical path is empty");

        if (::unlink (logicalPath.toRawUTF8()) != 0)
            return PortStatus::failure (errnoText ("remove", logicalPath));

        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("remove failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("remove failed: unknown exception");
    }
}

//==============================================================================
// Story 15 (CAP-11): arbitrary-offset reads — the streamer's open + seek +
// sequential reads (AD-6). Read handles only; a write handle refuses visibly.
//==============================================================================
PortStatus AppFsAdapter::seek (FileHandle handle, std::int64_t offsetBytes)
{
    try
    {
        if (offsetBytes < 0)
            return PortStatus::failure (gc::String ("seek failed: negative offset ")
                                            + gc::String ((std::int64_t) offsetBytes));
        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("seek failed: unknown or closed file handle");
        if (it->second.reader == nullptr)
            return PortStatus::failure ("seek failed: handle is not open for reading");
        if (! it->second.reader->setPosition (offsetBytes))
            return PortStatus::failure (gc::String ("seek failed: could not reach byte ")
                                            + gc::String ((std::int64_t) offsetBytes));
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("seek failed: exception: ") + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("seek failed: unknown exception");
    }
}

PortStatus AppFsAdapter::openExclusiveCreate (const gc::String& logicalPath, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("openExclusiveCreate failed: logical path is empty");

        const char* pathUtf8 = logicalPath.toRawUTF8();

        // AD-11 lock protocol on POSIX: O_EXCL creates exclusively; the holder
        // keeps an flock(LOCK_EX) on the descriptor. When the holder's process
        // dies the kernel closes the descriptor and drops the flock, so the next
        // acquirer's probe below distinguishes a live holder (EWOULDBLOCK) from
        // a stale lock (flock succeeds) and takes the stale one over.
        int fd = ::open (pathUtf8, O_CREAT | O_EXCL | O_WRONLY, 0600);

        if (fd < 0 && errno == EEXIST)
        {
            fd = ::open (pathUtf8, O_WRONLY); // stale lock or live holder?
            if (fd < 0)
                return PortStatus::failure (errnoText ("openExclusiveCreate", logicalPath));

            if (::flock (fd, LOCK_EX | LOCK_NB) != 0)
            {
                ::close (fd);
                return PortStatus::failure ("openExclusiveCreate failed: '" + logicalPath + "' is locked by another instance");
            }

            // Stale: take it over — remove and recreate exclusively.
            ::close (fd);
            if (::unlink (pathUtf8) != 0)
                return PortStatus::failure (errnoText ("openExclusiveCreate (stale-lock removal)", logicalPath));

            fd = ::open (pathUtf8, O_CREAT | O_EXCL | O_WRONLY, 0600);
            if (fd < 0)
                return PortStatus::failure ("openExclusiveCreate failed: '" + logicalPath + "' was locked (raced after stale-lock removal)");
        }

        if (fd < 0)
            return PortStatus::failure (errnoText ("openExclusiveCreate", logicalPath));

        if (::flock (fd, LOCK_EX | LOCK_NB) != 0)
        {
            ::close (fd);
            return PortStatus::failure ("openExclusiveCreate failed: '" + logicalPath + "' could not be flocked");
        }

        OpenFile entry;
        entry.lockFd = fd;
        const auto handle = nextHandle_++;
        files_.emplace (handle, std::move (entry));
        outHandle = handle;
        return PortStatus::success();
    }
    catch (const std::exception& e)
    {
        return PortStatus::failure (gc::String ("openExclusiveCreate failed: exception while opening '") + logicalPath + "': " + e.what());
    }
    catch (...)
    {
        return PortStatus::failure ("openExclusiveCreate failed: unknown exception while opening '" + logicalPath + "'");
    }
}
} // namespace gc::shell::android

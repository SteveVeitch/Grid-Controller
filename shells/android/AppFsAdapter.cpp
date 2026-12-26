#include "AppFsAdapter.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <limits>
#include <map>
#include <string>
#include <system_error>
#include "base/Path.h"
#include "base/String.h"
#include "base/Math.h"
#include "shells/common/ShellFiles.h"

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

bool pathExists (const gc::String& path)
{
    std::error_code error;
    return std::filesystem::exists (gc::shell::toFsPath (path), error);
}

bool isDirectory (const gc::String& path)
{
    std::error_code error;
    return std::filesystem::is_directory (gc::shell::toFsPath (path), error);
}

bool isRegularFile (const gc::String& path)
{
    std::error_code error;
    return std::filesystem::is_regular_file (gc::shell::toFsPath (path), error);
}

void closeQuietly (int& fd)
{
    if (fd >= 0)
    {
        ::close (fd);
        fd = -1;
    }
}
} // namespace

AppFsAdapter::~AppFsAdapter()
{
    // Handles the owner never closed: the exclusive-lock descriptors must not
    // leak (a leaked flock would refuse every future instance). Writer closing
    // here is silent by contract — close() is the reported path.
    for (auto& [handle, entry] : files_)
    {
        gc::ignoreUnused (handle);
        closeQuietly (entry.readFd);
        closeQuietly (entry.writeFd);
        closeQuietly (entry.lockFd);
    }
    files_.clear();
}

PortStatus AppFsAdapter::open (const gc::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("open failed: logical path is empty");

        OpenFile entry;
        const char* pathUtf8 = logicalPath.toRawUTF8();

        if (mode == FileAccessMode::read)
        {
            if (! isRegularFile (logicalPath))
                return PortStatus::failure ("open failed: '" + logicalPath + "' does not exist (read mode)");
            entry.readFd = ::open (pathUtf8, O_RDONLY | O_CLOEXEC);
            if (entry.readFd < 0)
                return PortStatus::failure ("open failed: could not open '" + logicalPath + "' for reading");
        }
        else if (mode == FileAccessMode::write)
        {
            // Write means create-or-replace: a fresh file, never a surprise append.
            entry.writeFd = ::open (pathUtf8, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
            if (entry.writeFd < 0)
            {
                if (pathExists (logicalPath))
                    return PortStatus::failure ("open failed: could not replace existing '" + logicalPath + "' (write mode)");
                return PortStatus::failure ("open failed: could not create '" + logicalPath + "' for writing (missing directory or no permission)");
            }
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
        if (it->second.readFd < 0)
            return PortStatus::failure ("read failed: handle is not open for reading");
        if (maxBytes == 0)
            return PortStatus::success();

        ssize_t got = -1;
        do
        {
            got = ::read (it->second.readFd, destinationBytes, maxBytes);
        } while (got < 0 && errno == EINTR);
        if (got < 0)
            return PortStatus::failure ("read failed: stream error after " + gc::String ((std::int64_t) it->second.readPos) + " bytes");
        it->second.readPos += static_cast<std::int64_t> (got);
        outBytesRead = static_cast<std::size_t> (got);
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
        if (it->second.writeFd < 0)
            return PortStatus::failure ("write failed: handle is not open for writing");
        if (numBytes == 0)
            return PortStatus::success();

        const auto* bytes = static_cast<const char*> (sourceBytes);
        std::size_t written = 0;
        while (written < numBytes)
        {
            const ssize_t n = ::write (it->second.writeFd, bytes + written, numBytes - written);
            if (n < 0)
            {
                if (errno == EINTR)
                    continue;
                return PortStatus::failure ("write failed: could not write " + gc::String ((int) numBytes) + " bytes");
            }
            if (n == 0)
                return PortStatus::failure ("write failed: could not write " + gc::String ((int) numBytes) + " bytes");
            written += static_cast<std::size_t> (n);
        }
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
        if (it->second.writeFd >= 0)
        {
            if (::fsync (it->second.writeFd) != 0)
                flushStatus = PortStatus::failure ("close failed: final flush lost bytes: "
                                                   + gc::String (std::strerror (errno)));
        }

        closeQuietly (it->second.readFd);
        closeQuietly (it->second.writeFd);
        closeQuietly (it->second.lockFd);   // releases the flock (the AD-11 lock)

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
        if (! isDirectory (logicalDirectory))
            return PortStatus::failure ("enumerate failed: '" + logicalDirectory + "' is not a directory");

        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator (gc::shell::toFsPath (logicalDirectory), error))
        {
            const gc::String name = gc::shell::fromFsPath (entry.path().filename());
            // The old toolkit enumerator ignored hidden entries (names
            // beginning with '.' on POSIX).
            if (name.startsWithChar ('.'))
                continue;
            outEntryNames.push_back (name);
        }
        if (error)
            return PortStatus::failure (gc::String ("enumerate failed: exception: ") + gc::String (error.message()));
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
        if (it->second.writeFd < 0)
            return PortStatus::success(); // read handles and lock handles have nothing to flush

        if (::fsync (it->second.writeFd) != 0)
            return PortStatus::failure ("flush failed: " + gc::String (std::strerror (errno)));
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
        outExists = pathExists (logicalPath); // file or directory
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

        if (isDirectory (logicalPath))
            outType = gc::core::io::EntryType::directory;
        else if (isRegularFile (logicalPath))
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
        if (it->second.readFd < 0)
            return PortStatus::failure ("seek failed: handle is not open for reading");
        if (::lseek (it->second.readFd, static_cast<off_t> (offsetBytes), SEEK_SET) != static_cast<off_t> (offsetBytes))
            return PortStatus::failure (gc::String ("seek failed: could not reach byte ")
                                            + gc::String ((std::int64_t) offsetBytes));
        it->second.readPos = offsetBytes;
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

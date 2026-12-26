// min/max macros from windows.h would break JUCE headers included later in this
// TU — keep them out from the start (the shells/windows/main.cpp pattern).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

#include "PlainFsAdapter.h"

#include <windows.h>
#include "base/String.h"
#include "ToolkitTextBridge.h"
#include "base/Math.h"

namespace gc::shell::windows
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

namespace
{
// Turns a GetLastError() code into a visible reason string: the numeric code plus
// the system's message text (the spine's visible-reason convention).
gc::String win32Error (const gc::String& what, const gc::String& path, DWORD error)
{
    wchar_t systemText[256] = {};
    const DWORD written = FormatMessageW (FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                          nullptr, error,
                                          MAKELANGID (LANG_NEUTRAL, SUBLANG_DEFAULT),
                                          systemText, 255, nullptr);
    gc::String message;
    if (written > 0)
        message = fromToolkitText (juce::String (juce::CharPointer_UTF32 ((const juce::CharPointer_UTF32::CharType*) systemText))).trim();

    return what + " failed for '" + path + "' (Win32 error " + gc::String ((int) error)
             + (message.isNotEmpty() ? ": " + message : "") + ")";
}
} // namespace

PlainFsAdapter::~PlainFsAdapter()
{
    // Handles the owner never closed: the exclusive-lock handles must not leak
    // (a leaked lock handle would refuse every future instance). Writer flushing
    // here is silent by contract — close() is the reported path.
    for (auto& [handle, entry] : files_)
    {
        gc::ignoreUnused (handle);
        if (entry.exclusiveOsHandle != nullptr)
            CloseHandle ((HANDLE) entry.exclusiveOsHandle);
    }
    files_.clear(); // stream destructors flush and close
}

PortStatus PlainFsAdapter::open (const gc::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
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
            return PortStatus::failure ("open failed: readWrite mode is not implemented by PlainFsAdapter yet (path '" + logicalPath + "')");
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

PortStatus PlainFsAdapter::read (FileHandle handle, void* destinationBytes, std::size_t maxBytes, std::size_t& outBytesRead)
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

PortStatus PlainFsAdapter::write (FileHandle handle, const void* sourceBytes, std::size_t numBytes)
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

PortStatus PlainFsAdapter::close (FileHandle handle)
{
    try
    {
        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("close failed: unknown or already-closed file handle");

        // Story 3: close must report a failed final flush (the story-1 ledger
        // item — destructor flushing is silent, FlushFileBuffers is the truth).
        PortStatus flushStatus = PortStatus::success();
        if (it->second.writer != nullptr)
        {
            it->second.writer->flush(); // flushes the stream buffer + FlushFileBuffers; sets status on failure
            if (! it->second.writer->getStatus().wasOk())
                flushStatus = PortStatus::failure ("close failed: final flush lost bytes: "
                                                   + fromToolkitText (it->second.writer->getStatus().getErrorMessage()));
        }

        if (it->second.exclusiveOsHandle != nullptr)
            CloseHandle ((HANDLE) it->second.exclusiveOsHandle); // releases the AD-11 lock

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

PortStatus PlainFsAdapter::enumerate (const gc::String& logicalDirectory, std::vector<gc::String>& outEntryNames)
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

PortStatus PlainFsAdapter::flush (FileHandle handle)
{
    try
    {
        const auto it = files_.find (handle);
        if (it == files_.end())
            return PortStatus::failure ("flush failed: unknown or closed file handle");
        if (it->second.writer == nullptr)
            return PortStatus::success(); // read handles and lock handles have nothing to flush

        it->second.writer->flush(); // sets status on FlushFileBuffers failure (real status, not a silent success)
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

PortStatus PlainFsAdapter::exists (const gc::String& logicalPath, bool& outExists)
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

PortStatus PlainFsAdapter::entryType (const gc::String& logicalPath, gc::core::io::EntryType& outType)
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

PortStatus PlainFsAdapter::rename (const gc::String& fromLogicalPath, const gc::String& toLogicalPath)
{
    try
    {
        if (fromLogicalPath.isEmpty() || toLogicalPath.isEmpty())
            return PortStatus::failure ("rename failed: logical path is empty");

        // MoveFileExW with REPLACE_EXISTING is a single atomic replace for
        // same-volume paths — the old complete target survives any failure.
        // (juce::File::moveFileTo is delete-then-move, which is NOT atomic, so
        // the raw call is used here; this adapter is the platform boundary.)
        if (! MoveFileExW ((LPCWSTR) fromLogicalPath.toWideCharPointer(),
                           (LPCWSTR) toLogicalPath.toWideCharPointer(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return PortStatus::failure (win32Error ("rename '" + fromLogicalPath + "' over '" + toLogicalPath + "'", toLogicalPath, GetLastError()));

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

PortStatus PlainFsAdapter::remove (const gc::String& logicalPath)
{
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("remove failed: logical path is empty");

        const juce::File file (toolkitText (logicalPath));
        if (! file.exists())
            return PortStatus::failure ("remove failed: '" + logicalPath + "' does not exist");
        if (! file.deleteFile())
            return PortStatus::failure ("remove failed: could not remove '" + logicalPath + "' (locked or no permission)");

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
PortStatus PlainFsAdapter::seek (FileHandle handle, std::int64_t offsetBytes)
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

PortStatus PlainFsAdapter::openExclusiveCreate (const gc::String& logicalPath, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("openExclusiveCreate failed: logical path is empty");

        const LPCWSTR widePath = (LPCWSTR) logicalPath.toWideCharPointer();

        // AD-11 lock protocol. The lock file is created exclusively (CREATE_NEW)
        // and held with FILE_SHARE_READ only: other instances may still read the
        // project, but their write-opens (and this call) fail with a sharing or
        // already-exists error — a visible refusal. When the holder's process
        // dies the OS closes its handle, so a next open succeeds: that is the
        // stale-lock takeover path below.
        HANDLE osHandle = CreateFileW (widePath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                       CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);

        if (osHandle == INVALID_HANDLE_VALUE)
        {
            const DWORD error = GetLastError();

            if (error == ERROR_FILE_EXISTS || error == ERROR_ALREADY_EXISTS)
            {
                // Exists: a live holder (sharing violation) or a stale lock
                // (previous process died). Opening for write discriminates them.
                HANDLE probe = CreateFileW (widePath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                            OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (probe == INVALID_HANDLE_VALUE)
                {
                    const DWORD probeError = GetLastError();
                    if (probeError == ERROR_SHARING_VIOLATION || probeError == ERROR_LOCK_VIOLATION)
                        return PortStatus::failure ("openExclusiveCreate failed: '" + logicalPath + "' is locked by another instance");
                    return PortStatus::failure (win32Error ("openExclusiveCreate (lock probe)", logicalPath, probeError));
                }

                CloseHandle (probe); // nobody holds it: the lock is stale
                if (! DeleteFileW (widePath))
                    return PortStatus::failure (win32Error ("openExclusiveCreate (stale-lock removal)", logicalPath, GetLastError()));

                osHandle = CreateFileW (widePath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
                if (osHandle == INVALID_HANDLE_VALUE)
                    return PortStatus::failure ("openExclusiveCreate failed: '" + logicalPath + "' was locked (raced after stale-lock removal)");
            }
            else if (error == ERROR_PATH_NOT_FOUND)
            {
                return PortStatus::failure ("openExclusiveCreate failed: the directory of '" + logicalPath + "' does not exist");
            }
            else
            {
                return PortStatus::failure (win32Error ("openExclusiveCreate", logicalPath, error));
            }
        }

        OpenFile entry;
        entry.exclusiveOsHandle = osHandle;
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
} // namespace gc::shell::windows

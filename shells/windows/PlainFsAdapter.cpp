// Story 48 (Epic 3 P4, D48-d): PlainFsAdapter without the toolkit. Path
// checks go through std::filesystem (UTF-8 conversion in ShellFiles.h); the
// byte streams use raw Win32 handles with the same sharing modes the toolkit
// streams used. The port contract and every refusal string are unchanged.
#ifndef WIN32_LEAN_AND_MEAN
    #define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
    #define NOMINMAX
#endif

#include "PlainFsAdapter.h"
#include "shells/common/ShellFiles.h"

#include <windows.h>

#include "base/Math.h"
#include "base/String.h"
#include "io/PortStatus.h"

#include <filesystem>
#include <limits>
#include <system_error>

namespace gc::shell::windows
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

namespace
{
gc::String wideToUtf8 (const wchar_t* wide, int length)
{
    if (wide == nullptr || length <= 0)
        return {};
    const int size = WideCharToMultiByte (CP_UTF8, 0, wide, length, nullptr, 0, nullptr, nullptr);
    if (size <= 0)
        return {};
    std::string bytes (static_cast<std::size_t> (size), '\0');
    WideCharToMultiByte (CP_UTF8, 0, wide, length, bytes.data(), size, nullptr, nullptr);
    return gc::String (bytes);
}

// "Win32 error <n>[: system text]" (the visible reason's parenthesised part).
gc::String win32ErrorText (DWORD error)
{
    wchar_t systemText[256] = {};
    const DWORD written = FormatMessageW (FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                                          nullptr, error,
                                          MAKELANGID (LANG_NEUTRAL, SUBLANG_DEFAULT),
                                          systemText, 255, nullptr);
    gc::String message;
    if (written > 0)
        message = wideToUtf8 (systemText, static_cast<int> (written)).trim();

    gc::String text = gc::String ("Win32 error ") + gc::String ((int) error);
    if (message.isNotEmpty())
        text << ": " << message;
    return text;
}

// Turns a GetLastError() code into a visible reason string: the numeric code plus
// the system's message text (the spine's visible-reason convention).
gc::String win32Error (const gc::String& what, const gc::String& path, DWORD error)
{
    return what + " failed for '" + path + "' (" + win32ErrorText (error) + ")";
}

std::filesystem::path toFsPath (const gc::String& path)
{
    return gc::shell::toFsPath (path);
}

gc::String fromFsPath (const std::filesystem::path& path)
{
    return gc::shell::fromFsPath (path);
}

bool isExistingFile (const gc::String& path)
{
    std::error_code error;
    const auto fsPath = toFsPath (path);
    return std::filesystem::exists (fsPath, error) && ! std::filesystem::is_directory (fsPath, error);
}

bool isExistingDirectory (const gc::String& path)
{
    std::error_code error;
    return std::filesystem::is_directory (toFsPath (path), error);
}

bool pathExists (const gc::String& path)
{
    std::error_code error;
    return std::filesystem::exists (toFsPath (path), error);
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
        if (entry.osHandle != nullptr)
            CloseHandle (static_cast<HANDLE> (entry.osHandle));
    }
    files_.clear();
}

PortStatus PlainFsAdapter::open (const gc::String& logicalPath, FileAccessMode mode, FileHandle& outHandle)
{
    outHandle = kInvalidFileHandle;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("open failed: logical path is empty");

        OpenFile entry;

        if (mode == FileAccessMode::read)
        {
            if (! isExistingFile (logicalPath))
                return PortStatus::failure ("open failed: '" + logicalPath + "' does not exist (read mode)");
            HANDLE handle = CreateFileW (logicalPath.toWideCharPointer(), GENERIC_READ,
                                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                         OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
                return PortStatus::failure ("open failed: could not open '" + logicalPath + "' for reading");
            entry.osHandle = handle;
            entry.readable = true;
        }
        else if (mode == FileAccessMode::write)
        {
            // Write means create-or-replace: a fresh file, never a surprise append.
            const auto widePath = logicalPath.toWideCharPointer();
            if (isExistingFile (logicalPath))
            {
                if (! DeleteFileW (widePath))
                    return PortStatus::failure ("open failed: could not replace existing '" + logicalPath + "' (write mode)");
            }
            HANDLE handle = CreateFileW (widePath, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                         OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (handle == INVALID_HANDLE_VALUE)
                return PortStatus::failure ("open failed: could not create '" + logicalPath + "' for writing (missing directory or no permission)");
            LARGE_INTEGER end {};
            if (! SetFilePointerEx (handle, end, &end, FILE_END))
            {
                CloseHandle (handle);
                return PortStatus::failure ("open failed: could not create '" + logicalPath + "' for writing (missing directory or no permission)");
            }
            entry.osHandle = handle;
            entry.writable = true;
            entry.position = static_cast<std::int64_t> (end.QuadPart);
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
        if (! it->second.readable)
            return PortStatus::failure ("read failed: handle is not open for reading");
        if (maxBytes == 0)
            return PortStatus::success();

        DWORD got = 0;
        if (! ReadFile (static_cast<HANDLE> (it->second.osHandle), destinationBytes,
                        static_cast<DWORD> (maxBytes), &got, nullptr))
            return PortStatus::failure ("read failed: stream error after " + gc::String ((std::int64_t) it->second.position) + " bytes");
        it->second.position += static_cast<std::int64_t> (got);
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
        if (! it->second.writable)
            return PortStatus::failure ("write failed: handle is not open for writing");
        if (numBytes == 0)
            return PortStatus::success();

        const char* source = static_cast<const char*> (sourceBytes);
        std::size_t remaining = numBytes;
        while (remaining > 0)
        {
            DWORD written = 0;
            if (! WriteFile (static_cast<HANDLE> (it->second.osHandle), source,
                             static_cast<DWORD> (remaining), &written, nullptr)
                || written == 0)
                return PortStatus::failure ("write failed: could not write " + gc::String ((int) numBytes) + " bytes");
            source += written;
            remaining -= written;
            it->second.position += static_cast<std::int64_t> (written);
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
        if (it->second.writable)
        {
            if (! FlushFileBuffers (static_cast<HANDLE> (it->second.osHandle)))
                flushStatus = PortStatus::failure ("close failed: final flush lost bytes: "
                                                   + win32ErrorText (GetLastError()));
        }

        if (it->second.osHandle != nullptr)
            CloseHandle (static_cast<HANDLE> (it->second.osHandle)); // also releases the AD-11 lock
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
        if (! isExistingDirectory (logicalDirectory))
            return PortStatus::failure ("enumerate failed: '" + logicalDirectory + "' is not a directory");

        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator (toFsPath (logicalDirectory), error))
        {
            const auto& path = entry.path();
            // The old toolkit enumerator ignored hidden entries (the
            // FILE_ATTRIBUTE_HIDDEN bit; std::filesystem does not expose it).
            if ((GetFileAttributesW (path.c_str()) & FILE_ATTRIBUTE_HIDDEN) != 0)
                continue;
            outEntryNames.push_back (fromFsPath (path.filename()));
        }
        if (error)
            return PortStatus::failure (gc::String ("enumerate failed: exception: ") + win32ErrorText (static_cast<DWORD> (error.value())));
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
        if (! it->second.writable)
            return PortStatus::success(); // read handles and lock handles have nothing to flush

        if (! FlushFileBuffers (static_cast<HANDLE> (it->second.osHandle)))
            return PortStatus::failure ("flush failed: " + win32ErrorText (GetLastError()));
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

PortStatus PlainFsAdapter::entryType (const gc::String& logicalPath, gc::core::io::EntryType& outType)
{
    outType = gc::core::io::EntryType::none;
    try
    {
        if (logicalPath.isEmpty())
            return PortStatus::failure ("entryType failed: logical path is empty");

        if (isExistingDirectory (logicalPath))
            outType = gc::core::io::EntryType::directory;
        else if (isExistingFile (logicalPath))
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
        if (! MoveFileExW (fromLogicalPath.toWideCharPointer(),
                           toLogicalPath.toWideCharPointer(),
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

        if (! pathExists (logicalPath))
            return PortStatus::failure ("remove failed: '" + logicalPath + "' does not exist");
        const BOOL removed = isExistingDirectory (logicalPath)
                                 ? RemoveDirectoryW (logicalPath.toWideCharPointer())
                                 : DeleteFileW (logicalPath.toWideCharPointer());
        if (removed == 0)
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
        if (! it->second.readable)
            return PortStatus::failure ("seek failed: handle is not open for reading");
        LARGE_INTEGER target {};
        target.QuadPart = offsetBytes;
        LARGE_INTEGER result {};
        if (! SetFilePointerEx (static_cast<HANDLE> (it->second.osHandle), target, &result, FILE_BEGIN))
            return PortStatus::failure (gc::String ("seek failed: could not reach byte ")
                                            + gc::String ((std::int64_t) offsetBytes));
        it->second.position = static_cast<std::int64_t> (result.QuadPart);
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

        const LPCWSTR widePath = logicalPath.toWideCharPointer();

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
        entry.osHandle = osHandle;
        entry.exclusiveLock = true;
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

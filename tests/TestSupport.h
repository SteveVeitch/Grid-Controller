#pragma once

// Shared core-test harness: the failure-injecting FS wrapper, the log recorder,
// and the small file helpers. Extracted verbatim from ProjectTests.cpp at story 4
// so LibraryTests.cpp reuses the same harness (the story-4 Code Map's "reuse"
// call) instead of forking it. Header-only; each TU keeps its own scratch-dir
// prefix wrapper.

#include <doctest/doctest.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/PortStatus.h"
#include "project/ProjectDoc.h"
#include "base/Path.h"
#include "base/String.h"
#include "base/Math.h"

namespace gc::testsupport
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

// Story 50: test-only path value with the few file verbs the fixtures need
// (std::filesystem). Lexical joining is gc::Path; AD-11 does not bind tests.
class TestFile final
{
public:
    struct Result
    {
        bool ok = false;
        [[nodiscard]] bool wasOk() const { return ok; }
    };

    TestFile() = default;
    TestFile (const char* path) : path_ (path) {}
    TestFile (const gc::String& path) : path_ (path) {}

    [[nodiscard]] static TestFile getTempDirectory()
    {
        std::error_code ec;
        const auto temp = std::filesystem::temp_directory_path (ec);
        return TestFile (gc::String (toUtf8 (temp)));
    }

    [[nodiscard]] TestFile getChildFile (const gc::String& relativeOrAbsolute) const
    {
        return TestFile (gc::Path (path_).getChildFile (relativeOrAbsolute).getFullPathName());
    }

    [[nodiscard]] TestFile getParentDirectory() const
    {
        return TestFile (gc::Path (path_).getParentDirectory().getFullPathName());
    }

    [[nodiscard]] gc::String getFullPathName() const { return gc::Path (path_).getFullPathName(); }
    [[nodiscard]] gc::String getFileName() const { return gc::Path (path_).getFileName(); }

    [[nodiscard]] bool exists() const
    {
        std::error_code ec;
        return std::filesystem::exists (toFsPath(), ec);
    }

    [[nodiscard]] bool existsAsFile() const
    {
        std::error_code ec;
        return std::filesystem::is_regular_file (toFsPath(), ec);
    }

    [[nodiscard]] bool isDirectory() const
    {
        std::error_code ec;
        return std::filesystem::is_directory (toFsPath(), ec);
    }

    Result createDirectory() const
    {
        std::error_code ec;
        std::filesystem::create_directories (toFsPath(), ec);
        std::error_code checkEc;
        const bool ok = std::filesystem::is_directory (toFsPath(), checkEc);
        return Result { ok };
    }

    bool deleteFile() const
    {
        std::error_code ec;
        if (! exists())
            return true;
        return std::filesystem::remove (toFsPath(), ec) && ! ec;
    }

    bool deleteRecursively() const
    {
        std::error_code ec;
        std::filesystem::remove_all (toFsPath(), ec);
        return ! ec && ! exists();
    }

    bool replaceWithText (const gc::String& contents) const
    {
        std::ofstream out (toFsPath(), std::ios::binary | std::ios::trunc);
        if (! out)
            return false;
        if (contents.isNotEmpty())
            out.write (contents.toRawUTF8(), static_cast<std::streamsize> (contents.getNumBytesAsUTF8()));
        return out.good();
    }

    [[nodiscard]] gc::String loadFileAsString() const
    {
        std::vector<char> bytes;
        if (! loadFileAsData (bytes))
            return {};
        return gc::String (std::string (bytes.data(), bytes.size()));
    }

    bool loadFileAsData (std::vector<char>& dest) const
    {
        std::ifstream in (toFsPath(), std::ios::binary);
        if (! in)
            return false;
        dest.assign (std::istreambuf_iterator<char> (in), std::istreambuf_iterator<char>());
        return in.good() || in.eof();
    }

    bool overwriteWithBytes (const void* data, std::size_t size) const
    {
        std::ofstream out (toFsPath(), std::ios::binary | std::ios::trunc);
        if (! out)
            return false;
        if (size > 0)
            out.write (static_cast<const char*> (data), static_cast<std::streamsize> (size));
        return out.good();
    }

    bool operator== (const TestFile& other) const { return path_ == other.path_; }
    bool operator!= (const TestFile& other) const { return ! (*this == other); }

private:
    [[nodiscard]] std::filesystem::path toFsPath() const
    {
        const gc::String full = gc::Path (path_).getFullPathName();
        const char* raw = full.toRawUTF8();
        return std::filesystem::path (std::u8string_view (reinterpret_cast<const char8_t*> (raw),
                                                          static_cast<std::size_t> (full.getNumBytesAsUTF8())));
    }

    [[nodiscard]] static std::string toUtf8 (const std::filesystem::path& path)
    {
        const auto u8 = path.u8string();
        return std::string (reinterpret_cast<const char*> (u8.data()), u8.size());
    }

    gc::String path_;
};

// A unique scratch directory per test under a per-TU prefix.
inline TestFile scratchDirUnder (const char* prefix, const char* name)
{
    const auto dir = TestFile::getTempDirectory().getChildFile (gc::String (prefix) + name);
    dir.deleteRecursively();
    dir.createDirectory();
    return dir;
}

inline gc::core::project::Track makeTrack (std::int64_t id, const char* name)
{
    gc::core::project::Track track;
    track.id = id;
    track.name = name;
    return track;
}

// A read-all helper for byte-for-byte file comparisons in the tests.
inline std::vector<char> readFileBytes (gc::core::io::IFileAccessPort& fs, const gc::String& path)
{
    FileHandle handle = kInvalidFileHandle;
    if (! fs.open (path, FileAccessMode::read, handle).ok)
        return {};

    std::vector<char> bytes;
    char chunk[4096];
    for (;;)
    {
        std::size_t got = 0;
        if (! fs.read (handle, chunk, sizeof (chunk), got).ok || got == 0)
            break;
        bytes.insert (bytes.end(), chunk, chunk + got);
    }
    gc::ignoreUnused (fs.close (handle));
    return bytes;
}

// A write helper for fixture bytes (exercises the port, like the reader).
inline bool writeFileBytes (gc::core::io::IFileAccessPort& fs, const gc::String& path, const void* bytes, std::size_t numBytes)
{
    FileHandle handle = kInvalidFileHandle;
    if (! fs.open (path, FileAccessMode::write, handle).ok)
        return false;
    const bool wrote = fs.write (handle, bytes, numBytes).ok;
    const bool flushed = fs.flush (handle).ok;
    const bool closed = fs.close (handle).ok;
    return wrote && flushed && closed;
}

inline bool fileExists (gc::core::io::IFileAccessPort& fs, const gc::String& path)
{
    bool exists = false;
    return fs.exists (path, exists).ok && exists;
}

// Forwards everything to a real adapter; single failure points make the
// flush/rename matrix rows injectable (and, from story 4, the read/write rows
// the import matrix needs).
class InjectingFs final : public gc::core::io::IFileAccessPort
{
public:
    explicit InjectingFs (gc::core::io::IFileAccessPort& innerIn)
        : inner (innerIn) {}

    bool failRead = false;
    bool failWrite = false;
    bool failFlush = false;
    bool failRename = false;
    bool failClose = false;
    // A5 (F4): path-scoped because remove() also serves lock/temp cleanup —
    // empty means no removal fails.
    gc::String failRemovePath;

    [[nodiscard]] PortStatus open (const gc::String& p, FileAccessMode m, FileHandle& h) override { return inner.open (p, m, h); }

    [[nodiscard]] PortStatus read (FileHandle h, void* d, std::size_t n, std::size_t& r) override
    {
        if (failRead)
            return PortStatus::failure ("injected read failure");
        return inner.read (h, d, n, r);
    }

    [[nodiscard]] PortStatus write (FileHandle h, const void* s, std::size_t n) override
    {
        if (failWrite)
            return PortStatus::failure ("injected write failure");
        return inner.write (h, s, n);
    }

    [[nodiscard]] PortStatus close (FileHandle h) override
    {
        // The real close still runs (a real failing close releases its handle);
        // only the reported status fails, like a flush-failed close would.
        const PortStatus innerStatus = inner.close (h);
        if (failClose)
            return PortStatus::failure ("injected close failure");
        return innerStatus;
    }
    [[nodiscard]] PortStatus enumerate (const gc::String& p, std::vector<gc::String>& o) override { return inner.enumerate (p, o); }
    [[nodiscard]] PortStatus exists (const gc::String& p, bool& e) override { return inner.exists (p, e); }
    [[nodiscard]] PortStatus entryType (const gc::String& p, gc::core::io::EntryType& t) override { return inner.entryType (p, t); }
    [[nodiscard]] PortStatus remove (const gc::String& p) override
    {
        if (failRemovePath.isNotEmpty() && p == failRemovePath)
            return PortStatus::failure ("injected remove failure");
        return inner.remove (p);
    }
    [[nodiscard]] PortStatus openExclusiveCreate (const gc::String& p, FileHandle& h) override { return inner.openExclusiveCreate (p, h); }

    [[nodiscard]] PortStatus flush (FileHandle h) override
    {
        if (failFlush)
            return PortStatus::failure ("injected flush failure");
        return inner.flush (h);
    }

    [[nodiscard]] PortStatus rename (const gc::String& from, const gc::String& to) override
    {
        if (failRename)
            return PortStatus::failure ("injected rename failure");
        return inner.rename (from, to);
    }

    // Story 15 (CAP-11): the arbitrary-offset reads ride through (the seek's
    // failure injection rides failRead — the read side of the port).
    [[nodiscard]] PortStatus seek (FileHandle h, std::int64_t offset) override
    {
        if (failRead)
            return PortStatus::failure ("injected read failure");
        return inner.seek (h, offset);
    }

private:
    gc::core::io::IFileAccessPort& inner;
};

// A5 (F3): an observing FS wrapper that records every port call as
// (kind, path), so two threads' file-event order can be asserted. Handle-only
// calls (write/read/flush/close/seek) are resolved to a path through the
// handle→path map filled in open/openExclusiveCreate. onEvent is invoked
// OUTSIDE the record mutex — a parked callback must block nobody.
class EventFs final : public gc::core::io::IFileAccessPort
{
public:
    struct Event
    {
        gc::String kind;
        gc::String path;
    };

    explicit EventFs (gc::core::io::IFileAccessPort& innerIn) : inner (innerIn) {}

    std::function<void (const gc::String& path)> onEvent;

    [[nodiscard]] std::size_t eventCount() const
    {
        const std::lock_guard<std::mutex> lock (mutex);
        return events_.size();
    }

    [[nodiscard]] std::vector<Event> events() const
    {
        const std::lock_guard<std::mutex> lock (mutex);
        return events_;
    }

    [[nodiscard]] PortStatus open (const gc::String& p, FileAccessMode m, FileHandle& h) override
    {
        const auto s = inner.open (p, m, h);
        if (s.ok)
            paths[h] = p;
        record ("open", p);
        return s;
    }

    [[nodiscard]] PortStatus read (FileHandle h, void* d, std::size_t n, std::size_t& r) override
    {
        const auto s = inner.read (h, d, n, r);
        record ("read", pathFor (h));
        return s;
    }

    [[nodiscard]] PortStatus write (FileHandle h, const void* s, std::size_t n) override
    {
        const auto status = inner.write (h, s, n);
        record ("write", pathFor (h));
        return status;
    }

    [[nodiscard]] PortStatus close (FileHandle h) override
    {
        const auto s = inner.close (h);
        record ("close", pathFor (h));
        paths.erase (h);
        return s;
    }

    [[nodiscard]] PortStatus enumerate (const gc::String& p, std::vector<gc::String>& o) override
    {
        const auto s = inner.enumerate (p, o);
        record ("enumerate", p);
        return s;
    }

    [[nodiscard]] PortStatus flush (FileHandle h) override
    {
        const auto s = inner.flush (h);
        record ("flush", pathFor (h));
        return s;
    }

    [[nodiscard]] PortStatus exists (const gc::String& p, bool& e) override
    {
        const auto s = inner.exists (p, e);
        record ("exists", p);
        return s;
    }

    [[nodiscard]] PortStatus entryType (const gc::String& p, gc::core::io::EntryType& t) override
    {
        const auto s = inner.entryType (p, t);
        record ("entryType", p);
        return s;
    }

    [[nodiscard]] PortStatus rename (const gc::String& from, const gc::String& to) override
    {
        const auto s = inner.rename (from, to);
        record ("rename", to);
        return s;
    }

    [[nodiscard]] PortStatus remove (const gc::String& p) override
    {
        const auto s = inner.remove (p);
        record ("remove", p);
        return s;
    }

    [[nodiscard]] PortStatus openExclusiveCreate (const gc::String& p, FileHandle& h) override
    {
        const auto s = inner.openExclusiveCreate (p, h);
        if (s.ok)
            paths[h] = p;
        record ("openExclusiveCreate", p);
        return s;
    }

    [[nodiscard]] PortStatus seek (FileHandle h, std::int64_t offset) override
    {
        const auto s = inner.seek (h, offset);
        record ("seek", pathFor (h));
        return s;
    }

private:
    void record (const char* kind, const gc::String& path)
    {
        {
            const std::lock_guard<std::mutex> lock (mutex);
            events_.push_back (Event { kind, path });
        }
        if (onEvent)
            onEvent (path);
    }

    [[nodiscard]] gc::String pathFor (FileHandle h) const
    {
        const std::lock_guard<std::mutex> lock (mutex);
        const auto it = paths.find (h);
        return it == paths.end() ? gc::String() : it->second;
    }

    gc::core::io::IFileAccessPort& inner;
    mutable std::mutex mutex;
    std::vector<Event> events_;
    std::map<FileHandle, gc::String> paths;
};

// Captures every log line so the tests can assert the visible-reason behaviour.
class LogRecorder final : public gc::core::io::IPlatformServicesPort
{
public:
    void log (gc::core::io::LogSeverity severity, const gc::String& message) override
    {
        entries.emplace_back (severity, message);
    }

    [[nodiscard]] gc::String appDataDirectory() const override { return appData; }

    [[nodiscard]] bool hasLine (const gc::String& fragment) const
    {
        for (const auto& [severity, message] : entries)
            if (message.contains (fragment))
                return true;
        return false;
    }

    gc::String appData;
    std::vector<std::pair<gc::core::io::LogSeverity, gc::String>> entries;
};
} // namespace gc::testsupport

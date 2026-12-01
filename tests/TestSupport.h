#pragma once

// Shared core-test harness: the failure-injecting FS wrapper, the log recorder,
// and the small file helpers. Extracted verbatim from ProjectTests.cpp at story 4
// so LibraryTests.cpp reuses the same harness (the story-4 Code Map's "reuse"
// call) instead of forking it. Header-only; each TU keeps its own scratch-dir
// prefix wrapper.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/PortStatus.h"
#include "project/ProjectDoc.h"

namespace gc::testsupport
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

// A unique scratch directory per test under a per-TU prefix.
inline juce::File scratchDirUnder (const char* prefix, const char* name)
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile (juce::String (prefix) + name);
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
inline std::vector<char> readFileBytes (gc::core::io::IFileAccessPort& fs, const juce::String& path)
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
    juce::ignoreUnused (fs.close (handle));
    return bytes;
}

// A write helper for fixture bytes (exercises the port, like the reader).
inline bool writeFileBytes (gc::core::io::IFileAccessPort& fs, const juce::String& path, const void* bytes, std::size_t numBytes)
{
    FileHandle handle = kInvalidFileHandle;
    if (! fs.open (path, FileAccessMode::write, handle).ok)
        return false;
    const bool wrote = fs.write (handle, bytes, numBytes).ok;
    const bool flushed = fs.flush (handle).ok;
    const bool closed = fs.close (handle).ok;
    return wrote && flushed && closed;
}

inline bool fileExists (gc::core::io::IFileAccessPort& fs, const juce::String& path)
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

    [[nodiscard]] PortStatus open (const juce::String& p, FileAccessMode m, FileHandle& h) override { return inner.open (p, m, h); }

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
    [[nodiscard]] PortStatus enumerate (const juce::String& p, std::vector<juce::String>& o) override { return inner.enumerate (p, o); }
    [[nodiscard]] PortStatus exists (const juce::String& p, bool& e) override { return inner.exists (p, e); }
    [[nodiscard]] PortStatus entryType (const juce::String& p, gc::core::io::EntryType& t) override { return inner.entryType (p, t); }
    [[nodiscard]] PortStatus remove (const juce::String& p) override { return inner.remove (p); }
    [[nodiscard]] PortStatus openExclusiveCreate (const juce::String& p, FileHandle& h) override { return inner.openExclusiveCreate (p, h); }

    [[nodiscard]] PortStatus flush (FileHandle h) override
    {
        if (failFlush)
            return PortStatus::failure ("injected flush failure");
        return inner.flush (h);
    }

    [[nodiscard]] PortStatus rename (const juce::String& from, const juce::String& to) override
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

// Captures every log line so the tests can assert the visible-reason behaviour.
class LogRecorder final : public gc::core::io::IPlatformServicesPort
{
public:
    void log (gc::core::io::LogSeverity severity, const juce::String& message) override
    {
        entries.emplace_back (severity, message);
    }

    [[nodiscard]] juce::String appDataDirectory() const override { return appData; }

    [[nodiscard]] bool hasLine (const juce::String& fragment) const
    {
        for (const auto& [severity, message] : entries)
            if (message.contains (fragment))
                return true;
        return false;
    }

    juce::String appData;
    std::vector<std::pair<gc::core::io::LogSeverity, juce::String>> entries;
};
} // namespace gc::testsupport

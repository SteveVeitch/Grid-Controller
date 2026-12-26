// Story-3 ledger settle (b): the AppFsAdapter's story-3 surface — the write/read
// round trip, rename atomicity, the exclusive-create lock protocol with stale
// takeover, flush status, and remove — proven on the device, not just by log
// lines. The POSIX adapter cannot run in gc_core_tests (that links the Windows
// PlainFsAdapter), so this minimal executable is built by the Android shell's
// CMake and driven over adb:
//
//   adb push <gradle cxx output>/appfs_adapter_tests /data/local/tmp/
//   adb shell chmod 755 /data/local/tmp/appfs_adapter_tests
//   adb shell /data/local/tmp/appfs_adapter_tests      (exit 0 = all legs pass)
//
// It links only gc_core (juce_core) and touches no JNI-dependent JUCE API: the
// fixtures live under /data/local/tmp (adb-shell writable), never under an app
// context. Every leg prints PASS/FAIL; the process exit code is 0 only when all
// legs pass, so an adb run is assertable, not just observable.
//
// JVM-less constraint (measured on the device): juce's ANDROID-only
// FileOutputStream::flushInternal() refreshes MediaStore metadata through JNI
// (SingleMediaScanner), which needs the app context — a standalone executable
// segfaults on it. flush() and close()-on-a-write-handle therefore crash JVM-less
// (close always flushes writers — that is story-3's contract). This executable
// avoids both: write handles end by scoped-adapter destruction, whose destructor
// path (flushBuffer + closeHandle) is pure POSIX and lands the buffered bytes;
// flush status is exercised on its refusal paths and on read handles. The
// write-handle flush/close status runs on-device inside the app — the story-4
// consume smoke's saves exercise it (green in logcat).

#include <juce_core/juce_core.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "AppFsAdapter.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "base/String.h"
#include "base/Time.h"
#include "ToolkitTextBridge.h"

namespace
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

int legsRun = 0;
int legsFailed = 0;

void leg (bool ok, const char* name, const gc::String& detail = {})
{
    ++legsRun;
    if (ok)
        std::printf ("PASS %s\n", name);
    else
    {
        ++legsFailed;
        std::printf ("FAIL %s: %s\n", name, detail.toRawUTF8());
    }
    std::fflush (stdout);
}

// Writes fixture bytes through the port and ends the handle by adapter
// destruction (the JVM-less constraint above — never close() a write handle
// here). The bytes are on disk once `writer` is destroyed.
bool writeFixture (const gc::String& path, const void* bytes, std::size_t numBytes)
{
    gc::shell::android::AppFsAdapter writer;
    FileHandle handle = kInvalidFileHandle;
    if (! writer.open (path, FileAccessMode::write, handle).ok)
        return false;
    return writer.write (handle, bytes, numBytes).ok;
}   // scoped destruction: flushBuffer + closeHandle (POSIX), bytes on disk

// Reads the whole file; a port refusal surfaces in outReason (a device-side
// read failure must fail the leg with its reason, never masquerade as a short
// read).
std::vector<char> readFileBytes (gc::shell::android::AppFsAdapter& fs, const gc::String& path, gc::String& outReason)
{
    outReason = {};
    std::vector<char> bytes;
    FileHandle handle = kInvalidFileHandle;
    if (auto s = fs.open (path, FileAccessMode::read, handle); ! s.ok)
    {
        outReason = s.reason;
        return bytes;
    }
    char chunk[4096];
    for (;;)
    {
        std::size_t got = 0;
        const auto s = fs.read (handle, chunk, sizeof (chunk), got);
        if (! s.ok)
        {
            outReason = s.reason;
            break;
        }
        if (got == 0)
            break;
        bytes.insert (bytes.end(), chunk, chunk + got);
    }
    if (auto s = fs.close (handle); ! s.ok && outReason.isEmpty())
        outReason = s.reason; // read handles: close is POSIX-only, safe
    return bytes;
}

bool fileExists (gc::shell::android::AppFsAdapter& fs, const gc::String& path)
{
    bool exists = false;
    return fs.exists (path, exists).ok && exists;
}
} // namespace

int main()
{
    setvbuf (stdout, nullptr, _IONBF, 0);

    const gc::String root = "/data/local/tmp/gc-appfs-tests-" + gc::String ((std::int64_t) gc::Time::currentTimeMillis());
    const juce::File rootDir (gc::toolkitText (root));
    if (! rootDir.createDirectory().wasOk())
    {
        std::printf ("FAIL workspace: could not create %s\n", root.toRawUTF8());
        return 1;
    }

    // Write/read round trip through the port: the write lands via the scoped
    // adapter's destructor, the read back goes through a fresh instance (a
    // true cross-instance round trip, like the story-3 reopen legs).
    {
        const auto file = rootDir.getChildFile ("roundtrip.bin");
        const char payload[] = "appfs round trip bytes";
        const bool written = writeFixture (gc::toolkitFullPath (file), payload, sizeof (payload) - 1);

        gc::shell::android::AppFsAdapter reader;
        gc::String readReason;
        const auto readBack = written ? readFileBytes (reader, gc::toolkitFullPath (file), readReason) : std::vector<char>();
        leg (written && readReason.isEmpty() && readBack.size() == sizeof (payload) - 1
                 && std::memcmp (readBack.data(), payload, readBack.size()) == 0,
             "write-read round trip", readReason);
    }

    // Flush status: a read handle flushes ok (nothing buffered); an unknown
    // handle refuses with a visible reason. (A write handle's flush runs juce's
    // JNI MediaScanner refresh — app-context only; see the header note.)
    {
        const auto file = rootDir.getChildFile ("flush.bin");
        writeFixture (gc::toolkitFullPath (file), "x", 1);

        gc::shell::android::AppFsAdapter fs;
        FileHandle readHandle = kInvalidFileHandle;
        const bool opened = fs.open (gc::toolkitFullPath (file), FileAccessMode::read, readHandle).ok;
        const bool readFlush = opened && fs.flush (readHandle).ok;
        const bool readClosed = fs.close (readHandle).ok;
        const auto refused = fs.flush (kInvalidFileHandle);
        leg (opened && readFlush && readClosed && ! refused.ok && refused.reason.isNotEmpty(), "flush status", refused.reason);
    }

    // Rename: plain move, then atomic replace over an existing target.
    {
        const auto fileA = rootDir.getChildFile ("rename-a.bin");
        const auto fileB = rootDir.getChildFile ("rename-b.bin");
        const auto fileC = rootDir.getChildFile ("rename-c.bin");
        writeFixture (gc::toolkitFullPath (fileA), "aaa", 3);
        writeFixture (gc::toolkitFullPath (fileB), "bbb", 3);

        gc::shell::android::AppFsAdapter fs;
        const bool plain = fs.rename (gc::toolkitFullPath (fileA), gc::toolkitFullPath (fileC)).ok;
        const bool aGone = ! fileExists (fs, gc::toolkitFullPath (fileA));
        gc::String cReason, bReason;
        const bool cHasA = readFileBytes (fs, gc::toolkitFullPath (fileC), cReason).size() == 3 && cReason.isEmpty();

        const bool replace = fs.rename (gc::toolkitFullPath (fileC), gc::toolkitFullPath (fileB)).ok;
        const bool cGone = ! fileExists (fs, gc::toolkitFullPath (fileC));
        const auto bBytes = readFileBytes (fs, gc::toolkitFullPath (fileB), bReason);
        const bool bHasC = bReason.isEmpty() && bBytes.size() == 3 && bBytes[0] == 'a';

        // The rename must be a single atomic replace, never delete-then-move;
        // a missing source refuses visibly (POSIX semantics preserved).
        const bool missingRefused = ! fs.rename (gc::toolkitFullPath (fileA), gc::toolkitFullPath (fileB)).ok;

        leg (plain && aGone && cHasA && replace && cGone && bHasC && missingRefused,
             "rename atomic replace", cReason + " " + bReason);
    }

    // Exclusive-create lock protocol: live-holder refusal, release, stale takeover.
    {
        const auto lockFile = rootDir.getChildFile ("proj.gcp.lock");
        gc::shell::android::AppFsAdapter instanceA;

        FileHandle handleA = kInvalidFileHandle;
        const bool acquired = instanceA.openExclusiveCreate (gc::toolkitFullPath (lockFile), handleA).ok && handleA != kInvalidFileHandle;

        gc::shell::android::AppFsAdapter instanceB;
        FileHandle handleB = kInvalidFileHandle;
        const auto refused = instanceB.openExclusiveCreate (gc::toolkitFullPath (lockFile), handleB);
        const bool liveRefused = ! refused.ok && refused.reason.contains ("locked by another instance") && handleB == kInvalidFileHandle;

        const bool released = instanceA.close (handleA).ok && instanceA.remove (gc::toolkitFullPath (lockFile)).ok;
        const bool reacquired = instanceB.openExclusiveCreate (gc::toolkitFullPath (lockFile), handleB).ok;
        const bool closedB = instanceB.close (handleB).ok; // leaves the lock file in place (the stale shape)

        // Stale takeover: the file exists but no live process holds the flock.
        gc::shell::android::AppFsAdapter instanceC;
        FileHandle handleC = kInvalidFileHandle;
        const bool takeover = instanceC.openExclusiveCreate (gc::toolkitFullPath (lockFile), handleC).ok;
        const bool closedC = instanceC.close (handleC).ok;

        leg (acquired && liveRefused && released && reacquired && closedB && takeover && closedC,
             "exclusive-create lock + stale takeover", refused.reason);
    }

    // Remove: existing removes; missing refuses visibly.
    {
        const auto file = rootDir.getChildFile ("remove-me.bin");
        writeFixture (gc::toolkitFullPath (file), "x", 1);

        gc::shell::android::AppFsAdapter fs;
        const bool removed = fs.remove (gc::toolkitFullPath (file)).ok && ! fileExists (fs, gc::toolkitFullPath (file));
        const auto refused = fs.remove (gc::toolkitFullPath (file));
        leg (removed && ! refused.ok && refused.reason.contains ("remove-me.bin"), "remove", refused.reason);
    }

    rootDir.deleteRecursively();

    std::printf ("%d legs, %d failed\n", legsRun, legsFailed);
    return legsFailed == 0 ? 0 : 1;
}

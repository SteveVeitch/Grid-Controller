// Story 3 core tests: the IFileAccessPort atomicity extensions and the AD-11
// lock protocol, the versioned container (AD-9), the bounded inverse-diff undo
// stack (AD-10) with its quiescence gate (AD-17), the relink report, and the
// process-death restore. Runs through the real PlainFsAdapter TU (the shell's
// own adapter — established story-1 precedent) and a small failure-injecting
// wrapper for the atomic-save matrix rows. No audio device, no platform code
// inside the core.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/PortStatus.h"
#include "PlainFsAdapter.h"
#include "project/AtomicFile.h"
#include "project/Container.h"
#include "project/LibraryIndex.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"

namespace
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;
using gc::core::project::ProjectDoc;
using gc::core::project::Track;

// A unique scratch directory per test.
juce::File scratchDir (const char* name)
{
    const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                         .getChildFile (juce::String ("gc-story3-") + name);
    dir.deleteRecursively();
    dir.createDirectory();
    return dir;
}

Track makeTrack (std::int64_t id, const char* name)
{
    Track track;
    track.id = id;
    track.name = name;
    return track;
}

// A read-all helper for byte-for-byte file comparisons in the tests.
std::vector<char> readFileBytes (gc::core::io::IFileAccessPort& fs, const juce::String& path)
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

bool fileExists (gc::core::io::IFileAccessPort& fs, const juce::String& path)
{
    bool exists = false;
    return fs.exists (path, exists).ok && exists;
}

// Forwards everything to a real adapter; single failure points make the
// flush/rename matrix rows injectable.
class InjectingFs final : public gc::core::io::IFileAccessPort
{
public:
    explicit InjectingFs (gc::core::io::IFileAccessPort& innerIn)
        : inner (innerIn) {}

    bool failFlush = false;
    bool failRename = false;
    bool failClose = false;

    [[nodiscard]] PortStatus open (const juce::String& p, FileAccessMode m, FileHandle& h) override { return inner.open (p, m, h); }
    [[nodiscard]] PortStatus read (FileHandle h, void* d, std::size_t n, std::size_t& r) override { return inner.read (h, d, n, r); }
    [[nodiscard]] PortStatus write (FileHandle h, const void* s, std::size_t n) override { return inner.write (h, s, n); }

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
} // namespace

//==============================================================================
// FS port extensions: flush-with-status, exists, entry type, rename, remove.
//==============================================================================

TEST_CASE ("FS port extensions: exists, entry type, rename over existing, remove")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("fs-extensions");
    const auto fileA = dir.getChildFile ("a.txt");
    const auto fileB = dir.getChildFile ("b.txt");
    const auto fileC = dir.getChildFile ("c.txt");

    bool exists = true;
    CHECK (fs.exists (fileA.getFullPathName(), exists).ok);
    CHECK_FALSE (exists);

    gc::core::io::EntryType type = gc::core::io::EntryType::file;
    CHECK (fs.entryType (fileA.getFullPathName(), type).ok);
    CHECK (type == gc::core::io::EntryType::none);

    // Create A ("aaa") and B ("bbb") through the port.
    for (const auto* text : { &fileA, &fileB })
    {
        FileHandle handle = kInvalidFileHandle;
        REQUIRE (fs.open (text->getFullPathName(), FileAccessMode::write, handle).ok);
        REQUIRE (fs.write (handle, text->getFileName().toRawUTF8(), 3).ok);
        CHECK (fs.flush (handle).ok);
        CHECK (fs.close (handle).ok);
    }

    CHECK (fs.exists (fileA.getFullPathName(), exists).ok);
    CHECK (exists);
    CHECK (fs.entryType (fileA.getFullPathName(), type).ok);
    CHECK (type == gc::core::io::EntryType::file);
    CHECK (fs.entryType (dir.getFullPathName(), type).ok);
    CHECK (type == gc::core::io::EntryType::directory);

    // Plain rename: A -> C, A gone, C carries A's bytes.
    CHECK (fs.rename (fileA.getFullPathName(), fileC.getFullPathName()).ok);
    CHECK_FALSE (fileExists (fs, fileA.getFullPathName()));
    CHECK (fileExists (fs, fileC.getFullPathName()));

    // Atomic replace: C renamed over B — B has C's bytes afterwards.
    CHECK (fs.rename (fileC.getFullPathName(), fileB.getFullPathName()).ok);
    CHECK_FALSE (fileExists (fs, fileC.getFullPathName()));
    const auto bytes = readFileBytes (fs, fileB.getFullPathName());
    REQUIRE (bytes.size() == 3);
    CHECK (std::memcmp (bytes.data(), "a.txt", 3) == 0);

    // Refusals are visible and name the path.
    CHECK_FALSE (fs.rename (fileC.getFullPathName(), fileB.getFullPathName()).ok);
    CHECK_FALSE (fs.remove (fileC.getFullPathName()).ok); // missing
    CHECK (fs.remove (fileB.getFullPathName()).ok);
    CHECK_FALSE (fileExists (fs, fileB.getFullPathName()));

    FileHandle handle = kInvalidFileHandle;
    CHECK_FALSE (fs.flush (kInvalidFileHandle).ok);
    CHECK_FALSE (fs.flush (handle).ok); // kInvalidFileHandle == 0

    dir.deleteRecursively();
}

TEST_CASE ("AD-11 lock protocol: second instance refused, read-only open succeeds, stale lock taken over")
{
    gc::shell::windows::PlainFsAdapter fsInstanceA;
    gc::shell::windows::PlainFsAdapter fsInstanceB;
    const auto dir = scratchDir ("lock-protocol");
    const auto lockFile = dir.getChildFile ("proj.gcp.lock");

    FileHandle handleA = kInvalidFileHandle;
    REQUIRE (fsInstanceA.openExclusiveCreate (lockFile.getFullPathName(), handleA).ok);
    REQUIRE (handleA != kInvalidFileHandle);

    // The second instance's write-open (lock acquisition) is refused, visibly.
    FileHandle handleB = kInvalidFileHandle;
    PortStatus refused = fsInstanceB.openExclusiveCreate (lockFile.getFullPathName(), handleB);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.isNotEmpty());
    CHECK (refused.reason.contains ("locked by another instance"));
    CHECK (handleB == kInvalidFileHandle);

    // A read-only open of a project file still succeeds while the lock is held.
    const auto project = dir.getChildFile ("proj.gcp");
    {
        FileHandle writeHandle = kInvalidFileHandle;
        REQUIRE (fsInstanceA.open (project.getFullPathName(), FileAccessMode::write, writeHandle).ok);
        REQUIRE (fsInstanceA.write (writeHandle, "container bytes", 15).ok);
        REQUIRE (fsInstanceA.close (writeHandle).ok);
    }
    FileHandle readHandle = kInvalidFileHandle;
    CHECK (fsInstanceB.open (project.getFullPathName(), FileAccessMode::read, readHandle).ok);
    CHECK (fsInstanceB.close (readHandle).ok);

    // Releasing the lock: the handle closes, the holder removes the file, and the
    // other instance can then acquire it.
    CHECK (fsInstanceA.close (handleA).ok);
    CHECK (fsInstanceA.remove (lockFile.getFullPathName()).ok);
    CHECK (fsInstanceB.openExclusiveCreate (lockFile.getFullPathName(), handleB).ok);

    // A lock file left behind by a dead process (no live handle) is taken over.
    CHECK (fsInstanceB.close (handleB).ok); // leaves the lock file in place
    FileHandle handleC = kInvalidFileHandle;
    CHECK (fsInstanceA.openExclusiveCreate (lockFile.getFullPathName(), handleC).ok);
    CHECK (fsInstanceA.close (handleC).ok);

    dir.deleteRecursively();
}

//==============================================================================
// AD-9: atomic saves — flush and rename failures leave the original intact.
//==============================================================================

TEST_CASE ("atomic save: a flush or rename failure keeps the original file intact and removes the temp")
{
    gc::shell::windows::PlainFsAdapter realFs;
    InjectingFs fs (realFs);
    const auto dir = scratchDir ("atomic-save");
    const auto file = dir.getChildFile ("proj.gcp");
    const auto temp = dir.getChildFile ("proj.gcp.tmp");

    ProjectDoc doc;
    doc.tempoMilliBpm = 120000;
    doc.tracks.push_back (makeTrack (1, "Kick"));

    REQUIRE (gc::core::project::Container::save (fs, file.getFullPathName(), doc, nullptr).ok);
    const auto originalBytes = readFileBytes (fs, file.getFullPathName());
    REQUIRE (originalBytes.size() > 0);

    // Flush failure: the refusal names the logical path and the operation; the
    // original file is intact and no partial temp is left behind.
    doc.tempoMilliBpm = 132000;
    fs.failFlush = true;
    const auto flushRefusal = gc::core::project::Container::save (fs, file.getFullPathName(), doc, nullptr);
    CHECK_FALSE (flushRefusal.ok);
    CHECK (flushRefusal.reason.contains ("proj.gcp"));
    CHECK (flushRefusal.reason.contains ("flush"));
    fs.failFlush = false;

    CHECK (readFileBytes (fs, file.getFullPathName()) == originalBytes);
    CHECK_FALSE (fileExists (fs, temp.getFullPathName()));

    // Rename failure: same guarantees on the rename arm.
    fs.failRename = true;
    const auto renameRefusal = gc::core::project::Container::save (fs, file.getFullPathName(), doc, nullptr);
    CHECK_FALSE (renameRefusal.ok);
    CHECK (renameRefusal.reason.contains ("proj.gcp"));
    CHECK (renameRefusal.reason.contains ("rename"));
    fs.failRename = false;

    CHECK (readFileBytes (fs, file.getFullPathName()) == originalBytes);
    CHECK_FALSE (fileExists (fs, temp.getFullPathName()));

    // Without injection the modified doc replaces the original.
    REQUIRE (gc::core::project::Container::save (fs, file.getFullPathName(), doc, nullptr).ok);
    const auto replacedBytes = readFileBytes (fs, file.getFullPathName());
    CHECK (replacedBytes != originalBytes);
    CHECK (gc::core::project::writeAtomically (fs, file.getFullPathName(), juce::String ("x")).ok);

    dir.deleteRecursively();
}

//==============================================================================
// AD-9: the versioned container — round trip, version gate, relink report.
//==============================================================================

TEST_CASE ("container round trip: doc is identical after save and load")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("round-trip");
    const auto file = dir.getChildFile ("proj.gcp");

    ProjectDoc doc;
    doc.sampleRate = 48000;
    doc.tempoMilliBpm = 121500;
    Track kick = makeTrack (1, "Kick");
    kick.level = 85;
    kick.pan = -30;
    kick.sends.push_back ({ 1, 64 });
    kick.inserts.push_back ({ 0, "placeholder" });
    doc.tracks.push_back (kick);
    doc.tracks.push_back (makeTrack (2, "Snare"));
    doc.assets.push_back ({ juce::String::repeatedString ("a", 64) }); // opaque fixture hex (no import pipeline before story 4)
    doc.clips = juce::var();                          // placeholder sections survive the round trip

    REQUIRE (gc::core::project::Container::save (fs, file.getFullPathName(), doc, nullptr).ok);

    ProjectDoc loaded;
    juce::String reason;
    REQUIRE (gc::core::project::Container::load (fs, file.getFullPathName(), loaded, nullptr, reason).ok);
    CHECK (loaded == doc);
    CHECK (reason.isEmpty());

    dir.deleteRecursively();
}

TEST_CASE ("container version gate: an unknown format_version is refused naming found vs supported")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("version-gate");
    const auto file = dir.getChildFile ("proj.gcp");

    const juce::String newer = R"({ "format_version": 2, "sample_rate": 48000, "tempo": 120000, "tracks": [], "assets": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, file.getFullPathName(), newer).ok);

    ProjectDoc doc;
    juce::String reason;
    CHECK_FALSE (gc::core::project::Container::load (fs, file.getFullPathName(), doc, nullptr, reason).ok);
    CHECK (reason.contains ("2"));
    CHECK (reason.contains ("supported"));
    CHECK (reason.contains ("1"));

    // No format_version at all, and a non-JSON file, are refusals too.
    REQUIRE (gc::core::project::writeAtomically (fs, file.getFullPathName(), juce::String (R"({ "sample_rate": 48000 })")).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, file.getFullPathName(), doc, nullptr, reason).ok);
    CHECK (reason.isNotEmpty());

    REQUIRE (gc::core::project::writeAtomically (fs, file.getFullPathName(), juce::String ("this is not json")).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, file.getFullPathName(), doc, nullptr, reason).ok);
    CHECK (reason.isNotEmpty());

    dir.deleteRecursively();
}

TEST_CASE ("relink report: hashes resolve through the index or are listed as missing, never path-edited")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("relink");
    const juce::String hashA = juce::String::repeatedString ("a", 64);
    const juce::String hashUpper = juce::String::repeatedString ("A", 64); // case is never identity
    const juce::String hashB = juce::String::repeatedString ("b", 64);

    gc::core::project::LibraryIndex index;
    REQUIRE (index.registerHash (hashA, "kick one-shot").ok);
    REQUIRE (index.registerHash (hashUpper, "kick one-shot").ok); // same entry as hashA after canonicalization
    CHECK (index.lookup (hashUpper.toLowerCase()));

    ProjectDoc doc;
    doc.assets.push_back ({ hashA });
    doc.assets.push_back ({ hashB });

    const auto report = gc::core::project::Container::resolveAssets (doc, index);
    REQUIRE (report.resolvedHashes.size() == 1);
    CHECK (report.resolvedHashes[0] == hashA);
    REQUIRE (report.missingHashes.size() == 1);
    CHECK (report.missingHashes[0] == hashB);

    // The index round trips through the port and refuses foreign hashes visibly.
    const auto indexFile = dir.getChildFile ("library-index.json");
    REQUIRE (index.save (fs, indexFile.getFullPathName()).ok);
    gc::core::project::LibraryIndex loaded;
    REQUIRE (loaded.load (fs, indexFile.getFullPathName()).ok);
    CHECK (loaded.size() == 1);
    CHECK (loaded.lookup (hashA));
    CHECK_FALSE (loaded.lookup (hashB));
    CHECK (loaded.nameFor (hashA) == "kick one-shot");
    CHECK_FALSE (index.registerHash ("not-a-hash", "x").ok);    // A version-gated index load names found vs supported.
    const auto versioned = dir.getChildFile ("index-v9.json");
    REQUIRE (gc::core::project::writeAtomically (fs, versioned.getFullPathName(), juce::String (R"({ "format_version": 9, "entries": [] })")).ok);
    juce::String versionReason;
    auto versionRefusal = loaded.load (fs, versioned.getFullPathName());
    CHECK_FALSE (versionRefusal.ok);
    CHECK (versionRefusal.reason.contains ("9"));
    CHECK (versionRefusal.reason.contains ("supported"));

    dir.deleteRecursively();
}

//==============================================================================
// AD-10: the bounded multi-level inverse-diff undo stack.
//==============================================================================

TEST_CASE ("undo equivalence: n commands restore exactly through the inverse diffs")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    const ProjectDoc d0 = doc;
    CHECK (stack.push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);
    CHECK (stack.push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    CHECK (stack.push (std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 100, 0, 80, -20)).ok);
    CHECK (stack.push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (2, "Snare"))).ok);
    CHECK (stack.push (std::make_unique<gc::core::undo::RemoveTrackCommand> (makeTrack (2, "Snare"))).ok);

    const ProjectDoc d1 = doc;
    CHECK_FALSE (d1 == d0);
    CHECK (stack.depth() == 5);
    CHECK_FALSE (stack.canRedo());

    // Undo everything: the doc is back at d0, bit for bit.
    for (int i = 0; i < 5; ++i)
        CHECK (stack.undo().ok);
    CHECK_FALSE (stack.canUndo());
    CHECK (doc == d0);

    // Redo everything: d1 again, exactly.
    for (int i = 0; i < 5; ++i)
        CHECK (stack.redo().ok);
    CHECK_FALSE (stack.canRedo());
    CHECK (doc == d1);
}

TEST_CASE ("undo/redo at the stack ends: no-op with a visible reason, stack intact")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    auto emptyUndo = stack.undo();
    CHECK_FALSE (emptyUndo.ok);
    CHECK (emptyUndo.reason.isNotEmpty());
    CHECK_FALSE (stack.canRedo());
    CHECK (stack.depth() == 0);

    auto emptyRedo = stack.redo();
    CHECK_FALSE (emptyRedo.ok);
    CHECK (emptyRedo.reason.isNotEmpty());
    CHECK (stack.depth() == 0);

    // A refusal left no half-state: a command still lands cleanly afterwards.
    CHECK (stack.push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 140000)).ok);
    CHECK (stack.depth() == 1);
    CHECK (doc.tempoMilliBpm == 140000);
}

TEST_CASE ("the stack is bounded: the oldest entries drop, the depth stays at the constant")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    const int pushed = gc::core::kMaxUndoDepth + 5;
    for (int i = 0; i < pushed; ++i)
        REQUIRE (stack.push (std::make_unique<gc::core::undo::SetTempoCommand> (120000 + i, 120000 + i + 1)).ok);

    CHECK (stack.depth() == gc::core::kMaxUndoDepth);

    // Undoing everything the stack holds lands on the state after the 5 dropped
    // commands — the bounded history, not the initial state.
    for (int i = 0; i < gc::core::kMaxUndoDepth; ++i)
        CHECK (stack.undo().ok);
    CHECK (doc.tempoMilliBpm == 120000 + 5);
}

TEST_CASE ("a diff that no longer applies is refused visibly, never guessed")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    CHECK (stack.push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);

    doc.tempoMilliBpm = 999999; // mutated outside a command — an AD-10 violation the stack must catch
    auto refused = stack.undo();
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("no longer matches"));
    CHECK (doc.tempoMilliBpm == 999999); // untouched
}

//==============================================================================
// AD-17: quiescence gating and the persisted undo boundary.
//==============================================================================

TEST_CASE ("a save requested mid-command is deferred at the gate and applied at the next quiescent point")
{
    const auto dir = scratchDir ("quiescence");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();
    juce::File (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::ProjectController controller (fs, services);
    const auto project = dir.getChildFile ("proj.gcp");
    REQUIRE (controller.create (project.getFullPathName()).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);

    // A command is "mid-application": the gate is held by the test.
    controller.undo().gate().beginCommand();
    CHECK (controller.save().ok); // deferred, not refused

    CHECK_FALSE (fileExists (fs, project.getFullPathName()));
    CHECK (services.hasLine ("deferred at the quiescence gate"));

    // The command finishes; the next quiescent point (tick) applies the save.
    controller.undo().gate().endCommand();
    CHECK (controller.tick (10).ok);
    CHECK (fileExists (fs, project.getFullPathName()));
    CHECK (services.hasLine ("applying the explicit save deferred at the quiescence gate"));

    dir.deleteRecursively();
}

TEST_CASE ("container round trip restores the doc and the same undo/redo boundary")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("undo-boundary");
    const auto file = dir.getChildFile ("proj.gcp");

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 100, 0, 80, -20)).ok);
    REQUIRE (stack.undo().ok); // boundary: 2 undo entries, 1 redo entry

    REQUIRE (gc::core::project::Container::save (fs, file.getFullPathName(), doc, &stack).ok);

    // A fresh port-worth of bytes: new doc, new stack, restore the boundary.
    ProjectDoc loadedDoc;
    juce::var history;
    juce::String reason;
    REQUIRE (gc::core::project::Container::load (fs, file.getFullPathName(), loadedDoc, &history, reason).ok);
    CHECK (loadedDoc == doc);

    gc::core::undo::UndoStack restored (loadedDoc);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 2);
    CHECK (restored.redoDepth() == 1);

    // The restored boundary is live: redo replays the third command exactly.
    const ProjectDoc afterTwoCommands = [&]
    {
        ProjectDoc d;
        d.tempoMilliBpm = 132000;
        d.tracks.push_back (makeTrack (1, "Kick"));
        return d;
    }();
    CHECK (loadedDoc == afterTwoCommands);
    CHECK (restored.redo().ok);
    CHECK (loadedDoc.tempoMilliBpm == 120000 + 12000);
    CHECK (loadedDoc.tracks[0].level == 80);
    CHECK (loadedDoc.tracks[0].pan == -20);

    dir.deleteRecursively();
}

//==============================================================================
// CAP-1: process-death restore through the controller.
//==============================================================================

TEST_CASE ("kill mid-edit and relaunch: the last autosave restores as a complete, undo-consistent state")
{
    const auto dir = scratchDir ("restore");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();
    juce::File (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile ("proj.gcp");

    const ProjectDoc expectedAfterRestore = [&]
    {
        ProjectDoc d;
        d.tempoMilliBpm = 132000;
        d.tracks.push_back (makeTrack (1, "Kick"));
        return d;
    }();

    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.create (project.getFullPathName()).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        const ProjectDoc& liveDoc = controller.doc();
        juce::ignoreUnused (liveDoc);

        // No explicit save ever happens: the project file does not exist yet.
        controller.requestAutosave();
        CHECK (controller.tick (1000).ok);
        CHECK (fileExists (fs, controller.autosavePathFor (project.getFullPathName())));
        CHECK_FALSE (fileExists (fs, project.getFullPathName()));

        // "Process death": the controller is dropped without close() ceremony.
    }

    gc::core::project::ProjectController relaunched (fs, services);
    REQUIRE (relaunched.openOrRestore (project.getFullPathName()).ok);
    CHECK (relaunched.doc() == expectedAfterRestore);
    CHECK (relaunched.undo().depth() == 2);

    // The restored state is undo-consistent: the stack works.
    CHECK (relaunched.undo().undo().ok);
    CHECK (relaunched.doc().tracks.empty());
    CHECK (relaunched.undo().redo().ok);
    CHECK (relaunched.doc() == expectedAfterRestore);
    CHECK (services.hasLine ("restoring the last autosave"));

    // A stale partial temp beside the autosave is ignored and removed (logged).
    FileHandle staleHandle = kInvalidFileHandle;
    const auto staleTemp = juce::File (relaunched.autosavePathFor (project.getFullPathName()) + ".tmp");
    REQUIRE (fs.open (staleTemp.getFullPathName(), FileAccessMode::write, staleHandle).ok);
    REQUIRE (fs.write (staleHandle, "partial", 7).ok);
    REQUIRE (fs.close (staleHandle).ok);

    CHECK (relaunched.close().ok);
    gc::core::project::ProjectController third (fs, services);
    CHECK (third.openOrRestore (project.getFullPathName()).ok);
    CHECK_FALSE (fileExists (fs, staleTemp.getFullPathName()));
    CHECK (services.hasLine ("stale partial temp"));

    dir.deleteRecursively();
}

TEST_CASE ("an explicit save supersedes the autosave; save with no open project is refused visibly")
{
    const auto dir = scratchDir ("save-supersedes");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();
    juce::File (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile ("proj.gcp");

    gc::core::project::ProjectController controller (fs, services);
    CHECK_FALSE (controller.save().ok); // nothing open: a visible refusal
    REQUIRE (controller.create (project.getFullPathName()).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);

    controller.requestAutosave();
    REQUIRE (controller.tick (5).ok);
    const auto autosave = controller.autosavePathFor (project.getFullPathName());
    CHECK (fileExists (fs, autosave));

    REQUIRE (controller.save().ok);
    CHECK (fileExists (fs, project.getFullPathName()));
    CHECK_FALSE (fileExists (fs, autosave)); // the autosave was superseded
    CHECK_FALSE (controller.hasUnsavedChanges());

    dir.deleteRecursively();
}

TEST_CASE ("second instance: write-open refused naming the lock, read-only fallback works")
{
    const auto dir = scratchDir ("second-instance");
    LogRecorder servicesA, servicesB;
    servicesA.appData = dir.getChildFile ("appdata-a").getFullPathName();
    servicesB.appData = dir.getChildFile ("appdata-b").getFullPathName();
    juce::File (servicesA.appData).createDirectory();
    juce::File (servicesB.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fsA, fsB;
    const auto project = dir.getChildFile ("proj.gcp");

    gc::core::project::ProjectController first (fsA, servicesA);
    REQUIRE (first.create (project.getFullPathName()).ok);
    REQUIRE (first.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (first.save().ok);

    gc::core::project::ProjectController second (fsB, servicesB);
    auto refused = second.open (project.getFullPathName());
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("locked"));
    CHECK (servicesB.hasLine ("project lock refused"));

    // AD-11: the second instance opens read-only with a visible reason, and the
    // read-only controller refuses to save.
    REQUIRE (second.openReadonly (project.getFullPathName()).ok);
    CHECK (second.isReadOnly());
    CHECK (second.doc().tracks.size() == 1);
    CHECK_FALSE (second.save().ok);
    CHECK (servicesB.hasLine ("read-only"));

    // After the first instance releases the lock, the second can open for editing.
    CHECK (first.close().ok);
    gc::core::project::ProjectController third (fsB, servicesB);
    REQUIRE (third.open (project.getFullPathName()).ok);
    CHECK_FALSE (third.isReadOnly());

    dir.deleteRecursively();
}

TEST_CASE ("open relinks by hash through the app-scoped index and reports missing ones")
{
    const auto dir = scratchDir ("controller-relink");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();
    juce::File (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile ("proj.gcp");
    const juce::String hashPresent = juce::String::repeatedString ("a", 64);
    const juce::String hashMissing = juce::String::repeatedString ("b", 64);

    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.create (project.getFullPathName()).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        // No asset command exists until the library stories own one; the fixture
        // references are registered directly so the relink report has entries.
        controller.doc().assets.push_back ({ hashPresent });
        controller.doc().assets.push_back ({ hashMissing });
        REQUIRE (controller.save().ok);
        CHECK (controller.close().ok);
    }

    {
        gc::core::project::LibraryIndex index;
        REQUIRE (index.registerHash (hashPresent, "kick").ok);
        REQUIRE (index.save (fs, dir.getChildFile ("appdata").getChildFile ("library-index.json").getFullPathName()).ok);
    }

    gc::core::project::ProjectController reopened (fs, services);
    REQUIRE (reopened.open (project.getFullPathName()).ok);
    CHECK (reopened.relinkReport().resolvedHashes.size() == 1);
    CHECK (reopened.relinkReport().missingHashes.size() == 1);
    CHECK (services.hasLine (hashMissing));
    CHECK (services.hasLine ("never path-edited"));

    // No absolute paths anywhere in the container bytes (AD-9).
    const auto bytes = readFileBytes (fs, project.getFullPathName());
    const juce::String text = juce::String::fromUTF8 (bytes.data(), (int) bytes.size());
    CHECK_FALSE (text.contains (project.getFullPathName()));
    CHECK_FALSE (text.contains (services.appData));

    dir.deleteRecursively();
}

TEST_CASE ("the container always saves the build's current format_version")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("format-version");
    const auto file = dir.getChildFile ("proj.gcp");

    ProjectDoc doc;
    doc.formatVersion = 99; // mutated — the writer must not trust the doc's field
    REQUIRE (gc::core::project::Container::save (fs, file.getFullPathName(), doc, nullptr).ok);

    ProjectDoc loaded;
    juce::String reason;
    REQUIRE (gc::core::project::Container::load (fs, file.getFullPathName(), loaded, nullptr, reason).ok);
    CHECK (loaded.formatVersion == gc::core::project::kCurrentFormatVersion);

    dir.deleteRecursively();
}

TEST_CASE ("a container with invalid UTF-8 bytes is refused, never silently substituted")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("utf8");
    const auto file = dir.getChildFile ("proj.gcp");

    FileHandle handle = kInvalidFileHandle;
    REQUIRE (fs.open (file.getFullPathName(), FileAccessMode::write, handle).ok);
    const std::uint8_t invalid[] = { 0x7B, 0x22, 0x61, 0x22, 0x3A, 0xFF, 0xFE, 0x7D };
    REQUIRE (fs.write (handle, invalid, sizeof (invalid)).ok);
    REQUIRE (fs.close (handle).ok);

    ProjectDoc doc;
    juce::String reason;
    CHECK_FALSE (gc::core::project::Container::load (fs, file.getFullPathName(), doc, nullptr, reason).ok);
    CHECK (reason.contains ("UTF-8"));
    CHECK (reason.contains ("proj.gcp"));

    dir.deleteRecursively();
}

TEST_CASE ("atomic save refuses a logical path that already ends in the temp suffix")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("tmp-suffix");
    const auto file = dir.getChildFile ("proj.gcp.tmp"); // collides with its own temp path

    auto refused = gc::core::project::writeAtomically (fs, file.getFullPathName(), juce::String ("x"));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("temp suffix"));
    CHECK_FALSE (fileExists (fs, file.getFullPathName())); // the sibling was never touched

    dir.deleteRecursively();
}

TEST_CASE ("atomic save: an injected close failure refuses, original intact, temp removed")
{
    gc::shell::windows::PlainFsAdapter realFs;
    InjectingFs fs (realFs);
    const auto dir = scratchDir ("atomic-close");
    const auto file = dir.getChildFile ("proj.gcp");
    const auto temp = dir.getChildFile ("proj.gcp.tmp");

    ProjectDoc doc;
    REQUIRE (gc::core::project::Container::save (fs, file.getFullPathName(), doc, nullptr).ok);
    const auto originalBytes = readFileBytes (fs, file.getFullPathName());

    doc.tempoMilliBpm = 132000;
    fs.failClose = true;
    const auto refusal = gc::core::project::Container::save (fs, file.getFullPathName(), doc, nullptr);
    CHECK_FALSE (refusal.ok);
    CHECK (refusal.reason.contains ("proj.gcp"));
    CHECK (refusal.reason.contains ("close"));
    fs.failClose = false;

    CHECK (readFileBytes (fs, file.getFullPathName()) == originalBytes);
    CHECK_FALSE (fileExists (fs, temp.getFullPathName()));

    dir.deleteRecursively();
}

TEST_CASE ("readAllUtf8's load guard is injectable and refuses oversized reads")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("read-guard");
    const auto file = dir.getChildFile ("proj.gcp");
    REQUIRE (gc::core::project::Container::save (fs, file.getFullPathName(), ProjectDoc {}, nullptr).ok);

    juce::String text;
    auto refused = gc::core::project::readAllUtf8 (fs, file.getFullPathName(), text, 16);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("load guard"));

    // The default (core budget) passes for the same file.
    CHECK (gc::core::project::readAllUtf8 (fs, file.getFullPathName(), text).ok);

    dir.deleteRecursively();
}

TEST_CASE ("a persisted history with an unknown op is refused visibly and leaves the stack intact")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);

    auto* history = new juce::DynamicObject();
    auto* entry = new juce::DynamicObject();
    entry->setProperty ("op", "futureOp");
    entry->setProperty ("record", juce::var (new juce::DynamicObject()));
    juce::Array<juce::var> entries;
    entries.add (juce::var (entry));
    history->setProperty ("entries", entries);
    history->setProperty ("redo", juce::Array<juce::var>());

    juce::String reason;
    CHECK_FALSE (stack.restoreHistory (juce::var (history), reason).ok);
    CHECK (reason.contains ("unknown undo op"));
    CHECK (stack.depth() == 1); // the refused restore changed nothing
}

TEST_CASE ("dirty tracking counts undo/redo: an undone edit is unsaved and autosaves")
{
    const auto dir = scratchDir ("revision-dirty");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();
    juce::File (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile ("proj.gcp");

    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.create (project.getFullPathName()).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (controller.save().ok);
    CHECK_FALSE (controller.hasUnsavedChanges());

    REQUIRE (controller.undo().undo().ok); // the doc now diverges from disk
    CHECK (controller.hasUnsavedChanges());

    controller.requestAutosave();
    REQUIRE (controller.tick (5).ok); // the autosave captures the undone state
    CHECK_FALSE (controller.hasUnsavedChanges());

    dir.deleteRecursively();
}

TEST_CASE ("openOrRestore prefers the newer autosave and falls back visibly when it is corrupt")
{
    const auto dir = scratchDir ("restore-policy");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();
    juce::File (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile ("proj.gcp");

    const ProjectDoc savedState = [&]
    {
        ProjectDoc d;
        d.tracks.push_back (makeTrack (1, "Kick"));
        return d;
    }();
    const ProjectDoc newerState = [&]
    {
        ProjectDoc d;
        d.tempoMilliBpm = 140000;
        d.tracks.push_back (makeTrack (1, "Kick"));
        return d;
    }();

    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.create (project.getFullPathName()).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        REQUIRE (controller.save().ok); // the project file holds savedState
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 140000)).ok); // newer, unsaved
        controller.requestAutosave();
        REQUIRE (controller.tick (10).ok); // the autosave holds newerState
        CHECK (fileExists (fs, project.getFullPathName()));
        CHECK (fileExists (fs, controller.autosavePathFor (project.getFullPathName())));
    }

    // Both files exist, the autosave newer: it wins, and the source is logged.
    {
        gc::core::project::ProjectController relaunched (fs, services);
        REQUIRE (relaunched.openOrRestore (project.getFullPathName()).ok);
        CHECK (relaunched.doc() == newerState);
        CHECK (services.hasLine ("restoring the last autosave"));
    }

    // A corrupt autosave: the project file is the visible fallback.
    const auto autosavePath = gc::core::project::ProjectController::autosavePathFor (services, project.getFullPathName());
    REQUIRE (gc::core::project::writeAtomically (fs, autosavePath, juce::String ("corrupt bytes")).ok);
    {
        gc::core::project::ProjectController relaunched (fs, services);
        REQUIRE (relaunched.openOrRestore (project.getFullPathName()).ok);
        CHECK (relaunched.doc() == savedState);
        CHECK (services.hasLine ("falling back to the project file"));
    }

    dir.deleteRecursively();
}

TEST_CASE ("a controller refuses create/open while a project is already open")
{
    const auto dir = scratchDir ("already-open");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();
    juce::File (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.create (dir.getChildFile ("a.gcp").getFullPathName()).ok);

    auto secondCreate = controller.create (dir.getChildFile ("b.gcp").getFullPathName());
    CHECK_FALSE (secondCreate.ok);
    CHECK (secondCreate.reason.contains ("already open"));

    auto secondOpen = controller.open (dir.getChildFile ("a.gcp").getFullPathName());
    CHECK_FALSE (secondOpen.ok);
    CHECK (secondOpen.reason.contains ("already open"));

    dir.deleteRecursively();
}

TEST_CASE ("same-named projects in different directories get distinct autosave slots")
{
    const auto dir = scratchDir ("autosave-slots");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();

    const auto pathA = dir.getChildFile ("nestedA").getChildFile ("proj.gcp").getFullPathName();
    const auto pathB = dir.getChildFile ("nestedB").getChildFile ("proj.gcp").getFullPathName();
    CHECK (gc::core::project::ProjectController::autosavePathFor (services, pathA)
           != gc::core::project::ProjectController::autosavePathFor (services, pathB));

    dir.deleteRecursively();
}

TEST_CASE ("a backward clock jump resyncs the autosave clock instead of stalling it")
{
    const auto dir = scratchDir ("clock-jump");
    LogRecorder services;
    services.appData = dir.getChildFile ("appdata").getFullPathName();
    juce::File (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile ("proj.gcp");

    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.create (project.getFullPathName()).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 121000)).ok);
    controller.requestAutosave();
    REQUIRE (controller.tick (1000).ok); // autosave; the clock baseline is 1000

    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (121000, 122000)).ok); // dirty again
    REQUIRE (controller.tick (200).ok); // backward jump: resync, the interval restarts
    CHECK (controller.hasUnsavedChanges());

    REQUIRE (controller.tick (230).ok); // 30 s after the resync: the autosave fires
    CHECK_FALSE (controller.hasUnsavedChanges());

    dir.deleteRecursively();
}

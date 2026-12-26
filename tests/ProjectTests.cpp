// Story 3 core tests: the IFileAccessPort atomicity extensions and the AD-11
// lock protocol, the versioned container (AD-9), the bounded inverse-diff undo
// stack (AD-10) with its quiescence gate (AD-17), the relink report, and the
// process-death restore. Runs through the real PlainFsAdapter TU (the shell's
// own adapter — established story-1 precedent) and a small failure-injecting
// wrapper for the atomic-save matrix rows. No audio device, no platform code
// inside the core.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>
#include <utility>
#include <vector>

#include "Constants.h"
#include "PlainFsAdapter.h"
#include "TestSupport.h"
#include "project/AtomicFile.h"
#include "project/Container.h"
#include "project/LibraryIndex.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace
{
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;
using gc::core::project::ProjectDoc;
using gc::core::project::Track;

// The shared harness (TestSupport.h) — reused verbatim by LibraryTests.cpp.
using gc::testsupport::EventFs;
using gc::testsupport::InjectingFs;
using gc::testsupport::LogRecorder;
using gc::testsupport::fileExists;
using gc::testsupport::makeTrack;
using gc::testsupport::readFileBytes;
using gc::testsupport::writeFileBytes;

// A unique scratch directory per test.
juce::File scratchDir (const char* name)
{
    return gc::testsupport::scratchDirUnder ("gc-story3-", name);
}

//==============================================================================
// Story 7 helpers: the program slots the commands carry, and a layered
// program builder (up to kMaxLayersPerPad one-layer defaults, hash overridden).
//==============================================================================
using ProgramSlot = gc::core::undo::SetPadProgramCommand::Slot;

[[nodiscard]] ProgramSlot programSlot (const gc::core::project::PadProgram& program)
{
    ProgramSlot slot;
    slot.present = true;
    slot.program = program;
    return slot;
}

[[nodiscard]] ProgramSlot emptySlot()
{
    return {};
}

[[nodiscard]] gc::core::project::PadProgram layeredProgram (int bank, int pad, const std::vector<gc::String>& hashes)
{
    gc::core::project::PadProgram program = gc::core::project::migrateLegacyPadProgram (bank, pad, hashes.front());
    for (std::size_t i = 1; i < hashes.size(); ++i)
    {
        gc::core::project::PadLayer layer;
        layer.hashHex = hashes[i];
        program.layers.push_back (layer);
    }
    return program;
}
} // namespace

//==============================================================================
// FS port extensions: flush-with-status, exists, entry type, rename, remove.
//==============================================================================

TEST_CASE ("FS port extensions: exists - entry type - rename over existing - remove")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("fs-extensions");
    const auto fileA = dir.getChildFile (gc::toolkitText ("a.txt"));
    const auto fileB = dir.getChildFile (gc::toolkitText ("b.txt"));
    const auto fileC = dir.getChildFile (gc::toolkitText ("c.txt"));

    bool exists = true;
    CHECK (fs.exists (gc::toolkitFullPath (fileA), exists).ok);
    CHECK_FALSE (exists);

    gc::core::io::EntryType type = gc::core::io::EntryType::file;
    CHECK (fs.entryType (gc::toolkitFullPath (fileA), type).ok);
    CHECK (type == gc::core::io::EntryType::none);

    // Create A ("aaa") and B ("bbb") through the port.
    for (const auto* text : { &fileA, &fileB })
    {
        FileHandle handle = kInvalidFileHandle;
        REQUIRE (fs.open (gc::fromToolkitText (text->getFullPathName()), FileAccessMode::write, handle).ok);
        REQUIRE (fs.write (handle, text->getFileName().toRawUTF8(), 3).ok);
        CHECK (fs.flush (handle).ok);
        CHECK (fs.close (handle).ok);
    }

    CHECK (fs.exists (gc::toolkitFullPath (fileA), exists).ok);
    CHECK (exists);
    CHECK (fs.entryType (gc::toolkitFullPath (fileA), type).ok);
    CHECK (type == gc::core::io::EntryType::file);
    CHECK (fs.entryType (gc::toolkitFullPath (dir), type).ok);
    CHECK (type == gc::core::io::EntryType::directory);

    // Plain rename: A -> C, A gone, C carries A's bytes.
    CHECK (fs.rename (gc::toolkitFullPath (fileA), gc::toolkitFullPath (fileC)).ok);
    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (fileA)));
    CHECK (fileExists (fs, gc::toolkitFullPath (fileC)));

    // Atomic replace: C renamed over B — B has C's bytes afterwards.
    CHECK (fs.rename (gc::toolkitFullPath (fileC), gc::toolkitFullPath (fileB)).ok);
    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (fileC)));
    const auto bytes = readFileBytes (fs, gc::toolkitFullPath (fileB));
    REQUIRE (bytes.size() == 3);
    CHECK (std::memcmp (bytes.data(), "a.txt", 3) == 0);

    // Refusals are visible and name the path.
    CHECK_FALSE (fs.rename (gc::toolkitFullPath (fileC), gc::toolkitFullPath (fileB)).ok);
    CHECK_FALSE (fs.remove (gc::toolkitFullPath (fileC)).ok); // missing
    CHECK (fs.remove (gc::toolkitFullPath (fileB)).ok);
    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (fileB)));

    FileHandle handle = kInvalidFileHandle;
    CHECK_FALSE (fs.flush (kInvalidFileHandle).ok);
    CHECK_FALSE (fs.flush (handle).ok); // kInvalidFileHandle == 0

    dir.deleteRecursively();
}

TEST_CASE ("AD-11 lock protocol: second instance refused - read-only open succeeds - stale lock taken over")
{
    gc::shell::windows::PlainFsAdapter fsInstanceA;
    gc::shell::windows::PlainFsAdapter fsInstanceB;
    const auto dir = scratchDir ("lock-protocol");
    const auto lockFile = dir.getChildFile (gc::toolkitText ("proj.gcp.lock"));

    FileHandle handleA = kInvalidFileHandle;
    REQUIRE (fsInstanceA.openExclusiveCreate (gc::toolkitFullPath (lockFile), handleA).ok);
    REQUIRE (handleA != kInvalidFileHandle);

    // The second instance's write-open (lock acquisition) is refused, visibly.
    FileHandle handleB = kInvalidFileHandle;
    PortStatus refused = fsInstanceB.openExclusiveCreate (gc::toolkitFullPath (lockFile), handleB);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.isNotEmpty());
    CHECK (refused.reason.contains ("locked by another instance"));
    CHECK (handleB == kInvalidFileHandle);

    // A read-only open of a project file still succeeds while the lock is held.
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    {
        FileHandle writeHandle = kInvalidFileHandle;
        REQUIRE (fsInstanceA.open (gc::toolkitFullPath (project), FileAccessMode::write, writeHandle).ok);
        REQUIRE (fsInstanceA.write (writeHandle, "container bytes", 15).ok);
        REQUIRE (fsInstanceA.close (writeHandle).ok);
    }
    FileHandle readHandle = kInvalidFileHandle;
    CHECK (fsInstanceB.open (gc::toolkitFullPath (project), FileAccessMode::read, readHandle).ok);
    CHECK (fsInstanceB.close (readHandle).ok);

    // Releasing the lock: the handle closes, the holder removes the file, and the
    // other instance can then acquire it.
    CHECK (fsInstanceA.close (handleA).ok);
    CHECK (fsInstanceA.remove (gc::toolkitFullPath (lockFile)).ok);
    CHECK (fsInstanceB.openExclusiveCreate (gc::toolkitFullPath (lockFile), handleB).ok);

    // A lock file left behind by a dead process (no live handle) is taken over.
    CHECK (fsInstanceB.close (handleB).ok); // leaves the lock file in place
    FileHandle handleC = kInvalidFileHandle;
    CHECK (fsInstanceA.openExclusiveCreate (gc::toolkitFullPath (lockFile), handleC).ok);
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
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const auto temp = dir.getChildFile (gc::toolkitText ("proj.gcp.tmp"));

    ProjectDoc doc;
    doc.tempoMilliBpm = 120000;
    doc.tracks.push_back (makeTrack (1, "Kick"));

    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    const auto originalBytes = readFileBytes (fs, gc::toolkitFullPath (file));
    REQUIRE (originalBytes.size() > 0);

    // Flush failure: the refusal names the logical path and the operation; the
    // original file is intact and no partial temp is left behind.
    doc.tempoMilliBpm = 132000;
    fs.failFlush = true;
    const auto flushRefusal = gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr);
    CHECK_FALSE (flushRefusal.ok);
    CHECK (flushRefusal.reason.contains ("proj.gcp"));
    CHECK (flushRefusal.reason.contains ("flush"));
    fs.failFlush = false;

    CHECK (readFileBytes (fs, gc::toolkitFullPath (file)) == originalBytes);
    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (temp)));

    // Rename failure: same guarantees on the rename arm.
    fs.failRename = true;
    const auto renameRefusal = gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr);
    CHECK_FALSE (renameRefusal.ok);
    CHECK (renameRefusal.reason.contains ("proj.gcp"));
    CHECK (renameRefusal.reason.contains ("rename"));
    fs.failRename = false;

    CHECK (readFileBytes (fs, gc::toolkitFullPath (file)) == originalBytes);
    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (temp)));

    // Without injection the modified doc replaces the original.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    const auto replacedBytes = readFileBytes (fs, gc::toolkitFullPath (file));
    CHECK (replacedBytes != originalBytes);
    CHECK (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String ("x")).ok);

    dir.deleteRecursively();
}

//==============================================================================
// AD-9: the versioned container — round trip, version gate, relink report.
//==============================================================================

TEST_CASE ("container round trip: doc is identical after save and load")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("round-trip");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    doc.sampleRate = 48000;
    doc.tempoMilliBpm = 121500;
    Track kick = makeTrack (1, "Kick");
    kick.level = 85;
    kick.pan = -30;
    kick.sends.push_back ({ 1, 64 });
    // Story 13: the typed insert row round-trips (a filter slot with its
    // parameter row; slot order is the chain order).
    kick.inserts.push_back ([] () {
        gc::core::project::InsertSlot insert;
        insert.slot = 0;
        insert.type = gc::core::kEffectFilter;
        insert.params[0] = 32;
        insert.params[1] = 20;
        return insert;
    } ());
    doc.tracks.push_back (kick);
    doc.tracks.push_back (makeTrack (2, "Snare"));

    // The fixture asset reference goes through a command now that story 4 owns
    // one (AD-10) — no direct doc mutation, even in a test fixture.
    gc::core::undo::UndoStack fixtureStack (doc);
    REQUIRE (fixtureStack.push (std::make_unique<gc::core::undo::AddAssetCommand> (
                 gc::core::project::AssetRef { gc::String::repeatedString ("a", 64) })).ok);
    // Story 7: the pad program rides the same round trip (project state; its
    // layer hash is the asset the command above added — the invariant holds in
    // fixtures too).
    gc::core::project::PadProgram program = gc::core::project::migrateLegacyPadProgram (
        2, 3, gc::String::repeatedString ("a", 64));
    REQUIRE (fixtureStack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                 2, 3,
                 gc::core::undo::SetPadProgramCommand::Slot {},
                 gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);
    // Story 8: the capture tier rides the same round trip — through its own
    // command (AD-10), to a non-default value, so the field's persistence is
    // proven, not the constructor default's.
    REQUIRE (fixtureStack.push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (
                 gc::core::kDefaultCaptureVelocity, gc::core::kCaptureTierHardVelocity)).ok);
    doc.clips.clear();                                // the typed sections survive the round trip as empty
    doc.arrangement.clear();

    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);

    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    CHECK (loaded == doc);
    CHECK (loaded.captureVelocity == gc::core::kCaptureTierHardVelocity);   // the tier round-trips exactly
    CHECK (reason.isEmpty());

    dir.deleteRecursively();
}

TEST_CASE ("container version gate: 1..current load - a newer version is refused naming found vs supported")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("version-gate");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // Story 21: the current format is 12, and the gate accepts 1..12 (AD-9, the
    // LibraryIndex pattern); v13 and beyond refuse visibly.
    const gc::String newer = R"({ "format_version": 13, "sample_rate": 48000, "tempo": 120000, "tracks": [], "assets": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), newer).ok);

    ProjectDoc doc;
    gc::String reason;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("13"));
    CHECK (reason.contains ("supported"));
    CHECK (reason.contains ("12"));

    // A v2 file loads through the same gate (the migration reads it).
    const gc::String v2 = R"({ "format_version": 2, "sample_rate": 48000, "tempo": 120000, "tracks": [], "assets": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v2).ok);
    CHECK (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);

    // No format_version at all, and a non-JSON file, are refusals too.
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String (R"({ "sample_rate": 48000 })")).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.isNotEmpty());

    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String ("this is not json")).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.isNotEmpty());

    dir.deleteRecursively();
}

TEST_CASE ("a v1 container migrates: pads read unassigned and the next save stamps the current version")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v1-migration");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // A story-3 v1 file: no pads key at all.
    const auto v1 = R"({ "format_version": 1, "sample_rate": 48000, "tempo": 132000,
                         "tracks": [ { "id": 1, "name": "Kick", "level": 100, "pan": 0, "sends": [], "inserts": [] } ],
                         "assets": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v1).ok);

    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.formatVersion == 1);                  // the loaded file's provenance
    CHECK (doc.tracks.size() == 1);
    CHECK (doc.pads.empty());                        // absent pad entries read as unassigned
    CHECK (doc.captureVelocity == gc::core::kDefaultCaptureVelocity);   // story 8: the absent tier migrates to Medium 90

    // The next save stamps the build's current version (the writer never
    // trusts the doc's field), and the reloaded doc round-trips. Equality
    // treats formatVersion as provenance and ignores it (triage #3), so the
    // v1-loaded doc compares equal to its own re-saved/reloaded form without
    // any field fixup — the across-reload comparison is the proof.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    const auto bytes = readFileBytes (fs, gc::toolkitFullPath (file));
    const auto text = gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
    const auto parsed = juce::JSON::parse (gc::toolkitText (text));
    CHECK ((int) parsed.getProperty ("format_version", juce::var (0)) == gc::core::project::kCurrentFormatVersion);

    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded == doc);
    CHECK (reloaded.formatVersion == gc::core::project::kCurrentFormatVersion);   // the stamp is on the file, not the content

    dir.deleteRecursively();
}

TEST_CASE ("a v2 container migrates: single-hash pads become one-layer programs with the documented defaults; the next save stamps 3")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v2-migration");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const auto hash = gc::String::repeatedString ("a", 64);

    // A story-6 v2 file: single-hash pad entries.
    const auto v2 = R"({ "format_version": 2, "sample_rate": 48000, "tempo": 132000, "tracks": [],
                         "assets": [ { "hash": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" } ],
                         "pads": [ { "bank": 2, "pad": 5, "hash": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" } ] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v2).ok);

    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    REQUIRE (doc.pads.size() == 1);
    const auto& program = doc.pads[0];
    CHECK (program.bank == 2);
    CHECK (program.pad == 5);
    REQUIRE (program.layers.size() == 1);
    CHECK (program.layers[0].hashHex == hash);
    // The documented migration defaults (story 7).
    CHECK (program.layers[0].level == 1000);
    CHECK (program.layers[0].pan == 0);
    CHECK (program.layers[0].tune == 0);
    CHECK (program.layers[0].filterType == 0);
    CHECK (program.layers[0].filterCutoffStep == 0);
    CHECK (program.layers[0].filterResonance == 0);
    CHECK (program.layers[0].envAttackMs == 0);
    CHECK (program.layers[0].envDecayMs == 0);
    CHECK (program.layers[0].envSustain == 100);
    CHECK (program.layers[0].envReleaseMs == 10);
    CHECK (program.layers[0].bandLow == 1);
    CHECK (program.layers[0].bandHigh == 127);
    CHECK (program.layers[0].chokeGroup == 0);
    CHECK (program.layers[0].muteGroup == 0);
    CHECK (program.outputTrackId == gc::core::kNoTrackId);
    CHECK (doc.captureVelocity == gc::core::kDefaultCaptureVelocity);   // story 8: the absent tier migrates to Medium 90

    // The next save stamps the current version and the reloaded doc round-trips.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded == doc);   // formatVersion is provenance; the content compares equal
    CHECK (reloaded.formatVersion == gc::core::project::kCurrentFormatVersion);
    CHECK (reloaded.pads.size() == 1);
    CHECK (reloaded.pads[0].layers.size() == 1);
    CHECK (reloaded.pads[0].layers[0].bandHigh == 127);

    dir.deleteRecursively();
}

TEST_CASE ("a v3 container migrates: the absent capture tier reads as Medium 90; the next save stamps the current version")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v3-migration");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // A story-7 v3 file: full program records, no capture_velocity key.
    const auto v3 = R"({ "format_version": 3, "sample_rate": 48000, "tempo": 132000, "tracks": [],
                         "assets": [ { "hash": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" } ],
                         "pads": [ { "bank": 1, "pad": 2, "output": -1,
                                     "layers": [ { "hash": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                                                   "level": 1000, "pan": 0, "tune": 0, "filter": 0, "cutoff": 0, "res": 0,
                                                   "attack": 0, "decay": 0, "sustain": 100, "release": 10,
                                                   "bandLow": 1, "bandHigh": 127, "choke": 0, "mute": 0 } ] } ] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v3).ok);

    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.formatVersion == 3);   // the loaded file's provenance
    REQUIRE (doc.pads.size() == 1);
    CHECK (doc.pads[0].bank == 1);
    CHECK (doc.pads[0].pad == 2);
    CHECK (doc.captureVelocity == gc::core::kDefaultCaptureVelocity);   // the v3→v4 migration default

    // The next save stamps the CURRENT version (5 with story 9) — and the
    // persisted capture key and pattern record are REQUIRED on reload.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    const auto bytes = readFileBytes (fs, gc::toolkitFullPath (file));
    const auto text = gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
    const auto parsed = juce::JSON::parse (gc::toolkitText (text));
    CHECK ((int) parsed.getProperty ("format_version", juce::var (0)) == gc::core::project::kCurrentFormatVersion);
    CHECK ((int) parsed.getProperty ("capture_velocity", juce::var (0)) == gc::core::kDefaultCaptureVelocity);

    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded == doc);   // the migrated tier compares equal across the reload
    CHECK (reloaded.formatVersion == gc::core::project::kCurrentFormatVersion);
    CHECK (reloaded.captureVelocity == gc::core::kDefaultCaptureVelocity);
    CHECK (reloaded.pattern == gc::core::project::Pattern {});   // the absent pattern migrates to the empty default

    dir.deleteRecursively();
}

TEST_CASE ("a v4 container round-trips the capture tier; out-of-set and non-integer keys refuse")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v4-tier");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // A tier outside the locked set refuses, NAMING the locked tiers.
    const auto outOfSet = R"({ "format_version": 4, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 87, "tracks": [], "assets": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), outOfSet).ok);
    ProjectDoc doc;
    gc::String reason;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("87"));
    CHECK (reason.contains ("locked tiers {50, 90, 120}"));

    // Inside v4 the key is REQUIRED as an integer — a dropped key is malformed,
    // never silently defaulted (the strict required-field rule).
    const auto missing = R"({ "format_version": 4, "sample_rate": 48000, "tempo": 120000, "tracks": [], "assets": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), missing).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("capture_velocity"));

    // A non-integer tier (a string) is the same refusal — no silent default.
    const auto asString = R"({ "format_version": 4, "sample_rate": 48000, "tempo": 120000, "capture_velocity": "90", "tracks": [], "assets": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), asString).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("capture_velocity"));

    // Every locked tier round-trips exactly.
    for (const int tier : { gc::core::kCaptureTierSoftVelocity,
                            gc::core::kCaptureTierMediumVelocity,
                            gc::core::kCaptureTierHardVelocity })
    {
        const auto tierFile = gc::String (R"({ "format_version": 4, "sample_rate": 48000, "tempo": 120000, "capture_velocity": )")
                                  + gc::String (tier) + gc::String (R"(, "tracks": [], "assets": [] })");
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), tierFile).ok);
        ProjectDoc loaded;
        gc::String tierReason;
        REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, tierReason).ok);
        CHECK (loaded.captureVelocity == tier);
        CHECK (loaded.formatVersion == 4);
    }

    dir.deleteRecursively();
}

TEST_CASE ("relink report: hashes resolve through the index or are listed as missing - never path-edited")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("relink");
    const gc::String hashA = gc::String::repeatedString ("a", 64);
    const gc::String hashUpper = gc::String::repeatedString ("A", 64); // case is never identity
    const gc::String hashB = gc::String::repeatedString ("b", 64);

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
    const auto indexFile = dir.getChildFile (gc::toolkitText ("library-index.json"));
    REQUIRE (index.save (fs, gc::toolkitFullPath (indexFile)).ok);
    gc::core::project::LibraryIndex loaded;
    REQUIRE (loaded.load (fs, gc::toolkitFullPath (indexFile)).ok);
    CHECK (loaded.size() == 1);
    CHECK (loaded.lookup (hashA));
    CHECK_FALSE (loaded.lookup (hashB));
    CHECK (loaded.nameFor (hashA) == "kick one-shot");
    CHECK_FALSE (index.registerHash ("not-a-hash", "x").ok);    // A version-gated index load names found vs supported.
    const auto versioned = dir.getChildFile (gc::toolkitText ("index-v9.json"));
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (versioned), gc::String (R"({ "format_version": 9, "entries": [] })")).ok);
    gc::String versionReason;
    auto versionRefusal = loaded.load (fs, gc::toolkitFullPath (versioned));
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
    CHECK (stack.push (std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 1000, 0, 80, -20)).ok);
    CHECK (stack.push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (2, "Snare"))).ok);
    CHECK (stack.push (std::make_unique<gc::core::undo::RemoveTrackCommand> (makeTrack (2, "Snare"))).ok);
    // Story 8: the capture tier rides the same inverse-diff discipline.
    CHECK (stack.push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (
               gc::core::kDefaultCaptureVelocity, gc::core::kCaptureTierHardVelocity)).ok);

    const ProjectDoc d1 = doc;
    CHECK_FALSE (d1 == d0);
    CHECK (stack.depth() == 6);
    CHECK_FALSE (stack.canRedo());

    // Undo everything: the doc is back at d0, bit for bit.
    for (int i = 0; i < 6; ++i)
        CHECK (stack.undo().ok);
    CHECK_FALSE (stack.canUndo());
    CHECK (doc == d0);

    // Redo everything: d1 again, exactly.
    for (int i = 0; i < 6; ++i)
        CHECK (stack.redo().ok);
    CHECK_FALSE (stack.canRedo());
    CHECK (doc == d1);
}

TEST_CASE ("undo/redo at the stack ends: no-op with a visible reason - stack intact")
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

TEST_CASE ("the stack is bounded: the oldest entries drop - the depth stays at the constant")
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

TEST_CASE ("a diff that no longer applies is refused visibly - never guessed")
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
// Story 8: the capture tier — one undoable command (a SetTempoCommand clone),
// tier-set validation shared with the loader, the factory branch, and the
// persisted-history rebuild.
//==============================================================================

TEST_CASE ("the capture tier command: one undoable field move - undo and redo restore exactly; nothing else moves")
{
    ProjectDoc doc;
    doc.tempoMilliBpm = 132000;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    gc::core::undo::UndoStack stack (doc);
    const ProjectDoc original = doc;   // snapshot BEFORE any tier command (tier at its default)

    // The selection: Soft 50 first, then Hard 120 — each ONE command whose
    // undo restores the prior tier exactly (the I/O matrix).
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (
                 gc::core::kDefaultCaptureVelocity, gc::core::kCaptureTierSoftVelocity)).ok);
    CHECK (doc.captureVelocity == gc::core::kCaptureTierSoftVelocity);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (
                 gc::core::kCaptureTierSoftVelocity, gc::core::kCaptureTierHardVelocity)).ok);
    CHECK (doc.captureVelocity == gc::core::kCaptureTierHardVelocity);

    // No project state other than the tier field moved: the doc with the tier
    // reset to its pre-selection value must equal the original snapshot
    // exactly — changing the tier never alters anything recorded.
    ProjectDoc tierReset = doc;
    tierReset.captureVelocity = gc::core::kDefaultCaptureVelocity;
    CHECK (tierReset == original);

    // Undo: the exact prior tier, then the default; redo re-applies in order.
    REQUIRE (stack.undo().ok);
    CHECK (doc.captureVelocity == gc::core::kCaptureTierSoftVelocity);
    REQUIRE (stack.undo().ok);
    CHECK (doc.captureVelocity == gc::core::kDefaultCaptureVelocity);
    CHECK (doc.tempoMilliBpm == 132000);   // the other fields never moved
    REQUIRE (stack.redo().ok);
    CHECK (doc.captureVelocity == gc::core::kCaptureTierSoftVelocity);
    REQUIRE (stack.redo().ok);
    CHECK (doc.captureVelocity == gc::core::kCaptureTierHardVelocity);
}

TEST_CASE ("the capture tier command refuses out-of-set proposals and drifted pre-states - naming the locked tiers")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    // A command proposing 87 is refused; the refusal names the locked tiers
    // {50, 90, 120} and the doc is untouched.
    auto refused = stack.push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (
                       gc::core::kDefaultCaptureVelocity, 87));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("87"));
    CHECK (refused.reason.contains ("locked tiers {50, 90, 120}"));
    CHECK (stack.depth() == 0);
    CHECK (doc.captureVelocity == gc::core::kDefaultCaptureVelocity);

    // A drifted pre-state (the doc mutated outside a command) refuses loudly.
    doc.captureVelocity = gc::core::kCaptureTierHardVelocity;   // the AD-10 violation the stack must catch
    auto drifted = stack.push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (
                       gc::core::kDefaultCaptureVelocity, gc::core::kCaptureTierSoftVelocity));
    CHECK_FALSE (drifted.ok);
    CHECK (drifted.reason.contains ("no longer matches the recorded pre-state"));
    CHECK (doc.captureVelocity == gc::core::kCaptureTierHardVelocity);   // untouched
}

TEST_CASE ("the capture tier command: the factory rebuilds the pair from its record and refuses out-of-set records")
{
    gc::core::undo::CommandPair pair;
    gc::String reason;

    auto* record = new juce::DynamicObject();
    record->setProperty ("before", gc::core::kDefaultCaptureVelocity);
    record->setProperty ("after", gc::core::kCaptureTierHardVelocity);
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("setCaptureTier", juce::var (record), pair, reason));
    CHECK (pair.forward->op() == "setCaptureTier");
    CHECK (pair.inverse->op() == "setCaptureTier");

    // The rebuilt pair replays: the forward applies 90 -> 120, its inverse
    // (apply's own output) applies 120 -> 90.
    ProjectDoc doc;
    REQUIRE (pair.forward->apply (doc, reason) != nullptr);
    CHECK (doc.captureVelocity == gc::core::kCaptureTierHardVelocity);
    REQUIRE (pair.inverse->apply (doc, reason) != nullptr);
    CHECK (doc.captureVelocity == gc::core::kDefaultCaptureVelocity);

    // An out-of-set record is refused through the loader's ONE rule.
    auto* badRecord = new juce::DynamicObject();
    badRecord->setProperty ("before", 87);
    badRecord->setProperty ("after", gc::core::kCaptureTierHardVelocity);
    gc::core::undo::CommandPair badPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setCaptureTier", juce::var (badRecord), badPair, reason));
    CHECK (reason.contains ("locked tiers"));

    // A record lacking its integer fields is refused too.
    auto* sparseRecord = new juce::DynamicObject();
    sparseRecord->setProperty ("after", gc::core::kCaptureTierSoftVelocity);
    gc::core::undo::CommandPair sparsePair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setCaptureTier", juce::var (sparseRecord), sparsePair, reason));
    CHECK (reason.contains ("integer before/after"));
}

TEST_CASE ("the persisted history rebuilds capture-tier commands; the boundary replays through the factory")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("tier-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetCaptureTierCommand> (
                 gc::core::kDefaultCaptureVelocity, gc::core::kCaptureTierHardVelocity)).ok);
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);

    ProjectDoc loadedDoc;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loadedDoc, &history, reason).ok);
    CHECK (loadedDoc.captureVelocity == gc::core::kCaptureTierHardVelocity);   // the tier persisted

    gc::core::undo::UndoStack restored (loadedDoc);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 1);
    CHECK (restored.redoDepth() == 0);

    // The rebuilt command replays exactly: undo restores Medium, redo re-applies Hard.
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.captureVelocity == gc::core::kDefaultCaptureVelocity);
    REQUIRE (restored.redo().ok);
    CHECK (loadedDoc.captureVelocity == gc::core::kCaptureTierHardVelocity);

    dir.deleteRecursively();
}

//==============================================================================
// Story 7: the pad programs — project state through commands (AD-10/AD-24),
// with the assignment⇔asset invariant extended to layers.
//==============================================================================

TEST_CASE ("program codec: the layer record's strict required-field rule; a dropped key refuses - never defaults")
{
    using gc::core::project::layerFromVar;
    using gc::core::project::layerToVar;

    gc::String reason;
    gc::core::project::PadLayer layer;
    layer.hashHex = gc::String::repeatedString ("a", 64);
    layer.level = 500;
    layer.bandHigh = 60;
    REQUIRE (layerFromVar (layerToVar (layer), layer, reason));
    CHECK (layer.level == 500);
    CHECK (layer.bandHigh == 60);

    // A dropped key is malformed: the strict rule refuses, naming the field.
    // The DynamicObject is OWNED by the var: the holder must outlive the
    // object's use (a temporary dies at the semicolon and deletes it — the
    // use-after-free the heap guard caught).
    juce::var dropped = layerToVar (layer);
    auto* object = dropped.getDynamicObject();
    REQUIRE (object != nullptr);
    object->removeProperty ("bandHigh");
    gc::core::project::PadLayer out;
    CHECK_FALSE_MESSAGE (layerFromVar (dropped, out, reason), reason);
    CHECK_MESSAGE (reason.contains ("bandHigh"), reason);
    CHECK_MESSAGE (reason.contains ("integer"), reason);

    // A non-integer value (a float) refuses too — persisted integers only.
    juce::var floatHolder = layerToVar (layer);
    auto* floatObject = floatHolder.getDynamicObject();
    floatObject->setProperty ("level", 3.5);
    CHECK_FALSE_MESSAGE (layerFromVar (floatHolder, out, reason), reason);
    CHECK_MESSAGE (reason.contains ("level"), reason);
}

TEST_CASE ("program codec: sparse programs round-trip; the one range rule refuses visibly")
{
    using gc::core::project::programFromVar;
    using gc::core::project::programToVar;
    const auto hash = gc::String::repeatedString ("a", 64);

    gc::String reason;
    auto program = layeredProgram (3, 7, { hash, gc::String::repeatedString ("b", 64) });
    program.layers[1].level = 500;
    program.layers[1].pan = -30;
    program.layers[1].tune = -12;
    program.layers[1].filterType = 2;
    program.layers[1].filterCutoffStep = 40;
    program.layers[1].filterResonance = 55;
    program.layers[1].envAttackMs = 120;
    program.layers[1].envDecayMs = 300;
    program.layers[1].envSustain = 40;
    program.layers[1].envReleaseMs = 800;
    program.layers[1].bandLow = 90;
    program.layers[1].bandHigh = 127;
    program.layers[1].chokeGroup = 3;
    program.layers[1].muteGroup = 1;

    gc::core::project::PadProgram out;
    REQUIRE (programFromVar (programToVar (program), out, reason));
    CHECK (out == program);   // every parameter round-trips exactly

    // The uppercase hash canonicalises at the codec (AD-9's canonical form).
    program.layers[0].hashHex = gc::String::repeatedString ("A", 64);
    REQUIRE (programFromVar (programToVar (program), out, reason));
    CHECK (out.layers[0].hashHex == hash);

    // The one whole-record rule (the loader's and the command's one rule):
    const auto refused = [&] (gc::core::project::PadProgram bad, const char* fragment)
    {
        gc::String r;
        const bool ok = programFromVar (programToVar (bad), out, r);
        const gc::String message = gc::String ("case '") + fragment + "': " + r;
        CHECK_FALSE_MESSAGE (ok, message);
        CHECK_MESSAGE (r.contains (fragment), message);
    };

    auto bad = program;
    bad.bank = gc::core::kPadBanks;
    refused (bad, "outside");
    bad = program;
    bad.pad = gc::core::kPadsPerBank;
    refused (bad, "outside");
    bad = program;
    bad.outputTrackId = 7;
    // Story 13: the routing id is validated against the doc's tracks — the
    // codec's call carries none, so the refusal names the non-track id.
    refused (bad, "is not a doc track id");
    bad = program;
    bad.layers.clear();
    refused (bad, "outside 1..");   // no empty program ever persists
    bad = program;
    bad.layers.push_back ({});
    bad.layers.back().hashHex = hash;
    bad.layers.push_back ({});
    bad.layers.back().hashHex = hash;
    bad.layers.push_back ({});
    bad.layers.back().hashHex = hash;
    refused (bad, "outside 1..");   // 5 layers: above the 4-layer budget
    bad = program;
    bad.layers[0].bandLow = 90;
    bad.layers[0].bandHigh = 40;    // inverted band
    refused (bad, "band");
    bad = program;
    bad.layers[0].bandLow = 0;
    refused (bad, "band");
    bad = program;
    bad.layers[0].level = 1001;
    refused (bad, "level");
    bad = program;
    bad.layers[0].pan = -101;
    refused (bad, "pan");
    bad = program;
    bad.layers[0].tune = 25;
    refused (bad, "tune");
    bad = program;
    bad.layers[0].filterType = 3;
    refused (bad, "filter type");
    bad = program;
    bad.layers[0].filterCutoffStep = 64;
    refused (bad, "cutoff step");
    bad = program;
    bad.layers[0].filterResonance = 101;
    refused (bad, "resonance");
    bad = program;
    bad.layers[0].envAttackMs = 2001;
    refused (bad, "attack");
    bad = program;
    bad.layers[0].envReleaseMs = 4001;
    refused (bad, "release");
    bad = program;
    bad.layers[0].chokeGroup = 9;
    refused (bad, "choke/mute group");
    bad = program;
    bad.layers[0].hashHex = "zz";
    refused (bad, "hex");
}

TEST_CASE ("program commands: replace over an occupied pad - undo restores the prior program exactly")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    const auto hashA = gc::String::repeatedString ("a", 64);
    const auto hashB = gc::String::repeatedString ("b", 64);

    auto first = layeredProgram (0, 0, { hashA });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (first))).ok);
    REQUIRE (doc.pads.size() == 1);
    CHECK (doc.pads[0].bank == 0);
    CHECK (doc.pads[0].pad == 0);
    REQUIRE (doc.pads[0].layers.size() == 1);
    CHECK (doc.pads[0].layers[0].hashHex == hashA);

    // Replace over the occupied pad with a two-layer program: one command.
    auto second = layeredProgram (0, 0, { hashB, hashA });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, programSlot (first), programSlot (second))).ok);
    REQUIRE (doc.pads.size() == 1);
    REQUIRE (doc.pads[0].layers.size() == 2);
    CHECK (doc.pads[0].layers[0].hashHex == hashB);

    REQUIRE (stack.undo().ok);   // undo restores the prior program exactly (layer indices too)
    REQUIRE (doc.pads.size() == 1);
    REQUIRE (doc.pads[0].layers.size() == 1);
    CHECK (doc.pads[0].layers[0].hashHex == hashA);
    REQUIRE (stack.redo().ok);
    CHECK (doc.pads[0].layers[0].hashHex == hashB);

    // Removing every layer unassigns the pad in the same command; undo
    // restores the layers exactly.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, programSlot (second), emptySlot())).ok);
    CHECK (doc.pads.empty());
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.pads.size() == 1);
    REQUIRE (doc.pads[0].layers.size() == 2);
    CHECK (doc.pads[0].layers[1].bandHigh == 127);
}

TEST_CASE ("the layered assignment-asset invariant: the command auto-adds missing layer assets and one undo removes exactly what it added")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    const auto hashA = gc::String::repeatedString ("a", 64);
    const auto hashB = gc::String::repeatedString ("b", 64);

    // Assigning a two-layer program whose assets are NOT in the doc: the SAME
    // command adds both AssetRefs (the engine's pool keep-set is the doc's
    // asset list).
    auto program = layeredProgram (0, 0, { hashA, hashB });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (program))).ok);
    REQUIRE (doc.assets.size() == 2);
    CHECK (doc.assets[0].hashHex == hashA);
    CHECK (doc.assets[1].hashHex == hashB);

    // One undo restores BOTH: the pad reverts to unassigned AND the assets the
    // command added are removed.
    REQUIRE (stack.undo().ok);
    CHECK (doc.assets.empty());
    CHECK (doc.pads.empty());
    REQUIRE (stack.redo().ok);
    REQUIRE (doc.assets.size() == 2);

    // An asset that existed BEFORE the command survives the undo (exact
    // restore of the pre-command state): pre-add hashA, then assign a program
    // naming hashA twice (duplicate layers share the one asset).
    REQUIRE (stack.undo().ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashA })).ok);
    auto duplicate = layeredProgram (0, 0, { hashA, hashA });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (duplicate))).ok);
    REQUIRE (doc.assets.size() == 1);   // hashA added once
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.assets.size() == 1);   // untouched: it predates the command
    CHECK (doc.assets[0].hashHex == hashA);
    CHECK (doc.pads.empty());
}

TEST_CASE ("program commands refuse bad bank/pad - malformed values - identity and drifted pre-states")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    const auto hashA = gc::String::repeatedString ("a", 64);

    // Out-of-range bank/pad.
    auto refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        gc::core::kPadBanks, 0, emptySlot(), programSlot (layeredProgram (gc::core::kPadBanks, 0, { hashA }))));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("outside"));
    refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, gc::core::kPadsPerBank, emptySlot(), programSlot (layeredProgram (0, gc::core::kPadsPerBank, { hashA }))));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("outside"));

    // The one whole-record rule at the COMMIT: an inverted band, an
    // out-of-range parameter, an unknown group, a non-master output, an empty
    // program and an over-count all refuse with the doc untouched.
    auto bad = layeredProgram (0, 0, { hashA });
    bad.layers[0].bandLow = 90;
    bad.layers[0].bandHigh = 40;
    refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (bad)));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("band"));
    bad = layeredProgram (0, 0, { hashA });
    bad.layers[0].chokeGroup = 9;
    refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (bad)));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("choke/mute group"));
    bad = layeredProgram (0, 0, { hashA });
    bad.outputTrackId = 3;
    refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (bad)));
    CHECK_FALSE (refused.ok);
    // Story 13: the routing validator reads the doc's tracks (this doc has
    // none), so a non-track id refuses naming it.
    CHECK (refused.reason.contains ("is not a doc track id"));
    // An empty AFTER program (present but zero layers) is not the unassign
    // shape: the layer-count rule refuses it — the fresh program carries no
    // routing field, so the reason is the layer budget's.
    bad = layeredProgram (0, 0, { hashA });   // a fresh program: no routing field carried over
    bad.layers.clear();
    refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (bad)));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("outside 1.."));
    CHECK (doc.pads.empty());   // every refusal left the stack untouched

    // A malformed hash refuses (the same rule the loader enforces).
    bad = layeredProgram (0, 0, { "not-a-hash" });
    refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (bad)));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("hex"));

    // Identity commands (before == after, including absent == absent) are
    // refused before anything moves.
    auto program = layeredProgram (0, 0, { hashA });
    refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, programSlot (program), programSlot (program)));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("identical"));
    refused = stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (3, 3, emptySlot(), emptySlot()));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("identical"));
    CHECK (doc.pads.empty());   // still untouched

    // Uppercase is canonicalised lowercase at the mutation boundary (AD-9).
    auto upper = layeredProgram (0, 0, { gc::String::repeatedString ("A", 64) });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (upper))).ok);
    CHECK (doc.pads[0].layers[0].hashHex == hashA);

    // Pre-state drift: the doc mutated outside a command, the undo refuses.
    doc.pads[0].layers[0].hashHex = gc::String::repeatedString ("b", 64);
    auto drifted = stack.undo();
    CHECK_FALSE (drifted.ok);
    CHECK (drifted.reason.contains ("no longer matches"));
}

TEST_CASE ("RemoveAssetCommand's layer cascade: whole programs re-insert sorted; partial programs restore as exact from/to patches")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    const auto hashA = gc::String::repeatedString ("a", 64);
    const auto hashB = gc::String::repeatedString ("b", 64);
    const auto hashC = gc::String::repeatedString ("c", 64);

    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashA })).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashB })).ok);
    // Pad 1/2: every layer references hashA → removed whole.
    auto whole = layeredProgram (1, 2, { hashA, hashA });
    // Pad 2/3: some layers reference hashA → survives, reduced.
    auto partial = layeredProgram (2, 3, { hashB, hashA, hashC });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (1, 2, emptySlot(), programSlot (whole))).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (2, 3, emptySlot(), programSlot (partial))).ok);
    REQUIRE (doc.pads.size() == 2);

    // The removal clears the referencing layers in the SAME command: pad 1/2
    // leaves whole; pad 2/3 keeps its non-referencing layers in order. The
    // assets after the removal: hashB (added up front) and hashC (the partial
    // program's auto-added asset — the invariant's asset side survives the
    // hashA removal; only hashA's asset goes).
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveAssetCommand> (gc::core::project::AssetRef { hashA })).ok);
    REQUIRE (doc.assets.size() == 2);
    CHECK (doc.assets[0].hashHex == hashB);
    CHECK (doc.assets[1].hashHex == hashC);
    REQUIRE (doc.pads.size() == 1);
    REQUIRE (doc.pads[0].layers.size() == 2);
    CHECK (doc.pads[0].layers[0].hashHex == hashB);
    CHECK (doc.pads[0].layers[1].hashHex == hashC);   // the layer order survives

    // One undo restores asset + programs together — layer indices and
    // parameters come back exactly (the partial patch restores the patched
    // shape's pre-state). All three assets return: hashA's removal was undone
    // and hashB/hashC never left.
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.assets.size() == 3);
    REQUIRE (doc.pads.size() == 2);
    REQUIRE (doc.pads[0].layers.size() == 2);
    CHECK (doc.pads[0].bank == 1);
    CHECK (doc.pads[0].pad == 2);
    CHECK (doc.pads[0].layers[0].hashHex == hashA);
    CHECK (doc.pads[0].layers[0].level == 1000);
    REQUIRE (doc.pads[1].layers.size() == 3);
    CHECK (doc.pads[1].layers[1].hashHex == hashA);
    CHECK (doc.pads[1].layers[1].bandHigh == 127);

    // Redo removes both again: hashA's asset goes with it; hashB and hashC
    // (the partial program's auto-added asset) remain.
    REQUIRE (stack.redo().ok);
    CHECK (doc.assets.size() == 2);
    CHECK (doc.pads.size() == 1);

    // The duplicate-hash cascade shape (allowed by the loader): a program
    // naming the removed hash TWICE erases both layers in one command.
    ProjectDoc doc2;
    gc::core::undo::UndoStack stack2 (doc2);
    REQUIRE (stack2.push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashA })).ok);
    auto doubled = layeredProgram (0, 0, { hashA, hashA });
    REQUIRE (stack2.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 0, emptySlot(), programSlot (doubled))).ok);
    REQUIRE (stack2.push (std::make_unique<gc::core::undo::RemoveAssetCommand> (gc::core::project::AssetRef { hashA })).ok);
    CHECK (doc2.pads.empty());
    CHECK (doc2.assets.empty());
    REQUIRE (stack2.undo().ok);
    REQUIRE (doc2.pads.size() == 1);
    REQUIRE (doc2.pads[0].layers.size() == 2);
    CHECK (doc2.pads[0].layers[0].hashHex == hashA);
    CHECK (doc2.pads[0].layers[1].hashHex == hashA);
}

TEST_CASE ("the loader refuses asset-less layers - duplicate pads - inverted bands - non-master outputs - empty and over-count layers")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("program-loader");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    gc::String reason;

    const auto hash = std::string (64, 'a');
    const auto record = [&] (const std::string& layers)
    {
        return "{ \"format_version\": 3, \"sample_rate\": 48000, \"tempo\": 120000, \"tracks\": [],"
               " \"assets\": [ { \"hash\": \"" + hash + "\" } ],"
               " \"pads\": [ " + layers + " ] }";
    };

    // The assignment⇔asset invariant extended to layers: an asset-less layer
    // hash is refused, naming the hash.
    const auto assetLess = record ("{ \"bank\": 0, \"pad\": 0, \"output\": -1, \"layers\":"
                                   " [ { \"hash\": \"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\","
                                   " \"level\": 1000, \"pan\": 0, \"tune\": 0, \"filter\": 0, \"cutoff\": 0, \"res\": 0,"
                                   " \"attack\": 0, \"decay\": 0, \"sustain\": 100, \"release\": 10,"
                                   " \"bandLow\": 1, \"bandHigh\": 127, \"choke\": 0, \"mute\": 0 } ] }");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String (assetLess)).ok);
    ProjectDoc doc;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("bbbbbbbb"));
    CHECK (reason.contains ("not a project asset"));

    // Duplicate (bank, pad) records are malformed and refused visibly — with
    // VALID layers (an empty layers array would refuse first, naming the layer
    // budget instead of the duplicate).
    const auto duplicate = record ("{ \"bank\": 1, \"pad\": 2, \"output\": -1, \"layers\":"
                                   " [ { \"hash\": \"" + hash + "\", \"level\": 1000, \"pan\": 0, \"tune\": 0, \"filter\": 0,"
                                   " \"cutoff\": 0, \"res\": 0, \"attack\": 0, \"decay\": 0, \"sustain\": 100, \"release\": 10,"
                                   " \"bandLow\": 1, \"bandHigh\": 127, \"choke\": 0, \"mute\": 0 } ] },"
                                   "{ \"bank\": 1, \"pad\": 2, \"output\": -1, \"layers\":"
                                   " [ { \"hash\": \"" + hash + "\", \"level\": 1000, \"pan\": 0, \"tune\": 0, \"filter\": 0,"
                                   " \"cutoff\": 0, \"res\": 0, \"attack\": 0, \"decay\": 0, \"sustain\": 100, \"release\": 10,"
                                   " \"bandLow\": 1, \"bandHigh\": 127, \"choke\": 0, \"mute\": 0 } ] }");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String (duplicate)).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("duplicate pad assignment"));

    // An inverted band refuses.
    const auto inverted = record ("{ \"bank\": 1, \"pad\": 2, \"output\": -1, \"layers\":"
                                  " [ { \"hash\": \"" + hash + "\", \"level\": 1000, \"pan\": 0, \"tune\": 0, \"filter\": 0,"
                                  " \"cutoff\": 0, \"res\": 0, \"attack\": 0, \"decay\": 0, \"sustain\": 100, \"release\": 10,"
                                  " \"bandLow\": 90, \"bandHigh\": 40, \"choke\": 0, \"mute\": 0 } ] }");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String (inverted)).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("band"));

    // A non-master output refuses: story 13's routing validator reads the
    // doc's tracks (this fixture has none), so the unknown id is named.
    const auto routed = record ("{ \"bank\": 1, \"pad\": 2, \"output\": 4, \"layers\": [] }");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String (routed)).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("is not a doc track id"));

    // An empty layers list refuses (no empty program ever persists).
    const auto emptyProgram = record ("{ \"bank\": 1, \"pad\": 2, \"output\": -1, \"layers\": [] }");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String (emptyProgram)).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("outside 1.."));

    // The valid form loads: the asset present, the layer record complete.
    const auto valid = record ("{ \"bank\": 1, \"pad\": 2, \"output\": -1, \"layers\":"
                               " [ { \"hash\": \"" + hash + "\", \"level\": 700, \"pan\": -20, \"tune\": -2, \"filter\": 1,"
                               " \"cutoff\": 33, \"res\": 40, \"attack\": 5, \"decay\": 100, \"sustain\": 30, \"release\": 50,"
                               " \"bandLow\": 1, \"bandHigh\": 60, \"choke\": 2, \"mute\": 0 } ] }");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String (valid)).ok);
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    REQUIRE (doc.pads.size() == 1);
    CHECK (doc.pads[0].bank == 1);
    CHECK (doc.pads[0].pad == 2);
    REQUIRE (doc.pads[0].layers.size() == 1);
    CHECK (doc.pads[0].layers[0].level == 700);
    CHECK (doc.pads[0].layers[0].chokeGroup == 2);

    dir.deleteRecursively();
}

TEST_CASE ("the persisted history rebuilds program commands; the boundary replays through the factory")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("program-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const auto hashA = gc::String::repeatedString ("a", 64);

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    auto program = layeredProgram (0, 5, { hashA, hashA });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (0, 5, emptySlot(), programSlot (program))).ok);
    REQUIRE (stack.undo().ok);   // boundary: 1 redo entry (the undone program; its assets left with it)
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);

    ProjectDoc loadedDoc;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loadedDoc, &history, reason).ok);

    gc::core::undo::UndoStack restored (loadedDoc);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 0);
    CHECK (restored.redoDepth() == 1);
    CHECK (loadedDoc.pads.empty());   // the undone program persisted as a redo entry

    // The rebuilt program command replays exactly — redo re-adds the assets,
    // undo removes them again.
    REQUIRE (restored.redo().ok);
    REQUIRE (loadedDoc.pads.size() == 1);
    CHECK (loadedDoc.pads[0].bank == 0);
    CHECK (loadedDoc.pads[0].pad == 5);
    REQUIRE (loadedDoc.pads[0].layers.size() == 2);
    CHECK (loadedDoc.pads[0].layers[1].hashHex == hashA);
    REQUIRE (loadedDoc.assets.size() == 1);
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.pads.empty());
    CHECK (loadedDoc.assets.empty());   // the reconstructed inverse removed what the forward added

    dir.deleteRecursively();
}

TEST_CASE ("the factory translates the legacy record shapes and refuses ambiguous or malformed ones")
{
    gc::core::undo::CommandPair pair;
    gc::String reason;
    const auto hash = gc::String::repeatedString ("a", 64);

    // Story-4 legacy shape: a bare asset record (no cascade entries).
    const auto legacyRecord = gc::core::project::assetToVar ({ hash });
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("removeAsset", legacyRecord, pair, reason));
    CHECK (pair.forward->op() == "removeAsset");
    CHECK (pair.inverse->op() == "addAsset");

    // Story-6 legacy cascade shape: single-hash pad entries translate to
    // one-layer documented-default programs (the exact shape the v2→v3 doc
    // migration produces for the same record).
    auto* cascade = new juce::DynamicObject();
    cascade->setProperty ("asset", gc::core::project::assetToVar ({ hash }));
    auto* legacyEntry = new juce::DynamicObject();
    legacyEntry->setProperty ("bank", 1);
    legacyEntry->setProperty ("pad", 2);
    legacyEntry->setProperty ("hash", gc::toolkitText (hash));
    juce::Array<juce::var> legacyPads;
    legacyPads.add (juce::var (legacyEntry));
    cascade->setProperty ("pads", legacyPads);
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("removeAsset", juce::var (cascade), pair, reason));
    CHECK (pair.forward->op() == "removeAsset");
    {
        ProjectDoc doc;
        CHECK (pair.forward->apply (doc, reason) == nullptr);   // the removal's pre-state: no such asset yet
        REQUIRE (pair.inverse->apply (doc, reason) != nullptr); // the add restores asset + the translated program
        REQUIRE (doc.assets.size() == 1);
        REQUIRE (doc.pads.size() == 1);
        CHECK (doc.pads[0].bank == 1);
        CHECK (doc.pads[0].pad == 2);
        REQUIRE (doc.pads[0].layers.size() == 1);
        CHECK (doc.pads[0].layers[0].hashHex == hash);
        CHECK (doc.pads[0].layers[0].bandHigh == 127);   // the documented migration defaults
        CHECK (doc.pads[0].layers[0].envReleaseMs == 10);
    }

    // Story-7 shape: whole programs + from/to patches. The patch's undo
    // verifies the doc's post-removal shape before restoring the pre-state.
    {
        juce::var wholeHolder (new juce::DynamicObject());   // the var owns the record object
        auto* wholeEntry = wholeHolder.getDynamicObject();
        wholeEntry->setProperty ("program", gc::core::project::programToVar (layeredProgram (3, 4, { hash })));
        juce::Array<juce::var> whole;
        whole.add (wholeEntry->getProperty ("program"));
        auto* patchObject = new juce::DynamicObject();
        patchObject->setProperty ("bank", 0);
        patchObject->setProperty ("pad", 1);
        patchObject->setProperty ("from", gc::core::project::programToVar (layeredProgram (0, 1, { hash, gc::String::repeatedString ("b", 64) })));
        patchObject->setProperty ("to", gc::core::project::programToVar (layeredProgram (0, 1, { gc::String::repeatedString ("b", 64) })));
        juce::Array<juce::var> patches;
        patches.add (juce::var (patchObject));
        auto* story7 = new juce::DynamicObject();
        story7->setProperty ("asset", gc::core::project::assetToVar ({ hash }));
        story7->setProperty ("whole", whole);
        story7->setProperty ("patches", patches);
        REQUIRE (gc::core::undo::makeCommandPairFromRecord ("removeAsset", juce::var (story7), pair, reason));
        ProjectDoc doc;
        // The inverse applies to the POST-REMOVAL doc: the record's own asset
        // is GONE (the removal took it), the patched entry (the patch's `to`)
        // is its verified pre-state, and the from side's other hash (hashB —
        // the surviving layer's asset) is still a doc asset, exactly as the
        // real runtime doc carried it.
        doc.assets.push_back ({ gc::String::repeatedString ("b", 64) });
        doc.pads.push_back (layeredProgram (0, 1, { gc::String::repeatedString ("b", 64) }));
        REQUIRE (pair.inverse->apply (doc, reason) != nullptr);   // the add restores both shapes
        REQUIRE (doc.assets.size() == 2);   // hashB (seeded) + the record's asset (restored)
        REQUIRE (doc.pads.size() == 2);
        CHECK (doc.pads[0].pad == 1);
        REQUIRE (doc.pads[0].layers.size() == 2);   // the patch restored both layers
        CHECK (doc.pads[0].layers[0].hashHex == hash);
        CHECK (doc.pads[1].pad == 4);               // the whole program re-inserted
        // The remove direction re-cuts the cascade.
        REQUIRE (pair.forward->apply (doc, reason) != nullptr);
        REQUIRE (doc.pads.size() == 1);
        REQUIRE (doc.pads[0].layers.size() == 1);
        CHECK (doc.pads[0].layers[0].hashHex == gc::String::repeatedString ("b", 64));
    }

    // The two shapes together are ambiguous — refused, loudly (the record
    // would silently drop one side's restores).
    {
        auto* mixed = new juce::DynamicObject();
        mixed->setProperty ("asset", gc::core::project::assetToVar ({ hash }));
        auto* legacyPad = new juce::DynamicObject();
        legacyPad->setProperty ("bank", 1);
        legacyPad->setProperty ("pad", 2);
        legacyPad->setProperty ("hash", gc::toolkitText (hash));
        juce::Array<juce::var> legacyPadsMixed;
        legacyPadsMixed.add (juce::var (legacyPad));
        mixed->setProperty ("pads", legacyPadsMixed);
        juce::Array<juce::var> wholeMixed;
        wholeMixed.add (gc::core::project::programToVar (layeredProgram (3, 4, { hash })));
        mixed->setProperty ("whole", wholeMixed);
        CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("removeAsset", juce::var (mixed), pair, reason));
        CHECK (reason.contains ("ambiguous"));
    }

    // The legacy setPadAssignment record translates to the program model: a
    // bare single-hash assignment rebuilds as a one-layer documented-default
    // program, consistent with the v2→v3 doc migration.
    {
        auto* legacyAssignment = new juce::DynamicObject();
        legacyAssignment->setProperty ("bank", 0);
        legacyAssignment->setProperty ("pad", 0);
        legacyAssignment->setProperty ("before", gc::toolkitText (gc::String()));
        legacyAssignment->setProperty ("after", gc::toolkitText (hash));
        legacyAssignment->setProperty ("addedAsset", 1);
        REQUIRE (gc::core::undo::makeCommandPairFromRecord ("setPadAssignment", juce::var (legacyAssignment), pair, reason));
        ProjectDoc doc;
        REQUIRE (pair.forward->apply (doc, reason) != nullptr);
        REQUIRE (doc.pads.size() == 1);
        REQUIRE (doc.pads[0].layers.size() == 1);
        CHECK (doc.pads[0].layers[0].hashHex == hash);
        CHECK (doc.pads[0].layers[0].envReleaseMs == 10);
        REQUIRE (doc.assets.size() == 1);
        REQUIRE (pair.inverse->apply (doc, reason) != nullptr);   // the undo
        CHECK (doc.pads.empty());
        CHECK (doc.assets.empty());   // removed because the forward added it
    }

    // An identity setPadProgram record that claims to have added assets is
    // refused: its inverse would remove assets the pad still references.
    {
        auto* identityRecord = new juce::DynamicObject();
        identityRecord->setProperty ("bank", 0);
        identityRecord->setProperty ("pad", 0);
        identityRecord->setProperty ("before", gc::core::project::programToVar (layeredProgram (0, 0, { hash })));
        identityRecord->setProperty ("after", gc::core::project::programToVar (layeredProgram (0, 0, { hash })));
        juce::Array<juce::var> added;
        added.add (gc::toolkitText (hash));
        identityRecord->setProperty ("addedAssets", added);
        CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setPadProgram", juce::var (identityRecord), pair, reason));
        CHECK (reason.contains ("identity"));
    }

    // A setPadProgram record whose program names a DIFFERENT bank/pad than
    // the command's own refuses (the consistency check).
    {
        auto* foreign = new juce::DynamicObject();
        foreign->setProperty ("bank", 0);
        foreign->setProperty ("pad", 0);
        foreign->setProperty ("after", gc::core::project::programToVar (layeredProgram (1, 1, { hash })));
        CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setPadProgram", juce::var (foreign), pair, reason));
        CHECK (reason.contains ("targets bank 0 pad 0"));
    }

    // A patch whose PATCHED side still references the removed hash refuses
    // (the `to` lost it by construction; carrying it would poison the doc).
    // The FROM side may carry other hashes — it is the pre-cascade state.
    {
        auto* mismatched = new juce::DynamicObject();
        mismatched->setProperty ("asset", gc::core::project::assetToVar ({ hash }));
        juce::Array<juce::var> patches;
        auto* patchObject = new juce::DynamicObject();
        patchObject->setProperty ("bank", 0);
        patchObject->setProperty ("pad", 1);
        patchObject->setProperty ("from", gc::core::project::programToVar (layeredProgram (0, 1, { hash, gc::String::repeatedString ("e", 64) })));
        patchObject->setProperty ("to", gc::core::project::programToVar (layeredProgram (0, 1, { hash })));
        patches.add (juce::var (patchObject));
        mismatched->setProperty ("patches", patches);
        CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("removeAsset", juce::var (mismatched), pair, reason));
        CHECK (reason.contains ("still references the removed hash"));
        // A patch whose sides carry only a foreign hash builds fine: the
        // factory verifies the removed hash's absence from `to`, not the
        // doc's wider asset set (the real doc carried those assets).
        auto* foreign = new juce::DynamicObject();
        foreign->setProperty ("asset", gc::core::project::assetToVar ({ hash }));
        juce::Array<juce::var> foreignPatches;
        auto* foreignPatch = new juce::DynamicObject();
        foreignPatch->setProperty ("bank", 0);
        foreignPatch->setProperty ("pad", 1);
        foreignPatch->setProperty ("from", gc::core::project::programToVar (layeredProgram (0, 1, { gc::String::repeatedString ("e", 64) })));
        foreignPatch->setProperty ("to", gc::core::project::programToVar (layeredProgram (0, 1, { gc::String::repeatedString ("e", 64) })));
        foreignPatches.add (juce::var (foreignPatch));
        foreign->setProperty ("patches", foreignPatches);
        CHECK (gc::core::undo::makeCommandPairFromRecord ("removeAsset", juce::var (foreign), pair, reason));
    }
}

//==============================================================================
// AD-17: quiescence gating and the persisted undo boundary.
//==============================================================================

TEST_CASE ("a save requested mid-command is deferred at the gate and applied at the next quiescent point")
{
    const auto dir = scratchDir ("quiescence");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::ProjectController controller (fs, services);
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);

    // A command is "mid-application": the gate is held by the test.
    controller.undo().gate().beginCommand();
    CHECK (controller.save().ok); // deferred, not refused

    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (project)));
    CHECK (services.hasLine ("deferred at the quiescence gate"));

    // The command finishes; the next quiescent point (tick) applies the save.
    controller.undo().gate().endCommand();
    CHECK (controller.tick (10).ok);
    CHECK (fileExists (fs, gc::toolkitFullPath (project)));
    CHECK (services.hasLine ("applying the explicit save deferred at the quiescence gate"));

    dir.deleteRecursively();
}

TEST_CASE ("container round trip restores the doc and the same undo/redo boundary")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("undo-boundary");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 1000, 0, 80, -20)).ok);
    REQUIRE (stack.undo().ok); // boundary: 2 undo entries, 1 redo entry

    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);

    // A fresh port-worth of bytes: new doc, new stack, restore the boundary.
    ProjectDoc loadedDoc;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loadedDoc, &history, reason).ok);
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

TEST_CASE ("kill mid-edit and relaunch: the last autosave restores as a complete - undo-consistent state")
{
    const auto dir = scratchDir ("restore");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    const ProjectDoc expectedAfterRestore = [&]
    {
        ProjectDoc d;
        d.tempoMilliBpm = 132000;
        d.tracks.push_back (makeTrack (1, "Kick"));
        return d;
    }();

    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        const ProjectDoc& liveDoc = controller.doc();
        gc::ignoreUnused (liveDoc);

        // No explicit save ever happens: the project file does not exist yet.
        controller.requestAutosave();
        CHECK (controller.tick (1000).ok);
        CHECK (fileExists (fs, controller.autosavePathFor (gc::toolkitFullPath (project))));
        CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (project)));

        // "Process death": the controller is dropped without close() ceremony.
    }

    gc::core::project::ProjectController relaunched (fs, services);
    REQUIRE (relaunched.openOrRestore (gc::toolkitFullPath (project)).ok);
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
    const auto staleTemp = gc::toolkitFile (relaunched.autosavePathFor (gc::toolkitFullPath (project)) + ".tmp");
    REQUIRE (fs.open (gc::toolkitFullPath (staleTemp), FileAccessMode::write, staleHandle).ok);
    REQUIRE (fs.write (staleHandle, "partial", 7).ok);
    REQUIRE (fs.close (staleHandle).ok);

    CHECK (relaunched.close().ok);
    gc::core::project::ProjectController third (fs, services);
    CHECK (third.openOrRestore (gc::toolkitFullPath (project)).ok);
    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (staleTemp)));
    CHECK (services.hasLine ("stale partial temp"));

    dir.deleteRecursively();
}

TEST_CASE ("an explicit save supersedes the autosave; save with no open project is refused visibly")
{
    const auto dir = scratchDir ("save-supersedes");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    gc::core::project::ProjectController controller (fs, services);
    CHECK_FALSE (controller.save().ok); // nothing open: a visible refusal
    REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);

    controller.requestAutosave();
    REQUIRE (controller.tick (5).ok);
    const auto autosave = controller.autosavePathFor (gc::toolkitFullPath (project));
    CHECK (fileExists (fs, autosave));

    REQUIRE (controller.save().ok);
    CHECK (fileExists (fs, gc::toolkitFullPath (project)));
    CHECK_FALSE (fileExists (fs, autosave)); // the autosave was superseded
    CHECK_FALSE (controller.hasUnsavedChanges());

    dir.deleteRecursively();
}

TEST_CASE ("second instance: write-open refused naming the lock - read-only fallback works")
{
    const auto dir = scratchDir ("second-instance");
    LogRecorder servicesA, servicesB;
    servicesA.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata-a")));
    servicesB.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata-b")));
    gc::toolkitFile (servicesA.appData).createDirectory();
    gc::toolkitFile (servicesB.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fsA, fsB;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    gc::core::project::ProjectController first (fsA, servicesA);
    REQUIRE (first.create (gc::toolkitFullPath (project)).ok);
    REQUIRE (first.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (first.save().ok);

    gc::core::project::ProjectController second (fsB, servicesB);
    auto refused = second.open (gc::toolkitFullPath (project));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("locked"));
    CHECK (servicesB.hasLine ("project lock refused"));

    // AD-11: the second instance opens read-only with a visible reason, and the
    // read-only controller refuses to save.
    REQUIRE (second.openReadonly (gc::toolkitFullPath (project)).ok);
    CHECK (second.isReadOnly());
    CHECK (second.doc().tracks.size() == 1);
    CHECK_FALSE (second.save().ok);
    CHECK (servicesB.hasLine ("read-only"));

    // After the first instance releases the lock, the second can open for editing.
    CHECK (first.close().ok);
    gc::core::project::ProjectController third (fsB, servicesB);
    REQUIRE (third.open (gc::toolkitFullPath (project)).ok);
    CHECK_FALSE (third.isReadOnly());

    dir.deleteRecursively();
}

TEST_CASE ("open relinks by hash through the app-scoped index and reports missing ones")
{
    const auto dir = scratchDir ("controller-relink");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hashPresent = gc::String::repeatedString ("a", 64);
    const gc::String hashMissing = gc::String::repeatedString ("b", 64);

    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        // The asset references go through asset commands (AD-10) — the story-3
        // direct-doc fixture bypass is settled.
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashPresent })).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { hashMissing })).ok);
        REQUIRE (controller.save().ok);
        CHECK (controller.close().ok);
    }

    {
        gc::core::project::LibraryIndex index;
        REQUIRE (index.registerHash (hashPresent, "kick").ok);
        REQUIRE (index.save (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")).getChildFile (gc::toolkitText ("library-index.json")))).ok);
    }

    gc::core::project::ProjectController reopened (fs, services);
    REQUIRE (reopened.open (gc::toolkitFullPath (project)).ok);
    CHECK (reopened.relinkReport().resolvedHashes.size() == 1);
    CHECK (reopened.relinkReport().missingHashes.size() == 1);
    CHECK (services.hasLine (hashMissing));
    CHECK (services.hasLine ("never path-edited"));

    // No absolute paths anywhere in the container bytes (AD-9).
    const auto bytes = readFileBytes (fs, gc::toolkitFullPath (project));
    const gc::String text = gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
    CHECK_FALSE (text.contains (gc::toolkitFullPath (project)));
    CHECK_FALSE (text.contains (services.appData));

    dir.deleteRecursively();
}

TEST_CASE ("the container always saves the build's current format_version")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("format-version");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    doc.formatVersion = 99; // mutated — the writer must not trust the doc's field
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);

    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    CHECK (loaded.formatVersion == gc::core::project::kCurrentFormatVersion);

    dir.deleteRecursively();
}

TEST_CASE ("a container with invalid UTF-8 bytes is refused - never silently substituted")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("utf8");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    FileHandle handle = kInvalidFileHandle;
    REQUIRE (fs.open (gc::toolkitFullPath (file), FileAccessMode::write, handle).ok);
    const std::uint8_t invalid[] = { 0x7B, 0x22, 0x61, 0x22, 0x3A, 0xFF, 0xFE, 0x7D };
    REQUIRE (fs.write (handle, invalid, sizeof (invalid)).ok);
    REQUIRE (fs.close (handle).ok);

    ProjectDoc doc;
    gc::String reason;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (reason.contains ("UTF-8"));
    CHECK (reason.contains ("proj.gcp"));

    dir.deleteRecursively();
}

TEST_CASE ("atomic save refuses a logical path that already ends in the temp suffix")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("tmp-suffix");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp.tmp")); // collides with its own temp path

    auto refused = gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), gc::String ("x"));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("temp suffix"));
    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (file))); // the sibling was never touched

    dir.deleteRecursively();
}

TEST_CASE ("atomic save: an injected close failure refuses - original intact - temp removed")
{
    gc::shell::windows::PlainFsAdapter realFs;
    InjectingFs fs (realFs);
    const auto dir = scratchDir ("atomic-close");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const auto temp = dir.getChildFile (gc::toolkitText ("proj.gcp.tmp"));

    ProjectDoc doc;
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    const auto originalBytes = readFileBytes (fs, gc::toolkitFullPath (file));

    doc.tempoMilliBpm = 132000;
    fs.failClose = true;
    const auto refusal = gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr);
    CHECK_FALSE (refusal.ok);
    CHECK (refusal.reason.contains ("proj.gcp"));
    CHECK (refusal.reason.contains ("close"));
    fs.failClose = false;

    CHECK (readFileBytes (fs, gc::toolkitFullPath (file)) == originalBytes);
    CHECK_FALSE (fileExists (fs, gc::toolkitFullPath (temp)));

    dir.deleteRecursively();
}

TEST_CASE ("readAllUtf8's load guard is injectable and refuses oversized reads")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("read-guard");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), ProjectDoc {}, nullptr).ok);

    gc::String text;
    auto refused = gc::core::project::readAllUtf8 (fs, gc::toolkitFullPath (file), text, 16);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("load guard"));

    // The default (core budget) passes for the same file.
    CHECK (gc::core::project::readAllUtf8 (fs, gc::toolkitFullPath (file), text).ok);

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

    gc::String reason;
    CHECK_FALSE (stack.restoreHistory (juce::var (history), reason).ok);
    CHECK (reason.contains ("unknown undo op"));
    CHECK (stack.depth() == 1); // the refused restore changed nothing
}

TEST_CASE ("dirty tracking counts undo/redo: an undone edit is unsaved and autosaves")
{
    const auto dir = scratchDir ("revision-dirty");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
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
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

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
        REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        REQUIRE (controller.save().ok); // the project file holds savedState
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 140000)).ok); // newer, unsaved
        controller.requestAutosave();
        REQUIRE (controller.tick (10).ok); // the autosave holds newerState
        CHECK (fileExists (fs, gc::toolkitFullPath (project)));
        CHECK (fileExists (fs, controller.autosavePathFor (gc::toolkitFullPath (project))));
    }

    // Both files exist, the autosave newer: it wins, and the source is logged.
    {
        gc::core::project::ProjectController relaunched (fs, services);
        REQUIRE (relaunched.openOrRestore (gc::toolkitFullPath (project)).ok);
        CHECK (relaunched.doc() == newerState);
        CHECK (services.hasLine ("restoring the last autosave"));
    }

    // A corrupt autosave: the project file is the visible fallback.
    const auto autosavePath = gc::core::project::ProjectController::autosavePathFor (services, gc::toolkitFullPath (project));
    REQUIRE (gc::core::project::writeAtomically (fs, autosavePath, gc::String ("corrupt bytes")).ok);
    {
        gc::core::project::ProjectController relaunched (fs, services);
        REQUIRE (relaunched.openOrRestore (gc::toolkitFullPath (project)).ok);
        CHECK (relaunched.doc() == savedState);
        CHECK (services.hasLine ("falling back to the project file"));
    }

    dir.deleteRecursively();
}

TEST_CASE ("a controller refuses create/open while a project is already open")
{
    const auto dir = scratchDir ("already-open");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.create (gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("a.gcp")))).ok);

    auto secondCreate = controller.create (gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("b.gcp"))));
    CHECK_FALSE (secondCreate.ok);
    CHECK (secondCreate.reason.contains ("already open"));

    auto secondOpen = controller.open (gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("a.gcp"))));
    CHECK_FALSE (secondOpen.ok);
    CHECK (secondOpen.reason.contains ("already open"));

    dir.deleteRecursively();
}

TEST_CASE ("same-named projects in different directories get distinct autosave slots")
{
    const auto dir = scratchDir ("autosave-slots");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));

    const auto pathA = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("nestedA")).getChildFile (gc::toolkitText ("proj.gcp")));
    const auto pathB = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("nestedB")).getChildFile (gc::toolkitText ("proj.gcp")));
    CHECK (gc::core::project::ProjectController::autosavePathFor (services, pathA)
           != gc::core::project::ProjectController::autosavePathFor (services, pathB));

    dir.deleteRecursively();
}

TEST_CASE ("a backward clock jump resyncs the autosave clock instead of stalling it")
{
    const auto dir = scratchDir ("clock-jump");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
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

//==============================================================================
// Story 9: the pattern (CAP-8 + the step velocity lane) — the v4→v5 migration,
// the v5 round trip with strict per-field refusals, the step/length/swing
// commands through the stack, the factory rebuild, the persisted history, and
// CAP-5's lane survival (a step edited to 127 is still exactly 127 after save
// and reload).
//==============================================================================

TEST_CASE ("a v4 container migrates: the absent pattern reads as the default empty pattern; the next save stamps the current version")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v4-pattern-migration");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // A story-8 v4 file: the "patterns": {} placeholder (the writer's shape).
    const auto v4WithKey = R"({ "format_version": 4, "sample_rate": 48000, "tempo": 132000, "capture_velocity": 120,
                                "tracks": [], "assets": [], "patterns": {} })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v4WithKey).ok);
    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.formatVersion == 4);   // the loaded file's provenance
    CHECK (doc.pattern == gc::core::project::Pattern {});   // the migration default (empty pattern)

    // A v4 file without the key at all migrates identically.
    const auto v4WithoutKey = R"({ "format_version": 4, "sample_rate": 48000, "tempo": 132000, "capture_velocity": 120,
                                   "tracks": [], "assets": [] })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v4WithoutKey).ok);
    ProjectDoc doc2;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc2, nullptr, reason).ok);
    CHECK (doc2.pattern == gc::core::project::Pattern {});

    // The next save stamps the build's current version — and the persisted
    // record is REQUIRED on reload.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc2, nullptr).ok);
    const auto bytes = readFileBytes (fs, gc::toolkitFullPath (file));
    const auto text = gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
    const auto parsed = juce::JSON::parse (gc::toolkitText (text));
    CHECK ((int) parsed.getProperty ("format_version", juce::var (0)) == gc::core::project::kCurrentFormatVersion);
    const auto patterns = parsed.getProperty ("patterns", juce::var());
    CHECK (patterns.getDynamicObject() != nullptr);
    CHECK ((int) patterns.getProperty ("length", juce::var (0)) == gc::core::kDefaultPatternLength);
    CHECK ((int) patterns.getProperty ("swing", juce::var (0)) == gc::core::kDefaultSwingPercent);
    CHECK ((long long) patterns.getProperty ("seed", juce::var (0)) == (long long) gc::core::kDefaultProjectSeed);

    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded == doc2);   // the migrated pattern compares equal across the reload
    CHECK (reloaded.formatVersion == gc::core::project::kCurrentFormatVersion);

    dir.deleteRecursively();
}

TEST_CASE ("a v5 container round-trips the pattern exactly; corrupt fields refuse naming the field")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v5-pattern");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    doc.pattern.length = 32;
    doc.pattern.swing = 58;
    doc.pattern.seed = 1234567890;
    {
        gc::core::project::PatternStep step;
        step.bank = 0; step.pad = 0; step.step = 0; step.on = 1;
        step.velocity = 127; step.probability = 75; step.ratchet = 4; step.length = 60;
        doc.pattern.steps.push_back (step);
    }
    {
        gc::core::project::PatternStep step;
        step.bank = 1; step.pad = 15; step.step = 31; step.on = 0;   // a dormant, toggled-off record
        step.velocity = 50; step.probability = 0; step.ratchet = 1; step.length = 1;
        doc.pattern.steps.push_back (step);
    }
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    CHECK (loaded == doc);   // exact per-field round trip
    REQUIRE (loaded.pattern.steps.size() == 2);
    CHECK (loaded.pattern.steps[0].velocity == 127);
    CHECK (loaded.pattern.steps[0].probability == 75);
    CHECK (loaded.pattern.steps[0].ratchet == 4);
    CHECK (loaded.pattern.steps[0].length == 60);
    CHECK (loaded.pattern.steps[1].on == 0);
    CHECK (loaded.pattern.steps[1].step == 31);   // a dormant slot survives past the length
    CHECK (loaded.formatVersion == gc::core::project::kCurrentFormatVersion);

    // The corrupt-field matrix: each refusal names the field (the ONE
    // validator's reason travels through the loader).
    const auto stepFixture = [] (const gc::String& overrides)
    {
        return gc::String (R"({ "format_version": 5, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                  "tracks": [], "assets": [],
                                  "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [ { )")
                   + overrides + gc::String (R"( } ] } })");
    };
    const auto patternFixture = [] (const gc::String& patternsJson)
    {
        return gc::String (R"({ "format_version": 5, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                  "tracks": [], "assets": [], "patterns": )")
                   + patternsJson + gc::String (R"( })");
    };
    struct CorruptCase { const gc::String json; const gc::String names; };
    const CorruptCase cases[] =
    {
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 0, \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "velocity 0" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 200, \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "velocity 200" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 101, \"ratchet\": 1, \"gate\": 100"), "probability 101" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 5, \"gate\": 100"), "ratchet 5" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 0"), "gate 0" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 101"), "gate 101" },
        { stepFixture ("\"bank\": 8, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "bank/pad 8/0" },
        { stepFixture ("\"bank\": 0, \"pad\": 16, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "bank/pad 0/16" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 64, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "step index 64" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 2, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "'on' 2" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": \"127\", \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "integer field" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "integer field" },   // the velocity key dropped
        { patternFixture ("{ \"length\": 0, \"swing\": 50, \"seed\": 1, \"steps\": [] }"), "length 0" },
        { patternFixture ("{ \"length\": 65, \"swing\": 50, \"seed\": 1, \"steps\": [] }"), "length 65" },
        { patternFixture ("{ \"length\": 16, \"swing\": 49, \"seed\": 1, \"steps\": [] }"), "swing 49" },
        { patternFixture ("{ \"length\": 16, \"swing\": 101, \"seed\": 1, \"steps\": [] }"), "swing 101" },
        { patternFixture ("{ \"length\": 16, \"swing\": 50, \"seed\": \"1\", \"steps\": [] }"), "seed as an integer" },
        { patternFixture ("{ \"length\": 16, \"swing\": 50, \"seed\": 1 }"), "steps" },   // the steps key dropped
        { patternFixture ("{ \"length\": 16, \"swing\": 50, \"seed\": 1, \"steps\": [ { \"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100 }, { \"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 0, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100 } ] }"), "duplicate pattern step" },
    };
    for (const auto& corrupt : cases)
    {
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), corrupt.json).ok);
        ProjectDoc refused;
        CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
        CHECK (reason.contains (corrupt.names));
    }

    // A newer version refuses, naming found vs supported. Story 21: the
    // ceiling is 12 - a v12 container loads (its own strict rule set), so the
    // refusing fixture is v13.
    const auto v9Refusal = R"({ "format_version": 13, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                          "tracks": [], "assets": [], "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v9Refusal).ok);
    ProjectDoc refused;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
    CHECK (reason.contains ("13"));
    CHECK (reason.contains ("supported 1..12"));
    dir.deleteRecursively();
}

TEST_CASE ("the step commands: one undoable field move - undo and redo restore exactly; nothing else moves")
{
    ProjectDoc doc;
    doc.tempoMilliBpm = 132000;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    gc::core::undo::UndoStack stack (doc);
    const ProjectDoc original = doc;   // snapshot BEFORE any step command (empty pattern)

    // Create the step (the tap's default: the capture tier's velocity,
    // probability 100 %, ratchet 1, gate 100 %), then edit its lane to 127,
    // then its probability to 75 — each ONE command.
    gc::core::project::PatternStep created;
    created.bank = 2; created.pad = 5; created.step = 9; created.on = 1;
    created.velocity = gc::core::kDefaultCaptureVelocity;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 2, 5, 9, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, created })).ok);
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].velocity == gc::core::kDefaultCaptureVelocity);

    gc::core::project::PatternStep lane127 = created;
    lane127.velocity = 127;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 2, 5, 9, gc::core::undo::SetStepCommand::Slot { true, created },
                 gc::core::undo::SetStepCommand::Slot { true, lane127 })).ok);
    CHECK (doc.pattern.steps[0].velocity == 127);

    gc::core::project::PatternStep prob75 = lane127;
    prob75.probability = 75;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 2, 5, 9, gc::core::undo::SetStepCommand::Slot { true, lane127 },
                 gc::core::undo::SetStepCommand::Slot { true, prob75 })).ok);
    CHECK (doc.pattern.steps[0].probability == 75);

    // The pattern-with-the-step-reset compares equal to the original snapshot
    // except the step fields — no other field moved.
    ProjectDoc stepReset = doc;
    stepReset.pattern = gc::core::project::Pattern {};
    CHECK (stepReset == original);

    // Undo everything: the exact prior states, then the empty pattern.
    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.steps[0].velocity == 127);
    CHECK (doc.pattern.steps[0].probability == 100);
    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.steps[0].velocity == gc::core::kDefaultCaptureVelocity);
    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.steps.empty());
    CHECK (doc.tempoMilliBpm == 132000);   // the other fields never moved
    CHECK (doc.pattern.length == gc::core::kDefaultPatternLength);

    // Redo re-applies in order.
    REQUIRE (stack.redo().ok);
    CHECK (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].velocity == gc::core::kDefaultCaptureVelocity);
    REQUIRE (stack.redo().ok);
    REQUIRE (stack.redo().ok);
    CHECK (doc.pattern.steps[0].velocity == 127);
    CHECK (doc.pattern.steps[0].probability == 75);
}

//==============================================================================
// The step delete: the DEL gesture reuses SetStepCommand's present→absent
// shape. The removal is one undoable command; the record (including its
// note-qualified identity and every authored field) comes back byte-exact.
//==============================================================================

TEST_CASE ("the step delete: a present-to-absent SetStepCommand removes exactly one record; undo and redo restore it exactly")
{
    using Command = gc::core::undo::SetStepCommand;
    using Slot = Command::Slot;

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    // The target carries non-default fields; a neighbour shares the step's
    // row so the removal must be precisely one record.
    gc::core::project::PatternStep target;
    target.bank = 0; target.pad = 3; target.step = 2; target.on = 0;
    target.velocity = 111; target.offset = -37; target.probability = 65;
    target.ratchet = 3; target.length = 42;
    gc::core::project::PatternStep neighbour;
    neighbour.bank = 0; neighbour.pad = 5; neighbour.step = 2; neighbour.on = 1;
    neighbour.velocity = 90;
    REQUIRE (stack.push (std::make_unique<Command> (0, 3, 2, Slot {}, Slot { true, target })).ok);
    REQUIRE (stack.push (std::make_unique<Command> (0, 5, 2, Slot {}, Slot { true, neighbour })).ok);
    const ProjectDoc beforeDelete = doc;
    REQUIRE (doc.pattern.steps.size() == 2);

    const int depthBefore = stack.depth();
    auto deleteCommand = std::make_unique<Command> (0, 3, 2, Slot { true, target }, Slot {});
    CHECK (deleteCommand->label().contains ("removed"));
    REQUIRE (stack.push (std::move (deleteCommand)).ok);
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0] == neighbour);

    // The exact pre-delete doc comes back on undo; redo removes again.
    REQUIRE (stack.undo().ok);
    CHECK (doc == beforeDelete);
    REQUIRE (stack.redo().ok);
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0] == neighbour);

    // Note-qualified leg: deleting (0,3,2,note 60) leaves the 67 sibling.
    gc::core::project::PatternStep note60;
    note60.bank = 0; note60.pad = 3; note60.step = 2; note60.on = 1;
    note60.velocity = 90; note60.note = 60;
    gc::core::project::PatternStep note67 = note60;
    note67.note = 67; note67.velocity = 55;
    REQUIRE (stack.push (std::make_unique<Command> (0, 3, 2, 60, Slot {}, Slot { true, note60 })).ok);
    REQUIRE (stack.push (std::make_unique<Command> (0, 3, 2, 67, Slot {}, Slot { true, note67 })).ok);
    const ProjectDoc beforeNoteDelete = doc;
    REQUIRE (stack.push (std::make_unique<Command> (0, 3, 2, 60, Slot { true, note60 }, Slot {})).ok);
    REQUIRE (doc.pattern.steps.size() == 2);   // neighbour + the 67 sibling
    for (const auto& step : doc.pattern.steps)
        CHECK (step.note != 60);
    REQUIRE (stack.undo().ok);
    CHECK (doc == beforeNoteDelete);
    REQUIRE (doc.pattern.steps.size() == 3);
    CHECK (doc.pattern.steps[0].note == 60);   // the canonical element-wise order
    CHECK (doc.pattern.steps[1].note == 67);
    CHECK (doc.pattern.steps[0].velocity == 90);
    CHECK (doc.pattern.steps[1].velocity == 55);

    // A drifted before-slot refuses, leaving the undo depth untouched.
    auto driftedStep = note60;
    driftedStep.velocity = 101;
    REQUIRE ((int) stack.depth() >= depthBefore);
    const int depthBeforeRefusals = stack.depth();
    auto drifted = stack.push (std::make_unique<Command> (0, 3, 2, 60, Slot { true, driftedStep }, Slot {}));
    CHECK_FALSE (drifted.ok);
    CHECK (drifted.reason.contains ("no longer matches the recorded pre-state"));
    CHECK (stack.depth() == depthBeforeRefusals);

    // An absent→absent command is an identity no-op (no undo entry).
    auto absent = stack.push (std::make_unique<Command> (0, 7, 9, Slot {}, Slot {}));
    CHECK_FALSE (absent.ok);
    CHECK (absent.reason.contains ("identical"));
    CHECK (stack.depth() == depthBeforeRefusals);
}

TEST_CASE ("the step delete survives save/reload: the before-only setStep record rebuilds through the factory and the restored undo re-creates the step")
{
    using Command = gc::core::undo::SetStepCommand;
    using Slot = Command::Slot;

    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("step-delete-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    gc::core::project::PatternStep authored;
    authored.bank = 0; authored.pad = 3; authored.step = 2; authored.on = 0;
    authored.velocity = 77; authored.offset = -19; authored.probability = 80;
    authored.ratchet = 2; authored.length = 55;
    REQUIRE (stack.push (std::make_unique<Command> (0, 3, 2, Slot {}, Slot { true, authored })).ok);
    const ProjectDoc withStep = doc;
    REQUIRE (stack.push (std::make_unique<Command> (0, 3, 2, Slot { true, authored }, Slot {})).ok);
    CHECK (doc.pattern.steps.empty());
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);

    ProjectDoc loaded;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, &history, reason).ok);
    CHECK (loaded.pattern.steps.empty());   // the deletion is the saved state

    gc::core::undo::UndoStack restored (loaded);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 2);
    CHECK (restored.redoDepth() == 0);
    REQUIRE (restored.undo().ok);
    CHECK (loaded == withStep);   // every authored field restored exactly
    REQUIRE (loaded.pattern.steps.size() == 1);
    CHECK (loaded.pattern.steps[0] == authored);
    REQUIRE (restored.redo().ok);
    CHECK (loaded.pattern.steps.empty());
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), loaded, &restored).ok);
    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded == loaded);

    // Hand-build the before-only record: the factory rebuilds both directions.
    auto* record = new juce::DynamicObject();
    record->setProperty ("bank", 0);
    record->setProperty ("pad", 3);
    record->setProperty ("step", 2);
    record->setProperty ("before", gc::core::project::patternStepToVar (authored));
    gc::core::undo::CommandPair pair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (record), pair, reason));
    // The before-only shape's forward applies to a doc carrying the step.
    ProjectDoc replay;
    replay.pattern.steps.push_back (authored);
    REQUIRE (pair.forward->apply (replay, reason) != nullptr);
    CHECK (replay.pattern.steps.empty());   // the saved deletion
    REQUIRE (pair.inverse->apply (replay, reason) != nullptr);
    REQUIRE (replay.pattern.steps.size() == 1);
    CHECK (replay.pattern.steps[0] == authored);

    // A record with NEITHER key is an identity and is refused.
    auto* emptyRecord = new juce::DynamicObject();
    emptyRecord->setProperty ("bank", 0);
    emptyRecord->setProperty ("pad", 3);
    emptyRecord->setProperty ("step", 2);
    gc::core::undo::CommandPair emptyPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (emptyRecord), emptyPair, reason));
    CHECK (reason.contains ("identity"));

    // The note-keyed variant carries its identity through the same shape.
    auto note60 = authored;
    note60.bank = 0; note60.pad = 4; note60.step = 5; note60.note = 60;
    gc::core::undo::UndoStack noteStack (doc);
    REQUIRE (noteStack.push (std::make_unique<Command> (0, 4, 5, 60, Slot {}, Slot { true, note60 })).ok);
    REQUIRE (noteStack.push (std::make_unique<Command> (0, 4, 5, 60, Slot { true, note60 }, Slot {})).ok);
    auto* noteObject = new juce::DynamicObject();
    noteObject->setProperty ("bank", 0);
    noteObject->setProperty ("pad", 4);
    noteObject->setProperty ("step", 5);
    noteObject->setProperty ("note", 60);
    noteObject->setProperty ("before", gc::core::project::patternStepToVar (note60));
    const juce::var noteRecord (noteObject);
    CHECK ((int) noteObject->getProperty ("note") == 60);
    CHECK_FALSE (noteObject->hasProperty ("after"));
    gc::core::undo::CommandPair notePair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("setStep", noteRecord, notePair, reason));
    ProjectDoc noteReplay (doc);
    noteReplay.pattern.steps.clear();
    REQUIRE (notePair.inverse->apply (noteReplay, reason) != nullptr);
    REQUIRE (noteReplay.pattern.steps.size() == 1);
    CHECK (noteReplay.pattern.steps[0].note == 60);
    CHECK (noteReplay.pattern.steps[0] == note60);

    dir.deleteRecursively();
}

TEST_CASE ("the step command refuses identity edits, drifted pre-states, out-of-range proposals and a full pattern")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    // An out-of-range proposal is refused through the ONE validator.
    gc::core::project::PatternStep step;
    step.bank = 0; step.pad = 0; step.step = 0; step.on = 1;
    step.velocity = 200;
    auto refusedRange = stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 0, gc::core::undo::SetStepCommand::Slot {}, gc::core::undo::SetStepCommand::Slot { true, step }));
    CHECK_FALSE (refusedRange.ok);
    CHECK (refusedRange.reason.contains ("velocity 200"));
    CHECK (doc.pattern.steps.empty());

    // Create the step (velocity 90), then re-push the identical state: the
    // identity edit is refused before anything moves (no no-op undo entry).
    step.velocity = 90;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 0, 0, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    REQUIRE (doc.pattern.steps.size() == 1);
    const int depthAfterCreate = 1;
    auto refusedIdentity = stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 0, gc::core::undo::SetStepCommand::Slot { true, step },
        gc::core::undo::SetStepCommand::Slot { true, step }));
    CHECK_FALSE (refusedIdentity.ok);
    CHECK (refusedIdentity.reason.contains ("identical"));
    CHECK (stack.depth() == depthAfterCreate);

    // A created step whose pre-state later drifts is refused loudly.
    gc::core::project::PatternStep edited = step;
    edited.velocity = 100;
    doc.pattern.steps[0].velocity = 40;   // mutated outside a command — an AD-10 violation
    auto drifted = stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 0, gc::core::undo::SetStepCommand::Slot { true, step },
        gc::core::undo::SetStepCommand::Slot { true, edited }));
    CHECK_FALSE (drifted.ok);
    CHECK (drifted.reason.contains ("no longer matches the recorded pre-state"));
    doc.pattern.steps[0].velocity = 90;   // restore for the budget leg

    // The persisted step-record budget: the 513th record is refused with the
    // numbers (AD-5) — 512 records fill the budget (128 (bank,pad) slots x 4
    // 16th slots; the already-created (0,0,0) record is one of them).
    for (int slot = 0; slot < 4 && (int) doc.pattern.steps.size() < (int) gc::core::kMaxPatternSteps; ++slot)
        for (int bank = 0; bank < gc::core::kPadBanks && (int) doc.pattern.steps.size() < (int) gc::core::kMaxPatternSteps; ++bank)
            for (int pad = bank == 0 && slot == 0 ? 1 : 0; pad < gc::core::kPadsPerBank && (int) doc.pattern.steps.size() < (int) gc::core::kMaxPatternSteps; ++pad)
            {
                gc::core::project::PatternStep filler;
                filler.bank = bank; filler.pad = pad; filler.step = slot; filler.on = 1;
                REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                             bank, pad, slot, gc::core::undo::SetStepCommand::Slot {},
                             gc::core::undo::SetStepCommand::Slot { true, filler })).ok);
            }
    REQUIRE ((int) doc.pattern.steps.size() == (int) gc::core::kMaxPatternSteps);
    gc::core::project::PatternStep overflow;
    overflow.bank = 0; overflow.pad = 0; overflow.step = 4; overflow.on = 1;
    auto refusedBudget = stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 0, 4, gc::core::undo::SetStepCommand::Slot {}, gc::core::undo::SetStepCommand::Slot { true, overflow }));
    CHECK_FALSE (refusedBudget.ok);
    CHECK (refusedBudget.reason.contains ("512-record budget"));
    CHECK ((int) doc.pattern.steps.size() == (int) gc::core::kMaxPatternSteps);
}

TEST_CASE ("the length and swing commands: one undoable move each; out-of-range refused")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPatternLengthCommand> (16, 5)).ok);
    CHECK (doc.pattern.length == 5);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetSwingCommand> (50, 54)).ok);
    CHECK (doc.pattern.swing == 54);

    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.swing == 50);
    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.length == 16);
    REQUIRE (stack.redo().ok);
    REQUIRE (stack.redo().ok);
    CHECK (doc.pattern.length == 5);
    CHECK (doc.pattern.swing == 54);

    // Length 0 / > 64 and swing outside 50..100 are refused, naming the range.
    auto refusedLength = stack.push (std::make_unique<gc::core::undo::SetPatternLengthCommand> (5, 0));
    CHECK_FALSE (refusedLength.ok);
    CHECK (refusedLength.reason.contains ("length 0"));
    auto refusedLengthHigh = stack.push (std::make_unique<gc::core::undo::SetPatternLengthCommand> (5, 65));
    CHECK_FALSE (refusedLengthHigh.ok);
    auto refusedSwing = stack.push (std::make_unique<gc::core::undo::SetSwingCommand> (54, 49));
    CHECK_FALSE (refusedSwing.ok);
    CHECK (refusedSwing.reason.contains ("swing 49"));
    auto refusedSwingHigh = stack.push (std::make_unique<gc::core::undo::SetSwingCommand> (54, 101));
    CHECK_FALSE (refusedSwingHigh.ok);

    // A drifted pre-state refuses loudly too.
    doc.pattern.length = 16;   // the AD-10 violation
    auto drifted = stack.push (std::make_unique<gc::core::undo::SetPatternLengthCommand> (5, 32));
    CHECK_FALSE (drifted.ok);
    CHECK (drifted.reason.contains ("no longer matches the recorded pre-state"));
    CHECK (doc.pattern.length == 16);
}

TEST_CASE ("the persisted history rebuilds the pattern commands; the boundary replays through the factory")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("pattern-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    gc::core::project::PatternStep step;
    step.bank = 0; step.pad = 3; step.step = 2; step.on = 1;
    step.velocity = 120; step.probability = 60; step.ratchet = 2; step.length = 40;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 3, 2, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPatternLengthCommand> (16, 5)).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetSwingCommand> (50, 66)).ok);
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);

    ProjectDoc loadedDoc;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loadedDoc, &history, reason).ok);
    CHECK (loadedDoc.pattern.steps.size() == 1);
    CHECK (loadedDoc.pattern.length == 5);
    CHECK (loadedDoc.pattern.swing == 66);

    gc::core::undo::UndoStack restored (loadedDoc);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 3);
    CHECK (restored.redoDepth() == 0);

    // The rebuilt boundary replays exactly: undo restores the default pattern.
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.pattern.swing == 50);
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.pattern.length == 16);
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.pattern.steps.empty());
    REQUIRE (restored.redo().ok);
    REQUIRE (restored.redo().ok);
    REQUIRE (restored.redo().ok);
    CHECK (loadedDoc.pattern.swing == 66);
    CHECK (loadedDoc.pattern.length == 5);
    CHECK (loadedDoc.pattern.steps[0].velocity == 120);

    // The factory rebuilds the pair from a step record; the rebuilt commands replay.
    gc::core::project::PatternStep factoryStep = step;
    factoryStep.bank = 1;
    factoryStep.pad = 2;
    factoryStep.step = 4;
    auto* record = new juce::DynamicObject();
    record->setProperty ("bank", 1);
    record->setProperty ("pad", 2);
    record->setProperty ("step", 4);
    record->setProperty ("after", gc::core::project::patternStepToVar (factoryStep));
    gc::core::undo::CommandPair pair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (record), pair, reason));
    ProjectDoc replay;
    REQUIRE (pair.forward->apply (replay, reason) != nullptr);
    REQUIRE (replay.pattern.steps.size() == 1);
    CHECK (replay.pattern.steps[0].velocity == 120);
    REQUIRE (pair.inverse->apply (replay, reason) != nullptr);
    CHECK (replay.pattern.steps.empty());

    // Corrupt records are refused: identity, a foreign slot, an out-of-range
    // field, and missing integers.
    auto* identityRecord = new juce::DynamicObject();
    identityRecord->setProperty ("bank", 1);
    identityRecord->setProperty ("pad", 2);
    identityRecord->setProperty ("step", 4);
    identityRecord->setProperty ("before", gc::core::project::patternStepToVar (factoryStep));
    identityRecord->setProperty ("after", gc::core::project::patternStepToVar (factoryStep));
    gc::core::undo::CommandPair identityPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (identityRecord), identityPair, reason));
    CHECK (reason.contains ("identity"));

    auto* foreignRecord = new juce::DynamicObject();
    foreignRecord->setProperty ("bank", 1);
    foreignRecord->setProperty ("pad", 2);
    foreignRecord->setProperty ("step", 4);
    gc::core::project::PatternStep foreign = factoryStep;
    foreign.bank = 5;
    foreignRecord->setProperty ("after", gc::core::project::patternStepToVar (foreign));
    gc::core::undo::CommandPair foreignPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (foreignRecord), foreignPair, reason));
    CHECK (reason.contains ("targets bank 1"));

    auto* rangeRecord = new juce::DynamicObject();
    rangeRecord->setProperty ("bank", 1);
    rangeRecord->setProperty ("pad", 2);
    rangeRecord->setProperty ("step", 4);
    gc::core::project::PatternStep outOfRange = factoryStep;
    outOfRange.probability = 101;
    rangeRecord->setProperty ("after", gc::core::project::patternStepToVar (outOfRange));
    gc::core::undo::CommandPair rangePair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (rangeRecord), rangePair, reason));
    CHECK (reason.contains ("probability 101"));

    auto* sparseRecord = new juce::DynamicObject();
    sparseRecord->setProperty ("after", gc::core::project::patternStepToVar (step));
    gc::core::undo::CommandPair sparsePair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (sparseRecord), sparsePair, reason));
    CHECK (reason.contains ("integer bank/pad/step"));

    // The length/swing factory branches validate both sides through the ONE
    // persisted ranges.
    auto* lengthRecord = new juce::DynamicObject();
    lengthRecord->setProperty ("before", 16);
    lengthRecord->setProperty ("after", 0);
    gc::core::undo::CommandPair lengthPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setPatternLength", juce::var (lengthRecord), lengthPair, reason));
    CHECK (reason.contains ("length outside"));

    auto* swingRecord = new juce::DynamicObject();
    swingRecord->setProperty ("before", 50);
    swingRecord->setProperty ("after", 101);
    gc::core::undo::CommandPair swingPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setSwing", juce::var (swingRecord), swingPair, reason));
    CHECK (reason.contains ("swing outside"));

    auto* goodLengthRecord = new juce::DynamicObject();
    goodLengthRecord->setProperty ("before", 16);
    goodLengthRecord->setProperty ("after", 32);
    gc::core::undo::CommandPair goodLengthPair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("setPatternLength", juce::var (goodLengthRecord), goodLengthPair, reason));
    ProjectDoc lengthReplay;
    REQUIRE (goodLengthPair.forward->apply (lengthReplay, reason) != nullptr);
    CHECK (lengthReplay.pattern.length == 32);
    REQUIRE (goodLengthPair.inverse->apply (lengthReplay, reason) != nullptr);
    CHECK (lengthReplay.pattern.length == 16);

    dir.deleteRecursively();
}

TEST_CASE ("lane survival (CAP-5): a step edited to 127 in the lane is still exactly 127 after save and reload")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("lane-survival");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    gc::core::project::PatternStep created;
    created.bank = 0; created.pad = 0; created.step = 0; created.on = 1;
    created.velocity = gc::core::kDefaultCaptureVelocity;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 0, 0, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, created })).ok);
    gc::core::project::PatternStep lane127 = created;
    lane127.velocity = 127;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 0, 0, gc::core::undo::SetStepCommand::Slot { true, created },
                 gc::core::undo::SetStepCommand::Slot { true, lane127 })).ok);

    // Save (post-command state), reopen fresh: exactly 127, nothing else moved.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);
    const auto savedDoc = doc;
    ProjectDoc loadedDoc;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loadedDoc, &history, reason).ok);
    REQUIRE (loadedDoc.pattern.steps.size() == 1);
    CHECK (loadedDoc.pattern.steps[0].velocity == 127);   // the lane value's one home holds
    CHECK (loadedDoc == savedDoc);

    dir.deleteRecursively();
}

//==============================================================================
// Story 10: the recorded timing (CAP-9) — the v5→v6 migration, the v6 round
// trip with strict per-field refusals, the four new commands (the take
// commit, quantise, count-in bars, quantise strength), and the factory
// rebuild of all of them.
//==============================================================================

TEST_CASE ("a v5 container migrates: offsets read 0 and the v6 defaults apply; the next save stamps the current version")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v5-story10-migration");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // A story-9 v5 file: the pattern record carries no offset keys and the
    // doc carries no count-in/strength keys.
    const auto v5 = R"({ "format_version": 5, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                         "tracks": [], "assets": [],
                         "patterns": { "length": 16, "swing": 50, "seed": 1,
                                       "steps": [ { "bank": 0, "pad": 0, "step": 3, "on": 1, "velocity": 90,
                                                    "probability": 100, "ratchet": 1, "gate": 100 } ] } })";
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v5).ok);
    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.formatVersion == 5);   // the loaded file's provenance
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].offset == 0);                  // the migration: the absent offset reads 0
    CHECK (doc.countInBars == gc::core::kDefaultCountInBars);           // the v6 defaults
    CHECK (doc.quantiseStrength == gc::core::kDefaultQuantiseStrength);

    // The next save stamps the current version, writes the offset key, and
    // the v6 defaults.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    const auto bytes = readFileBytes (fs, gc::toolkitFullPath (file));
    const auto text = gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
    const auto parsed = juce::JSON::parse (gc::toolkitText (text));
    CHECK ((int) parsed.getProperty ("format_version", juce::var (0)) == gc::core::project::kCurrentFormatVersion);
    CHECK ((int) parsed.getProperty ("count_in_bars", juce::var (-1)) == gc::core::kDefaultCountInBars);
    CHECK ((int) parsed.getProperty ("quantise_strength", juce::var (-1)) == gc::core::kDefaultQuantiseStrength);

    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded == doc);   // the migrated doc compares equal across the reload

    dir.deleteRecursively();
}

TEST_CASE ("a v6 container round-trips the recorded offsets exactly; corrupt fields refuse naming the field")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v6-recorded-timing");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    doc.countInBars = 2;
    doc.quantiseStrength = 75;
    doc.pattern.length = 16;
    doc.pattern.swing = 54;
    {
        gc::core::project::PatternStep step;
        step.bank = 0; step.pad = 0; step.step = 0; step.on = 1;
        step.velocity = 90; step.probability = 100; step.ratchet = 1; step.length = 0;   // former gate 100 = natural
        step.offset = 1234;
        doc.pattern.steps.push_back (step);
    }
    {
        gc::core::project::PatternStep step;
        step.bank = 1; step.pad = 5; step.step = 7; step.on = 1;
        step.velocity = 120; step.probability = 75; step.ratchet = 2; step.length = 40;
        step.offset = -98765;   // a negative residual (an early capture)
        doc.pattern.steps.push_back (step);
    }
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    CHECK (loaded == doc);   // the exact per-field round trip, offsets included
    REQUIRE (loaded.pattern.steps.size() == 2);
    CHECK (loaded.pattern.steps[0].offset == 1234);
    CHECK (loaded.pattern.steps[1].offset == -98765);
    CHECK (loaded.countInBars == 2);
    CHECK (loaded.quantiseStrength == 75);
    CHECK (loaded.formatVersion == gc::core::project::kCurrentFormatVersion);

    // The corrupt-field matrix: each refusal names the field (the ONE
    // validator's reason travels through the loader).
    const auto stepFixture = [] (const gc::String& overrides)
    {
        return gc::String (R"({ "format_version": 6, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                  "count_in_bars": 1, "quantise_strength": 100,
                                  "tracks": [], "assets": [],
                                  "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [ { )")
                   + overrides + gc::String (R"( } ] } })");
    };
    const auto docFixture = [] (const gc::String& topLevel, const gc::String& patternsJson)
    {
        return gc::String (R"({ "format_version": 6, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90, )")
                   + topLevel + gc::String (R"("tracks": [], "assets": [], "patterns": )")
                   + patternsJson + gc::String (R"( })");
    };
    struct CorruptCase { const gc::String json; const gc::String names; };
    const CorruptCase cases[] =
    {
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100, \"offset\": 805306368000"), "offset 805306368000" },   // ~745x the bound
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100, \"offset\": -805306368000"), "offset -805306368000" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100, \"offset\": \"1234\""), "not an integer" },
        { stepFixture ("\"bank\": 0, \"pad\": 0, \"step\": 0, \"on\": 1, \"velocity\": 90, \"probability\": 100, \"ratchet\": 1, \"gate\": 100"), "lacks the integer 'offset'" },   // a v6 record without the offset key
        { docFixture ("\"count_in_bars\": 3, \"quantise_strength\": 100, ", "{ \"length\": 16, \"swing\": 50, \"seed\": 1, \"steps\": [] }"), "count-in bars 3" },
        { docFixture ("\"count_in_bars\": 1, \"quantise_strength\": 101, ", "{ \"length\": 16, \"swing\": 50, \"seed\": 1, \"steps\": [] }"), "quantise strength 101" },
        { docFixture ("\"count_in_bars\": 1, ", "{ \"length\": 16, \"swing\": 50, \"seed\": 1, \"steps\": [] }"), "requires the count-in bars" },   // the strength key dropped
        { docFixture ("\"quantise_strength\": 100, ", "{ \"length\": 16, \"swing\": 50, \"seed\": 1, \"steps\": [] }"), "requires the count-in bars" },
        { docFixture ("\"count_in_bars\": \"1\", \"quantise_strength\": 100, ", "{ \"length\": 16, \"swing\": 50, \"seed\": 1, \"steps\": [] }"), "requires the count-in bars" },
    };
    for (const auto& corrupt : cases)
    {
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), corrupt.json).ok);
        ProjectDoc refused;
        CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
        CHECK (reason.contains (corrupt.names));
    }

    dir.deleteRecursively();
}

TEST_CASE ("the count-in and strength commands: one undoable move each; out-of-range and identity refused")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    CHECK (doc.countInBars == gc::core::kDefaultCountInBars);
    CHECK (doc.quantiseStrength == gc::core::kDefaultQuantiseStrength);

    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetCountInBarsCommand> (1, 0)).ok);
    CHECK (doc.countInBars == 0);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (100, 50)).ok);
    CHECK (doc.quantiseStrength == 50);

    REQUIRE (stack.undo().ok);
    CHECK (doc.quantiseStrength == 100);
    REQUIRE (stack.undo().ok);
    CHECK (doc.countInBars == 1);
    REQUIRE (stack.redo().ok);
    REQUIRE (stack.redo().ok);
    CHECK (doc.countInBars == 0);
    CHECK (doc.quantiseStrength == 50);

    // Out-of-range proposals are refused, naming the persisted ranges.
    auto refusedBars = stack.push (std::make_unique<gc::core::undo::SetCountInBarsCommand> (0, 3));
    CHECK_FALSE (refusedBars.ok);
    CHECK (refusedBars.reason.contains ("count-in bars 3"));
    auto refusedStrength = stack.push (std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (50, 101));
    CHECK_FALSE (refusedStrength.ok);
    CHECK (refusedStrength.reason.contains ("quantise strength 101"));

    // Identity commands are refused before anything moves (no no-op undo
    // entries — the SetStepCommand's identity rule).
    auto identityBars = stack.push (std::make_unique<gc::core::undo::SetCountInBarsCommand> (0, 0));
    CHECK_FALSE (identityBars.ok);
    CHECK (identityBars.reason.contains ("identical"));
    auto identityStrength = stack.push (std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (50, 50));
    CHECK_FALSE (identityStrength.ok);
    CHECK (identityStrength.reason.contains ("identical"));
    CHECK (stack.depth() == 2);
}

TEST_CASE ("the take commit: one command creates and replaces records - undo and redo restore exactly; the budget is all-or-nothing")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    // An authored record to re-hit (the re-hit keeps the authored fields and
    // re-arms `on`).
    gc::core::project::PatternStep authored;
    authored.bank = 0; authored.pad = 3; authored.step = 4; authored.on = 0;   // toggled off
    authored.velocity = 120; authored.probability = 60; authored.ratchet = 2; authored.length = 40;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 3, 4, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, authored })).ok);
    const int depthAfterAuthoring = 1;

    // The take: two NEW slots and the re-hit (velocity/offset from the hits;
    // the re-hit keeps probability/ratchet/gate and re-arms `on`).
    std::vector<gc::core::undo::CommitTakeCommand::Entry> entries;
    auto entry = [&] (int bank, int pad, int stepIndex, const gc::core::project::PatternStep* before,
                      int velocity, std::int64_t offset)
    {
        gc::core::undo::CommitTakeCommand::Entry e;
        e.bank = bank; e.pad = pad; e.stepIndex = stepIndex;
        if (before != nullptr)
        {
            e.before.present = true;
            e.before.step = *before;
        }
        e.after.present = true;
        e.after.step.bank = bank; e.after.step.pad = pad; e.after.step.step = stepIndex;
        e.after.step.on = 1;
        e.after.step.velocity = velocity;
        e.after.step.probability = before != nullptr ? before->probability : gc::core::kDefaultStepProbability;
        e.after.step.ratchet = before != nullptr ? before->ratchet : gc::core::kDefaultRatchet;
        e.after.step.length = before != nullptr ? before->length : gc::core::kDefaultStepLengthPercent;
        e.after.step.offset = offset;
        entries.push_back (std::move (e));
    };
    entry (1, 2, 0, nullptr, 90, 1234);
    entry (0, 7, 9, nullptr, 50, -400);
    entry (0, 3, 4, &doc.pattern.steps[0], 120, 0);

    const int depthBefore = stack.depth();
    REQUIRE (stack.push (std::make_unique<gc::core::undo::CommitTakeCommand> (entries)).ok);
    CHECK (stack.depth() == depthBefore + 1);   // ONE undoable command for the whole take
    REQUIRE (doc.pattern.steps.size() == 3);
    // The re-hit kept the authored fields and re-armed:
    bool reHitKept = false;
    for (const auto& step : doc.pattern.steps)
        if (step.bank == 0 && step.pad == 3 && step.step == 4)
        {
            reHitKept = step.on == 1 && step.velocity == 120 && step.probability == 60
                            && step.ratchet == 2 && step.length == 40 && step.offset == 0;
        }
    CHECK (reHitKept);

    // Undo restores every slot exactly (the created records vanish, the
    // re-hit returns to its toggled-off authored state, canonical order
    // intact).
    {
        auto undone = stack.undo();
        REQUIRE_MESSAGE (undone.ok, undone.reason);
    }
    CHECK (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].on == 0);
    CHECK (doc.pattern.steps[0].velocity == 120);
    CHECK (doc.pattern.steps[0].offset == 0);
    CHECK (stack.depth() == depthAfterAuthoring);

    // Redo re-applies the whole take.
    REQUIRE (stack.redo().ok);
    REQUIRE (doc.pattern.steps.size() == 3);
    // The canonical (step, bank, pad) order: the step-0 record first.
    CHECK (doc.pattern.steps[0].bank == 1);
    CHECK (doc.pattern.steps[0].pad == 2);
    CHECK (doc.pattern.steps[0].step == 0);
    CHECK (doc.pattern.steps[1].step == 4);
    CHECK (doc.pattern.steps[2].step == 9);

    // The all-or-nothing budget: fill the pattern to the budget, then a take
    // whose commit would exceed it refuses WHOLE (nothing moves).
    for (int slot = 0; slot < gc::core::kMaxPatternLength && (int) doc.pattern.steps.size() < (int) gc::core::kMaxPatternSteps; ++slot)
        for (int bank = 0; bank < gc::core::kPadBanks && (int) doc.pattern.steps.size() < (int) gc::core::kMaxPatternSteps; ++bank)
            for (int pad = 0; pad < gc::core::kPadsPerBank && (int) doc.pattern.steps.size() < (int) gc::core::kMaxPatternSteps; ++pad)
            {
                bool occupied = false;
                for (const auto& step : doc.pattern.steps)
                    if (step.bank == bank && step.pad == pad && step.step == slot)
                        occupied = true;
                if (occupied)
                    continue;
                gc::core::project::PatternStep filler;
                filler.bank = bank; filler.pad = pad; filler.step = slot; filler.on = 1;
                REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                             bank, pad, slot, gc::core::undo::SetStepCommand::Slot {},
                             gc::core::undo::SetStepCommand::Slot { true, filler })).ok);
            }
    REQUIRE ((int) doc.pattern.steps.size() == (int) gc::core::kMaxPatternSteps);

    // A take whose pre-state drifted (an occupied slot without the verified
    // before) refuses before anything moves.
    std::vector<gc::core::undo::CommitTakeCommand::Entry> driftedEntries;
    gc::core::undo::CommitTakeCommand::Entry drifted;
    drifted.bank = 7; drifted.pad = 9; drifted.stepIndex = 0;   // occupied by the filler above, no recorded before
    drifted.after.present = true;
    drifted.after.step.bank = 7; drifted.after.step.pad = 9; drifted.after.step.step = 0; drifted.after.step.on = 1;
    driftedEntries.push_back (drifted);
    auto refusedDrift = stack.push (std::make_unique<gc::core::undo::CommitTakeCommand> (driftedEntries));
    CHECK_FALSE (refusedDrift.ok);
    CHECK (refusedDrift.reason.contains ("no longer matches the recorded pre-state"));

    // A take on genuinely FREE slots beyond the budget refuses with the
    // numbers — all-or-nothing, nothing moves (slot 4 is free: the filler
    // covered slots 0..3).
    std::vector<gc::core::undo::CommitTakeCommand::Entry> freeEntries;
    gc::core::undo::CommitTakeCommand::Entry freeAdd;
    freeAdd.bank = 0; freeAdd.pad = 0; freeAdd.stepIndex = 4;
    freeAdd.after.present = true;
    freeAdd.after.step.bank = 0; freeAdd.after.step.pad = 0; freeAdd.after.step.step = 4; freeAdd.after.step.on = 1;
    freeEntries.push_back (freeAdd);
    auto refusedFree = stack.push (std::make_unique<gc::core::undo::CommitTakeCommand> (freeEntries));
    CHECK_FALSE (refusedFree.ok);
    CHECK (refusedFree.reason.contains ("512-record budget"));
    CHECK ((int) doc.pattern.steps.size() == (int) gc::core::kMaxPatternSteps);
}

TEST_CASE ("the quantise command: strength 50 moves every offset halfway; identity refused; undo restores exactly")
{
    ProjectDoc doc;
    doc.tempoMilliBpm = 90000;   // 90 BPM (CAP-9's success scenario)
    doc.quantiseStrength = 50;
    gc::core::undo::UndoStack stack (doc);

    const std::int64_t offsets[] = { 800, -1200, 3, -7, 123456, -123456 };
    for (int i = 0; i < 6; ++i)
    {
        gc::core::project::PatternStep step;
        step.bank = 0; step.pad = (int) i; step.step = (int) i; step.on = 1;
        step.velocity = 90;
        step.offset = offsets[i];
        REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                     0, (int) i, (int) i, gc::core::undo::SetStepCommand::Slot {},
                     gc::core::undo::SetStepCommand::Slot { true, step })).ok);
    }
    // An authored on-grid record (offset 0) beside the movers: quantise
    // leaves it untouched (the matrix's authored-records leg).
    {
        gc::core::project::PatternStep authored;
        authored.bank = 0; authored.pad = 6; authored.step = 6; authored.on = 1;
        authored.velocity = 120;
        authored.offset = 0;
        REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                     0, 6, 6, gc::core::undo::SetStepCommand::Slot {},
                     gc::core::undo::SetStepCommand::Slot { true, authored })).ok);
    }

    // Quantise-now at strength 50: every offset moves halfway (divFloor —
    // toward earlier, the swing rounding), in ONE command.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::QuantiseCommand>()).ok);
    CHECK (stack.depth() == 8);   // 7 step commands + ONE quantise command
    const std::int64_t expected[] = { 400, -600, 1, -4, 61728, -61728 };
    for (int i = 0; i < 6; ++i)
        CHECK (doc.pattern.steps[(std::size_t) i].offset == expected[i]);
    CHECK (doc.pattern.steps[6].offset == 0);   // the authored record untouched

    // Undo restores the pre-quantise offsets EXACTLY (CAP-9's AD-10 signal).
    REQUIRE (stack.undo().ok);
    for (int i = 0; i < 6; ++i)
        CHECK (doc.pattern.steps[(std::size_t) i].offset == offsets[i]);

    // Redo re-applies the same halfway move.
    REQUIRE (stack.redo().ok);
    for (int i = 0; i < 6; ++i)
        CHECK (doc.pattern.steps[(std::size_t) i].offset == expected[i]);

    // Strength 0 would move nothing: the identity refusal.
    doc.quantiseStrength = 0;
    auto refusedZero = stack.push (std::make_unique<gc::core::undo::QuantiseCommand>());
    CHECK_FALSE (refusedZero.ok);
    CHECK (refusedZero.reason.contains ("would move no offset"));

    // All-zero offsets move nothing either (an on-grid pattern at any
    // strength): the identity refusal.
    doc.quantiseStrength = 100;
    for (auto& step : doc.pattern.steps)
        step.offset = 0;
    auto refusedOnGrid = stack.push (std::make_unique<gc::core::undo::QuantiseCommand>());
    CHECK_FALSE (refusedOnGrid.ok);
    CHECK (refusedOnGrid.reason.contains ("would move no offset"));
    CHECK (stack.depth() == 8);   // the refusals pushed nothing (7 steps + 1 quantise)
}

TEST_CASE ("the persisted history rebuilds the story-10 commands through the factory")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("story10-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    // The take commit + the settings pair, then a save with the history.
    gc::core::project::PatternStep recorded;
    recorded.bank = 0; recorded.pad = 2; recorded.step = 5; recorded.on = 1;
    recorded.velocity = 90; recorded.probability = 100; recorded.ratchet = 1; recorded.length = 0;
    recorded.offset = 777;
    std::vector<gc::core::undo::CommitTakeCommand::Entry> entries;
    gc::core::undo::CommitTakeCommand::Entry entry;
    entry.bank = 0; entry.pad = 2; entry.stepIndex = 5;
    entry.after.present = true;
    entry.after.step = recorded;
    entries.push_back (entry);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::CommitTakeCommand> (entries)).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetCountInBarsCommand> (1, 2)).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (100, 60)).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::QuantiseCommand>()).ok);   // strength 60 over offset 777
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);

    ProjectDoc loadedDoc;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loadedDoc, &history, reason).ok);
    gc::core::undo::UndoStack restored (loadedDoc);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 4);

    // The rebuilt boundary replays: undo undoes the quantise (the exact
    // pre-quantise offsets), the strength, the count-in, and finally the
    // whole take.
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.pattern.steps[0].offset == 777);   // the exact pre-quantise offset (the strength-60 quantise had landed it at divFloor(777·40, 100) = 310)
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.quantiseStrength == 100);
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.countInBars == 1);
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.pattern.steps.empty());   // the take's exact inverse: the created record vanishes
    REQUIRE (restored.redo().ok);
    REQUIRE (restored.redo().ok);
    REQUIRE (restored.redo().ok);
    REQUIRE (restored.redo().ok);
    CHECK (loadedDoc.countInBars == 2);
    CHECK (loadedDoc.quantiseStrength == 60);
    CHECK (loadedDoc.pattern.steps[0].offset == 310);   // the quantise re-applied: divFloor(777·(100−60), 100)

    // The factory rebuilds the take pair directly; corrupt records refuse.
    auto* takeRecord = new juce::DynamicObject();
    juce::Array<juce::var> takeEntries;
    auto* takeEntry = new juce::DynamicObject();
    takeEntry->setProperty ("bank", 0);
    takeEntry->setProperty ("pad", 2);
    takeEntry->setProperty ("step", 5);
    takeEntry->setProperty ("after", gc::core::project::patternStepToVar (recorded));
    takeEntries.add (juce::var (takeEntry));
    takeRecord->setProperty ("entries", takeEntries);
    gc::core::undo::CommandPair pair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("commitTake", juce::var (takeRecord), pair, reason));
    ProjectDoc replay;
    REQUIRE (pair.forward->apply (replay, reason) != nullptr);
    CHECK (replay.pattern.steps[0].offset == 777);
    REQUIRE (pair.inverse->apply (replay, reason) != nullptr);
    CHECK (replay.pattern.steps.empty());

    // An identity take entry refuses.
    auto* identityTake = new juce::DynamicObject();
    juce::Array<juce::var> identityEntries;
    auto* identityEntry = new juce::DynamicObject();
    identityEntry->setProperty ("bank", 0);
    identityEntry->setProperty ("pad", 2);
    identityEntry->setProperty ("step", 5);
    identityEntry->setProperty ("before", gc::core::project::patternStepToVar (recorded));
    identityEntry->setProperty ("after", gc::core::project::patternStepToVar (recorded));
    identityEntries.add (juce::var (identityEntry));
    identityTake->setProperty ("entries", identityEntries);
    gc::core::undo::CommandPair identityPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("commitTake", juce::var (identityTake), identityPair, reason));
    CHECK (reason.contains ("identity"));

    // A duplicated take slot refuses.
    auto* dupTake = new juce::DynamicObject();
    juce::Array<juce::var> dupEntries;
    for (int i = 0; i < 2; ++i)
    {
        auto* dupEntry = new juce::DynamicObject();
        dupEntry->setProperty ("bank", 0);
        dupEntry->setProperty ("pad", 2);
        dupEntry->setProperty ("step", 5);
        dupEntry->setProperty ("after", gc::core::project::patternStepToVar (recorded));
        dupEntries.add (juce::var (dupEntry));
    }
    dupTake->setProperty ("entries", dupEntries);
    gc::core::undo::CommandPair dupPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("commitTake", juce::var (dupTake), dupPair, reason));
    CHECK (reason.contains ("duplicate"));

    // The settings pair's factory branches validate the ranges.
    auto* barsRecord = new juce::DynamicObject();
    barsRecord->setProperty ("before", 1);
    barsRecord->setProperty ("after", 3);
    gc::core::undo::CommandPair barsPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setCountInBars", juce::var (barsRecord), barsPair, reason));
    CHECK (reason.contains ("count-in outside"));

    auto* strengthRecord = new juce::DynamicObject();
    strengthRecord->setProperty ("before", 100);
    strengthRecord->setProperty ("after", 101);
    gc::core::undo::CommandPair strengthPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("setQuantiseStrength", juce::var (strengthRecord), strengthPair, reason));
    CHECK (reason.contains ("strength outside"));

    // The quantise record's factory branch: the captured lists rebuild both
    // directions; an identity or an out-of-range offset refuses.
    auto* quantiseRecord = new juce::DynamicObject();
    quantiseRecord->setProperty ("strength", 50);
    juce::Array<juce::var> beforeList, afterList;
    beforeList.add ((long long) 400);
    afterList.add ((long long) 200);
    quantiseRecord->setProperty ("before", beforeList);
    quantiseRecord->setProperty ("after", afterList);
    gc::core::undo::CommandPair quantisePair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("quantise", juce::var (quantiseRecord), quantisePair, reason));
    ProjectDoc quantiseReplay;
    quantiseReplay.pattern.steps.push_back (recorded);
    quantiseReplay.pattern.steps[0].offset = 400;
    REQUIRE (quantisePair.forward->apply (quantiseReplay, reason) != nullptr);
    CHECK (quantiseReplay.pattern.steps[0].offset == 200);
    REQUIRE (quantisePair.inverse->apply (quantiseReplay, reason) != nullptr);
    CHECK (quantiseReplay.pattern.steps[0].offset == 400);

    auto* identityQuantise = new juce::DynamicObject();
    identityQuantise->setProperty ("strength", 50);
    juce::Array<juce::var> sameList;
    sameList.add ((long long) 400);
    identityQuantise->setProperty ("before", sameList);
    identityQuantise->setProperty ("after", sameList);
    gc::core::undo::CommandPair identityQuantisePair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("quantise", juce::var (identityQuantise), identityQuantisePair, reason));
    CHECK (reason.contains ("identity"));

    auto* outOfRangeQuantise = new juce::DynamicObject();
    outOfRangeQuantise->setProperty ("strength", 50);
    juce::Array<juce::var> wildList;
    wildList.add ((long long) 805306368000);
    outOfRangeQuantise->setProperty ("before", wildList);
    outOfRangeQuantise->setProperty ("after", wildList);
    gc::core::undo::CommandPair wildPair;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord ("quantise", juce::var (outOfRangeQuantise), wildPair, reason));
    CHECK (reason.contains ("outside"));

    dir.deleteRecursively();
}
//==============================================================================
// Story 12: the melodic instrument's container (v7) — the kind discriminator's
// exclusive shape, the zone records (key/band/tune/loop + the asset
// invariant), the step's note identity (the chord rule) and the v6→v7
// migration both ways.
//==============================================================================

TEST_CASE ("a v7 container round-trips the melodic program: kind, zones, the shared filter/env and every step note")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v7-melodic");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hashA = gc::String::repeatedString ("a", 64);
    const gc::String hashB = gc::String::repeatedString ("b", 64);

    ProjectDoc doc;
    doc.assets.push_back ({ hashA });
    doc.assets.push_back ({ hashB });

    // The melodic program: two zones (distinct key ranges, a velocity band
    // each, one with loop points) + the shared filter/env.
    gc::core::project::PadProgram melodic;
    melodic.bank = 1;
    melodic.pad = 2;
    melodic.kind = gc::core::kPadProgramKindMelodic;
    gc::core::project::InstrumentZone zone0;
    zone0.hashHex = hashA;
    zone0.keyLow = 48;
    zone0.keyHigh = 59;
    zone0.bandLow = 1;
    zone0.bandHigh = 64;
    gc::core::project::InstrumentZone zone1;
    zone1.hashHex = hashB;
    zone1.keyLow = 60;
    zone1.keyHigh = 71;
    zone1.bandLow = 1;
    zone1.bandHigh = 127;
    zone1.tune = -12;
    zone1.loopStart = 4800;
    zone1.loopEnd = 19200;
    melodic.zones.push_back (zone0);
    melodic.zones.push_back (zone1);
    melodic.sharedFilterType = 1;
    melodic.sharedFilterCutoffStep = 40;
    melodic.sharedFilterResonance = 25;
    melodic.sharedEnvAttackMs = 12;
    melodic.sharedEnvDecayMs = 300;
    melodic.sharedEnvSustain = 70;
    melodic.sharedEnvReleaseMs = 250;
    doc.pads.push_back (melodic);

    // A note-keyed chord on one slot: two records, the same (bank, pad, step),
    // different notes (the uniqueness invariant is NOTE-qualified).
    gc::core::project::PatternStep noteRecord;
    noteRecord.bank = 1;
    noteRecord.pad = 2;
    noteRecord.step = 4;
    noteRecord.on = 1;
    noteRecord.velocity = 90;
    noteRecord.note = 60;
    doc.pattern.steps.push_back (noteRecord);
    gc::core::project::PatternStep chordRecord = noteRecord;
    chordRecord.note = 67;
    chordRecord.velocity = 50;
    doc.pattern.steps.push_back (chordRecord);

    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    CHECK (loaded == doc);
    CHECK (loaded.formatVersion == gc::core::project::kCurrentFormatVersion);
    REQUIRE (loaded.pads.size() == 1);
    CHECK (loaded.pads[0].kind == gc::core::kPadProgramKindMelodic);
    REQUIRE (loaded.pads[0].zones.size() == 2);
    CHECK (loaded.pads[0].zones[0].keyLow == 48);
    CHECK (loaded.pads[0].zones[0].keyHigh == 59);
    CHECK (loaded.pads[0].zones[1].loopStart == 4800);
    CHECK (loaded.pads[0].zones[1].loopEnd == 19200);
    CHECK (loaded.pads[0].zones[1].tune == -12);
    CHECK (loaded.pads[0].sharedFilterType == 1);
    CHECK (loaded.pads[0].sharedFilterCutoffStep == 40);
    CHECK (loaded.pads[0].sharedFilterResonance == 25);
    CHECK (loaded.pads[0].sharedEnvAttackMs == 12);
    CHECK (loaded.pads[0].sharedEnvDecayMs == 300);
    CHECK (loaded.pads[0].sharedEnvSustain == 70);
    CHECK (loaded.pads[0].sharedEnvReleaseMs == 250);
    CHECK (loaded.pads[0].layers.empty());   // the exclusivity: a melodic program carries no layers
    REQUIRE (loaded.pattern.steps.size() == 2);
    CHECK (loaded.pattern.steps[0].note == 60);
    CHECK (loaded.pattern.steps[1].note == 67);   // the chord's second record survives

    dir.deleteRecursively();
}

TEST_CASE ("a v6 container migrates: every program reads drum kind, every step note -1; the next save stamps 7")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v6-to-v7");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);

    // A story-10 v6 file: layered drum programs, note-less steps (no kind, no
    // note, no zones, no shared keys).
    gc::String v6 = gc::String (R"({ "format_version": 6, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                       "count_in_bars": 1, "quantise_strength": 100,
                                       "tracks": [],
                                       "assets": [ { "hash": "HASH" } ],
                                       "pads": [ { "bank": 0, "pad": 1, "output": -1,
                                                   "layers": [ { "hash": "HASH",
                                                                 "level": 800, "pan": 0, "tune": 0, "filter": 0, "cutoff": 0, "res": 0,
                                                                 "attack": 0, "decay": 0, "sustain": 100, "release": 10,
                                                                 "bandLow": 1, "bandHigh": 127, "choke": 0, "mute": 0 } ] } ],
                                       "patterns": { "length": 16, "swing": 50, "seed": 1,
                                                     "steps": [ { "bank": 0, "pad": 1, "step": 0, "on": 1, "velocity": 90,
                                                                  "probability": 100, "ratchet": 1, "gate": 100, "offset": -123 } ] } })");
    v6 = v6.replace ("HASH", hash);
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v6).ok);

    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.formatVersion == 6);   // the loaded file's provenance
    REQUIRE (doc.pads.size() == 1);
    CHECK (doc.pads[0].kind == gc::core::kPadProgramKindDrum);   // the v6→v7 migration's drum default
    REQUIRE (doc.pads[0].layers.size() == 1);
    CHECK (doc.pads[0].layers[0].level == 800);   // the layer record intact
    CHECK (doc.pads[0].zones.empty());
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].note == gc::core::kNoteUnset);   // the absent note reads the sentinel
    CHECK (doc.pattern.steps[0].offset == -123);   // the v6 offset still round-trips

    // The next save stamps 7 — and a v7 record REQUIRES the kind and the
    // note (the writer wrote them, so the reload is exact).
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded == doc);
    CHECK (reloaded.formatVersion == gc::core::project::kCurrentFormatVersion);

    dir.deleteRecursively();
}

TEST_CASE ("the v7 kind rules: a dropped kind, a mixed payload and a bad kind value refuse naming the field")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v7-kind-rules");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);

    // The pad-record fragments (escaped literals — no lone-quote raw strings).
    const gc::String layerJson =
        "\"layers\": [ { \"hash\": \"HASH\", \"level\": 1000, \"pan\": 0, \"tune\": 0, \"filter\": 0, \"cutoff\": 0, \"res\": 0,"
        " \"attack\": 0, \"decay\": 0, \"sustain\": 100, \"release\": 10, \"bandLow\": 1, \"bandHigh\": 127, \"choke\": 0, \"mute\": 0 } ]";
    const gc::String zoneJson =
        "\"zones\": [ { \"hash\": \"HASH\", \"keyLow\": 48, \"keyHigh\": 59, \"bandLow\": 1, \"bandHigh\": 127,"
        " \"tune\": 0, \"loopStart\": 0, \"loopEnd\": 0 } ]";
    const gc::String sharedJson =
        "\"sharedFilter\": 0, \"sharedCutoff\": 0, \"sharedRes\": 0, \"sharedAttack\": 0, \"sharedDecay\": 0,"
        " \"sharedSustain\": 100, \"sharedRelease\": 10";

    struct Case { gc::String pads; gc::String names; };
    std::vector<Case> cases;
    auto padsRecord = [] (const gc::String& inner)
    {
        return gc::String ("[ { \"bank\": 0, \"pad\": 0, \"output\": -1, ") + inner + " } ]";
    };
    // The kind key DROPPED from a v7 record: malformed, never defaulted.
    cases.push_back ({ padsRecord (layerJson + ", " + sharedJson), "requires the kind" });
    // A MIXED record: both payloads — refused naming the offending field.
    cases.push_back ({ padsRecord ("\"kind\": 0, " + layerJson + ", " + zoneJson + ", " + sharedJson),
                       "is drum kind but carries 1 zones" });
    cases.push_back ({ padsRecord ("\"kind\": 1, " + layerJson + ", " + zoneJson + ", " + sharedJson),
                       "is melodic kind but carries 1 layers" });
    // A NEITHER record: an empty drum payload — no empty program persists.
    cases.push_back ({ padsRecord ("\"kind\": 0, \"layers\": [], " + sharedJson),
                       "carries 0 layers" });
    // A bad kind value.
    cases.push_back ({ padsRecord ("\"kind\": 5, \"layers\": [], " + sharedJson),
                       "kind 5" });
    // A melodic record missing the shared keys.
    cases.push_back ({ padsRecord ("\"kind\": 1, \"layers\": [], " + zoneJson),
                       "requires the integer 'sharedFilter'" });

    for (const auto& corrupt : cases)
    {
        gc::String json = gc::String (R"({ "format_version": 7, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                              "count_in_bars": 1, "quantise_strength": 100,
                                              "tracks": [], "assets": [ { "hash": "HASH" } ], "pads": PADS,
                                              "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })");
        json = json.replace ("PADS", corrupt.pads).replace ("HASH", hash);   // PADS first: its fragments carry HASH placeholders too
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), json).ok);
        ProjectDoc refused;
        gc::String reason;
        CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
        INFO ("the kind-rules case's refusal was: " << reason);
        CHECK (reason.contains (corrupt.names));
    }

    dir.deleteRecursively();
}

TEST_CASE ("the v7 zone rules: the key/band/tune/loop shapes and the asset invariant refuse naming the bounds")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v7-zone-rules");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);

    // The zone record (escaped literals, the fields parameterized).
    const auto zoneJson = [] (const gc::String& hashValue, const gc::String& fields)
    {
        return gc::String ("\"zones\": [ { \"hash\": \"") + hashValue + "\", " + fields + " } ]";
    };
    const gc::String keys48_59 = "\"keyLow\": 48, \"keyHigh\": 59";
    const gc::String bandFull = "\"bandLow\": 1, \"bandHigh\": 127";
    const gc::String noLoop = "\"tune\": 0, \"loopStart\": 0, \"loopEnd\": 0";

    struct Case { gc::String zones; gc::String names; };
    std::vector<Case> cases;
    cases.push_back ({ zoneJson (hash, keys48_59 + ", \"bandLow\": 1, \"bandHigh\": 127, " + noLoop),
                       "is not inside 0..127" });   // replaced below with the inverted range
    cases[0] = { zoneJson (hash, "\"keyLow\": 60, \"keyHigh\": 48, " + bandFull + ", " + noLoop),
                 "is not inside 0..127" };       // the INVERTED key range
    cases.push_back ({ zoneJson (hash, "\"keyLow\": -1, \"keyHigh\": 59, " + bandFull + ", " + noLoop),
                       "is not inside 0..127" });   // a key outside the 0..127 domain
    cases.push_back ({ zoneJson (hash, keys48_59 + ", \"bandLow\": 90, \"bandHigh\": 60, " + noLoop),
                       "is not inside 1..127" });   // an inverted velocity band
    cases.push_back ({ zoneJson (hash, keys48_59 + ", " + bandFull + ", \"tune\": 25, \"loopStart\": 0, \"loopEnd\": 0"),
                       "tune 25" });                // a tune outside the locked ±24
    cases.push_back ({ zoneJson (hash, keys48_59 + ", " + bandFull + ", \"tune\": 0, \"loopStart\": 100, \"loopEnd\": 50"),
                       "loop points" });            // an inverted loop pair
    cases.push_back ({ zoneJson (hash, keys48_59 + ", " + bandFull + ", \"tune\": 0, \"loopStart\": -5, \"loopEnd\": 0"),
                       "loop points" });            // a negative loop position
    // THE ASSET INVARIANT: an asset-less zone is refused naming the hash —
    // a WELL-FORMED hash that is not an asset (the format check passes; the
    // membership check refuses).
    cases.push_back ({ zoneJson (gc::String::repeatedString ("c", 64), keys48_59 + ", " + bandFull + ", " + noLoop),
                       "not a project asset" });

    for (const auto& corrupt : cases)
    {
        gc::String json = gc::String (R"({ "format_version": 7, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                              "count_in_bars": 1, "quantise_strength": 100,
                                              "tracks": [], "assets": [ { "hash": "HASH" } ],
                                              "pads": [ { "bank": 0, "pad": 0, "output": -1, "kind": 1, "layers": [], ZONES, SHARED } ],
                                              "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })");
        json = json.replace ("ZONES", corrupt.zones)
                       .replace ("SHARED", "\"sharedFilter\": 0, \"sharedCutoff\": 0, \"sharedRes\": 0, \"sharedAttack\": 0,"
                                           " \"sharedDecay\": 0, \"sharedSustain\": 100, \"sharedRelease\": 10")
                       .replace ("HASH", hash);
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), json).ok);
        ProjectDoc refused;
        gc::String reason;
        CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
        INFO ("the zone-rules case's refusal was: " << reason);
        CHECK (reason.contains (corrupt.names));
    }

    // Overlapping key ranges are LEGAL (containment order decides) and
    // zero-width (low == high) is legal too.
    gc::String legal = gc::String (R"({ "format_version": 7, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                          "count_in_bars": 1, "quantise_strength": 100,
                                          "tracks": [], "assets": [ { "hash": "HASH" } ],
                                          "pads": [ { "bank": 0, "pad": 0, "output": -1, "kind": 1, "layers": [],
                                                      "zones": [ { "hash": "HASH", "keyLow": 60, "keyHigh": 60, "bandLow": 1, "bandHigh": 127, "tune": 0, "loopStart": 0, "loopEnd": 0 },
                                                                  { "hash": "HASH", "keyLow": 48, "keyHigh": 71, "bandLow": 1, "bandHigh": 127, "tune": 0, "loopStart": 0, "loopEnd": 0 } ],
                                                      "sharedFilter": 0, "sharedCutoff": 0, "sharedRes": 0, "sharedAttack": 0, "sharedDecay": 0, "sharedSustain": 100, "sharedRelease": 10 } ],
                                          "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })");
    legal = legal.replace ("HASH", hash);
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), legal).ok);
    ProjectDoc legalDoc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), legalDoc, nullptr, reason).ok);
    REQUIRE (legalDoc.pads.size() == 1);
    REQUIRE (legalDoc.pads[0].zones.size() == 2);
    CHECK (legalDoc.pads[0].zones[0].keyLow == 60);   // the containment order: the FIRST containing zone sounds
    CHECK (legalDoc.pads[0].zones[1].keyLow == 48);

    dir.deleteRecursively();
}

TEST_CASE ("the v7 note rules: the range, the note-qualified uniqueness, the strict v7 key and the v6 leniency")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v7-note-rules");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);

    // The note range: −1 (the drum sentinel) and 0..127 are legal; −2 and
    // 128 are not.
    const auto noteFixture = [&] (const gc::String& noteValue, int version)
    {
        gc::String json = gc::String (R"({ "format_version": VERSION, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                              "count_in_bars": 1, "quantise_strength": 100,
                                              "tracks": [], "assets": [ { "hash": "HASH" } ], "pads": [],
                                              "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [ { "bank": 0, "pad": 0, "step": 0, "on": 1,
                                                              "velocity": 90, "probability": 100, "ratchet": 1, "gate": 100, "offset": 0, "note": NOTE } ] } })");
        return json.replace ("VERSION", gc::String (version)).replace ("HASH", hash).replace ("NOTE", noteValue);
    };
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), noteFixture ("-1", 7)).ok);
    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].note == gc::core::kNoteUnset);

    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), noteFixture ("127", 7)).ok);
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.pattern.steps[0].note == 127);

    for (const auto* bad : { "-2", "128" })
    {
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), noteFixture (bad, 7)).ok);
        ProjectDoc refused;
        CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
        CHECK (reason.contains ("note"));
    }

    // The STRICT v7 rule: a step record missing the note key refuses (a
    // dropped key is malformed, never defaulted).
    gc::String v7NoNote = gc::String (R"({ "format_version": 7, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                              "count_in_bars": 1, "quantise_strength": 100,
                                              "tracks": [], "assets": [ { "hash": "HASH" } ], "pads": [],
                                              "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [ { "bank": 0, "pad": 0, "step": 0, "on": 1,
                                                              "velocity": 90, "probability": 100, "ratchet": 1, "gate": 100, "offset": 0 } ] } })");
    v7NoNote = v7NoNote.replace ("HASH", hash);
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v7NoNote).ok);
    ProjectDoc refusedStrict;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refusedStrict, nullptr, reason).ok);
    CHECK (reason.contains ("note"));

    // The v6 LENIENCY: the same record without the note key reads the
    // sentinel (the migration).
    gc::String v6NoNote = v7NoNote.replace ("\"format_version\": 7", "\"format_version\": 6");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v6NoNote).ok);
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.formatVersion == 6);
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].note == gc::core::kNoteUnset);

    // The NOTE-QUALIFIED uniqueness: two records on one slot with DIFFERENT
    // notes are legal; the same note twice refuses.
    auto chord = [&] (int note0, int note1)
    {
        gc::String json = gc::String (R"({ "format_version": 7, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                              "count_in_bars": 1, "quantise_strength": 100,
                                              "tracks": [], "assets": [ { "hash": "HASH" } ], "pads": [],
                                              "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [
                                                              { "bank": 0, "pad": 0, "step": 0, "on": 1, "velocity": 90, "probability": 100, "ratchet": 1, "gate": 100, "offset": 0, "note": N0 },
                                                              { "bank": 0, "pad": 0, "step": 0, "on": 1, "velocity": 50, "probability": 100, "ratchet": 1, "gate": 100, "offset": 0, "note": N1 } ] } })");
        return json.replace ("HASH", hash).replace ("N0", gc::String (note0)).replace ("N1", gc::String (note1));
    };
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), chord (60, 67)).ok);
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    REQUIRE (doc.pattern.steps.size() == 2);
    CHECK (doc.pattern.steps[0].note == 60);   // the canonical order: the lower note first
    CHECK (doc.pattern.steps[1].note == 67);

    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), chord (60, 60)).ok);
    ProjectDoc refusedDuplicate;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refusedDuplicate, nullptr, reason).ok);
    CHECK (reason.contains ("duplicate pattern step"));
    CHECK (reason.contains ("note 60"));

    dir.deleteRecursively();
}

TEST_CASE ("the story-12 commands: the note-qualified SetStepCommand and the note-keyed take commit round-trip")
{
    ProjectDoc doc;
    doc.assets.push_back ({ gc::String::repeatedString ("a", 64) });
    gc::core::undo::UndoStack stack (doc);

    // A chord: TWO note-keyed records on the same slot, each ONE command.
    gc::core::project::PatternStep note60;
    note60.bank = 0; note60.pad = 3; note60.step = 2; note60.on = 1;
    note60.velocity = 90; note60.note = 60;
    gc::core::project::PatternStep note67 = note60;
    note67.note = 67; note67.velocity = 50;

    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (0, 3, 2, 60,
                gc::core::undo::SetStepCommand::Slot {},
                gc::core::undo::SetStepCommand::Slot { true, note60 })).ok);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (0, 3, 2, 67,
                gc::core::undo::SetStepCommand::Slot {},
                gc::core::undo::SetStepCommand::Slot { true, note67 })).ok);
    REQUIRE (doc.pattern.steps.size() == 2);
    CHECK (doc.pattern.steps[0].note == 60);   // the canonical (step, bank, pad, note) order
    CHECK (doc.pattern.steps[1].note == 67);

    // The note-lane velocity edit: ONE note-qualified command; the chord
    // sibling's record is untouched.
    auto edited = note60;
    edited.velocity = 111;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (0, 3, 2, 60,
                gc::core::undo::SetStepCommand::Slot { true, note60 },
                gc::core::undo::SetStepCommand::Slot { true, edited })).ok);
    CHECK (doc.pattern.steps[0].velocity == 111);
    CHECK (doc.pattern.steps[1].velocity == 50);   // the sibling untouched

    // Undo restores the exact prior velocity (the lane's rule).
    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.steps[0].velocity == 90);

    // The note-qualified identity is refused (an unchanged re-drag commits
    // nothing — the story-7 rule, note-qualified).
    auto identity = stack.push (std::make_unique<gc::core::undo::SetStepCommand> (0, 3, 2, 60,
                                     gc::core::undo::SetStepCommand::Slot { true, note60 },
                                     gc::core::undo::SetStepCommand::Slot { true, note60 }));
    CHECK_FALSE (identity.ok);
    CHECK (identity.reason.contains ("identical"));

    // The note-qualified take commit: two note-keyed entries fold as ONE
    // command; the exact inverse restores both (the chord rule).
    std::vector<gc::core::undo::CommitTakeCommand::Entry> takeEntries;
    gc::core::undo::CommitTakeCommand::Entry takeEntry0;
    takeEntry0.bank = 0; takeEntry0.pad = 3; takeEntry0.stepIndex = 5; takeEntry0.note = 60;
    takeEntry0.after = gc::core::undo::SetStepCommand::Slot { true, note60 };
    takeEntry0.after.step.step = 5;
    gc::core::undo::CommitTakeCommand::Entry takeEntry1 = takeEntry0;
    takeEntry1.note = 67;
    takeEntry1.after = gc::core::undo::SetStepCommand::Slot { true, note67 };
    takeEntry1.after.step.step = 5;
    takeEntries.push_back (takeEntry0);
    takeEntries.push_back (takeEntry1);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::CommitTakeCommand> (takeEntries)).ok);
    REQUIRE (doc.pattern.steps.size() == 4);   // the two slot-2 chord records + the two slot-5 takes

    // The undo removes exactly the take's records (the chord at slot 2 stays).
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.pattern.steps.size() == 2);
    CHECK (doc.pattern.steps[0].step == 2);
    CHECK (doc.pattern.steps[0].note == 60);

    // The persisted history round-trips: the note-qualified records rebuild
    // through the factory (the strict round-trip).
    gc::String reason;
    gc::core::undo::CommandPair pair;
    auto* recordObject = new juce::DynamicObject();
    recordObject->setProperty ("bank", 0);
    recordObject->setProperty ("pad", 3);
    recordObject->setProperty ("step", 2);
    recordObject->setProperty ("note", 60);
    recordObject->setProperty ("after", gc::core::project::patternStepToVar (edited));
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (recordObject), pair, reason));
    CHECK (reason.isEmpty());
}

TEST_CASE ("the v7 zone budget: a 9-zone melodic program refuses naming the 8-zone budget (all-or-nothing, the loader)")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v7-zone-budget");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);

    // NINE zones: one past the budget — the refusal names the 8-zone cap
    // (AD-5: the numbers, never a silent truncation).
    gc::String zones;
    for (int i = 0; i < 9; ++i)
    {
        const int keyLow = 12 + i * 10;   // well-formed, distinct, non-overlapping ranges
        zones += gc::String ("{ \"hash\": \"HASH\", \"keyLow\": ") + gc::String (keyLow)
                     + ", \"keyHigh\": " + gc::String (keyLow + 9)
                     + ", \"bandLow\": 1, \"bandHigh\": 127, \"tune\": 0, \"loopStart\": 0, \"loopEnd\": 0 }";
        if (i < 8)
            zones += ", ";
    }
    gc::String json = gc::String (R"({ "format_version": 7, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                          "count_in_bars": 1, "quantise_strength": 100,
                                          "tracks": [], "assets": [ { "hash": "HASH" } ],
                                          "pads": [ { "bank": 0, "pad": 0, "output": -1, "kind": 1, "layers": [], "zones": [ ZONES ],
                                                      "sharedFilter": 0, "sharedCutoff": 0, "sharedRes": 0, "sharedAttack": 0,
                                                      "sharedDecay": 0, "sharedSustain": 100, "sharedRelease": 10 } ],
                                          "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })");
    json = json.replace ("ZONES", zones).replace ("HASH", hash);

    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), json).ok);
    ProjectDoc refused;
    gc::String reason;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
    INFO ("the 9-zone refusal was: " << reason);
    CHECK (reason.contains ("carries 9 zones"));
    CHECK (reason.contains ("1..8"));

    // EIGHT zones load (the budget's own edge is legal): the same fixture
    // generator over 8 records (keys 12..91).
    gc::String eightZones;
    for (int i = 0; i < 8; ++i)
    {
        const int keyLow = 12 + i * 10;
        eightZones += gc::String ("{ \"hash\": \"HASH\", \"keyLow\": ") + gc::String (keyLow)
                          + ", \"keyHigh\": " + gc::String (keyLow + 9)
                          + ", \"bandLow\": 1, \"bandHigh\": 127, \"tune\": 0, \"loopStart\": 0, \"loopEnd\": 0 }";
        if (i < 7)
            eightZones += ", ";
    }
    json = gc::String (R"({ "format_version": 7, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                             "count_in_bars": 1, "quantise_strength": 100,
                             "tracks": [], "assets": [ { "hash": "HASH" } ],
                             "pads": [ { "bank": 0, "pad": 0, "output": -1, "kind": 1, "layers": [], "zones": [ ZONES ],
                                         "sharedFilter": 0, "sharedCutoff": 0, "sharedRes": 0, "sharedAttack": 0,
                                         "sharedDecay": 0, "sharedSustain": 100, "sharedRelease": 10 } ],
                             "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })");
    json = json.replace ("ZONES", eightZones).replace ("HASH", hash);
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), json).ok);
    ProjectDoc accepted;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), accepted, nullptr, reason).ok);
    REQUIRE (accepted.pads.size() == 1);
    CHECK (accepted.pads[0].zones.size() == 8);   // the budget's edge

    dir.deleteRecursively();
}

TEST_CASE ("a melodic program's undo history survives save/load/restore: the lenient rebuild parses the PRESENT kind and shared keys")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v7-melodic-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hashA = gc::String::repeatedString ("a", 64);

    // A melodic program (the shared filter/env values NON-default — they
    // must survive the history round trip) + a note-keyed take commit.
    ProjectDoc doc;
    doc.assets.push_back ({ hashA });
    gc::core::project::PadProgram melodic;
    melodic.bank = 0;
    melodic.pad = 0;
    melodic.kind = gc::core::kPadProgramKindMelodic;
    gc::core::project::InstrumentZone zone;
    zone.hashHex = hashA;
    zone.keyLow = 60;
    zone.keyHigh = 71;
    zone.bandLow = 1;
    zone.bandHigh = 127;
    zone.tune = -5;
    zone.loopStart = 480;
    zone.loopEnd = 1920;
    melodic.zones.push_back (zone);
    melodic.sharedFilterType = 2;
    melodic.sharedFilterCutoffStep = 33;
    melodic.sharedFilterResonance = 41;
    melodic.sharedEnvAttackMs = 17;
    melodic.sharedEnvDecayMs = 240;
    melodic.sharedEnvSustain = 65;
    melodic.sharedEnvReleaseMs = 220;
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodic })).ok);

    gc::core::project::PatternStep noteRecord;
    noteRecord.bank = 0; noteRecord.pad = 0; noteRecord.step = 3; noteRecord.on = 1;
    noteRecord.velocity = 90; noteRecord.note = 67; noteRecord.offset = -222;
    std::vector<gc::core::undo::CommitTakeCommand::Entry> takeEntries;
    gc::core::undo::CommitTakeCommand::Entry takeEntry;
    takeEntry.bank = 0; takeEntry.pad = 0; takeEntry.stepIndex = 3; takeEntry.note = 67;
    takeEntry.after = gc::core::undo::SetStepCommand::Slot { true, noteRecord };
    takeEntries.push_back (takeEntry);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::CommitTakeCommand> (takeEntries)).ok);

    // Save with the history; load in a fresh stack; the history RESTORES.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);
    ProjectDoc loadedDoc;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loadedDoc, &history, reason).ok);
    gc::core::undo::UndoStack restored (loadedDoc);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 2);   // both commands rebuilt (the lenient read parsed the PRESENT kind/shared keys)

    // The rebuilt pair replays: undo the take (the note-keyed record leaves;
    // the melodic program stays melodic with its shared values).
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.pattern.steps.empty());
    REQUIRE (loadedDoc.pads.size() == 1);
    CHECK (loadedDoc.pads[0].kind == gc::core::kPadProgramKindMelodic);
    CHECK (loadedDoc.pads[0].sharedFilterType == 2);
    CHECK (loadedDoc.pads[0].sharedFilterCutoffStep == 33);
    CHECK (loadedDoc.pads[0].sharedFilterResonance == 41);
    CHECK (loadedDoc.pads[0].sharedEnvAttackMs == 17);
    CHECK (loadedDoc.pads[0].sharedEnvDecayMs == 240);
    CHECK (loadedDoc.pads[0].sharedEnvSustain == 65);
    CHECK (loadedDoc.pads[0].sharedEnvReleaseMs == 220);
    REQUIRE (loadedDoc.pads[0].zones.size() == 1);
    CHECK (loadedDoc.pads[0].zones[0].tune == -5);
    CHECK (loadedDoc.pads[0].zones[0].loopStart == 480);
    CHECK (loadedDoc.pads[0].zones[0].loopEnd == 1920);

    // Undo the program command: the pad is unassigned (the exact inverse);
    // redo rebuilds it melodic, note intact.
    REQUIRE (restored.undo().ok);
    CHECK (loadedDoc.pads.empty());
    REQUIRE (restored.redo().ok);
    REQUIRE (loadedDoc.pads.size() == 1);
    CHECK (loadedDoc.pads[0].kind == gc::core::kPadProgramKindMelodic);
    REQUIRE (restored.redo().ok);
    REQUIRE (loadedDoc.pattern.steps.size() == 1);
    CHECK (loadedDoc.pattern.steps[0].note == 67);
    CHECK (loadedDoc.pattern.steps[0].offset == -222);

    dir.deleteRecursively();
}

TEST_CASE ("the asset cascade extends to melodic zones: the partial patch and the whole removal restore exactly")
{
    ProjectDoc doc;
    const gc::String hashA = gc::String::repeatedString ("a", 64);
    const gc::String hashB = gc::String::repeatedString ("b", 64);
    doc.assets.push_back ({ hashA });
    doc.assets.push_back ({ hashB });

    // The melodic program: zone 0 names hash A, zone 1 hash B.
    gc::core::project::PadProgram melodic;
    melodic.bank = 1;
    melodic.pad = 4;
    melodic.kind = gc::core::kPadProgramKindMelodic;
    gc::core::project::InstrumentZone zone0;
    zone0.hashHex = hashA;
    zone0.keyLow = 60;
    zone0.keyHigh = 71;
    gc::core::project::InstrumentZone zone1;
    zone1.hashHex = hashB;
    zone1.keyLow = 72;
    zone1.keyHigh = 83;
    melodic.zones.push_back (zone0);
    melodic.zones.push_back (zone1);
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (
        1, 4, gc::core::undo::SetPadProgramCommand::Slot {},
        gc::core::undo::SetPadProgramCommand::Slot { true, melodic })).ok);

    // Removing hash A: the PARTIAL cascade — zone 0 leaves, zone 1 survives,
    // the pad survives (the program patch).
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveAssetCommand> (gc::core::project::AssetRef { hashA })).ok);
    REQUIRE (doc.pads.size() == 1);
    REQUIRE (doc.pads[0].zones.size() == 1);
    CHECK (doc.pads[0].zones[0].hashHex == hashB);
    CHECK (doc.pads[0].kind == gc::core::kPadProgramKindMelodic);
    CHECK (doc.assets.size() == 1);   // hash A left the doc (no other reference)

    // The exact inverse restores zone 0 in place (indices and parameters).
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.pads.size() == 1);
    REQUIRE (doc.pads[0].zones.size() == 2);
    CHECK (doc.pads[0].zones[0].hashHex == hashA);
    CHECK (doc.pads[0].zones[0].keyLow == 60);
    CHECK (doc.pads[0].zones[1].hashHex == hashB);
    CHECK (doc.assets.size() == 2);

    // Removing hash B now (the re-applied removal first: the same partial
    // cascade) — then hash A: the WHOLE removal (every zone referenced it).
    REQUIRE (stack.redo().ok);   // hash A removed again (zone 0 gone)
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveAssetCommand> (gc::core::project::AssetRef { hashB })).ok);
    CHECK (doc.pads.empty());    // the last zone left: the whole program removed
    CHECK (doc.assets.empty());

    // The exact inverse restores the whole program + BOTH assets.
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.pads.size() == 1);
    REQUIRE (doc.pads[0].zones.size() == 1);
    CHECK (doc.pads[0].zones[0].hashHex == hashB);
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.pads[0].zones.size() == 2);
    CHECK (doc.pads[0].zones[0].hashHex == hashA);
    CHECK (doc.pads[0].zones[1].hashHex == hashB);
    CHECK (doc.assets.size() == 2);
}

//==============================================================================
// Story 13: the mixer and the built-in effects (CAP-12) — container v8: the
// typed inserts, the master block, the validated routing and the new
// commands' round trips (the loader's and the commands' shared ONE validator).
//==============================================================================
TEST_CASE ("a v8 container round-trips the typed inserts and the master block; the next save stamps 8")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v8-mixer");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    Track kick = makeTrack (1, "Kick");
    // The loader's canonical shape: four slots (a directly-constructed Track
    // carries an empty vector — the test writes the loaded shape explicitly).
    for (int i = 0; i < gc::core::kMaxInsertsPerTrack; ++i)
        kick.inserts.push_back (gc::core::project::InsertSlot {});
    kick.inserts[0] = [] () {
        gc::core::project::InsertSlot insert;
        insert.slot = 0;
        insert.type = gc::core::kEffectFilter;
        insert.params[0] = 40;
        insert.params[1] = 55;
        return insert;
    } ();
    kick.inserts[2] = [] () {
        gc::core::project::InsertSlot insert;
        insert.slot = 2;
        insert.type = gc::core::kEffectDelay;
        insert.params[0] = 8;
        insert.params[1] = 35;
        insert.params[2] = 30;
        return insert;
    } ();
    doc.tracks.push_back (kick);
    doc.master.level = 850;
    doc.master.inserts[0] = [] () {
        gc::core::project::InsertSlot insert;
        insert.slot = 0;
        insert.type = gc::core::kEffectEq;
        insert.params[0] = -3;
        insert.params[1] = 2;
        insert.params[2] = 1;
        insert.params[3] = 40;
        return insert;
    } ();

    // The matrix's "Mixer state round-trip" row: the ROUTING survives too — a
    // pad program routed to the track (outputTrackId = the track id, D5),
    // persisted through the same container (the assignment⇔asset invariant
    // holds in fixtures, so the layer's hash rides the asset list).
    const gc::String routedHash = gc::String::repeatedString ("a", 64);
    doc.assets.push_back ({ routedHash });
    gc::core::project::PadProgram routed = gc::core::project::migrateLegacyPadProgram (2, 3, routedHash);
    routed.outputTrackId = 1;
    doc.pads.push_back (routed);

    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    CHECK (loaded == doc);
    REQUIRE (loaded.tracks.size() == 1);
    CHECK (loaded.tracks[0].inserts[0].type == gc::core::kEffectFilter);
    CHECK (loaded.tracks[0].inserts[0].params[1] == 55);
    CHECK (loaded.tracks[0].inserts[1].type == gc::core::kEffectNone);
    CHECK (loaded.tracks[0].inserts[2].type == gc::core::kEffectDelay);
    CHECK (loaded.master.level == 850);
    CHECK (loaded.master.inserts[0].type == gc::core::kEffectEq);
    CHECK (loaded.master.inserts[1].type == gc::core::kEffectNone);
    // The route: save/reload keeps the pad's output track id exactly (D5).
    REQUIRE (loaded.pads.size() == 1);
    CHECK (loaded.pads[0].bank == 2);
    CHECK (loaded.pads[0].pad == 3);
    CHECK (loaded.pads[0].outputTrackId == 1);
    dir.deleteRecursively();
}

TEST_CASE ("a v7 container migrates: the placeholder inserts read as empty slots and the master defaults; the next save stamps 8")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v7-to-v8-mixer");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);
    // A v7 file: a placeholder insert string (story 3's free typeName never
    // named a real effect), no master key, one track.
    gc::String v7 = gc::String (R"({ "format_version": 7, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                       "count_in_bars": 1, "quantise_strength": 100,
                                       "tracks": [ { "id": 1, "name": "Kick", "level": 1000, "pan": 0, "sends": [],
                                                     "inserts": [ { "slot": 0, "type": "placeholder" } ] } ],
                                       "assets": [ { "hash": "HASH" } ],
                                       "pads": [],
                                       "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })");
    v7 = v7.replace ("HASH", hash);
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v7).ok);
    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.formatVersion == 7);
    REQUIRE (doc.tracks.size() == 1);
    for (const auto& insert : doc.tracks[0].inserts)
        CHECK (insert.type == gc::core::kEffectNone);   // the placeholder never named a real effect
    CHECK (doc.master.level == gc::core::kDefaultMasterLevel);   // the v7 master block mints the default
    CHECK (doc.master.inserts[0].type == gc::core::kEffectNone);

    // The next save stamps 8 — and a v8 record REQUIRES the master key.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded.formatVersion == gc::core::project::kCurrentFormatVersion);
    CHECK (reloaded == doc);
    dir.deleteRecursively();
}

TEST_CASE ("the v8 strict rules: a missing master key, a bad type, an out-of-range parameter and a non-track routing refuse naming the field")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v8-strict");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);

    // A v8 container WITHOUT the master key: malformed, never defaulted.
    gc::String noMaster = gc::String (R"({ "format_version": 8, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                              "count_in_bars": 1, "quantise_strength": 100,
                                              "tracks": [], "assets": [],
                                              "pads": [], "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), noMaster).ok);
    ProjectDoc refused;
    gc::String reason;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
    CHECK (reason.contains ("master"));

    // An insert with a type outside the built-in set.
    gc::String badType = gc::String (R"({ "format_version": 8, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                              "count_in_bars": 1, "quantise_strength": 100,
                                              "tracks": [ { "id": 1, "name": "T", "level": 1000, "pan": 0, "sends": [],
                                                           "inserts": [ { "slot": 0, "type": 7, "params": [0, 0, 0, 0] } ] } ],
                                              "master": { "level": 1000, "inserts": [ { "slot": 0, "type": 0, "params": [0, 0, 0, 0] }, { "slot": 1, "type": 0, "params": [0, 0, 0, 0] } ] },
                                              "assets": [], "pads": [],
                                              "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), badType).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
    CHECK (reason.contains ("outside the built-in set"));

    // An insert parameter outside its type's range (a filter cutoff step 64).
    gc::String badParam = badType.replace ("\"type\": 7, \"params\": [0, 0, 0, 0]",
                                             "\"type\": 1, \"params\": [64, 0, 0, 0]");
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), badParam).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
    CHECK (reason.contains ("is outside"));

    // A program routed to a track id that is not a doc track (routing needs
    // the track to exist first, D1).
    gc::String routed = gc::String (R"({ "format_version": 8, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                              "count_in_bars": 1, "quantise_strength": 100,
                                              "tracks": [], "assets": [ { "hash": "HASH" } ],
                                              "pads": [ { "bank": 0, "pad": 0, "output": 5, "kind": 0,
                                                          "layers": [ { "hash": "HASH", "level": 1000, "pan": 0, "tune": 0, "filter": 0, "cutoff": 0,
                                                                       "res": 0, "attack": 0, "decay": 0, "sustain": 100, "release": 10,
                                                                       "bandLow": 1, "bandHigh": 127, "choke": 0, "mute": 0 } ],
                                                          "zones": [], "sharedFilter": 0, "sharedCutoff": 0, "sharedRes": 0,
                                                          "sharedAttack": 0, "sharedDecay": 0, "sharedSustain": 100, "sharedRelease": 10 } ],
                                              "master": { "level": 1000, "inserts": [ { "slot": 0, "type": 0, "params": [0, 0, 0, 0] }, { "slot": 1, "type": 0, "params": [0, 0, 0, 0] } ] },
                                              "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] } })").replace ("HASH", hash);
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), routed).ok);
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
    CHECK (reason.contains ("is not a doc track id"));
    dir.deleteRecursively();
}

TEST_CASE ("the story-13 commands: insert/master/send undo exactly and the D7 removal re-routes the routed pads in ONE command")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);

    // Track + a routed pad program (the route's track id 1).
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Track 1"))).ok);
    // The loader's canonical four-slot row (a directly-constructed Track
    // carries an empty vector; the command tests write the loaded shape).
    for (int i = 0; i < gc::core::kMaxInsertsPerTrack; ++i)
        doc.tracks[0].inserts.push_back (gc::core::project::InsertSlot {});
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddAssetCommand> (
                 gc::core::project::AssetRef { gc::String::repeatedString ("a", 64) })).ok);
    gc::core::project::PadProgram program = gc::core::project::migrateLegacyPadProgram (0, 0, gc::String::repeatedString ("a", 64));
    program.outputTrackId = 1;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                 0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
                 gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok);

    // The insert type switch: ONE command; the undo restores the empty slot.
    gc::core::project::InsertSlot filter;
    filter.slot = 0;
    filter.type = gc::core::kEffectFilter;
    filter.params[0] = 32;
    filter.params[1] = 20;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetInsertCommand> (
                 1, 0, gc::core::project::InsertSlot {}, filter)).ok);
    CHECK (doc.tracks[0].inserts[0].type == gc::core::kEffectFilter);
    REQUIRE (stack.undo().ok);
    CHECK (doc.tracks[0].inserts[0].type == gc::core::kEffectNone);
    REQUIRE (stack.redo().ok);

    // The master level + master insert (D6) ride the same discipline.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetMasterMixerCommand> (1000, 700)).ok);
    CHECK (doc.master.level == 700);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetInsertCommand> (
                 gc::core::kNoTrackId, 0, gc::core::project::InsertSlot {}, [] () {
                     gc::core::project::InsertSlot insert;
                     insert.slot = 0;
                     insert.type = gc::core::kEffectCompressor;
                     insert.params[0] = 50;
                     insert.params[1] = 4;
                     insert.params[2] = 5;
                     insert.params[3] = 100;
                     return insert;
                 } ())).ok);
    CHECK (doc.master.inserts[0].type == gc::core::kEffectCompressor);

    // The send amount: ONE command per drag; the doc's send entry appears/disappears.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetSendCommand> (1, 1, 0, 90)).ok);
    REQUIRE (doc.tracks[0].sends.size() == 1);
    CHECK (doc.tracks[0].sends[0].bus == 1);
    CHECK (doc.tracks[0].sends[0].amount == 90);
    REQUIRE (stack.undo().ok);
    CHECK (doc.tracks[0].sends.empty());   // amount 0 leaves no entry (the canonical shape)

    // The D7 removal: the routed pad falls back to master INSIDE the same
    // command; one undo restores the track AND its route exactly. (The
    // removal's pre-state track is the doc's CURRENT record — the redone
    // filter insert included.)
    auto removalTrack = doc.tracks[0];
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveTrackCommand> (removalTrack)).ok);
    CHECK (doc.tracks.empty());
    REQUIRE (doc.pads.size() == 1);
    CHECK (doc.pads[0].outputTrackId == gc::core::kNoTrackId);
    REQUIRE (stack.undo().ok);
    CHECK (doc.tracks.size() == 1);
    CHECK (doc.pads[0].outputTrackId == 1);
    // Redo the removal, then the deeper undo: the route comes back again.
    REQUIRE (stack.redo().ok);
    CHECK (doc.pads[0].outputTrackId == gc::core::kNoTrackId);
}

TEST_CASE ("the story-13 commands refuse out-of-range targets: a 5th track insert, a bad type and an out-of-range send")
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Track 1"))).ok);

    // A 5th track insert slot: refused with the 4-slot budget's numbers.
    auto refused = stack.push (std::make_unique<gc::core::undo::SetInsertCommand> (
        1, 4, gc::core::project::InsertSlot {}, [] () {
            gc::core::project::InsertSlot insert;
            insert.slot = 4;
            insert.type = gc::core::kEffectFilter;
            return insert;
        } ()));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("4-slot budget"));
    // The master budget names its own 2 slots.
    refused = stack.push (std::make_unique<gc::core::undo::SetInsertCommand> (
        gc::core::kNoTrackId, 2, gc::core::project::InsertSlot {}, [] () {
            gc::core::project::InsertSlot insert;
            insert.slot = 2;
            insert.type = gc::core::kEffectFilter;
            return insert;
        } ()));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("2-slot master budget"));
    // A type outside the six refuses naming the set.
    refused = stack.push (std::make_unique<gc::core::undo::SetInsertCommand> (
        1, 0, gc::core::project::InsertSlot {}, [] () {
            gc::core::project::InsertSlot insert;
            insert.type = 9;
            return insert;
        } ()));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("outside the built-in set"));
    // A send amount outside 0..127 refuses naming the range.
    refused = stack.push (std::make_unique<gc::core::undo::SetSendCommand> (1, 1, 0, 128));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("0..127"));
    // An unknown track target refuses naming the id.
    refused = stack.push (std::make_unique<gc::core::undo::SetSendCommand> (7, 1, 0, 10));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("no track with id 7"));
}

TEST_CASE ("the story-13 factory: the setInsert/setMasterMixer/setSend records rebuild both directions")
{
    gc::String reason;
    gc::core::undo::CommandPair pair;

    auto* insertRecord = new juce::DynamicObject();
    insertRecord->setProperty ("target", (long long) 1);
    insertRecord->setProperty ("slot", 0);
    insertRecord->setProperty ("before", insertToVar (gc::core::project::InsertSlot {}));
    gc::core::project::InsertSlot after;
    after.type = gc::core::kEffectFilter;
    after.params[0] = 32;
    insertRecord->setProperty ("after", insertToVar (after));
    REQUIRE (makeCommandPairFromRecord ("setInsert", juce::var (insertRecord), pair, reason));
    ProjectDoc replay;
    replay.tracks.push_back (makeTrack (1, "T"));
    REQUIRE (pair.forward->apply (replay, reason) != nullptr);
    CHECK (replay.tracks[0].inserts[0].type == gc::core::kEffectFilter);
    REQUIRE (pair.inverse->apply (replay, reason) != nullptr);
    CHECK (replay.tracks[0].inserts[0].type == gc::core::kEffectNone);

    auto* masterRecord = new juce::DynamicObject();
    masterRecord->setProperty ("before", 1000);
    masterRecord->setProperty ("after", 700);
    REQUIRE (makeCommandPairFromRecord ("setMasterMixer", juce::var (masterRecord), pair, reason));
    ProjectDoc masterReplay;
    REQUIRE (pair.forward->apply (masterReplay, reason) != nullptr);
    CHECK (masterReplay.master.level == 700);

    auto* sendRecord = new juce::DynamicObject();
    sendRecord->setProperty ("id", (long long) 1);
    sendRecord->setProperty ("bus", 2);
    sendRecord->setProperty ("before", 0);
    sendRecord->setProperty ("after", 64);
    REQUIRE (makeCommandPairFromRecord ("setSend", juce::var (sendRecord), pair, reason));
    ProjectDoc sendReplay;
    sendReplay.tracks.push_back (makeTrack (1, "T"));
    REQUIRE (pair.forward->apply (sendReplay, reason) != nullptr);
    CHECK (sendReplay.tracks[0].sends[0].bus == 2);
    CHECK (sendReplay.tracks[0].sends[0].amount == 64);

    // An identity setInsert record is not a command.
    auto* identityInsert = new juce::DynamicObject();
    identityInsert->setProperty ("target", (long long) 1);
    identityInsert->setProperty ("slot", 0);
    identityInsert->setProperty ("before", insertToVar (gc::core::project::InsertSlot {}));
    identityInsert->setProperty ("after", insertToVar (gc::core::project::InsertSlot {}));
    CHECK_FALSE (makeCommandPairFromRecord ("setInsert", juce::var (identityInsert), pair, reason));
    CHECK (reason.contains ("identity"));
}



//==============================================================================
// Story 14: the clips and the arrangement (CAP-10) — the v9 codec round-trip,
// the v8 migration, the strict v9 rules, the ONE validators, and the six
// commands' undo/redo/persisted-records/factory.
//==============================================================================

namespace
{
// A well-formed clip fixture (a routed pad's frozen rows): one captured pad
// (bank 0 / pad 0), one step at slot 0.
[[nodiscard]] gc::core::project::Clip makeStory14Clip (std::int64_t id, std::int64_t trackId, const char* name = "Clip 1")
{
    gc::core::project::Clip clip;
    clip.id = id;
    clip.trackId = trackId;
    clip.name = name;
    clip.lengthBars = 2;
    clip.follow = gc::core::kClipFollowNone;
    clip.pads = { 0 };
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 0;
    step.on = 1;
    step.velocity = 100;
    clip.steps.push_back (step);
    return clip;
}
} // namespace

TEST_CASE ("a v9 container round-trips the typed clips and the arrangement; the next save stamps 9")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v9-clips");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    doc.tracks.push_back (makeTrack (2, "Snare"));
    auto clip = makeStory14Clip (1, 1);
    clip.follow = gc::core::kClipFollowNextInTrack;
    doc.clips.push_back (clip);
    doc.clips.push_back (makeStory14Clip (2, 2, "Clip 2"));
    doc.arrangement.push_back ({ 1, 0, 4 });
    doc.arrangement.push_back ({ 2, 4, 8 });

    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    CHECK (loaded == doc);
    REQUIRE (loaded.clips.size() == 2);
    CHECK (loaded.clips[0].id == 1);
    CHECK (loaded.clips[0].trackId == 1);
    CHECK (loaded.clips[0].name == "Clip 1");
    CHECK (loaded.clips[0].lengthBars == 2);
    CHECK (loaded.clips[0].follow == gc::core::kClipFollowNextInTrack);
    REQUIRE (loaded.clips[0].pads.size() == 1);
    CHECK (loaded.clips[0].pads[0] == 0);
    REQUIRE (loaded.clips[0].steps.size() == 1);
    CHECK (loaded.clips[0].steps[0].bank == 0);
    CHECK (loaded.clips[0].steps[0].pad == 0);
    CHECK (loaded.clips[0].steps[0].step == 0);
    CHECK (loaded.clips[0].steps[0].velocity == 100);
    REQUIRE (loaded.arrangement.size() == 2);
    CHECK (loaded.arrangement[0].clipId == 1);
    CHECK (loaded.arrangement[0].startBar == 0);
    CHECK (loaded.arrangement[0].endBar == 4);
    CHECK (loaded.arrangement[1].clipId == 2);
    CHECK (loaded.arrangement[1].startBar == 4);
    CHECK (loaded.arrangement[1].endBar == 8);
    dir.deleteRecursively();
}

TEST_CASE ("a v8 container migrates: the placeholder clip/arrangement objects read as empty vectors; the next save stamps the current version")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v8-to-v9-clips");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);
    // A v8 file: the placeholder clip/arrangement OBJECTS (story 3's sketch
    // shape) — they never carried content.
    gc::String v8 = gc::String (R"({ "format_version": 8, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                        "count_in_bars": 1, "quantise_strength": 100,
                                        "tracks": [ { "id": 1, "name": "Kick", "level": 1000, "pan": 0, "sends": [], "inserts": [] } ],
                                        "master": { "level": 1000, "inserts": [ { "slot": 0, "type": 0, "params": [0,0,0,0] },
                                                                                 { "slot": 1, "type": 0, "params": [0,0,0,0] } ] },
                                        "assets": [ { "hash": "HASH" } ],
                                        "pads": [],
                                        "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] },
                                        "clips": {}, "arrangement": {} })");
    v8 = v8.replace ("HASH", hash);
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v8).ok);
    ProjectDoc doc;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    CHECK (doc.formatVersion == 8);
    CHECK (doc.clips.empty());
    CHECK (doc.arrangement.empty());
    // The next save stamps the current version (story 21: 12) and the typed keys carry the arrays.
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded.formatVersion == gc::core::project::kCurrentFormatVersion);
    CHECK (reloaded.clips.empty());
    CHECK (reloaded.arrangement.empty());
    CHECK (reloaded.regions.empty());
    dir.deleteRecursively();
}

TEST_CASE ("the v9 strict rules: a dropped key, an out-of-range value, a duplicate clip id and an orphan span refuse naming the field")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v9-strict-clips");
    const auto tryLoad = [&] (const gc::String& json, gc::String& reason)
    {
        const auto file = dir.getChildFile (gc::toolkitText ("probe.gcp"));
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), json).ok);
        ProjectDoc doc;
        return gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok;
    };
    const gc::String prologue = R"({ "format_version": 9, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                                       "count_in_bars": 1, "quantise_strength": 100,
                                       "tracks": [ { "id": 1, "name": "Kick", "level": 1000, "pan": 0, "sends": [], "inserts": [] } ],
                                       "master": { "level": 1000, "inserts": [ { "slot": 0, "type": 0, "params": [0,0,0,0] },
                                                                                { "slot": 1, "type": 0, "params": [0,0,0,0] } ] },
                                       "assets": [], "pads": [],
                                       "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] }, )";
    const gc::String epilogue = " }";
    const gc::String clipRecord = R"({ "id": 1, "trackId": 1, "name": "Clip 1", "lengthBars": 2, "follow": 0,
                                       "pads": [0], "steps": [ { "bank": 0, "pad": 0, "step": 0, "on": 1, "velocity": 100,
                                                                 "probability": 100, "ratchet": 1, "gate": 100, "offset": 0,
                                                                 "note": -1 } ] })";

    // A dropped clips key (the v9 container requires both arrays).
    gc::String reason;
    CHECK_FALSE (tryLoad (prologue + R"("tracks_missing_marker": 0, "arrangement": [])" + epilogue, reason));
    CHECK (reason.contains ("clips"));
    // A dropped clip field (the strict layer-record rule).
    CHECK_FALSE (tryLoad (prologue + R"("clips": [ { "id": 1, "trackId": 1, "name": "C", "follow": 0, "pads": [], "steps": [] } ], "arrangement": [])" + epilogue, reason));
    CHECK (reason.contains ("integer field"));
    // An out-of-range value names the field.
    CHECK_FALSE (tryLoad (prologue + R"("clips": [ { "id": 1, "trackId": 1, "name": "C", "lengthBars": 300, "follow": 0, "pads": [0], "steps": [] } ], "arrangement": [])" + epilogue, reason));
    CHECK (reason.contains ("lengthBars"));
    CHECK_FALSE (tryLoad (prologue + R"("clips": [ { "id": 1, "trackId": 1, "name": "C", "lengthBars": 1, "follow": 5, "pads": [0], "steps": [] } ], "arrangement": [])" + epilogue, reason));
    CHECK (reason.contains ("follow"));
    // Duplicate clip ids refuse.
    const gc::String duplicateJson = prologue + gc::String (R"("clips": [)") + clipRecord
                                           + gc::String (", ") + clipRecord + R"(], "arrangement": [])" + epilogue;
    CHECK_FALSE (tryLoad (duplicateJson, reason));
    CHECK (reason.contains ("duplicate clip id"));
    // An orphan span refuses (it names an unknown clip).
    const gc::String orphanJson = prologue + gc::String (R"("clips": [)") + clipRecord
                                        + R"(], "arrangement": [ { "clipId": 99, "startBar": 0, "endBar": 2 } ])" + epilogue;
    CHECK_FALSE (tryLoad (orphanJson, reason));
    CHECK (reason.contains ("not a doc clip"));
    dir.deleteRecursively();
}

TEST_CASE ("the ONE clip/span validators refuse naming the bound")
{
    gc::String reason;
    const std::int64_t knownIds[2] = { 1, 2 };
    auto clip = makeStory14Clip (1, 1);
    REQUIRE (gc::core::project::isValidClip (clip, reason, knownIds, 2));
    clip.id = 0;
    CHECK_FALSE (gc::core::project::isValidClip (clip, reason, knownIds, 2));
    CHECK (reason.contains ("nonzero"));
    clip = makeStory14Clip (1, 1);
    clip.trackId = 3;
    CHECK_FALSE (gc::core::project::isValidClip (clip, reason, knownIds, 2));
    CHECK (reason.contains ("not a doc track id"));
    clip = makeStory14Clip (1, 1);
    clip.name = "";
    CHECK_FALSE (gc::core::project::isValidClip (clip, reason, knownIds, 2));
    CHECK (reason.contains ("name"));
    clip = makeStory14Clip (1, 1);
    clip.name = gc::String::repeatedString ("x", gc::core::kMaxClipNameChars + 1);
    CHECK_FALSE (gc::core::project::isValidClip (clip, reason, knownIds, 2));
    CHECK (reason.contains ("name"));
    clip = makeStory14Clip (1, 1);
    clip.pads = { 0, 0 };
    CHECK_FALSE (gc::core::project::isValidClip (clip, reason, knownIds, 2));
    CHECK (reason.contains ("twice"));
    clip = makeStory14Clip (1, 1);
    clip.pads = {};
    CHECK_FALSE (gc::core::project::isValidClip (clip, reason, knownIds, 2));
    CHECK (reason.contains ("captures 0 pads"));
    clip = makeStory14Clip (1, 1);
    clip.steps.push_back ([&] () {
        gc::core::project::PatternStep s;
        s.bank = 1; s.pad = 0; s.step = 0; s.on = 1;
        return s;
    } ());
    CHECK_FALSE (gc::core::project::isValidClip (clip, reason, knownIds, 2));
    CHECK (reason.contains ("does not capture"));

    gc::core::project::ArrangementSpan span { 1, 3, 9 };
    REQUIRE (gc::core::project::isValidArrangementSpan (span, reason));
    span.endBar = span.startBar;
    CHECK_FALSE (gc::core::project::isValidArrangementSpan (span, reason));
    CHECK (reason.contains ("bar-aligned"));
    span = { 1, 5, gc::core::kMaxArrangementBars + 1 };
    CHECK_FALSE (gc::core::project::isValidArrangementSpan (span, reason));
    CHECK (reason.contains ("bar-aligned"));

    // The doc-level rule: the per-track budget (the 7th clip on one track)
    // and the span-reference rule.
    std::vector<gc::core::project::Clip> clips;
    for (int i = 1; i <= gc::core::kMaxClipsPerTrack + 1; ++i)
        clips.push_back (makeStory14Clip (i, 1, ("C" + gc::String (i)).toRawUTF8()));
    CHECK_FALSE (gc::core::project::isValidClipsAndArrangement (clips, {}, knownIds, 2, reason));
    CHECK (reason.contains ("-slot budget"));
    clips.pop_back();
    CHECK (gc::core::project::isValidClipsAndArrangement (clips, {}, knownIds, 2, reason));
    std::vector<gc::core::project::ArrangementSpan> spans { { 1, 0, 2 } };
    CHECK (gc::core::project::isValidClipsAndArrangement (clips, spans, knownIds, 2, reason));
    spans.push_back ({ 99, 2, 4 });
    CHECK_FALSE (gc::core::project::isValidClipsAndArrangement (clips, spans, knownIds, 2, reason));
    CHECK (reason.contains ("not a doc clip"));
}

TEST_CASE ("the story-14 commands: capture, edit, cascade removal, load-to-live, commit and span gestures round-trip")
{
    ProjectDoc doc;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    doc.tracks.push_back (makeTrack (2, "Snare"));
    // A routed pad with an authored step (the capture snapshot's source).
    auto program = gc::core::project::migrateLegacyPadProgram (0, 0, gc::String::repeatedString ("a", 64));
    program.outputTrackId = 1;
    doc.pads.push_back (program);
    gc::core::project::PatternStep authored;
    authored.bank = 0;
    authored.pad = 0;
    authored.step = 0;
    authored.on = 1;
    authored.velocity = 100;
    doc.pattern.steps.push_back (authored);
    gc::core::undo::UndoStack stack (doc);

    // The capture: ONE AddClipCommand computes the routed pads' rows at apply.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddClipCommand> ((std::int64_t) 1, gc::String ("Clip 1"))).ok);
    REQUIRE (doc.clips.size() == 1);
    CHECK (doc.clips[0].id == 1);
    CHECK (doc.clips[0].trackId == 1);
    CHECK (doc.clips[0].name == "Clip 1");
    CHECK (doc.clips[0].pads == std::vector<int> { 0 });
    REQUIRE (doc.clips[0].steps.size() == 1);
    CHECK (doc.clips[0].steps[0].velocity == 100);
    CHECK (doc.clips[0].follow == gc::core::kClipFollowNone);
    // The undo restores the empty clip set exactly; redo re-adds.
    const auto docWithClip = doc;
    REQUIRE (stack.undo().ok);
    CHECK (doc.clips.empty());
    REQUIRE (stack.redo().ok);
    CHECK (doc == docWithClip);

    // The edit: ONE SetClipCommand (rename + length + follow); identity refused.
    auto before = doc.clips[0];
    auto after = before;
    after.name = "Break";
    after.lengthBars = 4;
    after.follow = gc::core::kClipFollowNextInTrack;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetClipCommand> (before, after)).ok);
    CHECK (doc.clips[0] == after);
    REQUIRE (stack.undo().ok);
    CHECK (doc.clips[0] == before);
    REQUIRE (stack.redo().ok);
    // The stack refused the identity edit: the depth is unchanged (nothing
    // commits).
    const int depthAfterEdit = stack.depth();
    CHECK_FALSE (stack.push (std::make_unique<gc::core::undo::SetClipCommand> (after, after)).ok);
    CHECK (stack.depth() == depthAfterEdit);

    // The span gestures (D6): place, move, resize, remove — ONE command each.
    gc::core::undo::SetSpanCommand::SpanSlot empty;
    gc::core::undo::SetSpanCommand::SpanSlot placed;
    placed.present = true;
    placed.span = { 1, 0, 4 };
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetSpanCommand> (empty, placed)).ok);
    REQUIRE (doc.arrangement.size() == 1);
    CHECK (doc.arrangement[0].startBar == 0);
    CHECK (doc.arrangement[0].endBar == 4);
    // Move (a drag): the before side is verified.
    gc::core::undo::SetSpanCommand::SpanSlot moved;
    moved.present = true;
    moved.span = { 1, 2, 6 };
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetSpanCommand> (placed, moved)).ok);
    CHECK (doc.arrangement[0].startBar == 2);
    REQUIRE (stack.undo().ok);
    CHECK (doc.arrangement[0].startBar == 0);
    REQUIRE (stack.redo().ok);
    // Resize (an edge drag).
    gc::core::undo::SetSpanCommand::SpanSlot resized;
    resized.present = true;
    resized.span = { 1, 2, 9 };
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetSpanCommand> (moved, resized)).ok);
    CHECK (doc.arrangement[0].endBar == 9);
    // An identity span edit is refused.
    CHECK_FALSE (stack.push (std::make_unique<gc::core::undo::SetSpanCommand> (resized, resized)).ok);
    // A place naming an unknown clip refuses.
    gc::core::undo::SetSpanCommand::SpanSlot orphan;
    orphan.present = true;
    orphan.span = { 99, 0, 2 };
    REQUIRE_FALSE (stack.push (std::make_unique<gc::core::undo::SetSpanCommand> (empty, orphan)).ok);
    // Remove.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetSpanCommand> (resized, empty)).ok);
    CHECK (doc.arrangement.empty());

    // The cascade removal (D7): the clip AND its spans go in ONE command; the
    // undo restores both.
    doc.arrangement.push_back ({ 1, 0, 4 });
    doc.arrangement.push_back ({ 1, 4, 8 });
    doc.arrangement.push_back ({ 2, 8, 10 });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddClipCommand> (makeStory14Clip (2, 2, "Clip 2"))).ok);
    REQUIRE (doc.clips.size() == 2);
    auto clipTwo = doc.clips[1];
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveClipCommand> (clipTwo)).ok);
    REQUIRE (doc.clips.size() == 1);
    REQUIRE (doc.arrangement.size() == 2);   // clip 1's spans survive; clip 2's cascade away (none here)
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.clips.size() == 2);
    CHECK (doc.clips[1] == clipTwo);

    // The removal WITH spans: the clip's two spans cascade in the same
    // command (clip 2's own span survives — it names a live clip).
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveClipCommand> (doc.clips[0])).ok);
    CHECK (doc.clips.size() == 1);
    CHECK (doc.arrangement.size() == 1);
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.clips.size() == 2);
    REQUIRE (doc.arrangement.size() == 3);

    // LoadClipCommand (D10): the clip's frozen rows become the global pattern's
    // rows for its captured pads; the undo restores the exact prior vector.
    doc.clips[0].steps.clear();
    doc.clips[0].steps.push_back ([&] () {
        gc::core::project::PatternStep s;
        s.bank = 0; s.pad = 0; s.step = 3; s.on = 1; s.velocity = 55;
        return s;
    } ());
    const auto stepsBefore = doc.pattern.steps;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::LoadClipCommand> (doc.clips[0])).ok);
    REQUIRE (doc.pattern.steps.size() == 1);
    CHECK (doc.pattern.steps[0].step == 3);
    CHECK (doc.pattern.steps[0].velocity == 55);
    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.steps == stepsBefore);
    // An identity load (the rows already match) is refused.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::LoadClipCommand> (doc.clips[0])).ok);
    REQUIRE_FALSE (stack.push (std::make_unique<gc::core::undo::LoadClipCommand> (doc.clips[0])).ok);
    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.steps == stepsBefore);

    // CommitArrangementCommand (D4): the take appends as ONE undoable command.
    std::vector<gc::core::project::ArrangementSpan> take;
    take.push_back ({ 1, 10, 14 });
    take.push_back ({ 2, 14, 18 });
    REQUIRE (stack.push (std::make_unique<gc::core::undo::CommitArrangementCommand> (take)).ok);
    REQUIRE (doc.arrangement.size() == 5);
    CHECK (doc.arrangement[3].startBar == 10);
    CHECK (doc.arrangement[4].endBar == 18);
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.arrangement.size() == 3);
    CHECK (doc.arrangement[2].endBar == 10);
    // An empty take commits nothing (refused).
    const std::vector<gc::core::project::ArrangementSpan> emptyTake;
    CHECK_FALSE (stack.push (std::make_unique<gc::core::undo::CommitArrangementCommand> (emptyTake)).ok);
    // The all-or-nothing span budget: fill to the budget, then a take is
    // refused whole.
    std::vector<gc::core::project::ArrangementSpan> filler;
    while (doc.arrangement.size() < (std::size_t) gc::core::kMaxArrangementSpans)
    {
        const int bar = (int) doc.arrangement.size() * 2;
        filler.push_back ({ 1, bar, bar + 1 });
        doc.arrangement.push_back (filler.back());
    }
    const std::vector<gc::core::project::ArrangementSpan> overBudgetTake { { 1, 0, 2 } };
    CHECK_FALSE (stack.push (std::make_unique<gc::core::undo::CommitArrangementCommand> (overBudgetTake)).ok);
}

TEST_CASE ("the story-14 factory: the clip/span records rebuild both directions")
{
    ProjectDoc doc;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    auto program = gc::core::project::migrateLegacyPadProgram (0, 0, gc::String::repeatedString ("a", 64));
    program.outputTrackId = 1;
    doc.pads.push_back (program);
    gc::core::project::PatternStep authored;
    authored.bank = 0;
    authored.pad = 0;
    authored.step = 0;
    authored.on = 1;
    doc.pattern.steps.push_back (authored);
    gc::core::undo::UndoStack stack (doc);

    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddClipCommand> ((std::int64_t) 1, gc::String ("Clip 1"))).ok);
    const std::vector<gc::core::project::ArrangementSpan> oneSpan { { 1, 0, 3 } };
    REQUIRE (stack.push (std::make_unique<gc::core::undo::CommitArrangementCommand> (oneSpan)).ok);

    // The persisted history: the LAST TWO entries' records rebuild both
    // directions through the factory (the UndoStack::restoreHistory shape).
    juce::var history = stack.historyToVar();
    auto* historyObject = history.getDynamicObject();
    REQUIRE (historyObject != nullptr);
    const auto entries = historyObject->getProperty ("entries").getArray();
    REQUIRE (entries != nullptr);
    REQUIRE (entries->size() == 2);
    // The rebuild replays the stack (the UndoStack::restoreHistory shape):
    // the INVERSES re-apply last-to-first (the undo walk), then the FORWARDS
    // first-to-last (the redo walk) — the doc returns to the pre-state
    // exactly, and each rebuilt command is in its record's moment.
    std::vector<gc::core::undo::CommandPair> pairs;
    for (int i = 0; i < (int) entries->size(); ++i)
    {
        auto* entryObject = (*entries)[(std::int64_t) i].getDynamicObject();
        REQUIRE (entryObject != nullptr);
        gc::core::undo::CommandPair pair;
        gc::String reason;
        REQUIRE (gc::core::undo::makeCommandPairFromRecord (gc::fromToolkitText (entryObject->getProperty ("op").toString()),
                                                           entryObject->getProperty ("record"), pair, reason));
        pairs.push_back (std::move (pair));
    }
    const auto pre = doc;
    gc::String applyReason;
    for (int i = (int) pairs.size() - 1; i >= 0; --i)
    {
        auto inverseBack = pairs[(std::size_t) i].inverse->apply (doc, applyReason);
        REQUIRE_MESSAGE (inverseBack != nullptr, applyReason);
    }
    for (std::size_t i = 0; i < pairs.size(); ++i)
    {
        auto forwardBack = pairs[i].forward->apply (doc, applyReason);
        REQUIRE_MESSAGE (forwardBack != nullptr, applyReason);
    }
    CHECK (doc == pre);

    // A malformed record refuses: an identity setClip and an unknown op.
    gc::core::undo::CommandPair pair;
    gc::String reason;
    auto* identityClip = new juce::DynamicObject();
    identityClip->setProperty ("before", gc::core::project::clipToVar (makeStory14Clip (1, 1)));
    identityClip->setProperty ("after", gc::core::project::clipToVar (makeStory14Clip (1, 1)));
    CHECK_FALSE (makeCommandPairFromRecord ("setClip", juce::var (identityClip), pair, reason));
    CHECK (reason.contains ("identity"));
    CHECK_FALSE (makeCommandPairFromRecord ("notAnOp", juce::var (new juce::DynamicObject()), pair, reason));
}

TEST_CASE ("the track removal cascades the track's clips and their spans; undo restores all (D8)")
{
    ProjectDoc doc;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    doc.tracks.push_back (makeTrack (2, "Snare"));
    auto program = gc::core::project::migrateLegacyPadProgram (0, 0, gc::String::repeatedString ("a", 64));
    program.outputTrackId = 1;
    doc.pads.push_back (program);
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddClipCommand> ((std::int64_t) 1, gc::String ("Clip 1"))).ok);
    const std::vector<gc::core::project::ArrangementSpan> oneSpan { { 1, 0, 4 } };
    REQUIRE (stack.push (std::make_unique<gc::core::undo::CommitArrangementCommand> (oneSpan)).ok);
    REQUIRE (doc.clips.size() == 1);
    REQUIRE (doc.arrangement.size() == 1);

    // The removal: the routed pad falls back to master AND the clip + its
    // span cascade in the SAME command.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveTrackCommand> (doc.tracks[0])).ok);
    REQUIRE (doc.tracks.size() == 1);
    CHECK (doc.pads[0].outputTrackId == gc::core::kNoTrackId);
    CHECK (doc.clips.empty());
    CHECK (doc.arrangement.empty());

    // The undo restores the track, the route, the clip and the span.
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.tracks.size() == 2);
    CHECK (doc.pads[0].outputTrackId == 1);
    REQUIRE (doc.clips.size() == 1);
    REQUIRE (doc.arrangement.size() == 1);
    CHECK (doc.clips[0].trackId == 1);
    CHECK (doc.arrangement[0].clipId == doc.clips[0].id);
}

//==============================================================================
// Story 14, review round: the command-level legs the audit found missing —
// the AddClip budget refusals, the loadClip record's factory rebuild (the
// full pre-state vector), and the removeTrack cascade's wrapped record.
//==============================================================================

TEST_CASE ("the AddClip budget refusals: a 7th clip on one track and the 49th total refuse naming the numbers")
{
    ProjectDoc doc;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    doc.tracks.push_back (makeTrack (2, "Snare"));
    // The routing: pad 0/0 → track 1 (the fresh capture's snapshot source).
    auto program = gc::core::project::migrateLegacyPadProgram (0, 0, gc::String::repeatedString ("a", 64));
    program.outputTrackId = 1;
    doc.pads.push_back (program);
    gc::core::project::PatternStep authored;
    authored.bank = 0;
    authored.pad = 0;
    authored.step = 0;
    authored.on = 1;
    doc.pattern.steps.push_back (authored);
    gc::core::undo::UndoStack stack (doc);

    // Six clips on track 1 (the fresh capture's per-track maximum).
    for (int i = 1; i <= gc::core::kMaxClipsPerTrack; ++i)
        REQUIRE (stack.push (std::make_unique<gc::core::undo::AddClipCommand> ((std::int64_t) 1,
            gc::String ("Clip ") + gc::String (i))).ok);
    const int depthAtSix = stack.depth();

    // The 7th clip on the track refuses naming the 6-slot budget.
    const auto perTrackRefused = stack.push (std::make_unique<gc::core::undo::AddClipCommand> (
        (std::int64_t) 1, gc::String ("Clip 7")));
    CHECK_FALSE (perTrackRefused.ok);
    CHECK (perTrackRefused.reason.contains (gc::String (gc::core::kMaxClipsPerTrack) + "-slot budget"));
    CHECK (stack.depth() == depthAtSix);   // the refusal commits nothing

    // The 49th total: 48 clips spread across the 8 tracks (the rebuilt form
    // with a valid clip; the target track's own count stays inside the
    // per-track budget so the TOTAL budget is what refuses).
    doc.clips.clear();
    for (int i = 1; i <= gc::core::kMaxClipsTotal; ++i)
    {
        const std::int64_t trackId = (std::int64_t) (((i - 1) / gc::core::kMaxClipsPerTrack) + 1);
        auto clip = makeStory14Clip (i, trackId <= 2 ? trackId : 2, ("C" + gc::String (i)).toRawUTF8());
        doc.clips.push_back (clip);
    }
    // The rebuilt form with a valid clip on track 1 (5 clips there).
    auto fortyNinth = makeStory14Clip (gc::core::kMaxClipsTotal + 1, 1, "C49");
    // Track 1 carries 5 clips in the spread above (ids 1..5 → track 1... the
    // spread maps 6 per track: track 1 = ids 1..6). Rebuild the spread so
    // track 1 carries only 5 (the total still 48): move one of track 1's
    // clips to track 2 (the doc is the fixture; the loader is not run here).
    for (auto& clip : doc.clips)
        if (clip.trackId == 1 && clip.id != 1)
        {
            clip.trackId = 2;
            break;
        }
    const auto totalRefused = stack.push (std::make_unique<gc::core::undo::AddClipCommand> (fortyNinth));
    CHECK_FALSE (totalRefused.ok);
    CHECK (totalRefused.reason.contains (gc::String (gc::core::kMaxClipsTotal) + "-clip budget"));
    CHECK (doc.clips.size() == (std::size_t) gc::core::kMaxClipsTotal);   // nothing landed
}

TEST_CASE ("the loadClip record rebuilds both directions through the factory (the full pre-state vector)")
{
    ProjectDoc doc;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    // The routing: pad 0/0 → track 1 (the capture's source) — plus a
    // NON-captured pad's step (1/2) the load must not touch.
    auto program = gc::core::project::migrateLegacyPadProgram (0, 0, gc::String::repeatedString ("a", 64));
    program.outputTrackId = 1;
    doc.pads.push_back (program);
    gc::core::project::PatternStep captured;
    captured.bank = 0;
    captured.pad = 0;
    captured.step = 0;
    captured.on = 1;
    captured.velocity = 100;
    doc.pattern.steps.push_back (captured);
    gc::core::project::PatternStep other;
    other.bank = 1;
    other.pad = 2;
    other.step = 5;
    other.on = 1;
    other.velocity = 90;
    doc.pattern.steps.push_back (other);
    gc::core::undo::UndoStack stack (doc);

    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddClipCommand> ((std::int64_t) 1, gc::String ("Clip 1"))).ok);
    // The clip's frozen rows differ from the pattern's (the load moves
    // something): slot 3 / velocity 55.
    doc.clips[0].steps.clear();
    gc::core::project::PatternStep clipStep;
    clipStep.bank = 0;
    clipStep.pad = 0;
    clipStep.step = 3;
    clipStep.on = 1;
    clipStep.velocity = 55;
    doc.clips[0].steps.push_back (clipStep);

    const auto pre = doc;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::LoadClipCommand> (doc.clips[0])).ok);
    // The load: the captured pad's row replaced by the clip's; the
    // NON-captured step untouched (the full pre-state vector carried it).
    REQUIRE (doc.pattern.steps.size() == 2);
    CHECK (doc.pattern.steps[0].bank == 0);
    CHECK (doc.pattern.steps[0].step == 3);
    CHECK (doc.pattern.steps[0].velocity == 55);
    CHECK (doc.pattern.steps[1].bank == 1);
    CHECK (doc.pattern.steps[1].pad == 2);
    CHECK (doc.pattern.steps[1].step == 5);

    // The persisted history: the LAST entry's loadClip record rebuilds both
    // directions through the factory (the record's "before" is the FULL
    // pre-load vector — the non-captured step rides it).
    juce::var history = stack.historyToVar();
    auto* historyObject = history.getDynamicObject();
    REQUIRE (historyObject != nullptr);
    const auto entries = historyObject->getProperty ("entries").getArray();
    REQUIRE (entries != nullptr);
    REQUIRE (entries->size() == 2);
    auto* entryObject = (*entries)[1].getDynamicObject();
    REQUIRE (entryObject != nullptr);
    CHECK (entryObject->getProperty ("op").toString() == "loadClip");
    gc::core::undo::CommandPair pair;
    gc::String reason;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord (gc::fromToolkitText (entryObject->getProperty ("op").toString()),
                                                       entryObject->getProperty ("record"), pair, reason));
    // The rebuilt inverse restores the EXACT prior full vector; the rebuilt
    // forward re-applies the load.
    gc::String applyReason;
    auto inverseBack = pair.inverse->apply (doc, applyReason);
    REQUIRE_MESSAGE (inverseBack != nullptr, applyReason);
    CHECK (doc == pre);
    auto forwardBack = pair.forward->apply (doc, applyReason);
    REQUIRE_MESSAGE (forwardBack != nullptr, applyReason);
    CHECK (doc.pattern.steps.size() == 2);
    CHECK (doc.pattern.steps[0].step == 3);
    CHECK (doc.pattern.steps[1].bank == 1);
}

TEST_CASE ("the removeTrack cascade's wrapped record rebuilds through the factory (the clips/spans keys)")
{
    ProjectDoc doc;
    doc.tracks.push_back (makeTrack (1, "Kick"));
    doc.tracks.push_back (makeTrack (2, "Snare"));
    auto program = gc::core::project::migrateLegacyPadProgram (0, 0, gc::String::repeatedString ("a", 64));
    program.outputTrackId = 1;
    doc.pads.push_back (program);
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddClipCommand> ((std::int64_t) 1, gc::String ("Clip 1"))).ok);
    const std::vector<gc::core::project::ArrangementSpan> oneSpan { { 1, 0, 4 } };
    REQUIRE (stack.push (std::make_unique<gc::core::undo::CommitArrangementCommand> (oneSpan)).ok);

    // The removal: the wrapped record { track, routedPrograms, removedClips,
    // removedSpans } persists; the factory rebuilds both directions.
    const auto pre = doc;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveTrackCommand> (doc.tracks[0])).ok);
    REQUIRE (doc.tracks.size() == 1);
    CHECK (doc.clips.empty());
    CHECK (doc.arrangement.empty());

    juce::var history = stack.historyToVar();
    auto* historyObject = history.getDynamicObject();
    REQUIRE (historyObject != nullptr);
    const auto entries = historyObject->getProperty ("entries").getArray();
    REQUIRE (entries != nullptr);
    REQUIRE (entries->size() == 3);
    auto* entryObject = (*entries)[2].getDynamicObject();
    REQUIRE (entryObject != nullptr);
    CHECK (entryObject->getProperty ("op").toString() == "removeTrack");
    // The wrapped record carries the cascade keys.
    auto* recordObject = entryObject->getProperty ("record").getDynamicObject();
    REQUIRE (recordObject != nullptr);
    CHECK (recordObject->hasProperty ("removedClips"));
    CHECK (recordObject->hasProperty ("removedSpans"));
    gc::core::undo::CommandPair pair;
    gc::String reason;
    REQUIRE_MESSAGE (gc::core::undo::makeCommandPairFromRecord (gc::fromToolkitText (entryObject->getProperty ("op").toString()),
                              entryObject->getProperty ("record"), pair, reason), reason);
    // The rebuilt inverse restores the track + routes + clips + spans; the
    // rebuilt forward re-removes them. (The tracks vector's ORDER differs —
    // the restore appends the track after its survivors, the story-3
    // restore's documented shape — so the leg asserts the restored STATE.)
    gc::String applyReason;
    auto inverseBack = pair.inverse->apply (doc, applyReason);
    REQUIRE_MESSAGE (inverseBack != nullptr, applyReason);
    REQUIRE (doc.tracks.size() == 2);
    CHECK (doc.tracks[0].id == 2);   // the survivor first (the append restore)
    CHECK (doc.tracks[1].id == 1);
    CHECK (doc.pads[0].outputTrackId == 1);   // the route restored
    REQUIRE (doc.clips.size() == 1);
    CHECK (doc.clips[0].id == 1);
    CHECK (doc.clips[0].trackId == 1);
    REQUIRE (doc.arrangement.size() == 1);
    CHECK (doc.arrangement[0].clipId == 1);
    CHECK (doc.arrangement[0].startBar == 0);
    CHECK (doc.arrangement[0].endBar == 4);
    auto forwardBack = pair.forward->apply (doc, applyReason);
    REQUIRE_MESSAGE (forwardBack != nullptr, applyReason);
    CHECK (doc.tracks.size() == 1);
    CHECK (doc.clips.empty());
    CHECK (doc.arrangement.empty());
}


//==============================================================================
// Story 15 (CAP-11): the v10 region container — the ONE validators, the strict
// codec, the v9-empty migration, the three commands (undo/redo/identity), the
// persisted-history factory branches and the track/asset cascades.
//==============================================================================

namespace
{
gc::core::project::AudioRegion makeRegion (std::int64_t id, std::int64_t trackId, const gc::String& hash,
                                           int startBar = 0, int lengthBars = 1)
{
    gc::core::project::AudioRegion region;
    region.id = id;
    region.trackId = trackId;
    region.name = gc::String ("Region ") + gc::String ((int) id);
    region.hashHex = hash;
    region.startBar = startBar;
    region.lengthBars = lengthBars;
    region.sourceOffsetFrames = 0;
    region.sourceLengthFrames = 48000;
    region.fadeInFrames = 0;
    region.fadeOutFrames = 0;
    region.loop = 0;
    return region;
}

// A minimal doc with one track and one asset — the commands' context.
void seedRegionDoc (gc::core::project::ProjectDoc& doc, const gc::String& hash)
{
    doc.tracks.push_back (makeTrack (1, "Kick"));
    doc.assets.push_back (gc::core::project::AssetRef { hash });
}

// A minimal but COMPLETE v10 container JSON around the given regions (the
// load-level refusal legs' fixture; the codec's own writer is the other path).
[[nodiscard]] gc::String regionContainerJson (const gc::String& hash, const juce::Array<juce::var>& regions)
{
    auto* object = new juce::DynamicObject();
    object->setProperty ("format_version", 10);
    object->setProperty ("sample_rate", 48000);
    object->setProperty ("tempo", 120000);
    object->setProperty ("capture_velocity", 90);
    object->setProperty ("count_in_bars", 1);
    object->setProperty ("quantise_strength", 100);
    auto* track = new juce::DynamicObject();
    track->setProperty ("id", (long long) 1);
    track->setProperty ("name", "Kick");
    track->setProperty ("level", 1000);
    track->setProperty ("pan", 0);
    track->setProperty ("sends", juce::Array<juce::var> {});
    juce::Array<juce::var> trackInserts;
    for (int i = 0; i < gc::core::kMaxInsertsPerTrack; ++i)
    {
        auto* trackInsert = new juce::DynamicObject();
        trackInsert->setProperty ("slot", i);
        trackInsert->setProperty ("type", 0);
        juce::Array<juce::var> trackParams;
        for (int p = 0; p < 4; ++p)
            trackParams.add (0);
        trackInsert->setProperty ("params", trackParams);
        trackInserts.add (juce::var (trackInsert));
    }
    track->setProperty ("inserts", trackInserts);
    juce::Array<juce::var> tracks;
    tracks.add (juce::var (track));
    object->setProperty ("tracks", tracks);
    auto* master = new juce::DynamicObject();
    master->setProperty ("level", 1000);
    juce::Array<juce::var> masterInserts;
    for (int i = 0; i < gc::core::kMaxMasterInserts; ++i)
    {
        auto* insert = new juce::DynamicObject();
        insert->setProperty ("slot", i);
        insert->setProperty ("type", 0);
        juce::Array<juce::var> params;
        for (int p = 0; p < 4; ++p)
            params.add (0);
        insert->setProperty ("params", params);
        masterInserts.add (juce::var (insert));
    }
    master->setProperty ("inserts", masterInserts);
    object->setProperty ("master", juce::var (master));
    auto* asset = new juce::DynamicObject();
    asset->setProperty ("hash", gc::toolkitText (hash));
    juce::Array<juce::var> assets;
    assets.add (juce::var (asset));
    object->setProperty ("assets", assets);
    object->setProperty ("pads", juce::Array<juce::var> {});
    auto* pattern = new juce::DynamicObject();
    pattern->setProperty ("length", 16);
    pattern->setProperty ("swing", 50);
    pattern->setProperty ("seed", (long long) 1);
    pattern->setProperty ("steps", juce::Array<juce::var> {});
    object->setProperty ("patterns", juce::var (pattern));
    object->setProperty ("clips", juce::Array<juce::var> {});
    object->setProperty ("arrangement", juce::Array<juce::var> {});
    object->setProperty ("regions", regions);
    return gc::fromToolkitText (juce::JSON::toString (juce::var (object)));
}
} // namespace

TEST_CASE ("story 15: the v10 codec round-trips regions; a v9 file reads them empty and the save stamps the current version")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v10-regions");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);

    ProjectDoc doc;
    seedRegionDoc (doc, hash);
    doc.regions.push_back (makeRegion (1, 1, hash, 4, 2));
    doc.regions[0].sourceOffsetFrames = 120;
    doc.regions[0].fadeInFrames = 240;
    doc.regions[0].loop = 1;
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);

    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    CHECK (loaded.formatVersion == gc::core::project::kCurrentFormatVersion);
    REQUIRE (loaded.regions.size() == 1);
    CHECK (loaded.regions[0] == doc.regions[0]);   // structural round-trip

    // A v9 file (no regions key) reads EMPTY and the next save stamps the current version.
    gc::String v9 = gc::String (R"({ "format_version": 9, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
                              "count_in_bars": 1, "quantise_strength": 100,
                              "tracks": [ { "id": 1, "name": "Kick", "level": 1000, "pan": 0, "sends": [], "inserts": [] } ],
                              "master": { "level": 1000, "inserts": [ { "slot": 0, "type": 0, "params": [0,0,0,0] },
                                                                       { "slot": 1, "type": 0, "params": [0,0,0,0] } ] },
                              "assets": [ { "hash": "HASH" } ], "pads": [],
                              "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [] },
                              "clips": [], "arrangement": [] })");
    v9 = v9.replace ("HASH", hash);
    const auto v9File = dir.getChildFile (gc::toolkitText ("v9.gcp"));
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (v9File), v9).ok);
    ProjectDoc migrated;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (v9File), migrated, nullptr, reason).ok);
    CHECK (migrated.formatVersion == 9);
    CHECK (migrated.regions.empty());
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (v9File), migrated, nullptr).ok);
    ProjectDoc restamped;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (v9File), restamped, nullptr, reason).ok);
    CHECK (restamped.formatVersion == gc::core::project::kCurrentFormatVersion);
    CHECK (restamped.regions.empty());

    dir.deleteRecursively();
}

//==============================================================================
// Epic-1 retro A1 / F11: a melodic note MOVE is ONE SetStepNoteCommand. The old
// shells expressed it as a note-mismatched SetStepCommand, which the validator
// refuses (and left the note stuck — W53 never ran). These pin the one command,
// its exact inverse, the stale regression shape, every refusal, the persisted
// history rebuild and the strict factory branch.
//==============================================================================

namespace
{
// A three-record chord + companion fixture: two notes on bank 0 / pad 3 / step 2
// (distinct authored fields) and one record on step 5.
struct NoteMoveFixture
{
    ProjectDoc doc;
    gc::core::undo::UndoStack stack { doc };
    gc::core::project::PatternStep note60;
    gc::core::project::PatternStep note67;
    gc::core::project::PatternStep step5;

    NoteMoveFixture()
    {
        note60.bank = 0; note60.pad = 3; note60.step = 2; note60.on = 1;
        note60.note = 60; note60.velocity = 90; note60.probability = 75;
        note60.ratchet = 2; note60.length = 40; note60.offset = -123;
        note67 = note60;
        note67.note = 67; note67.velocity = 50; note67.probability = 100;
        note67.ratchet = 1; note67.length = 0; note67.offset = 456;
        step5 = note60;
        step5.step = 5; step5.velocity = 111; step5.probability = 33;
        step5.ratchet = 3; step5.length = 88; step5.offset = 789;

        const auto add = [this] (const gc::core::project::PatternStep& s)
        {
            return stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                s.bank, s.pad, s.step, s.note, gc::core::undo::SetStepCommand::Slot {},
                gc::core::undo::SetStepCommand::Slot { true, s }));
        };
        // REQUIRE is not usable in a constructor's helper lambda body here; the
        // tests check the depth before exercising the move.
        add (note60); add (note67); add (step5);
    }

    // The record with the given (step, note); nullptr when absent.
    const gc::core::project::PatternStep* find (int stepIndex, int note) const
    {
        for (const auto& s : doc.pattern.steps)
            if (s.step == stepIndex && s.note == note)
                return &s;
        return nullptr;
    }
};
} // namespace

TEST_CASE ("A1/F11: a melodic note move is ONE SetStepNoteCommand with an exact undo/redo")
{
    NoteMoveFixture f;
    REQUIRE (f.doc.pattern.steps.size() == 3);
    CHECK (f.stack.depth() == 3);

    const auto before = f.stack.depth();
    REQUIRE (f.stack.push (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, 3, 2, 60, 64)).ok);
    CHECK (f.stack.depth() == before + 1);
    REQUIRE (f.doc.pattern.steps.size() == 3);   // the record count never changes

    // Canonical (step, bank, pad, note) order: 64 before 67, then step 5.
    REQUIRE (f.doc.pattern.steps.size() == 3);
    CHECK (f.doc.pattern.steps[0].step == 2);
    CHECK (f.doc.pattern.steps[0].note == 64);
    CHECK (f.doc.pattern.steps[1].note == 67);
    CHECK (f.doc.pattern.steps[2].step == 5);

    // Every authored field carries verbatim; ONLY the note key changes.
    const auto* moved = f.find (2, 64);
    REQUIRE (moved != nullptr);
    gc::core::project::PatternStep expected = f.note60;
    expected.note = 64;
    CHECK (*moved == expected);
    CHECK (f.find (2, 60) == nullptr);
    const auto* sibling = f.find (2, 67);
    REQUIRE (sibling != nullptr);
    CHECK (*sibling == f.note67);
    const auto* companion = f.find (5, 60);
    REQUIRE (companion != nullptr);
    CHECK (*companion == f.step5);

    // Undo restores note 60 in its canonical slot, byte-for-byte; no note 64.
    REQUIRE (f.stack.undo().ok);
    CHECK (f.stack.depth() == before);
    REQUIRE (f.doc.pattern.steps.size() == 3);
    CHECK (f.find (2, 60) != nullptr);
    CHECK (*f.find (2, 60) == f.note60);
    CHECK (f.find (2, 64) == nullptr);

    // Redo returns to the moved state (the inverse's inverse holds).
    REQUIRE (f.stack.redo().ok);
    CHECK (f.stack.depth() == before + 1);
    REQUIRE (f.doc.pattern.steps.size() == 3);
    CHECK (f.find (2, 60) == nullptr);
    REQUIRE (f.find (2, 64) != nullptr);
    CHECK (*f.find (2, 64) == expected);
}

TEST_CASE ("A1/F11: the stale note-mismatched SetStepCommand still refuses with its reason")
{
    NoteMoveFixture f;
    auto moved = f.note60;
    moved.note = 64;
    const auto before = f.stack.depth();
    const auto beforeDoc = f.doc;

    // The OLD shell gesture: the slot carries a DIFFERENT note than the command.
    auto refused = f.stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
        0, 3, 2, 60, gc::core::undo::SetStepCommand::Slot { true, f.note60 },
        gc::core::undo::SetStepCommand::Slot { true, moved }));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("does not match the command's note"));
    CHECK (f.stack.depth() == before);
    CHECK (f.doc == beforeDoc);
}

TEST_CASE ("A1/F11: every note-move refusal leaves the doc and the undo depth untouched")
{
    NoteMoveFixture f;
    const auto before = f.stack.depth();
    const auto beforeDoc = f.doc;

    const auto checkRefusal = [&] (std::unique_ptr<gc::core::undo::UndoCommand> command,
                                   const char* reasonFragment)
    {
        const auto result = f.stack.push (std::move (command));
        INFO ("the refusal was: " << result.reason);
        CHECK_FALSE (result.ok);
        CHECK (result.reason.contains (reasonFragment));
        CHECK (f.stack.depth() == before);
        CHECK (f.doc == beforeDoc);
    };

    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, 3, 2, 60, 60), "identical");
    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, 3, 2, 60, 67), "already carries");
    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, 3, 2, 61, 64), "no record at the source note");
    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (
                      0, 3, 2, gc::core::kNoteUnset, 64), "drum record has no note to move");
    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, 3, 2, 60, 128), "not a key inside");
    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, 3, 2, 60, -1), "not a key inside");
    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (gc::core::kPadBanks, 3, 2, 60, 64), "outside");
    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, gc::core::kPadsPerBank, 2, 60, 64), "outside");
    checkRefusal (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, 3, gc::core::kMaxPatternLength, 60, 64), "outside");
}

TEST_CASE ("A1/F11: a note move survives save, reload and a strict persisted-history rebuild")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("note-move-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    NoteMoveFixture f;
    REQUIRE (f.stack.push (std::make_unique<gc::core::undo::SetStepNoteCommand> (0, 3, 2, 60, 64)).ok);
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), f.doc, &f.stack).ok);

    ProjectDoc loaded;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, &history, reason).ok);
    REQUIRE (loaded.pattern.steps.size() == 3);
    CHECK (loaded.pattern.steps[0].note == 64);

    gc::core::undo::UndoStack restored (loaded);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 4);   // three creates + the note move

    // The rebuilt inverse restores note 60 exactly, with every authored field.
    REQUIRE (restored.undo().ok);
    REQUIRE (loaded.pattern.steps.size() == 3);
    const auto found = std::find_if (loaded.pattern.steps.begin(), loaded.pattern.steps.end(),
                                     [] (const gc::core::project::PatternStep& s) { return s.step == 2 && s.note == 60; });
    REQUIRE (found != loaded.pattern.steps.end());
    CHECK ((*found) == f.note60);   // the fixture's authored record is the oracle
    CHECK (std::find_if (loaded.pattern.steps.begin(), loaded.pattern.steps.end(),
                         [] (const gc::core::project::PatternStep& s) { return s.step == 2 && s.note == 64; })
           == loaded.pattern.steps.end());
    REQUIRE (restored.redo().ok);
    CHECK (loaded.pattern.steps[0].note == 64);

    dir.deleteRecursively();
}

TEST_CASE ("A1/F11: the persisted setStepNote factory rebuilds the pair and refuses malformed records")
{
    gc::String reason;
    const auto makeRecord = [] (int bank, int pad, int step, int note, int newNote)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("bank", bank);
        object->setProperty ("pad", pad);
        object->setProperty ("step", step);
        object->setProperty ("note", note);
        object->setProperty ("newNote", newNote);
        return juce::var (object);
    };

    // A valid record rebuilds both halves; forward and inverse are the two
    // opposing note moves, and they replay exactly on a doc with a source note.
    gc::core::undo::CommandPair pair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord (
                  "setStepNote", makeRecord (0, 3, 2, 60, 64), pair, reason));
    CHECK (reason.isEmpty());
    CHECK (pair.forward->op() == "setStepNote");
    CHECK (pair.inverse->op() == "setStepNote");

    ProjectDoc replay;
    gc::core::undo::UndoStack replayStack (replay);
    gc::core::project::PatternStep source;
    source.bank = 0; source.pad = 3; source.step = 2; source.note = 60; source.on = 1;
    source.velocity = 90;
    REQUIRE (replayStack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 3, 2, 60, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, source })).ok);
    REQUIRE (replayStack.push (std::move (pair.forward)).ok);
    REQUIRE (replay.pattern.steps.size() == 1);
    CHECK (replay.pattern.steps[0].note == 64);
    REQUIRE (replayStack.push (std::move (pair.inverse)).ok);
    REQUIRE (replay.pattern.steps.size() == 1);
    CHECK (replay.pattern.steps[0].note == 60);

    // Missing newNote / a non-integer newNote / identity / sentinel / an
    // out-of-range step are all refused by the ONE factory branch.
    {
        auto* sparse = new juce::DynamicObject();
        sparse->setProperty ("bank", 0); sparse->setProperty ("pad", 3);
        sparse->setProperty ("step", 2); sparse->setProperty ("note", 60);
        gc::core::undo::CommandPair refused;
        CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord (
                         "setStepNote", juce::var (sparse), refused, reason));
        CHECK (reason.contains ("integer bank/pad/step/note/newNote"));
    }
    {
        auto* nonInt = new juce::DynamicObject();
        nonInt->setProperty ("bank", 0); nonInt->setProperty ("pad", 3);
        nonInt->setProperty ("step", 2); nonInt->setProperty ("note", 60);
        nonInt->setProperty ("newNote", "64");
        gc::core::undo::CommandPair refused;
        CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord (
                         "setStepNote", juce::var (nonInt), refused, reason));
        CHECK (reason.contains ("integer bank/pad/step/note/newNote"));
    }
    gc::core::undo::CommandPair refused;
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord (
                      "setStepNote", makeRecord (0, 3, 2, 60, 60), refused, reason));
    CHECK (reason.contains ("identity"));
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord (
                      "setStepNote", makeRecord (0, 3, 2, gc::core::kNoteUnset, 64), refused, reason));
    CHECK (reason.contains ("drum record has no note to move"));
    CHECK_FALSE (gc::core::undo::makeCommandPairFromRecord (
                      "setStepNote", makeRecord (0, 3, gc::core::kMaxPatternLength, 60, 64), refused, reason));
    CHECK (reason.contains ("bank/pad/step outside"));
}

TEST_CASE ("story 15: the strict v10 codec and the ONE validators refuse, naming the field")
{
    const gc::String hash = gc::String::repeatedString ("a", 64);
    const auto region = makeRegion (1, 1, hash);
    gc::String reason;

    // The strict read: a dropped key is malformed, never defaulted.
    auto dropped = gc::core::project::regionToVar (region);
    dropped.getDynamicObject()->removeProperty ("sourceOffsetFrames");
    gc::core::project::AudioRegion parsed;
    CHECK_FALSE (gc::core::project::regionFromVar (dropped, parsed, reason));
    CHECK (reason.contains ("sourceOffsetFrames"));

    // The out-of-range values.
    auto overLength = region;
    overLength.startBar = 4;
    overLength.lengthBars = gc::core::kMaxArrangementBars;   // startBar 4 + 256 > the grid
    CHECK_FALSE (gc::core::project::isValidRegion (overLength, reason));
    CHECK (reason.contains ("lengthBars"));

    auto badFade = region;
    badFade.fadeInFrames = gc::core::kMaxRegionFadeFrames + 1;
    CHECK_FALSE (gc::core::project::isValidRegion (badFade, reason));
    CHECK (reason.contains ("fade-in"));

    auto badHash = region;
    badHash.hashHex = "not-a-hash";
    CHECK_FALSE (gc::core::project::isValidRegion (badHash, reason));
    CHECK (reason.contains ("hex"));

    auto zeroId = region;
    zeroId.id = 0;
    CHECK_FALSE (gc::core::project::isValidRegion (zeroId, reason));
    CHECK (reason.contains ("nonzero"));

    // The doc-level rules: duplicate ids, orphan tracks, non-asset hashes,
    // overlaps and the budgets.
    const std::int64_t trackIds[1] = { 1 };
    std::vector<gc::core::project::AssetRef> assets { gc::core::project::AssetRef { hash } };

    auto dup = makeRegion (1, 1, hash, 4, 1);
    std::vector<gc::core::project::AudioRegion> dupList { dup, dup };
    CHECK_FALSE (gc::core::project::isValidRegions (dupList, assets, trackIds, 1, reason));
    CHECK (reason.contains ("duplicate region id"));

    std::vector<gc::core::project::AudioRegion> orphanList { makeRegion (1, 7, hash) };
    CHECK_FALSE (gc::core::project::isValidRegions (orphanList, assets, trackIds, 1, reason));
    CHECK (reason.contains ("not a doc track"));

    std::vector<gc::core::project::AudioRegion> orphanHashList { makeRegion (1, 1, gc::String::repeatedString ("b", 64)) };
    CHECK_FALSE (gc::core::project::isValidRegions (orphanHashList, assets, trackIds, 1, reason));
    CHECK (reason.contains ("not a project asset"));

    std::vector<gc::core::project::AudioRegion> overlapList { makeRegion (1, 1, hash, 0, 2), makeRegion (2, 1, hash, 1, 1) };
    CHECK_FALSE (gc::core::project::isValidRegions (overlapList, assets, trackIds, 1, reason));
    CHECK (reason.contains ("overlap"));

    std::vector<gc::core::project::AudioRegion> full;
    for (int i = 0; i < gc::core::kMaxRegionsPerTrack; ++i)
        full.push_back (makeRegion (i + 1, 1, hash, i * 2, 1));
    full.push_back (makeRegion (gc::core::kMaxRegionsPerTrack + 1, 1, hash, gc::core::kMaxRegionsPerTrack * 2, 1));
    CHECK_FALSE (gc::core::project::isValidRegions (full, assets, trackIds, 1, reason));
    CHECK (reason.contains ("16-region budget"));
}

TEST_CASE ("story 15: the region commands - undo/redo identity, the unchanged edit commits nothing, the budgets and the overlaps refuse")
{
    const gc::String hash = gc::String::repeatedString ("a", 64);
    ProjectDoc doc;
    seedRegionDoc (doc, hash);
    gc::core::undo::UndoStack stack (doc);

    // ONE AddRegionCommand: the asset already carries the hash (seeded), so
    // the auto-add is a no-op; the canonical insert rides alone.
    auto added = std::make_unique<gc::core::undo::AddRegionCommand> (makeRegion (0, 1, hash, 0, 1));
    REQUIRE (stack.push (std::move (added)).ok);
    REQUIRE (doc.regions.size() == 1);
    CHECK (doc.regions[0].id == 1);
    CHECK (doc.assets.size() == 1);

    // The undo restores the region; the pre-seeded asset stays.
    REQUIRE (stack.undo().ok);
    CHECK (doc.regions.empty());
    CHECK (doc.assets.size() == 1);
    REQUIRE (stack.redo().ok);
    REQUIRE (doc.regions.size() == 1);
    CHECK (doc.regions[0].id == 1);
    CHECK (doc.assets.size() == 1);

    // The AUTO-ADD path: a region whose hash is NOT yet an asset adds it in
    // the SAME command, and the single undo removes exactly that asset.
    const gc::String freshHash = gc::String::repeatedString ("b", 64);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddRegionCommand> (makeRegion (0, 1, freshHash, 4, 1))).ok);
    REQUIRE (doc.assets.size() == 2);
    CHECK (doc.assets[1].hashHex == freshHash);
    REQUIRE (stack.undo().ok);
    CHECK (doc.assets.size() == 1);   // the remove-if-added fact
    REQUIRE (stack.redo().ok);
    REQUIRE (stack.undo().ok);        // drop it again for the next legs
    REQUIRE (stack.redo().ok);
    REQUIRE (stack.undo().ok);

    // An unchanged edit commits nothing.
    const auto before = doc.regions[0];
    auto identity = std::make_unique<gc::core::undo::SetRegionCommand> (before, before);
    gc::String reason;
    CHECK_FALSE (stack.push (std::move (identity)).ok);

    // The move by one bar: ONE command, the undo restores exactly.
    auto after = before;
    after.startBar = 1;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetRegionCommand> (before, after)).ok);
    CHECK (doc.regions[0].startBar == 1);
    REQUIRE (stack.undo().ok);
    CHECK (doc.regions[0].startBar == 0);
    REQUIRE (stack.redo().ok);
    CHECK (doc.regions[0].startBar == 1);
    REQUIRE (stack.undo().ok);

    // The D6 overlap refuses naming both regions and the bars.
    auto second = makeRegion (0, 1, hash, 0, 1);   // overlaps the restored region at bar 0
    auto secondCmd = std::make_unique<gc::core::undo::AddRegionCommand> (second);
    const auto overlapStatus = stack.push (std::move (secondCmd));
    CHECK_FALSE (overlapStatus.ok);
    CHECK (overlapStatus.reason.contains ("overlap"));

    // The per-track budget refuses (16 regions on one track).
    for (int i = 0; i < gc::core::kMaxRegionsPerTrack - 1; ++i)
    {
        auto filler = makeRegion (0, 1, hash, (i + 1) * 2, 1);
        REQUIRE (stack.push (std::make_unique<gc::core::undo::AddRegionCommand> (filler)).ok);
    }
    auto over = makeRegion (0, 1, hash, (gc::core::kMaxRegionsPerTrack + 1) * 2, 1);
    auto overCmd = std::make_unique<gc::core::undo::AddRegionCommand> (over);
    const auto overStatus = stack.push (std::move (overCmd));
    CHECK_FALSE (overStatus.ok);
    CHECK (overStatus.reason.contains ("16-region budget"));
}

TEST_CASE ("story 15: the track and asset removals cascade the regions in the SAME command; one undo restores all")
{
    const gc::String hash = gc::String::repeatedString ("a", 64);
    ProjectDoc doc;
    seedRegionDoc (doc, hash);
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddRegionCommand> (makeRegion (0, 1, hash, 0, 1))).ok);
    REQUIRE (doc.regions.size() == 1);

    // The track removal cascades the region; the undo restores both.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveTrackCommand> (doc.tracks[0])).ok);
    CHECK (doc.tracks.empty());
    CHECK (doc.regions.empty());
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.tracks.size() == 1);
    REQUIRE (doc.regions.size() == 1);
    CHECK (doc.regions[0].trackId == 1);

    // The asset removal cascades every region referencing it; the undo
    // restores both.
    const auto assetStatus = stack.push (std::make_unique<gc::core::undo::RemoveAssetCommand> (gc::core::project::AssetRef { hash }));
    REQUIRE (assetStatus.ok);
    CHECK (doc.assets.empty());
    CHECK (doc.regions.empty());
    REQUIRE (stack.undo().ok);
    REQUIRE (doc.assets.size() == 1);
    REQUIRE (doc.regions.size() == 1);
    CHECK (doc.regions[0].hashHex == hash);
}

TEST_CASE ("story 15: the region records rebuild through the factory and survive save/reload")
{
    const gc::String hash = gc::String::repeatedString ("a", 64);
    ProjectDoc doc;
    seedRegionDoc (doc, hash);
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddRegionCommand> (makeRegion (0, 1, hash, 0, 1))).ok);
    const auto before = doc.regions[0];
    auto after = before;
    after.startBar = 2;
    after.fadeInFrames = 240;
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetRegionCommand> (before, after)).ok);

    // The records survive save/reload: the restored history replays both ways
    // (the factory rebuilds every region op).
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("region-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);
    ProjectDoc reloaded;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, &history, reason).ok);
    REQUIRE (reloaded.regions.size() == 1);
    CHECK (reloaded.regions[0] == after);

    gc::core::undo::UndoStack restoredStack (reloaded);
    REQUIRE (restoredStack.restoreHistory (history, reason).ok);
    CHECK (restoredStack.depth() == 2);
    // The restored history still undoes (the SetRegionCommand inverse).
    REQUIRE (restoredStack.undo().ok);
    CHECK (reloaded.regions[0] == before);
    REQUIRE (restoredStack.redo().ok);
    CHECK (reloaded.regions[0] == after);
    dir.deleteRecursively();
}

TEST_CASE ("story 15: the wrapped cascade records rebuild through the factory; the rebuilt sides replay the cascade")
{
    const gc::String hash = gc::String::repeatedString ("a", 64);
    ProjectDoc doc;
    seedRegionDoc (doc, hash);
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddRegionCommand> (makeRegion (0, 1, hash, 0, 1))).ok);

    // The track removal's wrapped record carries removedRegions.
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveTrackCommand> (doc.tracks[0])).ok);
    CHECK (doc.regions.empty());
    gc::String reason;
    {
        // The stack's persisted history: the wrapped removeTrack record.
        const auto historyVar = stack.historyToVar();
        auto* object = historyVar.getDynamicObject();
        REQUIRE (object != nullptr);
        const auto* entries = object->getProperty ("entries").getArray();
        REQUIRE (entries != nullptr);
        REQUIRE (entries->size() == 2);
        const auto removeTrack = (*entries)[1];
        REQUIRE (removeTrack.getDynamicObject() != nullptr);
        CHECK (removeTrack.getDynamicObject()->getProperty ("op").toString() == "removeTrack");
        const auto record = removeTrack.getDynamicObject()->getProperty ("record");
        auto* recordObject = record.getDynamicObject();
        REQUIRE (recordObject != nullptr);
        const auto* regions = recordObject->getProperty ("removedRegions").getArray();
        REQUIRE (regions != nullptr);
        CHECK (regions->size() == 1);

        // The factory rebuilds the pair; the rebuilt INVERSE restores the
        // region on undo, and the rebuilt FORWARD re-removes it on redo.
        gc::core::undo::CommandPair pair;
        REQUIRE (gc::core::undo::makeCommandPairFromRecord ("removeTrack", record, pair, reason));
        REQUIRE (pair.inverse != nullptr);
        REQUIRE (pair.forward != nullptr);
        gc::String applyReason;
        auto inverseBack = pair.inverse->apply (doc, applyReason);
        REQUIRE_MESSAGE (inverseBack != nullptr, applyReason);
        CHECK (doc.tracks.size() == 1);
        REQUIRE (doc.regions.size() == 1);
        CHECK (doc.regions[0].trackId == 1);
        auto forwardBack = pair.forward->apply (doc, applyReason);
        REQUIRE_MESSAGE (forwardBack != nullptr, applyReason);
        CHECK (doc.tracks.empty());
        CHECK (doc.regions.empty());
    }

    // The asset removal's wrapped record carries removedRegions too.
    REQUIRE (stack.undo().ok);   // the track restore (the redo side clears — the re-push below is fresh)
    REQUIRE (stack.push (std::make_unique<gc::core::undo::RemoveAssetCommand> (gc::core::project::AssetRef { hash })).ok);
    CHECK (doc.regions.empty());
    {
        const auto historyVar = stack.historyToVar();
        auto* object = historyVar.getDynamicObject();
        REQUIRE (object != nullptr);
        const auto* entries = object->getProperty ("entries").getArray();
        REQUIRE (entries != nullptr);
        REQUIRE (entries->size() == 2);
        const auto removeAsset = (*entries)[1];
        REQUIRE (removeAsset.getDynamicObject() != nullptr);
        CHECK (removeAsset.getDynamicObject()->getProperty ("op").toString() == "removeAsset");
        const auto record = removeAsset.getDynamicObject()->getProperty ("record");
        auto* recordObject = record.getDynamicObject();
        REQUIRE (recordObject != nullptr);
        const auto* regions = recordObject->getProperty ("removedRegions").getArray();
        REQUIRE (regions != nullptr);
        CHECK (regions->size() == 1);

        gc::core::undo::CommandPair pair;
        REQUIRE (gc::core::undo::makeCommandPairFromRecord ("removeAsset", record, pair, reason));
        gc::String applyReason;
        auto inverseBack = pair.inverse->apply (doc, applyReason);
        REQUIRE_MESSAGE (inverseBack != nullptr, applyReason);
        CHECK (doc.assets.size() == 1);
        REQUIRE (doc.regions.size() == 1);
        CHECK (doc.regions[0].hashHex == hash);
        auto forwardBack = pair.forward->apply (doc, applyReason);
        REQUIRE_MESSAGE (forwardBack != nullptr, applyReason);
        CHECK (doc.assets.empty());
        CHECK (doc.regions.empty());
    }
}

TEST_CASE ("story 15: an addRegion record's addedAsset round-trips save/reload; the rebuilt undo removes exactly the auto-added asset")
{
    const gc::String fresh = gc::String::repeatedString ("b", 64);
    ProjectDoc doc;
    seedRegionDoc (doc, gc::String::repeatedString ("a", 64));   // the doc's asset is NOT the region's hash
    gc::core::undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::AddRegionCommand> (makeRegion (0, 1, fresh, 0, 1))).ok);
    REQUIRE (doc.assets.size() == 2);
    CHECK (doc.assets[1].hashHex == fresh);   // the auto-add

    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("region-added-asset");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);
    ProjectDoc reloaded;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, &history, reason).ok);

    gc::core::undo::UndoStack restoredStack (reloaded);
    REQUIRE (restoredStack.restoreHistory (history, reason).ok);
    REQUIRE (restoredStack.depth() == 1);
    // The rebuilt undo removes exactly the auto-added asset with the region.
    REQUIRE (restoredStack.undo().ok);
    CHECK (reloaded.regions.empty());
    REQUIRE (reloaded.assets.size() == 1);
    CHECK (reloaded.assets[0].hashHex == gc::String::repeatedString ("a", 64));
    // The rebuilt redo re-adds both.
    REQUIRE (restoredStack.redo().ok);
    REQUIRE (reloaded.regions.size() == 1);
    REQUIRE (reloaded.assets.size() == 2);
    CHECK (reloaded.assets[1].hashHex == fresh);
    dir.deleteRecursively();
}

TEST_CASE ("story 15: the assign flow's helpers - the floored project-rate conversion and the whole-bar round-UP")
{
    // 24,000 frames at a 48 kHz store rate at a 48 kHz project: identity.
    CHECK (gc::core::undo::regionSourceFramesAtProjectRate (24000, 48000, 48000) == 24000);
    // 24,000 stored frames at a 24 kHz source at a 48 kHz project: ×2.
    CHECK (gc::core::undo::regionSourceFramesAtProjectRate (24000, 24000, 48000) == 48000);
    // 12,000 stored at 48 kHz into a 24 kHz project: the FLOOR (half).
    CHECK (gc::core::undo::regionSourceFramesAtProjectRate (12000, 48000, 24000) == 6000);
    // A 6,001-frame source at a 44,100 Hz store at 48 kHz: floored.
    const std::int64_t floored = 6001 * 48000 / 44100;
    CHECK (gc::core::undo::regionSourceFramesAtProjectRate (6001, 44100, 48000) == floored);

    // 96 BPM (96,000 milli-BPM) at 48 kHz: one bar = 16 × 48000·15000/96000
    // = 120,000 frames. 240,000 project frames = exactly 2 bars (round-up = 2).
    CHECK (gc::core::undo::regionLengthBarsForSource (240000, 48000, 96000) == 2);
    // 120,001 frames: just over one bar — rounds UP to 2.
    CHECK (gc::core::undo::regionLengthBarsForSource (120001, 48000, 96000) == 2);
    // 120,000 frames: exactly one bar — 1 (no spurious second bar).
    CHECK (gc::core::undo::regionLengthBarsForSource (120000, 48000, 96000) == 1);
    // 1 frame: the minimum (a whole bar).
    CHECK (gc::core::undo::regionLengthBarsForSource (1, 48000, 96000) == 1);
    // The zero/negative guards.
    CHECK (gc::core::undo::regionLengthBarsForSource (0, 48000, 96000) == gc::core::kMinRegionLengthBars);
    CHECK (gc::core::undo::regionSourceFramesAtProjectRate (0, 48000, 48000) == 0);
}

TEST_CASE ("story 15: a v10 file whose regions overlap (or break the per-track budget) is refused by the load naming the field")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v10-region-refusals");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const gc::String hash = gc::String::repeatedString ("a", 64);
    const auto regionVar = [] (std::int64_t id, int startBar)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", (long long) id);
        object->setProperty ("trackId", (long long) 1);
        object->setProperty ("name", gc::toolkitText (gc::String ("Region ") + gc::String ((int) id)));
        object->setProperty ("hash", gc::toolkitText (gc::String::repeatedString ("a", 64)));
        object->setProperty ("startBar", startBar);
        object->setProperty ("lengthBars", 2);
        object->setProperty ("sourceOffsetFrames", (long long) 0);
        object->setProperty ("sourceLengthFrames", (long long) 48000);
        object->setProperty ("fadeInFrames", (long long) 0);
        object->setProperty ("fadeOutFrames", (long long) 0);
        object->setProperty ("loop", 0);
        return juce::var (object);
    };

    // The overlap: two regions on one track sharing bar time.
    {
        juce::Array<juce::var> regions;
        regions.add (regionVar (1, 0));
        regions.add (regionVar (2, 1));
        auto container = regionContainerJson (hash, regions);
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), container).ok);
        ProjectDoc doc;
        gc::String reason;
        CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
        CHECK (reason.contains ("overlap"));
        CHECK (reason.contains ("Region 1"));
    }

    // The per-track budget: 17 non-overlapping regions on one track.
    {
        juce::Array<juce::var> regions;
        for (int i = 0; i < gc::core::kMaxRegionsPerTrack + 1; ++i)
            regions.add (regionVar (i + 1, i * 4));
        auto container = regionContainerJson (hash, regions);
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), container).ok);
        ProjectDoc doc;
        gc::String reason;
        CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
        CHECK (reason.contains ("16-region budget"));
    }

    dir.deleteRecursively();
}

//==============================================================================
// 2026-12-05: the ONE tempo-nudge rule — the control bounds and the int64
// arithmetic. The shell derives every drawer tap through this function, so an
// out-of-range doc tempo must never jump back into the control range.
//==============================================================================
TEST_CASE ("nudgedTempoMilliBpm clamps at the control bounds and never jumps an out-of-range doc tempo")
{
    // A normal upward nudge from inside the range.
    CHECK (gc::core::nudgedTempoMilliBpm (120000, gc::core::kTempoNudgeFineMilliBpm) == 121000);

    // Clamped at the upper bound (290000 + 10000 = exactly the max).
    CHECK (gc::core::nudgedTempoMilliBpm (290000, gc::core::kTempoNudgeCoarseMilliBpm)
           == gc::core::kTempoControlMaxMilliBpm);

    // An out-of-range doc tempo: a downward nudge clamps to the max, never
    // jumps to the min; an upward nudge from an out-of-range base is inert.
    CHECK (gc::core::nudgedTempoMilliBpm (480000, -gc::core::kTempoNudgeCoarseMilliBpm) == 470000);
    CHECK (gc::core::nudgedTempoMilliBpm (480000, gc::core::kTempoNudgeFineMilliBpm) == 480000);

    // The lower bound: a downward nudge is inert (no wrap, no jump).
    CHECK (gc::core::nudgedTempoMilliBpm (gc::core::kTempoControlMinMilliBpm, -gc::core::kTempoNudgeFineMilliBpm)
           == gc::core::kTempoControlMinMilliBpm);

    // An out-of-range LOW doc tempo: a downward nudge moves away and is inert
    // (never a jump up to the min); an upward nudge steps toward the range.
    CHECK (gc::core::nudgedTempoMilliBpm (10000, -gc::core::kTempoNudgeFineMilliBpm) == 10000);
    CHECK (gc::core::nudgedTempoMilliBpm (10000, gc::core::kTempoNudgeFineMilliBpm) == 11000);
}

//==============================================================================
// Story 22 (owner request 2026-12-15): reset to a brand-new empty project.
//==============================================================================

TEST_CASE ("story 22: resetToNewProject opens a fresh default doc, clears the undo history and saves immediately")
{
    const auto dir = scratchDir ("story22-reset");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // A kept-library sentinel: the reset must not touch the library store.
    const auto storeDir = gc::toolkitFile (gc::core::project::ProjectController::libraryStoreDirectoryFor (services));
    REQUIRE (storeDir.createDirectory().wasOk());
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (storeDir.getChildFile (gc::toolkitText ("kept-blob"))),
                                                 gc::String ("library bytes")).ok);

    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 140000)).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    controller.requestAutosave();
    REQUIRE (controller.tick (5).ok);
    const auto autosave = controller.autosavePathFor (gc::toolkitFullPath (project));
    CHECK (fileExists (fs, autosave));

    CHECK (controller.resetToNewProject().ok);
    CHECK (controller.doc() == ProjectDoc {});          // the fresh default doc
    CHECK (controller.undo().depth() == 0);             // the history is gone
    CHECK (controller.undo().redoDepth() == 0);
    CHECK (controller.undo().revision() == 0);
    CHECK_FALSE (controller.hasUnsavedChanges());       // the fresh state is on disk
    CHECK (fileExists (fs, gc::toolkitFullPath (project)));
    CHECK_FALSE (fileExists (fs, autosave));            // the stale autosave is gone
    CHECK (fileExists (fs, gc::toolkitFullPath (storeDir.getChildFile (gc::toolkitText ("kept-blob")))));   // the library survived

    // The on-disk project IS the fresh default with no history, and a relaunch
    // cannot restore the replaced project.
    ProjectDoc loaded;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (project), loaded, &history, reason).ok);
    CHECK (loaded == ProjectDoc {});
    {
        gc::core::undo::UndoStack restored (loaded);
        CHECK (restored.restoreHistory (history, reason).ok);
        CHECK (restored.depth() == 0);
        CHECK (restored.redoDepth() == 0);
    }
    REQUIRE (controller.close().ok);
    gc::core::project::ProjectController relaunched (fs, services);
    REQUIRE (relaunched.openOrRestore (gc::toolkitFullPath (project)).ok);
    CHECK (relaunched.doc() == ProjectDoc {});
    CHECK (relaunched.undo().depth() == 0);

    dir.deleteRecursively();
}

TEST_CASE ("story 22: a write failure leaves the old project and autosave intact, and an unopened/read-only project refuses")
{
    const auto dir = scratchDir ("story22-reset-refusals");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter realFs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // Nothing open: a visible refusal.
    {
        gc::core::project::ProjectController empty (realFs, services);
        auto refused = empty.resetToNewProject();
        CHECK_FALSE (refused.ok);
        CHECK (refused.reason.contains ("no project is open"));
    }

    gc::core::project::ProjectController holder (realFs, services);
    REQUIRE (holder.create (gc::toolkitFullPath (project)).ok);
    REQUIRE (holder.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (holder.save().ok);
    const auto withTrack = holder.doc();
    holder.requestAutosave();
    REQUIRE (holder.tick (5).ok);
    const auto autosave = holder.autosavePathFor (gc::toolkitFullPath (project));
    CHECK (fileExists (realFs, autosave));

    // Read-only (a second instance): refused; the doc and the history stand.
    {
        LogRecorder servicesB;
        servicesB.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata-b")));
        gc::toolkitFile (servicesB.appData).createDirectory();
        gc::shell::windows::PlainFsAdapter fsB;
        gc::core::project::ProjectController readonly (fsB, servicesB);
        REQUIRE (readonly.openReadonly (gc::toolkitFullPath (project)).ok);
        const ProjectDoc before = readonly.doc();
        const int depthBefore = readonly.undo().depth();
        auto refused = readonly.resetToNewProject();
        CHECK_FALSE (refused.ok);
        CHECK (refused.reason.contains ("read-only"));
        CHECK (readonly.doc() == before);
        CHECK (readonly.undo().depth() == depthBefore);
    }

    // An injected write failure: the old file and its autosave are untouched
    // and the in-memory doc is never half-reset.
    {
        gc::shell::windows::PlainFsAdapter fs;
        const auto failedProject = dir.getChildFile (gc::toolkitText ("failed.gcp"));
        InjectingFs failing (fs);
        gc::core::project::ProjectController controller (failing, services);
        REQUIRE (controller.create (gc::toolkitFullPath (failedProject)).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (2, "Snare"))).ok);
        REQUIRE (controller.save().ok);
        const auto before = controller.doc();
        failing.failWrite = true;
        auto refused = controller.resetToNewProject();
        CHECK_FALSE (refused.ok);
        CHECK (controller.doc() == before);              // no half-reset
        CHECK (controller.undo().depth() == 1);          // the history stands
        failing.failWrite = false;
        ProjectDoc loaded;
        gc::String reason;
        REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (failedProject), loaded, nullptr, reason).ok);
        CHECK (loaded == before);                        // the old project file stands
    }

    dir.deleteRecursively();
}

//==============================================================================
// Epic-1 retro A5 (F3/F4): the two-phase reset's failure and serialization
// legs. All three rows use the same scratch/LogRecorder/PlainFsAdapter pattern
// as the story-22 rows above.
//==============================================================================

TEST_CASE ("story 22/A5: a failed superseded-autosave removal refuses the reset and leaves everything untouched")
{
    const auto dir = scratchDir ("story22-a5-remove-failure");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter realFs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    InjectingFs failing (realFs);
    gc::core::project::ProjectController controller (failing, services);
    REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (controller.save().ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (2, "Snare"))).ok);
    controller.requestAutosave();
    REQUIRE (controller.tick (5).ok);

    const auto autosave = controller.autosavePathFor (gc::toolkitFullPath (project));
    REQUIRE (fileExists (realFs, autosave));
    const auto projectBytes = readFileBytes (realFs, gc::toolkitFullPath (project));
    const auto autosaveBytes = readFileBytes (realFs, autosave);
    const ProjectDoc docBefore = controller.doc();
    const int depthBefore = controller.undo().depth();
    const bool dirtyBefore = controller.hasUnsavedChanges();

    failing.failRemovePath = autosave;
    const auto refused = controller.resetToNewProject();
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("could not be removed"));
    CHECK (controller.doc() == docBefore);
    CHECK (controller.undo().depth() == depthBefore);
    CHECK (controller.hasUnsavedChanges() == dirtyBefore);
    CHECK (readFileBytes (realFs, gc::toolkitFullPath (project)) == projectBytes);
    CHECK (readFileBytes (realFs, autosave) == autosaveBytes);
    CHECK_FALSE (fileExists (realFs, gc::toolkitFullPath (project) + ".tmp"));

    failing.failRemovePath.clear();
    REQUIRE (controller.resetToNewProject().ok);
    CHECK_FALSE (fileExists (realFs, autosave));
    REQUIRE (controller.close().ok);
    gc::core::project::ProjectController relaunched (realFs, services);
    REQUIRE (relaunched.openOrRestore (gc::toolkitFullPath (project)).ok);
    CHECK (relaunched.doc() == ProjectDoc {});
    CHECK (relaunched.undo().depth() == 0);

    dir.deleteRecursively();
}

TEST_CASE ("story 22/A5: a commit failure after the autosave removal refuses, keeps the old project file and re-autosaves")
{
    const auto dir = scratchDir ("story22-a5-commit-failure");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter realFs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    InjectingFs failing (realFs);
    gc::core::project::ProjectController controller (failing, services);
    REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (controller.save().ok);
    const ProjectDoc savedDoc = controller.doc();
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (2, "Snare"))).ok);
    controller.requestAutosave();
    REQUIRE (controller.tick (5).ok);
    // One more edit after the autosave: the commit-refusal leg must observe a
    // genuinely dirty in-memory doc that cannot be written back.
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (3, "Hat"))).ok);

    const auto autosave = controller.autosavePathFor (gc::toolkitFullPath (project));
    REQUIRE (fileExists (realFs, autosave));
    const auto projectBytes = readFileBytes (realFs, gc::toolkitFullPath (project));

    failing.failRename = true;
    const auto refused = controller.resetToNewProject();
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("already removed"));
    CHECK (refused.reason.contains ("re-autosaved at the next tick"));
    CHECK_FALSE (fileExists (realFs, autosave));
    CHECK (controller.hasUnsavedChanges());
    CHECK_FALSE (controller.doc() == ProjectDoc {});   // the old doc is still live
    CHECK_FALSE (fileExists (realFs, gc::toolkitFullPath (project) + ".tmp"));
    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (realFs, gc::toolkitFullPath (project), loaded, nullptr, reason).ok);
    CHECK (loaded == savedDoc);                    // the explicit save stands

    failing.failRename = false;
    REQUIRE (controller.tick (6).ok);
    CHECK (fileExists (realFs, autosave));
    CHECK_FALSE (fileExists (realFs, gc::toolkitFullPath (project) + ".tmp"));
    ProjectDoc fromAutosave;
    REQUIRE (gc::core::project::Container::load (realFs, autosave, fromAutosave, nullptr, reason).ok);
    CHECK (fromAutosave == controller.doc());

    dir.deleteRecursively();
}

TEST_CASE ("story 22/A5: a tick overlapping the reset never re-creates the old project's autosave")
{
    // The serialization mutex decides the winner. Both orderings are exercised
    // symmetrically: whichever thread parks first inside its file work holds the
    // mutex, so the other thread cannot touch the filesystem at all until it is
    // released. The 200 ms negative check can only pass wrongly (a scheduling
    // stall), never fail wrongly — the decisive assertion is the event order.
    const auto dir = scratchDir ("story22-a5-serialization");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter realFs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    EventFs eventsFs (realFs);

    SUBCASE ("a tick parked on the autosave temp write serialises ahead of the reset")
    {
        auto controller = std::make_unique<gc::core::project::ProjectController> (eventsFs, services);
        REQUIRE (controller->create (gc::toolkitFullPath (project)).ok);
        REQUIRE (controller->undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        REQUIRE (controller->save().ok);
        REQUIRE (controller->undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (2, "Snare"))).ok);
        controller->requestAutosave();

        const auto autosavePath = controller->autosavePathFor (gc::toolkitFullPath (project));
        std::atomic<bool> parked { false };
        std::atomic<bool> release { false };
        eventsFs.onEvent = [&] (const gc::String& path)
        {
            if (path == autosavePath + ".tmp")
            {
                parked.store (true);
                while (! release.load())
                    std::this_thread::yield();
            }
        };
        std::atomic<bool> tickOk { false };
        std::atomic<bool> resetOk { false };
        std::thread tickThread ([&] { tickOk.store (controller->tick (5).ok); });
        while (! parked.load())
            std::this_thread::yield();
        const std::size_t tickEvents = eventsFs.eventCount();
        std::thread resetThread ([&] { resetOk.store (controller->resetToNewProject().ok); });
        std::this_thread::sleep_for (std::chrono::milliseconds (200));
        CHECK (eventsFs.eventCount() == tickEvents);   // the reset could not make progress
        release.store (true);
        tickThread.join();
        resetThread.join();
        eventsFs.onEvent = {};

        CHECK (tickOk.load());
        CHECK (resetOk.load());
        const auto log = eventsFs.events();
        std::size_t lastParked = 0;
        for (std::size_t i = 0; i < log.size(); ++i)
            if (log[i].path == autosavePath + ".tmp")
                lastParked = i;
        REQUIRE (log.size() > lastParked + 1);
        CHECK (log[lastParked + 1].path == autosavePath);  // the reset's autosave check follows
        CHECK_FALSE (fileExists (realFs, autosavePath));
        CHECK_FALSE (fileExists (realFs, gc::toolkitFullPath (project) + ".tmp"));
        REQUIRE (controller->close().ok);
        gc::core::project::ProjectController relaunched (realFs, services);
        REQUIRE (relaunched.openOrRestore (gc::toolkitFullPath (project)).ok);
        CHECK (relaunched.doc() == ProjectDoc {});
        CHECK (relaunched.undo().depth() == 0);
    }

    SUBCASE ("a reset parked on the project temp write serialises ahead of a tick")
    {
        auto controller = std::make_unique<gc::core::project::ProjectController> (eventsFs, services);
        REQUIRE (controller->create (gc::toolkitFullPath (project)).ok);
        REQUIRE (controller->undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
        REQUIRE (controller->save().ok);
        REQUIRE (controller->undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (2, "Snare"))).ok);
        controller->requestAutosave();
        REQUIRE (controller->tick (5).ok);
        controller->requestAutosave();

        const auto autosavePath = controller->autosavePathFor (gc::toolkitFullPath (project));
        std::atomic<bool> parked { false };
        std::atomic<bool> release { false };
        eventsFs.onEvent = [&] (const gc::String& path)
        {
            if (path == gc::toolkitFullPath (project) + ".tmp")
            {
                parked.store (true);
                while (! release.load())
                    std::this_thread::yield();
            }
        };
        std::atomic<bool> resetOk { false };
        std::atomic<bool> tickOk { false };
        std::thread resetThread ([&] { resetOk.store (controller->resetToNewProject().ok); });
        while (! parked.load())
            std::this_thread::yield();
        const std::size_t resetEvents = eventsFs.eventCount();
        std::thread tickThread ([&] { tickOk.store (controller->tick (6).ok); });
        std::this_thread::sleep_for (std::chrono::milliseconds (200));
        CHECK (eventsFs.eventCount() == resetEvents);   // the tick could not make progress
        release.store (true);
        resetThread.join();
        tickThread.join();
        eventsFs.onEvent = {};

        CHECK (resetOk.load());
        CHECK (tickOk.load());
        const auto log = eventsFs.events();
        std::size_t lastParked = 0;
        for (std::size_t i = 0; i < log.size(); ++i)
            if (log[i].path == gc::toolkitFullPath (project) + ".tmp")
                lastParked = i;
        REQUIRE (log.size() > lastParked + 1);
        CHECK (log[lastParked + 1].path == autosavePath);  // the reset's autosave check, then only the tick
        CHECK_FALSE (fileExists (realFs, autosavePath));
        CHECK_FALSE (fileExists (realFs, gc::toolkitFullPath (project) + ".tmp"));
        ProjectDoc loaded;
        gc::String reason;
        REQUIRE (gc::core::project::Container::load (realFs, gc::toolkitFullPath (project), loaded, nullptr, reason).ok);
        CHECK (loaded == ProjectDoc {});
        REQUIRE (controller->close().ok);
        gc::core::project::ProjectController relaunched (realFs, services);
        REQUIRE (relaunched.openOrRestore (gc::toolkitFullPath (project)).ok);
        CHECK (relaunched.doc() == ProjectDoc {});
        CHECK (relaunched.undo().depth() == 0);
    }

    dir.deleteRecursively();
}

TEST_CASE ("the persisted-history factory table: 32 unique ops, every command op handled (retro A11)")
{
    using namespace gc::core::undo;
    std::vector<gc::String> ops;
    for (const auto& handler : kDocCommandRecordHandlers)
        ops.push_back (gc::String (handler.op));
    CHECK (ops.size() == 32);
    std::sort (ops.begin(), ops.end());
    CHECK (std::adjacent_find (ops.begin(), ops.end()) == ops.end());   // unique

    const std::vector<gc::String> expected {
        "setTempo", "setCaptureTier", "setTrackMixer", "addTrack", "removeTrack",
        "setInsert", "setMasterMixer", "setSend", "addAsset", "removeAsset",
        "setPadProgram", "setStep", "setStepNote", "setPatternLength", "setSwing",
        "setCountInBars", "setQuantiseStrength", "commitTake", "quantise",
        "importPadKit", "setPadAssignment", "addClip", "removeClip", "setClip",
        "loadClip", "commitArrangement", "setSpan", "addRegion", "removeRegion",
        "setRegion", "applyStepPreset", "importPattern"
    };
    std::vector<gc::String> sortedExpected = expected;
    std::sort (sortedExpected.begin(), sortedExpected.end());
    CHECK (ops == sortedExpected);
    for (const auto& handler : kDocCommandRecordHandlers)
        CHECK (handler.rebuild != nullptr);
}

TEST_CASE ("the persisted-history factory refuses an unknown op with the terminal reason (retro A11)")
{
    using namespace gc::core::undo;
    CommandPair pair;
    gc::String reason;
    CHECK_FALSE (makeCommandPairFromRecord ("noSuchOp", juce::var(), pair, reason));
    CHECK (reason == "unknown undo op 'noSuchOp' in the persisted history");
}

//==============================================================================
// Story 38 (Epic 2 W5): the portable pattern file's ImportPatternCommand.
//==============================================================================

namespace
{
gc::core::project::PatternFileStep makeFileStep (int pad, int step, int note = gc::core::kNoteUnset, int velocity = 90)
{
    gc::core::project::PatternFileStep s;
    s.pad = pad;
    s.step = step;
    s.note = note;
    s.velocity = velocity;
    s.on = 1;
    return s;
}

void pushStep (gc::core::undo::UndoStack& stack, const gc::core::project::PatternStep& step)
{
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 step.bank, step.pad, step.step, step.note,
                 gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, step })).ok);
}
} // namespace

TEST_CASE ("story 38: an import replaces the bank's records and sets length and swing; undo restores exactly")
{
    using namespace gc::core::undo;
    using namespace gc::core::project;

    ProjectDoc doc;
    UndoStack stack (doc);

    auto makeStep = [] (int bank, int pad, int step, int note)
    {
        PatternStep s;
        s.bank = bank;
        s.pad = pad;
        s.step = step;
        s.note = note;
        s.on = 1;
        return s;
    };
    pushStep (stack, makeStep (0, 1, 2, gc::core::kNoteUnset));
    pushStep (stack, makeStep (1, 0, 4, gc::core::kNoteUnset));
    pushStep (stack, makeStep (1, 3, 9, 60));
    pushStep (stack, makeStep (2, 2, 5, gc::core::kNoteUnset));
    const int tempoBefore = doc.tempoMilliBpm;
    const ProjectDoc before = doc;

    PatternFileData file;
    file.name = "Pattern 1";
    file.length = 32;
    file.swing = 62;
    file.steps.push_back (makeFileStep (5, 1));
    file.steps.push_back (makeFileStep (5, 1, 64));   // chord on the same pad/step
    file.steps.push_back (makeFileStep (7, 10));

    REQUIRE (stack.push (std::make_unique<ImportPatternCommand> (1, file)).ok);
    const ProjectDoc applied = doc;

    CHECK (doc.pattern.length == 32);
    CHECK (doc.pattern.swing == 62);
    CHECK (doc.tempoMilliBpm == tempoBefore);

    // Other banks survive; bank 1's old drum AND note-keyed records are gone.
    std::vector<PatternStep> bank0, bank1, bank2;
    for (const auto& s : doc.pattern.steps)
    {
        if (s.bank == 0) bank0.push_back (s);
        if (s.bank == 1) bank1.push_back (s);
        if (s.bank == 2) bank2.push_back (s);
    }
    CHECK (bank0.size() == 1);
    CHECK (bank2.size() == 1);
    REQUIRE (bank1.size() == 3);
    std::vector<PatternStep> expected;
    for (const auto& s : file.steps)
        expected.push_back (s.toPatternStep (1));
    sortStepsCanonical (expected);
    CHECK (bank1 == expected);

    // Canonical doc order.
    std::vector<PatternStep> sorted = doc.pattern.steps;
    sortStepsCanonical (sorted);
    CHECK (doc.pattern.steps == sorted);

    REQUIRE (stack.undo().ok);
    CHECK (doc == before);
    REQUIRE (stack.redo().ok);
    CHECK (doc == applied);
}

TEST_CASE ("story 38: an import that equals the bank is refused with nothing changed")
{
    using namespace gc::core::undo;
    using namespace gc::core::project;

    ProjectDoc doc;
    UndoStack stack (doc);
    PatternStep existing;
    existing.bank = 1;
    existing.pad = 5;
    existing.step = 1;
    existing.on = 1;
    pushStep (stack, existing);

    PatternFileData file;
    file.name = "Same";
    file.length = doc.pattern.length;
    file.swing = doc.pattern.swing;
    file.steps.push_back (makeFileStep (5, 1));
    const ProjectDoc before = doc;
    const int depthBefore = stack.depth();

    gc::String reason;
    auto command = std::make_unique<ImportPatternCommand> (1, file);
    const auto refused = stack.push (std::move (command));
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("refused pattern import: the bank already holds this pattern"));
    CHECK (doc == before);
    CHECK (stack.depth() == depthBefore);

    // Out-of-range bank refuses naming the bank and touches nothing.
    const auto badBank = stack.push (std::make_unique<ImportPatternCommand> (gc::core::kPadBanks, file));
    CHECK_FALSE (badBank.ok);
    CHECK (badBank.reason.contains ("refused pattern import: bank "));
    CHECK (doc == before);
    CHECK (stack.depth() == depthBefore);
}

TEST_CASE ("story 38: an import over the budget is refused whole")
{
    using namespace gc::core::undo;
    using namespace gc::core::project;

    ProjectDoc doc;
    for (int i = 0; i < 500; ++i)
    {
        PatternStep s;
        s.bank = 0;
        s.pad = i % gc::core::kPadsPerBank;
        s.step = i / gc::core::kPadsPerBank;
        s.on = 1;
        doc.pattern.steps.push_back (s);
    }
    sortStepsCanonical (doc.pattern.steps);
    gc::String reason;
    REQUIRE (isValidPattern (doc.pattern, reason));
    const ProjectDoc before = doc;

    PatternFileData over;
    over.length = 16;
    over.swing = 50;
    for (int i = 0; i < 13; ++i)
        over.steps.push_back (makeFileStep (i, 0));

    UndoStack stack (doc);
    auto command = std::make_unique<ImportPatternCommand> (1, over);
    gc::String why;
    CHECK (command->apply (doc, why) == nullptr);
    CHECK (why == "refused pattern import: the pattern would carry 513 step records (the budget is 512)");
    CHECK (doc == before);

    // At exactly the 512-record budget the same import applies.
    PatternFileData fits = over;
    fits.steps.pop_back();
    REQUIRE (stack.push (std::make_unique<ImportPatternCommand> (1, fits)).ok);
    CHECK (doc.pattern.steps.size() == gc::core::kMaxPatternSteps);
}

TEST_CASE ("story 38: the import's history record round-trips through save, reload and restoreHistory")
{
    using namespace gc::core::undo;
    using namespace gc::core::project;

    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("import-pattern-history");
    const auto filePath = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    UndoStack stack (doc);
    PatternStep oldStep;
    oldStep.bank = 1;
    oldStep.pad = 3;
    oldStep.step = 9;
    oldStep.note = 60;
    oldStep.on = 1;
    pushStep (stack, oldStep);
    const ProjectDoc preApply = doc;

    PatternFileData file;
    file.name = "History";
    file.length = 32;
    file.swing = 60;
    file.steps.push_back (makeFileStep (0, 4, gc::core::kNoteUnset, 120));
    file.steps.push_back (makeFileStep (2, 11, 61, 100));

    REQUIRE (stack.push (std::make_unique<ImportPatternCommand> (1, file)).ok);
    const ProjectDoc applied = doc;
    REQUIRE (Container::save (fs, gc::toolkitFullPath (filePath), doc, &stack).ok);

    ProjectDoc loaded;
    juce::var history;
    gc::String reason;
    REQUIRE (Container::load (fs, gc::toolkitFullPath (filePath), loaded, &history, reason).ok);
    CHECK (loaded.formatVersion == kCurrentFormatVersion);
    CHECK (loaded == doc);

    UndoStack restored (loaded);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == stack.depth());
    REQUIRE (restored.undo().ok);
    CHECK (loaded == preApply);
    REQUIRE (restored.redo().ok);
    CHECK (loaded == applied);

    dir.deleteRecursively();
}

//==============================================================================
// Story 28.1 (Epic 1 retro A14): the read-only save state for the chrome.
//==============================================================================

TEST_CASE ("saveState: saved after create; unsaved after a command; autosaved after tick; saved after save; autosaved again")
{
    const auto dir = scratchDir ("savestate");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    gc::core::project::ProjectController controller (fs, services);
    using SaveState = gc::core::project::ProjectController::SaveState;

    CHECK (controller.saveState (0) == SaveState::closed);   // nothing open yet

    REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
    CHECK (controller.saveState (controller.undo().revision()) == SaveState::saved);

    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);
    CHECK (controller.saveState (controller.undo().revision()) == SaveState::unsaved);

    controller.requestAutosave();
    REQUIRE (controller.tick (1000).ok);
    CHECK (controller.saveState (controller.undo().revision()) == SaveState::autosaved);

    REQUIRE (controller.save().ok);
    CHECK (controller.saveState (controller.undo().revision()) == SaveState::saved);

    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (132000, 144000)).ok);
    CHECK (controller.saveState (controller.undo().revision()) == SaveState::unsaved);
    controller.requestAutosave();
    REQUIRE (controller.tick (2000).ok);
    CHECK (controller.saveState (controller.undo().revision()) == SaveState::autosaved);

    // A revision from the engine frame lagging behind the last write reads
    // unsaved (the stale-frame honesty rule); the same number reads autosaved.
    CHECK (controller.saveState (controller.undo().revision() - 1) == SaveState::unsaved);

    REQUIRE (controller.close().ok);
    CHECK (controller.saveState (controller.undo().revision()) == SaveState::closed);

    // readOnly while open read-only.
    gc::core::project::ProjectController reader (fs, services);
    REQUIRE (reader.openReadonly (gc::toolkitFullPath (project)).ok);
    CHECK (reader.saveState (reader.undo().revision()) == SaveState::readOnly);
    REQUIRE (reader.close().ok);

    dir.deleteRecursively();
}

TEST_CASE ("saveState: a restore from the autosave reads autosaved; a restore from the project file reads saved")
{
    const auto dir = scratchDir ("savestate-restore");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("proj2.gcp"));
    using SaveState = gc::core::project::ProjectController::SaveState;

    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
        REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok);
        controller.requestAutosave();
        REQUIRE (controller.tick (1000).ok);
        // Dropped without close(): only the autosave exists.
    }
    {
        gc::core::project::ProjectController restored (fs, services);
        REQUIRE (restored.openOrRestore (gc::toolkitFullPath (project)).ok);
        CHECK (restored.saveState (restored.undo().revision()) == SaveState::autosaved);
        REQUIRE (restored.save().ok);
        CHECK (restored.saveState (restored.undo().revision()) == SaveState::saved);
        REQUIRE (restored.close().ok);
    }
    {
        gc::core::project::ProjectController reopened (fs, services);
        REQUIRE (reopened.open (gc::toolkitFullPath (project)).ok);
        CHECK (reopened.saveState (reopened.undo().revision()) == SaveState::saved);
        REQUIRE (reopened.close().ok);
    }

    dir.deleteRecursively();
}

//==============================================================================
// Story 34 (Epic 2 W2): the projects store, registry and migration.
//==============================================================================

TEST_CASE ("story 34: project names are validated")
{
    gc::String reason;
    using gc::core::project::ProjectController;
    for (const char* good : { "A", "Project-1", "snare_kit_2", "123", "a-b_c", "AbCdEfGhIjKlMnOpQrStUvWxYz123456" })
        CHECK (ProjectController::isValidProjectName (good, reason));
    CHECK (reason.isEmpty());

    for (const char* bad : { "", "a b", "a/b", "a.b", "a\\b", "a:b", "a*b", "a?b", "a#b", "abc-def-tail-too-long-name-1234567890",
                             "caf\xC3\xA9", "a\tb" })
        CHECK_FALSE (ProjectController::isValidProjectName (bad, reason));
    CHECK (reason.isNotEmpty());

    CHECK_FALSE (ProjectController::isValidProjectName (gc::String::repeatedString ("x", gc::core::kMaxProjectNameChars + 1), reason));
    CHECK (reason.contains ("longer than"));
    CHECK (gc::String (gc::core::kMaxProjectNameChars) == "32");
}

TEST_CASE ("story 34: the next default name skips used ones")
{
    using gc::core::project::ProjectController;
    CHECK (ProjectController::nextDefaultProjectName ({}) == "Project-1");
    CHECK (ProjectController::nextDefaultProjectName ({ "Other" }) == "Project-1");
    CHECK (ProjectController::nextDefaultProjectName ({ "Project-1" }) == "Project-2");
    CHECK (ProjectController::nextDefaultProjectName ({ "project-1", "Project-2" }) == "Project-3");
    CHECK (ProjectController::nextDefaultProjectName ({ "Project-2", "Project-4" }) == "Project-1");
}

TEST_CASE ("story 34: listProjects returns only project files, sorted")
{
    const auto dir = scratchDir ("story34-list");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (projectsDir.getChildFile (gc::toolkitText ("beta.gcp"))), "b", 1));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (projectsDir.getChildFile (gc::toolkitText ("Alpha.gcp"))), "a", 1));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (projectsDir.getChildFile (gc::toolkitText ("notes.txt"))), "n", 1));
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (projectsDir.getChildFile (gc::toolkitText ("alpha.gcp-1234.autosave"))), "x", 1));
    REQUIRE (projectsDir.getChildFile (gc::toolkitText ("Folder.gcp")).createDirectory().wasOk());

    gc::core::project::ProjectController controller (fs, services);
    std::vector<gc::String> names;
    REQUIRE (controller.listProjects (names).ok);
    REQUIRE (names.size() == 2);
    CHECK (names[0] == "Alpha");
    CHECK (names[1] == "beta");

    // A missing projects directory lists as empty (a fresh install before the
    // shell creates it).
    LogRecorder servicesB;
    servicesB.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata-missing")));
    gc::toolkitFile (servicesB.appData).createDirectory();
    gc::core::project::ProjectController fresh (fs, servicesB);
    std::vector<gc::String> none;
    CHECK (fresh.listProjects (none).ok);
    CHECK (none.empty());

    dir.deleteRecursively();
}

TEST_CASE ("story 34: the autosave is a sibling of its project")
{
    const auto dir = scratchDir ("story34-autosave-sibling");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.createNamed ("Song").ok);
    const auto projectPath = gc::toolkitFile (gc::core::project::ProjectController::projectPathFor (services, "Song"));
    CHECK (projectPath.getParentDirectory() == projectsDir);

    const auto autosave = gc::toolkitFile (controller.autosavePathFor (gc::toolkitFullPath (projectPath)));
    CHECK (autosave.getParentDirectory() == projectPath.getParentDirectory());
    CHECK (autosave.getFileName().startsWith (projectPath.getFileName()));
    CHECK (autosave.getFileName().endsWith (gc::core::kAutosaveFileSuffix));

    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 140000)).ok);
    controller.requestAutosave();
    REQUIRE (controller.tick (5).ok);
    CHECK (fileExists (fs, gc::toolkitFullPath (autosave)));

    // Same-named projects in different directories keep distinct slots.
    const auto dirA = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("a")).getChildFile (gc::toolkitText ("p.gcp")));
    const auto dirB = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("b")).getChildFile (gc::toolkitText ("p.gcp")));
    CHECK (gc::core::project::ProjectController::autosavePathFor (services, dirA)
           != gc::core::project::ProjectController::autosavePathFor (services, dirB));

    dir.deleteRecursively();
}

TEST_CASE ("story 34: migration moves the legacy project and its autosave once and is a no-op the second time")
{
    const auto dir = scratchDir ("story34-migration");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    const auto legacyPath = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("grid-ui.gcp")));
    const auto legacyAutosave = gc::toolkitFullPath (gc::toolkitFile (services.appData)
                                    .getChildFile (gc::toolkitText ("grid-ui.gcp-" + gc::String ((std::int64_t) gc::String (legacyPath).hashCode64()) + ".autosave")));

    {
        gc::core::project::ProjectController legacy (fs, services);
        REQUIRE (legacy.create (legacyPath).ok);
        REQUIRE (legacy.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 144000)).ok);
        REQUIRE (legacy.save().ok);
        REQUIRE (legacy.close().ok);
    }
    REQUIRE (fileExists (fs, legacyPath));
    // The pre-story-34 autosave lived in the app-data root under the old name
    // formula: write it there by hand (a copy of the saved container).
    const auto legacyBytes = readFileBytes (fs, legacyPath);
    REQUIRE_FALSE (legacyBytes.empty());
    REQUIRE (gc::testsupport::writeFileBytes (fs, legacyAutosave, legacyBytes.data(), legacyBytes.size()));
    REQUIRE (fileExists (fs, legacyAutosave));

    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.migrateLegacyProject (legacyPath).ok);
    const auto targetPath = gc::core::project::ProjectController::projectPathFor (services, "Project-1");
    const auto targetAutosave = gc::core::project::ProjectController::autosavePathFor (services, targetPath);
    CHECK (fileExists (fs, targetPath));
    CHECK_FALSE (fileExists (fs, legacyPath));
    CHECK (fileExists (fs, targetAutosave));
    CHECK_FALSE (fileExists (fs, legacyAutosave));
    CHECK (controller.activeProjectName() == "Project-1");

    std::vector<gc::String> names;
    REQUIRE (controller.listProjects (names).ok);
    REQUIRE (names.size() == 1);
    CHECK (names[0] == "Project-1");

    // The migrated project restores the autosaved state.
    REQUIRE (controller.openOrRestore (targetPath).ok);
    CHECK (controller.doc().tempoMilliBpm == 144000);
    REQUIRE (controller.close().ok);

    // Second call: projects/ already holds a project -> a no-op success.
    REQUIRE (controller.migrateLegacyProject (legacyPath).ok);
    CHECK_FALSE (fileExists (fs, legacyPath));

    dir.deleteRecursively();
}

TEST_CASE ("story 34: a failed migration rename leaves both files and reports the reason")
{
    const auto dir = scratchDir ("story34-migration-fail");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter realFs;
    const auto legacyPath = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("grid-ui.gcp")));
    const auto legacyAutosave = gc::toolkitFullPath (gc::toolkitFile (services.appData)
                                    .getChildFile (gc::toolkitText ("grid-ui.gcp-" + gc::String ((std::int64_t) gc::String (legacyPath).hashCode64()) + ".autosave")));
    {
        gc::core::project::ProjectController legacy (realFs, services);
        REQUIRE (legacy.create (legacyPath).ok);
        REQUIRE (legacy.save().ok);
        REQUIRE (legacy.close().ok);
    }
    const auto legacyBytes = readFileBytes (realFs, legacyPath);
    REQUIRE_FALSE (legacyBytes.empty());
    REQUIRE (gc::testsupport::writeFileBytes (realFs, legacyAutosave, legacyBytes.data(), legacyBytes.size()));

    InjectingFs failing (realFs);
    failing.failRename = true;
    gc::core::project::ProjectController controller (failing, services);
    const auto refused = controller.migrateLegacyProject (legacyPath);
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("migration refused"));
    CHECK (services.hasLine ("migration of"));
    CHECK (fileExists (realFs, legacyPath));
    CHECK (fileExists (realFs, legacyAutosave));
    CHECK_FALSE (fileExists (realFs, gc::core::project::ProjectController::projectPathFor (services, "Project-1")));

    std::vector<gc::String> names;
    REQUIRE (controller.listProjects (names).ok);
    CHECK (names.empty());

    dir.deleteRecursively();
}

TEST_CASE ("story 34: createNamed writes the file at once and refuses an existing name")
{
    const auto dir = scratchDir ("story34-createnamed");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    {
        gc::core::project::ProjectController controller (fs, services);
        gc::String reason;
        const auto invalid = controller.createNamed ("bad name");
        CHECK_FALSE (invalid.ok);
        CHECK (invalid.reason.contains ("create refused"));

        REQUIRE (controller.createNamed ("Set_One").ok);
        const auto path = gc::core::project::ProjectController::projectPathFor (services, "Set_One");
        CHECK (fileExists (fs, path));
        CHECK (controller.isOpen());
        CHECK (controller.projectName() == "Set_One");
        CHECK (controller.activeProjectName() == "Set_One");
        CHECK (controller.doc() == ProjectDoc {});
        CHECK (controller.undo().depth() == 0);
        CHECK_FALSE (controller.hasUnsavedChanges());

        // The fresh container is on disk and loadable immediately.
        ProjectDoc loaded;
        gc::String loadReason;
        REQUIRE (gc::core::project::Container::load (fs, path, loaded, nullptr, loadReason).ok);
        CHECK (loaded == ProjectDoc {});
        REQUIRE (controller.close().ok);
    }
    {
        gc::core::project::ProjectController controller (fs, services);
        const auto duplicate = controller.createNamed ("set_one");   // unique ignoring case
        CHECK_FALSE (duplicate.ok);
        CHECK (duplicate.reason.contains ("already exists"));

        // A second distinct name works and becomes the registry's active project.
        REQUIRE (controller.createNamed ("Set_Two").ok);
        CHECK (controller.activeProjectName() == "Set_Two");
        REQUIRE (controller.close().ok);
    }
    {
        gc::core::project::ProjectController reader (fs, services);
        CHECK (reader.activeProjectName() == "Set_Two");
        std::vector<gc::String> names;
        REQUIRE (reader.listProjects (names).ok);
        REQUIRE (names.size() == 2);
        CHECK (names[0] == "Set_One");
        CHECK (names[1] == "Set_Two");
    }

    dir.deleteRecursively();
}

TEST_CASE ("story 34: switchTo autosaves the outgoing project, releases its lock and opens the target")
{
    const auto dir = scratchDir ("story34-switch");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    const auto onePath = gc::core::project::ProjectController::projectPathFor (services, "One");
    const auto twoPath = gc::core::project::ProjectController::projectPathFor (services, "Two");
    {
        gc::core::project::ProjectController other (fs, services);
        REQUIRE (other.createNamed ("Two").ok);
        REQUIRE (other.close().ok);
    }

    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.createNamed ("One").ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 144000)).ok);
    const auto outAutosave = controller.autosavePathFor (onePath);

    REQUIRE (controller.switchTo ("Two").ok);
    CHECK (controller.isOpen());
    CHECK (controller.projectName() == "Two");
    CHECK (controller.doc() == ProjectDoc {});
    // The outgoing project was saved as an autosave (not an explicit save):
    // its project file is still the fresh default, its autosave carries the edit.
    CHECK (fileExists (fs, outAutosave));
    CHECK_FALSE (fileExists (fs, onePath + ".lock"));
    CHECK (fileExists (fs, twoPath + ".lock"));
    {
        ProjectDoc onDisk;
        gc::String reason;
        REQUIRE (gc::core::project::Container::load (fs, onePath, onDisk, nullptr, reason).ok);
        CHECK (onDisk.tempoMilliBpm == gc::core::kDefaultTempoMilliBpm);
    }

    // Switching back restores One's autosave (the honest AUTOSAVED state).
    REQUIRE (controller.switchTo ("one").ok);   // case-insensitive resolution
    CHECK (controller.projectName() == "One");
    CHECK (controller.doc().tempoMilliBpm == 144000);
    CHECK (controller.saveState (controller.undo().revision()) == gc::core::project::ProjectController::SaveState::autosaved);
    CHECK_FALSE (fileExists (fs, twoPath + ".lock"));
    CHECK (fileExists (fs, onePath + ".lock"));

    // An unknown or invalid name refuses and leaves the current project open.
    const auto unknown = controller.switchTo ("Missing");
    CHECK_FALSE (unknown.ok);
    CHECK (unknown.reason.contains ("no project named"));
    CHECK (controller.isOpen());
    CHECK (controller.projectName() == "One");
    const auto invalid = controller.switchTo ("bad name");
    CHECK_FALSE (invalid.ok);
    CHECK (invalid.reason.contains ("switch refused"));
    CHECK (controller.projectName() == "One");

    REQUIRE (controller.close().ok);
    dir.deleteRecursively();
}

TEST_CASE ("story 34: a switch to a corrupt project re-opens the previous one and names the reason")
{
    const auto dir = scratchDir ("story34-switch-corrupt");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    const auto threePath = gc::core::project::ProjectController::projectPathFor (services, "Three");
    {
        gc::core::project::ProjectController other (fs, services);
        REQUIRE (other.createNamed ("Three").ok);
        REQUIRE (other.close().ok);
    }
    REQUIRE (gc::testsupport::writeFileBytes (fs, threePath, "corrupt bytes", 13));

    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.createNamed ("One").ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 144000)).ok);
    const auto docBefore = controller.doc();

    const auto refused = controller.switchTo ("Three");
    CHECK_FALSE (refused.ok);
    CHECK (refused.reason.contains ("switch refused"));
    CHECK (controller.isOpen());
    CHECK (controller.projectName() == "One");
    CHECK (controller.doc().tempoMilliBpm == 144000);   // restored from the outgoing autosave
    CHECK (controller.doc().tempoMilliBpm == docBefore.tempoMilliBpm);
    // The lock is back on the previous project.
    CHECK (fileExists (fs, gc::core::project::ProjectController::projectPathFor (services, "One") + ".lock"));
    CHECK_FALSE (fileExists (fs, threePath + ".lock"));

    REQUIRE (controller.close().ok);
    dir.deleteRecursively();
}

TEST_CASE ("story 34: the registry's active project follows the switch")
{
    const auto dir = scratchDir ("story34-registry-switch");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    {
        gc::core::project::ProjectController other (fs, services);
        REQUIRE (other.createNamed ("Two").ok);
        REQUIRE (other.close().ok);
    }

    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.createNamed ("One").ok);
        CHECK (controller.activeProjectName() == "One");
        REQUIRE (controller.switchTo ("Two").ok);
        CHECK (controller.activeProjectName() == "Two");
        REQUIRE (controller.close().ok);
    }

    // A fresh controller reads the persisted registry.
    gc::core::project::ProjectController reader (fs, services);
    CHECK (reader.activeProjectName() == "Two");
    const auto registryPath = gc::core::project::ProjectController::registryPathFor (services);
    const auto registryBytes = readFileBytes (fs, registryPath);
    const gc::String text = gc::String::fromUTF8 (registryBytes.data(), (int) registryBytes.size());
    const juce::var parsed = juce::JSON::parse (gc::toolkitText (text));
    const auto* object = parsed.getDynamicObject();
    REQUIRE (object != nullptr);
    CHECK ((int) object->getProperty ("format") == gc::core::kProjectRegistryFormatVersion);
    CHECK (object->getProperty ("active").toString() == "Two");
    const auto* recent = object->getProperty ("recent").getArray();
    REQUIRE (recent != nullptr);
    REQUIRE (recent->size() >= 2);
    CHECK ((*recent)[0].toString() == "Two");
    CHECK ((*recent)[1].toString() == "One");

    dir.deleteRecursively();
}

TEST_CASE ("story 34: renameOpenProject moves the project, its autosave and its lock; the save state is unchanged")
{
    const auto dir = scratchDir ("story34-rename");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.createNamed ("Old").ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 144000)).ok);
    REQUIRE (controller.save().ok);
    CHECK (controller.saveState (controller.undo().revision()) == gc::core::project::ProjectController::SaveState::saved);
    const auto docBefore = controller.doc();
    const auto oldPath = gc::core::project::ProjectController::projectPathFor (services, "Old");
    const auto newPath = gc::core::project::ProjectController::projectPathFor (services, "New_Name");

    REQUIRE (controller.renameOpenProject ("New_Name").ok);
    CHECK (controller.projectName() == "New_Name");
    CHECK (controller.doc() == docBefore);
    CHECK (controller.saveState (controller.undo().revision()) == gc::core::project::ProjectController::SaveState::saved);
    CHECK_FALSE (controller.hasUnsavedChanges());
    CHECK (fileExists (fs, newPath));
    CHECK_FALSE (fileExists (fs, oldPath));
    CHECK_FALSE (fileExists (fs, oldPath + ".lock"));
    CHECK (fileExists (fs, newPath + ".lock"));
    CHECK (controller.activeProjectName() == "New_Name");

    std::vector<gc::String> names;
    REQUIRE (controller.listProjects (names).ok);
    REQUIRE (names.size() == 1);
    CHECK (names[0] == "New_Name");

    // Rename refusal cases leave the open project untouched.
    CHECK_FALSE (controller.renameOpenProject ("New_Name").ok);
    CHECK_FALSE (controller.renameOpenProject ("bad name").ok);
    CHECK (controller.projectName() == "New_Name");

    // The renamed project reopens with its doc.
    REQUIRE (controller.close().ok);
    gc::core::project::ProjectController reopened (fs, services);
    REQUIRE (reopened.openOrRestore (newPath).ok);
    CHECK (reopened.doc() == docBefore);
    REQUIRE (reopened.close().ok);

    // A rename does NOT carry a superseded autosave to the new name (that
    // stale autosave would win the next open's restore and lose edits made
    // after the last autosave): the current state is written to the new file
    // and the old autosave is removed. An edit after the last autosave must
    // survive the rename.
    gc::core::project::ProjectController second (fs, services);
    REQUIRE (second.createNamed ("WithAuto").ok);
    REQUIRE (second.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 150000)).ok);
    second.requestAutosave();
    REQUIRE (second.tick (5).ok);
    const auto oldAutoPath = gc::core::project::ProjectController::projectPathFor (services, "WithAuto");
    const auto oldAutosave = second.autosavePathFor (oldAutoPath);
    REQUIRE (fileExists (fs, oldAutosave));
    REQUIRE (second.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (150000, 155000)).ok);   // newer than the autosave
    REQUIRE (second.renameOpenProject ("Moved").ok);
    const auto movedPath = gc::core::project::ProjectController::projectPathFor (services, "Moved");
    const auto movedAutosave = second.autosavePathFor (movedPath);
    CHECK_FALSE (fileExists (fs, oldAutosave));
    CHECK_FALSE (fileExists (fs, movedAutosave));
    CHECK_FALSE (fileExists (fs, oldAutoPath));
    REQUIRE (second.close().ok);

    gc::core::project::ProjectController restored (fs, services);
    REQUIRE (restored.openOrRestore (movedPath).ok);
    CHECK (restored.doc().tempoMilliBpm == 155000);   // the post-autosave edit survived
    REQUIRE (restored.close().ok);

    dir.deleteRecursively();
}

TEST_CASE ("story 34: duplicateOpenProject equals the source byte for byte and leaves the source open")
{
    const auto dir = scratchDir ("story34-duplicate");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.createNamed ("Source").ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 144000)).ok);
    REQUIRE (controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok);
    REQUIRE (controller.save().ok);

    const auto sourcePath = gc::core::project::ProjectController::projectPathFor (services, "Source");
    const auto copyPath = gc::core::project::ProjectController::projectPathFor (services, "Copy");
    REQUIRE (controller.duplicateOpenProject ("Copy").ok);

    CHECK (controller.isOpen());
    CHECK (controller.projectName() == "Source");
    CHECK (controller.activeProjectName() == "Source");
    CHECK (fileExists (fs, copyPath));
    CHECK (readFileBytes (fs, copyPath) == readFileBytes (fs, sourcePath));
    CHECK_FALSE (fileExists (fs, copyPath + ".lock"));   // the copy is not open

    std::vector<gc::String> names;
    REQUIRE (controller.listProjects (names).ok);
    REQUIRE (names.size() == 2);

    // A duplicate of an existing name refuses.
    const auto duplicateAgain = controller.duplicateOpenProject ("copy");
    CHECK_FALSE (duplicateAgain.ok);
    CHECK (duplicateAgain.reason.contains ("duplicate refused"));
    CHECK_FALSE (controller.duplicateOpenProject ("Source").ok);

    REQUIRE (controller.close().ok);
    gc::core::project::ProjectController copy (fs, services);
    REQUIRE (copy.openOrRestore (copyPath).ok);
    CHECK (copy.doc().tempoMilliBpm == 144000);
    CHECK (copy.doc().tracks.size() == 1);
    REQUIRE (copy.close().ok);

    dir.deleteRecursively();
}

TEST_CASE ("story 34: deleteProject refuses the open project and removes a closed one")
{
    const auto dir = scratchDir ("story34-delete");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter fs;
    {
        gc::core::project::ProjectController other (fs, services);
        REQUIRE (other.createNamed ("Gone").ok);
        REQUIRE (other.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 144000)).ok);
        REQUIRE (other.save().ok);
        other.requestAutosave();
        REQUIRE (other.tick (5).ok);
        REQUIRE (other.close().ok);
    }
    gc::core::project::ProjectController controller (fs, services);
    REQUIRE (controller.createNamed ("Keep").ok);

    const auto gonePath = gc::core::project::ProjectController::projectPathFor (services, "Gone");
    const auto goneAutosave = controller.autosavePathFor (gonePath);
    REQUIRE (fileExists (fs, gonePath));
    REQUIRE (fileExists (fs, goneAutosave));
    // A stale lock left by a crashed process is removed too.
    REQUIRE (gc::testsupport::writeFileBytes (fs, gonePath + ".lock", "", 0));

    // The open project cannot be deleted (D34-e).
    const auto openRefused = controller.deleteProject ("Keep");
    CHECK_FALSE (openRefused.ok);
    CHECK (openRefused.reason.contains ("is the open project"));
    CHECK (openRefused.reason.contains ("open another project first"));
    CHECK (fileExists (fs, gc::core::project::ProjectController::projectPathFor (services, "Keep")));

    // Invalid and unknown names refuse.
    CHECK_FALSE (controller.deleteProject ("bad name").ok);
    CHECK_FALSE (controller.deleteProject ("Missing").ok);

    REQUIRE (controller.deleteProject ("gone").ok);   // case-insensitive resolution
    CHECK_FALSE (fileExists (fs, gonePath));
    CHECK_FALSE (fileExists (fs, goneAutosave));
    CHECK_FALSE (fileExists (fs, gonePath + ".lock"));

    std::vector<gc::String> names;
    REQUIRE (controller.listProjects (names).ok);
    REQUIRE (names.size() == 1);
    CHECK (names[0] == "Keep");

    // After closing, the last project can be deleted; active clears.
    REQUIRE (controller.close().ok);
    REQUIRE (controller.deleteProject ("Keep").ok);
    REQUIRE (controller.listProjects (names).ok);
    CHECK (names.empty());
    CHECK (controller.activeProjectName().isEmpty());

    dir.deleteRecursively();
}

TEST_CASE ("story 34: a failed old-file cleanup after a rename is a warning, not a refusal")
{
    const auto dir = scratchDir ("story34-rename-fail");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    const auto projectsDir = gc::toolkitFile (gc::core::project::ProjectController::projectsDirectoryFor (services));
    REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
    REQUIRE (projectsDir.createDirectory().wasOk());

    gc::shell::windows::PlainFsAdapter realFs;
    InjectingFs failing (realFs);
    gc::core::project::ProjectController controller (failing, services);
    REQUIRE (controller.createNamed ("Old").ok);
    const auto oldPath = gc::core::project::ProjectController::projectPathFor (services, "Old");
    const auto newPath = gc::core::project::ProjectController::projectPathFor (services, "New");
    failing.failRemovePath = oldPath;

    const auto renamed = controller.renameOpenProject ("New");
    CHECK (renamed.ok);   // the rename itself applied
    CHECK (services.hasLine ("rename cleanup"));
    CHECK (fileExists (realFs, oldPath));
    CHECK (fileExists (realFs, newPath));
    CHECK (fileExists (realFs, newPath + ".lock"));
    CHECK_FALSE (fileExists (realFs, oldPath + ".lock"));

    // The live project moved to the new path (still open and consistent).
    CHECK (controller.isOpen());
    CHECK (controller.projectName() == "New");
    REQUIRE (controller.close().ok);

    dir.deleteRecursively();
}

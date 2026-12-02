// Story 16a core tests: the pack importer's manifest parse (all five
// formats), the .xpa zip-over-port path, the kit→slot assembly (D4 mapping +
// the unsupported-field counts), the idempotence, the mid-pack abort, the D10
// caps, the composite ImportPadKitCommand's undo/redo/record round-trip +
// factory branch, and the v10→v11 bank-name migration + strict codec. Runs
// through the real PlainFsAdapter TU (the established precedent) with
// synthesized fixtures — no audio files are committed to the repo.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <vector>

#include "Constants.h"
#include "PlainFsAdapter.h"
#include "project/AtomicFile.h"
#include "project/Container.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/PackImporter.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"

namespace
{
using namespace gc::core;
using namespace gc::core::project;
using namespace gc::core::undo;
using gc::shell::windows::PlainFsAdapter;

juce::File scratchPackDir (const char* name)
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile (juce::String ("gc-story16a-") + name + "-" + juce::String (juce::Random::getSystemRandom().nextInt()));
    dir.deleteRecursively();
    dir.createDirectory();
    return dir;
}

// A distinct 16-bit mono WAV (no audio files committed to the repo).
std::vector<char> wavBytes (int numSamples)
{
    std::vector<char> bytes;
    const auto pushU32 = [&bytes] (std::uint32_t v)
    {
        for (int shift : { 0, 8, 16, 24 })
            bytes.push_back ((char) ((v >> shift) & 0xFFu));
    };
    const auto pushU16 = [&bytes] (std::uint16_t v)
    {
        bytes.push_back ((char) (v & 0xFFu));
        bytes.push_back ((char) ((v >> 8) & 0xFFu));
    };
    const std::uint32_t dataBytes = (std::uint32_t) numSamples * 2u;
    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (36u + dataBytes);
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    pushU32 (16u);
    pushU16 (1u);
    pushU16 (1u);
    pushU32 (48000u);
    pushU32 (96000u);
    pushU16 (2u);
    pushU16 (16u);
    bytes.insert (bytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (dataBytes);
    for (int i = 0; i < numSamples; ++i)
        pushU16 ((std::uint16_t) ((i % 900) * 7 - 3000));
    return bytes;
}

// A two-kit synthesized pack (the F9 layout): Expansion.xml + Cache.json +
// TagsCache.json + two .xpm programs + three WAVs + a [Previews] folder + a
// pattern file. Kit A: instruments 1..2 (pad 0 two layers), TuneFine +
// SimultTarget + an out-of-range MuteGroup — the stated counts. Kit B: an
// overlong ProgramName and its only populated instrument on slot 17 (the
// >16 spill).
struct FixturePack
{
    juce::File dir;
    juce::StringArray wavNames { "Kick One.WAV", "Snare One.WAV", "Tom One.WAV" };

    FixturePack (const juce::File& root)
        : dir (root.getChildFile ("pack"))
    {
        const auto previews = dir.getChildFile ("[Previews]");
        dir.createDirectory();
        previews.createDirectory();
        auto fs = PlainFsAdapter();
        std::vector<std::vector<char>> bytes;
        for (int length : { 4800, 5400, 6000 })
            bytes.push_back (wavBytes (length));
        for (std::size_t w = 0; w < wavNames.size(); ++w)
            juce::ignoreUnused (writeAtomically (fs, dir.getChildFile (wavNames[(int) w]).getFullPathName(),
                                                 bytes[w].data(), bytes[w].size()));
        juce::ignoreUnused (writeAtomically (fs, previews.getChildFile ("Preview One.WAV").getFullPathName(),
                                             bytes[0].data(), bytes[0].size()));
        juce::ignoreUnused (writeAtomically (fs, dir.getChildFile ("Alpha Kit.mpcpattern").getFullPathName(),
                                             juce::String ("pattern")));
        juce::ignoreUnused (writeAtomically (fs, dir.getChildFile ("Expansion.xml").getFullPathName(),
                                             juce::String ("<?xml version=\"1.0\"?>\n"
                                                           "<expansion version=\"2.0.0.0\"><identifier>com.test.pack</identifier>"
                                                           "<title>Test Pack</title><type>drum</type></expansion>")));
        juce::ignoreUnused (writeAtomically (fs, dir.getChildFile ("Cache.json").getFullPathName(),
                                             juce::String ("{ \"value0\": { \"version\": 2, \"programs\": [ \"Alpha Kit.xpm\", \"Beta Kit.xpm\" ], "
                                                           "\"samples\": [ \"Kick One.WAV\", \"Snare One.WAV\", \"Tom One.WAV\" ] } }")));
        juce::ignoreUnused (writeAtomically (fs, dir.getChildFile ("TagsCache.json").getFullPathName(),
                                             juce::String ("{ \"value0\": { \"items\": ["
                                                           "{ \"type\": 0, \"name\": \"Kick One\", \"fileName\": \"Kick One.WAV\","
                                                           "  \"tags\": { \"value0\": [], \"value1\": [], \"value2\": [],"
                                                           "             \"value3\": [\"Drum\"], \"value4\": [\"Test\"], \"value5\": [] } }"
                                                           "] } }")));
        juce::ignoreUnused (writeAtomically (fs, dir.getChildFile ("Alpha Kit.xpm").getFullPathName(),
                                             juce::String ("<?xml version=\"1.0\"?>\n"
                                                           "<MPCVObject>\n  <Program type=\"Drum\">\n    <ProgramName>Alpha Kit</ProgramName>\n"
                                                           "    <Instrument number=\"1\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>\n"
                                                           "      <Layers>\n"
                                                           "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
                                                           "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                           "<SampleName>Kick One</SampleName></Layer>\n"
                                                           "        <Layer number=\"2\"><Active>True</Active><Volume>0.800000</Volume><Pan>0.400000</Pan>"
                                                           "<TuneCoarse>2</TuneCoarse><TuneFine>12</TuneFine><VelStart>64</VelStart><VelEnd>127</VelEnd>"
                                                           "<SampleName>Snare One</SampleName></Layer>\n"
                                                           "      </Layers>\n"
                                                           "    </Instrument>\n"
                                                           "    <Instrument number=\"2\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>"
                                                           "<SimultTarget1>5</SimultTarget1>\n"
                                                           "      <Layers>\n"
                                                           "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
                                                           "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                           "<SampleName>Snare One</SampleName></Layer>\n"
                                                           "      </Layers>\n"
                                                           "    </Instrument>\n"
                                                           "    <Instrument number=\"3\">\n      <MuteGroup>9</MuteGroup><Polyphony>1</Polyphony>\n"
                                                           "      <Layers>\n"
                                                           "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
                                                           "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                           "<SampleName>Kick One</SampleName></Layer>\n"
                                                           "      </Layers>\n"
                                                           "    </Instrument>\n"
                                                           "  </Program>\n</MPCVObject>")));
        juce::ignoreUnused (writeAtomically (fs, dir.getChildFile ("Beta Kit.xpm").getFullPathName(),
                                             juce::String ("<?xml version=\"1.0\"?>\n"
                                                           "<MPCVObject>\n  <Program type=\"Drum\">\n"
                                                           "    <ProgramName>Beta Kit With A Deliberately Overlong Program Name</ProgramName>\n"
                                                           "    <Instrument number=\"17\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>\n"
                                                           "      <Layers>\n"
                                                           "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
                                                           "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                           "<SampleName>Tom One</SampleName></Layer>\n"
                                                           "      </Layers>\n"
                                                           "    </Instrument>\n"
                                                           "  </Program>\n</MPCVObject>")));
    }
};

struct SmokeHarness
{
    struct HarnessServices final : public gc::core::io::IPlatformServicesPort
    {
        void log (gc::core::io::LogSeverity, const juce::String&) override {}
        [[nodiscard]] juce::String appDataDirectory() const override
        {
            return juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile ("gc-story16a-appdata").getFullPathName();
        }
    };

    // The services FIRST: the member-initialisation order follows the
    // declaration order, and the importer/pack read the store directory
    // from them at construction.
    HarnessServices harnessServices;
    PlainFsAdapter fs;
    LibraryIndex index;
    Importer importer;
    PackImporter pack;

    explicit SmokeHarness (const char* name)
        : dir (scratchPackDir (name)),
          fixture (dir),
          importer (fs, fs, ProjectController::libraryStoreDirectoryFor (harnessServices)),
          pack (fs, importer)
    {
        juce::File (ProjectController::libraryStoreDirectoryFor (harnessServices)).createDirectory();
    }

    juce::File dir;
    FixturePack fixture;
};
} // namespace

//==============================================================================
TEST_CASE ("story 16a: the manifest parse - all five formats, [Previews] skipped, the pattern recognized")
{
    SmokeHarness h ("manifest");
    PackImporter::Analysis analysis;
    juce::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (h.fixture.dir.getFullPathName(), analysis, reason).ok, reason);

    CHECK (analysis.packTitle == "Test Pack");
    CHECK (analysis.packIdentifier == "com.test.pack");
    REQUIRE (analysis.kits.size() == 2);
    CHECK (analysis.kits[0].programName == "Alpha Kit");
    CHECK (analysis.kits[0].banksNeeded == 1);
    REQUIRE (analysis.kits[0].pads.size() == 3);
    REQUIRE (analysis.kits[0].pads[0].layers.size() == 2);
    CHECK (analysis.kits[0].pads[0].layers[0].level == 1000);
    CHECK (analysis.kits[0].pads[0].layers[1].level == 800);
    CHECK (analysis.kits[0].pads[0].layers[1].tune == 2);
    CHECK (analysis.kits[0].pads[0].layers[1].bandLow == 64);
    CHECK (analysis.kits[0].pads[0].layers[1].bandHigh == 127);
    CHECK (analysis.kits[0].pads[2].layers[0].chokeGroup == 8);   // MuteGroup 9 clamps to 8 (counted)
    CHECK (analysis.kits[1].programName == "Beta Kit With A Deliberately Overlong Program Name");
    CHECK (analysis.kits[1].banksNeeded == 2);   // the slot-17 spill
    CHECK (analysis.kits[1].pads[0].bankOffset == 1);
    CHECK (analysis.wavFiles.size() == 3);
    CHECK_FALSE (analysis.wavFiles.contains ("Preview One.WAV"));   // [Previews] skipped (D2)
    CHECK (analysis.recognizedPatterns.contains ("Alpha Kit.mpcpattern"));   // F4

    // The declared-unsupported counts (D4: never silent).
    int tuneFine = 0, simult = 0, muteClamp = 0;
    for (const auto& kind : analysis.kits[0].unsupported)
    {
        if (kind.kind.startsWith ("TuneFine")) tuneFine += kind.count;
        if (kind.kind.startsWith ("Simultaneous")) simult += kind.count;
        if (kind.kind.startsWith ("MuteGroup")) muteClamp += kind.count;
    }
    CHECK (tuneFine == 1);
    CHECK (simult == 1);
    CHECK (muteClamp == 1);
    CHECK (analysis.sampleTags.size() > 0);   // the TagsCache parse ran

    h.dir.deleteRecursively();
}

TEST_CASE ("story 16a: the .xpa zip-over-port path lands the same kits; a corrupt archive refuses naming the stage")
{
    SmokeHarness h ("xpa");
    const auto xpaFile = h.dir.getChildFile ("Test Pack.xpa");
    {
        juce::FileOutputStream out (xpaFile);
        REQUIRE (out.openedOk());
        juce::ZipFile::Builder builder;
        builder.addFile (h.fixture.dir.getChildFile ("Expansion.xml"), 0, "Expansion.xml");
        builder.addFile (h.fixture.dir.getChildFile ("Cache.json"), 0, "Cache.json");
        builder.addFile (h.fixture.dir.getChildFile ("TagsCache.json"), 0, "TagsCache.json");
        builder.addFile (h.fixture.dir.getChildFile ("Alpha Kit.xpm"), 0, "Alpha Kit.xpm");
        builder.addFile (h.fixture.dir.getChildFile ("Beta Kit.xpm"), 0, "Beta Kit.xpm");
        builder.addFile (h.fixture.dir.getChildFile ("Alpha Kit.mpcpattern"), 0, "Alpha Kit.mpcpattern");
        for (const auto& name : h.fixture.wavNames)
            builder.addFile (h.fixture.dir.getChildFile (name), 0, name);
        double progress = 0.0;
        CHECK (builder.writeToStream (out, &progress));
        out.flush();
    }

    PackImporter::Analysis analysis;
    juce::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (xpaFile.getFullPathName(), analysis, reason).ok, reason);
    CHECK (analysis.fromArchive);
    CHECK (analysis.packTitle == "Test Pack");
    CHECK (analysis.kits.size() == 2);
    CHECK (analysis.wavFiles.size() == 3);
    CHECK (analysis.recognizedPatterns.size() == 1);

    // The commit through the archive: the WAVs enter through the ONE
    // importer's in-memory entry (same hash, same decode, same blob).
    PackImporter::Commit commit;
    REQUIRE (h.pack.commit (analysis, { 0, 1 }, h.index, commit, reason).ok);
    CHECK (commit.kitsImported == 2);
    CHECK (commit.wavsImported == 3);
    CHECK (commit.programs.size() == 4);
    CHECK (h.index.size() == 3);

    // A corrupt/foreign archive refuses at the archive stage.
    const auto corrupt = h.dir.getChildFile ("corrupt.xpa");
    juce::ignoreUnused (gc::core::project::writeAtomically (h.fs, corrupt.getFullPathName(), "not a zip", 9));
    PackImporter::Analysis refused;
    juce::String refusedReason;
    CHECK_FALSE (h.pack.analyze (corrupt.getFullPathName(), refused, refusedReason).ok);
    CHECK (refusedReason.contains ("archive"));

    h.dir.deleteRecursively();
}

TEST_CASE ("story 16a: the composite command - one undoable import, undo/redo exact, the factory rebuilds both directions")
{
    SmokeHarness h ("command");
    PackImporter::Analysis analysis;
    juce::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (h.fixture.dir.getFullPathName(), analysis, reason).ok, reason);
    PackImporter::Commit commit;
    REQUIRE (h.pack.commit (analysis, { 0, 1 }, h.index, commit, reason).ok);

    ProjectDoc doc;
    UndoStack stack (doc);
    std::array<juce::String, kPadBanks> namesBefore {};
    std::vector<ImportPadKitCommand::Slot> slots;
    for (const auto& program : commit.programs)
    {
        ImportPadKitCommand::Slot slot;
        slot.bank = program.bank;
        slot.pad = program.pad;
        slot.afterPresent = true;
        slot.after = program;
        slots.push_back (slot);
    }
    std::array<juce::String, kPadBanks> namesAfter {};
    for (std::size_t i = 0; i < commit.banksNamed.size() && i < commit.bankNames.size(); ++i)
        namesAfter[(std::size_t) commit.banksNamed[i]] = commit.bankNames[i];
    CHECK (namesAfter[0] == "Alpha Kit");
    CHECK (namesAfter[1] == juce::String ("Beta Kit With A Deliberately Overlong Program Name").substring (0, 32));

    const ProjectDoc pre = doc;
    REQUIRE (stack.push (std::make_unique<ImportPadKitCommand> (commit.assets, slots, namesBefore, namesAfter)).ok);
    CHECK ((int) doc.pads.size() == 4);
    CHECK (doc.bankNames[0] == "Alpha Kit");
    CHECK ((int) doc.assets.size() == 3);

    REQUIRE (stack.undo().ok);
    CHECK (doc == pre);
    REQUIRE (stack.redo().ok);
    CHECK ((int) doc.pads.size() == 4);
    // The undo removes exactly the assets the forward added.
    REQUIRE (stack.undo().ok);
    CHECK (doc == pre);
    CHECK (doc.assets.empty());
    REQUIRE (stack.redo().ok);

    // The record round-trip: the pushed forward's record rebuilds through the
    // factory and the rebuilt pair applies/undoes identically on a fresh doc.
    // (The forward is on the stack; its record carries the added-asset fact.)
    auto& entry = *doc.pads.begin();
    (void) entry;
    const auto record = stack.historyToVar();
    UndoStack restored (doc);
    // The restored pair replays onto a doc in the POST-import state (the
    // pushed forward's record is what the history carries).
    ProjectDoc freshDoc = doc;
    UndoStack freshStack (freshDoc);
    REQUIRE (freshStack.restoreHistory (record, reason).ok);
    CHECK (freshStack.undo().ok);   // the rebuilt inverse undoes the import
    CHECK (freshDoc == pre);
    CHECK (freshStack.redo().ok);
    CHECK ((int) freshDoc.pads.size() == 4);

    // An identity re-apply (the doc already carries the pack) is refused.
    CHECK_FALSE (stack.push (std::make_unique<ImportPadKitCommand> (commit.assets, slots, namesAfter, namesAfter)).ok);

    h.dir.deleteRecursively();
}

TEST_CASE ("story 16a: the mid-pack abort - no partial project state, the earlier entries stay, the stage is named")
{
    SmokeHarness h ("abort");
    // A one-program pack with one good and one malformed sample.
    const auto broken = h.dir.getChildFile ("broken");
    broken.createDirectory();
    auto fs = PlainFsAdapter();
    juce::ignoreUnused (writeAtomically (fs, broken.getChildFile ("Expansion.xml").getFullPathName(),
                                         juce::String ("<expansion><identifier>x</identifier><title>Broken</title></expansion>")));
    juce::ignoreUnused (writeAtomically (fs, broken.getChildFile ("Alpha Kit.xpm").getFullPathName(),
                                         juce::String ("<MPCVObject><Program type=\"Drum\"><ProgramName>Alpha Kit</ProgramName>"
                                                       "<Instrument number=\"1\"><MuteGroup>0</MuteGroup><Layers>"
                                                       "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                       "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                       "<SampleName>Kick One</SampleName></Layer>"
                                                       "<Layer number=\"2\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                       "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                       "<SampleName>Snare One</SampleName></Layer>"
                                                       "</Layers></Instrument></Program></MPCVObject>")));
    juce::ignoreUnused (writeAtomically (fs, broken.getChildFile ("Cache.json").getFullPathName(),
                                         juce::String ("{ \"value0\": { \"programs\": [ \"Alpha Kit.xpm\" ], "
                                                       "\"samples\": [ \"Kick One.WAV\", \"Snare One.WAV\" ] } }")));
    const auto kick = wavBytes (4800);
    juce::ignoreUnused (writeAtomically (fs, broken.getChildFile ("Kick One.WAV").getFullPathName(), kick.data(), kick.size()));

    PackImporter::Analysis analysis;
    juce::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (broken.getFullPathName(), analysis, reason).ok, reason);
    REQUIRE (analysis.kits.size() == 1);

    ProjectDoc doc;
    const ProjectDoc before = doc;
    UndoStack stack (doc);
    PackImporter::Commit commit;
    CHECK_FALSE (h.pack.commit (analysis, { 0 }, h.index, commit, reason).ok);
    CHECK (reason.contains ("wav-import"));
    CHECK (commit.refusals.size() == 1);
    CHECK (commit.refusals[0].stage == "wav import");
    CHECK (doc == before);          // no partial project state
    CHECK (h.index.size() == 1);    // the earlier import stayed (idempotence)

    h.dir.deleteRecursively();
}

TEST_CASE ("story 16a: the D10 caps - the kit cap, the instrument cap, the name truncation")
{
    SmokeHarness h ("caps");
    // 9 .xpm programs refuse (the 8-kit budget).
    auto fs = PlainFsAdapter();
    for (int i = 0; i < 9; ++i)
        juce::ignoreUnused (writeAtomically (fs, h.fixture.dir.getChildFile (juce::String ("Kit") + juce::String (i) + ".xpm").getFullPathName(),
                                             juce::String ("<MPCVObject><Program type=\"Drum\"><ProgramName>K" + juce::String (i)
                                                              + "</ProgramName><Instrument number=\"1\"><MuteGroup>0</MuteGroup><Layers>"
                                                              "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                              "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                              "<SampleName>Kick One</SampleName></Layer></Layers></Instrument>"
                                                              "</Program></MPCVObject>")));
    juce::String reason;
    PackImporter::Analysis refused;
    CHECK_FALSE (h.pack.analyze (h.fixture.dir.getFullPathName(), refused, reason).ok);
    CHECK (reason.contains ("-kit import budget"));

    // A 129th instrument refuses (the MPC pad count).
    const auto big = h.dir.getChildFile ("big");
    big.createDirectory();
    juce::ignoreUnused (writeAtomically (fs, big.getChildFile ("Expansion.xml").getFullPathName(),
                                         juce::String ("<expansion><identifier>x</identifier><title>Big</title></expansion>")));
    juce::String xpm = "<MPCVObject><Program type=\"Drum\"><ProgramName>Big</ProgramName>";
    for (int n = 1; n <= 129; ++n)
        xpm << "<Instrument number=\"" << n << "\"><MuteGroup>0</MuteGroup><Layers>"
            << "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
            << "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
            << "<SampleName>Kick One</SampleName></Layer></Layers></Instrument>";
    xpm << "</Program></MPCVObject>";
    juce::ignoreUnused (writeAtomically (fs, big.getChildFile ("Big Kit.xpm").getFullPathName(), xpm));
    const auto bigKick = wavBytes (4800);
    juce::ignoreUnused (writeAtomically (fs, big.getChildFile ("Kick One.WAV").getFullPathName(),
                                         bigKick.data(), bigKick.size()));
    PackImporter::Analysis bigAnalysis;
    juce::String bigReason;
    const auto refusedOk = h.pack.analyze (big.getFullPathName(), bigAnalysis, bigReason);
    CHECK_FALSE (refusedOk.ok);
    CHECK (bigReason.contains ("the MPC pad count"));

    // The name truncation helper (the byte bound; whole characters).
    const juce::String longName = "Beta Kit With A Deliberately Overlong Program Name";
    CHECK (PackImporter::bankNameNeedsTruncation (longName));
    const auto truncated = PackImporter::truncateBankName (longName);
    CHECK ((int) truncated.getNumBytesAsUTF8() <= kMaxBankNameChars);
    CHECK (truncated == longName.substring (0, 32));
    CHECK_FALSE (PackImporter::bankNameNeedsTruncation (juce::String ("Alpha Kit")));

    h.dir.deleteRecursively();
}

TEST_CASE ("story 16a: the v11 container round-trips the bank names; a v10 file migrates; a v11 file without the key refuses")
{
    SmokeHarness h ("v11");
    PackImporter::Analysis analysis;
    juce::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (h.fixture.dir.getFullPathName(), analysis, reason).ok, reason);
    PackImporter::Commit commit;
    REQUIRE (h.pack.commit (analysis, { 0, 1 }, h.index, commit, reason).ok);

    ProjectDoc doc;
    UndoStack stack (doc);
    std::array<juce::String, kPadBanks> namesBefore {};
    std::vector<ImportPadKitCommand::Slot> slots;
    for (const auto& program : commit.programs)
    {
        ImportPadKitCommand::Slot slot;
        slot.bank = program.bank;
        slot.pad = program.pad;
        slot.afterPresent = true;
        slot.after = program;
        slots.push_back (slot);
    }
    std::array<juce::String, kPadBanks> namesAfter {};
    for (std::size_t i = 0; i < commit.banksNamed.size() && i < commit.bankNames.size(); ++i)
        namesAfter[(std::size_t) commit.banksNamed[i]] = commit.bankNames[i];
    REQUIRE (stack.push (std::make_unique<ImportPadKitCommand> (commit.assets, slots, namesBefore, namesAfter)).ok);

    // The v11 container round-trips (the names included).
    const auto path = h.dir.getChildFile ("proj.gcp").getFullPathName();
    REQUIRE (Container::save (h.fs, path, doc, &stack).ok);
    ProjectDoc reloaded;
    REQUIRE (Container::load (h.fs, path, reloaded, nullptr, reason).ok);
    CHECK (reloaded == doc);
    CHECK (reloaded.bankNames[0] == "Alpha Kit");

    // The v10 migration: strip the key, stamp 10 — the names read empty and
    // the doc is content-identical apart from them.
    {
        juce::String fileText;
        io::FileHandle handle = io::kInvalidFileHandle;
        std::vector<char> bytes;
        std::size_t got = 0;
        char chunk[8192];
        if (h.fs.open (path, io::FileAccessMode::read, handle).ok)
        {
            for (;;)
            {
                if (! h.fs.read (handle, chunk, sizeof (chunk), got).ok || got == 0)
                    break;
                bytes.insert (bytes.end(), chunk, chunk + got);
            }
            juce::ignoreUnused (h.fs.close (handle));
        }
        fileText = juce::String::fromUTF8 (bytes.data(), (int) bytes.size());
        const auto parsed = juce::JSON::parse (fileText);
        auto* object = parsed.getDynamicObject();
        REQUIRE (object != nullptr);
        object->setProperty ("format_version", 10);
        object->removeProperty ("bank_names");
        const auto v10Text = juce::JSON::toString (parsed, true);
        REQUIRE (gc::core::project::writeAtomically (h.fs, path, v10Text.toRawUTF8(), v10Text.getNumBytesAsUTF8()).ok);
        ProjectDoc v10Loaded;
        REQUIRE (Container::load (h.fs, path, v10Loaded, nullptr, reason).ok);
        CHECK (v10Loaded.formatVersion == 10);
        bool anyName = false;
        for (const auto& name : v10Loaded.bankNames)
            if (name.isNotEmpty())
                anyName = true;
        CHECK_FALSE (anyName);
        ProjectDoc expected = doc;
        expected.formatVersion = 10;
        for (auto& name : expected.bankNames)
            name = juce::String();
        CHECK (v10Loaded == expected);
    }

    // The strict rule: a v11 file without the bank_names key refuses.
    {
        const auto parsed = juce::JSON::parse ([&]
        {
            juce::String text;
            io::FileHandle handle = io::kInvalidFileHandle;
            std::vector<char> bytes;
            std::size_t got = 0;
            char chunk[8192];
            if (h.fs.open (path, io::FileAccessMode::read, handle).ok)
            {
                for (;;)
                {
                    if (! h.fs.read (handle, chunk, sizeof (chunk), got).ok || got == 0)
                        break;
                    bytes.insert (bytes.end(), chunk, chunk + got);
                }
                juce::ignoreUnused (h.fs.close (handle));
            }
            return juce::String::fromUTF8 (bytes.data(), (int) bytes.size());
        }());
        auto* object = parsed.getDynamicObject();
        REQUIRE (object != nullptr);
        object->setProperty ("format_version", 11);
        object->removeProperty ("bank_names");
        const auto strictText = juce::JSON::toString (parsed, true);
        REQUIRE (gc::core::project::writeAtomically (h.fs, path, strictText.toRawUTF8(), strictText.getNumBytesAsUTF8()).ok);
        ProjectDoc refused;
        juce::String refusedReason;
        CHECK_FALSE (Container::load (h.fs, path, refused, nullptr, refusedReason).ok);
        CHECK (refusedReason.contains ("bank_names"));
    }

    h.dir.deleteRecursively();
}

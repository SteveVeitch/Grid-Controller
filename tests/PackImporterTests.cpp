// Story 16a core tests: the pack importer's manifest parse (all five
// formats), the .xpa zip-over-port path, the kit→slot assembly (D4 mapping +
// the unsupported-field counts), the idempotence, the mid-pack abort, the D10
// caps, the composite ImportPadKitCommand's undo/redo/record round-trip +
// factory branch, and the v10→v11 bank-name migration + strict codec. Runs
// through the real PlainFsAdapter TU (the established precedent) with
// synthesized fixtures — no audio files are committed to the repo.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <string>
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
#include "project/Zip.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Math.h"
#include "base/Json.h"
#include "ToolkitTextBridge.h"

namespace
{
using namespace gc::core;
using namespace gc::core::project;
using namespace gc::core::undo;
using gc::shell::windows::PlainFsAdapter;

juce::File scratchPackDir (const char* name)
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                   .getChildFile (gc::toolkitText (gc::String ("gc-story16a-") + name + "-" + gc::String (juce::Random::getSystemRandom().nextInt())));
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

// Story 43: the .xpa fixtures are built with the core's own gc::ZipWriter.
std::vector<char> readFileBytes (const juce::File& file)
{
    juce::MemoryBlock block;
    if (! file.loadFileAsData (block))
        return {};
    const auto* data = static_cast<const char*> (block.getData());
    return std::vector<char> (data, data + block.getSize());
}

bool writeZip (const juce::File& target, const std::vector<std::pair<juce::File, gc::String>>& entries,
               int compressionLevel = 0)
{
    gc::ZipWriter writer;
    for (const auto& entry : entries)
    {
        const auto bytes = readFileBytes (entry.first);
        if (! writer.addEntry (entry.second, bytes.data(), bytes.size(), compressionLevel))
            return false;
    }
    std::vector<char> archive;
    if (! writer.finish (archive))
        return false;
    juce::FileOutputStream out (target);
    if (! out.openedOk())
        return false;
    out.setPosition (0);
    out.truncate();
    if (! archive.empty())
        out.write (archive.data(), archive.size());
    out.flush();
    return out.getStatus().wasOk();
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
    gc::StringArray wavNames { "Kick One.WAV", "Snare One.WAV", "Tom One.WAV" };

    FixturePack (const juce::File& root)
        : dir (root.getChildFile (gc::toolkitText ("pack")))
    {
        const auto previews = dir.getChildFile (gc::toolkitText ("[Previews]"));
        dir.createDirectory();
        previews.createDirectory();
        auto fs = PlainFsAdapter();
        std::vector<std::vector<char>> bytes;
        for (int length : { 4800, 5400, 6000 })
            bytes.push_back (wavBytes (length));
        for (std::size_t w = 0; w < wavNames.size(); ++w)
            gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText (wavNames[(int) w]))),
                                                 bytes[w].data(), bytes[w].size()));
        gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (previews.getChildFile (gc::toolkitText ("Preview One.WAV"))),
                                             bytes[0].data(), bytes[0].size()));
        gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("Alpha Kit.mpcpattern"))),
                                             gc::String ("pattern")));
        gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("Expansion.xml"))),
                                             gc::String ("<?xml version=\"1.0\"?>\n"
                                                           "<expansion version=\"2.0.0.0\"><identifier>com.test.pack</identifier>"
                                                           "<title>Test Pack</title><type>drum</type></expansion>")));
        gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("Cache.json"))),
                                             gc::String ("{ \"value0\": { \"version\": 2, \"programs\": [ \"Alpha Kit.xpm\", \"Beta Kit.xpm\" ], "
                                                           "\"samples\": [ \"Kick One.WAV\", \"Snare One.WAV\", \"Tom One.WAV\" ] } }")));
        gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("TagsCache.json"))),
                                             gc::String ("{ \"value0\": { \"items\": ["
                                                           "{ \"type\": 0, \"name\": \"Kick One\", \"fileName\": \"Kick One.WAV\","
                                                           "  \"tags\": { \"value0\": [], \"value1\": [], \"value2\": [],"
                                                           "             \"value3\": [\"Drum\"], \"value4\": [\"Test\"], \"value5\": [] } }"
                                                           "] } }")));
        gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("Alpha Kit.xpm"))),
                                             gc::String ("<?xml version=\"1.0\"?>\n"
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
        gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("Beta Kit.xpm"))),
                                             gc::String ("<?xml version=\"1.0\"?>\n"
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
        void log (gc::core::io::LogSeverity, const gc::String&) override {}
        [[nodiscard]] gc::String appDataDirectory() const override
        {
            return gc::toolkitFullPath (juce::File::getSpecialLocation (juce::File::tempDirectory)
                       .getChildFile (gc::toolkitText ("gc-story16a-appdata")));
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
        gc::toolkitFile (ProjectController::libraryStoreDirectoryFor (harnessServices)).createDirectory();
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
    gc::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (h.fixture.dir), analysis, reason).ok, reason);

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
    const auto xpaFile = h.dir.getChildFile (gc::toolkitText ("Test Pack.xpa"));
    {
        std::vector<std::pair<juce::File, gc::String>> entries;
        const auto addEntry = [&entries, &h] (const char* name)
        {
            entries.emplace_back (h.fixture.dir.getChildFile (gc::toolkitText (name)), gc::String (name));
        };
        addEntry ("Expansion.xml");
        addEntry ("Cache.json");
        addEntry ("TagsCache.json");
        addEntry ("Alpha Kit.xpm");
        addEntry ("Beta Kit.xpm");
        addEntry ("Alpha Kit.mpcpattern");
        for (const auto& name : h.fixture.wavNames)
            entries.emplace_back (h.fixture.dir.getChildFile (gc::toolkitText (name)), name);
        REQUIRE (writeZip (xpaFile, entries));
    }

    PackImporter::Analysis analysis;
    gc::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (xpaFile), analysis, reason).ok, reason);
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
    const auto corrupt = h.dir.getChildFile (gc::toolkitText ("corrupt.xpa"));
    gc::ignoreUnused (gc::core::project::writeAtomically (h.fs, gc::toolkitFullPath (corrupt), "not a zip", 9));
    PackImporter::Analysis refused;
    gc::String refusedReason;
    CHECK_FALSE (h.pack.analyze (gc::toolkitFullPath (corrupt), refused, refusedReason).ok);
    CHECK (refusedReason.contains ("archive"));

    h.dir.deleteRecursively();
}

TEST_CASE ("story 16a: the composite command - one undoable import, undo/redo exact, the factory rebuilds both directions")
{
    SmokeHarness h ("command");
    PackImporter::Analysis analysis;
    gc::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (h.fixture.dir), analysis, reason).ok, reason);
    PackImporter::Commit commit;
    REQUIRE (h.pack.commit (analysis, { 0, 1 }, h.index, commit, reason).ok);

    ProjectDoc doc;
    UndoStack stack (doc);
    std::array<gc::String, kPadBanks> namesBefore {};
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
    std::array<gc::String, kPadBanks> namesAfter {};
    for (std::size_t i = 0; i < commit.banksNamed.size() && i < commit.bankNames.size(); ++i)
        namesAfter[(std::size_t) commit.banksNamed[i]] = commit.bankNames[i];
    CHECK (namesAfter[0] == "Alpha Kit");
    CHECK (namesAfter[1] == gc::String ("Beta Kit With A Deliberately Overlong Program Name").substring (0, 32));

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
    const auto broken = h.dir.getChildFile (gc::toolkitText ("broken"));
    broken.createDirectory();
    auto fs = PlainFsAdapter();
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (broken.getChildFile (gc::toolkitText ("Expansion.xml"))),
                                         gc::String ("<expansion><identifier>x</identifier><title>Broken</title></expansion>")));
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (broken.getChildFile (gc::toolkitText ("Alpha Kit.xpm"))),
                                         gc::String ("<MPCVObject><Program type=\"Drum\"><ProgramName>Alpha Kit</ProgramName>"
                                                       "<Instrument number=\"1\"><MuteGroup>0</MuteGroup><Layers>"
                                                       "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                       "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                       "<SampleName>Kick One</SampleName></Layer>"
                                                       "<Layer number=\"2\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                       "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                       "<SampleName>Snare One</SampleName></Layer>"
                                                       "</Layers></Instrument></Program></MPCVObject>")));
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (broken.getChildFile (gc::toolkitText ("Cache.json"))),
                                         gc::String ("{ \"value0\": { \"programs\": [ \"Alpha Kit.xpm\" ], "
                                                       "\"samples\": [ \"Kick One.WAV\", \"Snare One.WAV\" ] } }")));
    const auto kick = wavBytes (4800);
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (broken.getChildFile (gc::toolkitText ("Kick One.WAV"))), kick.data(), kick.size()));

    PackImporter::Analysis analysis;
    gc::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (broken), analysis, reason).ok, reason);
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
        gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (h.fixture.dir.getChildFile (gc::toolkitText (gc::String ("Kit") + gc::String (i) + ".xpm"))),
                                             gc::String ("<MPCVObject><Program type=\"Drum\"><ProgramName>K" + gc::String (i)
                                                              + "</ProgramName><Instrument number=\"1\"><MuteGroup>0</MuteGroup><Layers>"
                                                              "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                              "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                              "<SampleName>Kick One</SampleName></Layer></Layers></Instrument>"
                                                              "</Program></MPCVObject>")));
    gc::String reason;
    PackImporter::Analysis refused;
    CHECK_FALSE (h.pack.analyze (gc::toolkitFullPath (h.fixture.dir), refused, reason).ok);
    CHECK (reason.contains ("-kit import budget"));

    // A 129th instrument refuses (the MPC pad count).
    const auto big = h.dir.getChildFile (gc::toolkitText ("big"));
    big.createDirectory();
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (big.getChildFile (gc::toolkitText ("Expansion.xml"))),
                                         gc::String ("<expansion><identifier>x</identifier><title>Big</title></expansion>")));
    gc::String xpm = "<MPCVObject><Program type=\"Drum\"><ProgramName>Big</ProgramName>";
    for (int n = 1; n <= 129; ++n)
        xpm << "<Instrument number=\"" << n << "\"><MuteGroup>0</MuteGroup><Layers>"
            << "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
            << "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
            << "<SampleName>Kick One</SampleName></Layer></Layers></Instrument>";
    xpm << "</Program></MPCVObject>";
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (big.getChildFile (gc::toolkitText ("Big Kit.xpm"))), xpm));
    const auto bigKick = wavBytes (4800);
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (big.getChildFile (gc::toolkitText ("Kick One.WAV"))),
                                         bigKick.data(), bigKick.size()));
    PackImporter::Analysis bigAnalysis;
    gc::String bigReason;
    const auto refusedOk = h.pack.analyze (gc::toolkitFullPath (big), bigAnalysis, bigReason);
    CHECK_FALSE (refusedOk.ok);
    CHECK (bigReason.contains ("the MPC pad count"));

    // The name truncation helper (the byte bound; whole characters).
    const gc::String longName = "Beta Kit With A Deliberately Overlong Program Name";
    CHECK (PackImporter::bankNameNeedsTruncation (longName));
    const auto truncated = PackImporter::truncateBankName (longName);
    CHECK ((int) truncated.getNumBytesAsUTF8() <= kMaxBankNameChars);
    CHECK (truncated == longName.substring (0, 32));
    CHECK_FALSE (PackImporter::bankNameNeedsTruncation (gc::String ("Alpha Kit")));

    h.dir.deleteRecursively();
}

TEST_CASE ("story 16a: the v11 container round-trips the bank names; a v10 file migrates; a v11 file without the key refuses")
{
    SmokeHarness h ("v11");
    PackImporter::Analysis analysis;
    gc::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (h.fixture.dir), analysis, reason).ok, reason);
    PackImporter::Commit commit;
    REQUIRE (h.pack.commit (analysis, { 0, 1 }, h.index, commit, reason).ok);

    ProjectDoc doc;
    UndoStack stack (doc);
    std::array<gc::String, kPadBanks> namesBefore {};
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
    std::array<gc::String, kPadBanks> namesAfter {};
    for (std::size_t i = 0; i < commit.banksNamed.size() && i < commit.bankNames.size(); ++i)
        namesAfter[(std::size_t) commit.banksNamed[i]] = commit.bankNames[i];
    REQUIRE (stack.push (std::make_unique<ImportPadKitCommand> (commit.assets, slots, namesBefore, namesAfter)).ok);

    // The v11 container round-trips (the names included).
    const auto path = gc::toolkitFullPath (h.dir.getChildFile (gc::toolkitText ("proj.gcp")));
    REQUIRE (Container::save (h.fs, path, doc, &stack).ok);
    ProjectDoc reloaded;
    REQUIRE (Container::load (h.fs, path, reloaded, nullptr, reason).ok);
    CHECK (reloaded == doc);
    CHECK (reloaded.bankNames[0] == "Alpha Kit");

    // The v10 migration: strip the key, stamp 10 — the names read empty and
    // the doc is content-identical apart from them.
    {
        gc::String fileText;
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
            gc::ignoreUnused (h.fs.close (handle));
        }
        fileText = gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
        const auto parsed = gc::Json::parse (fileText);
        auto* object = parsed.getDynamicObject();
        REQUIRE (object != nullptr);
        object->setProperty ("format_version", 10);
        object->removeProperty ("bank_names");
        const auto v10Text = gc::Json::toString (parsed, true);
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
            name = gc::String();
        CHECK (v10Loaded == expected);
    }

    // The strict rule: a v11 file without the bank_names key refuses.
    {
        const auto parsed = gc::Json::parse ([&]
        {
            gc::String text;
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
                gc::ignoreUnused (h.fs.close (handle));
            }
            return gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
        }());
        auto* object = parsed.getDynamicObject();
        REQUIRE (object != nullptr);
        object->setProperty ("format_version", 11);
        object->removeProperty ("bank_names");
        const auto strictText = gc::Json::toString (parsed, true);
        REQUIRE (gc::core::project::writeAtomically (h.fs, path, strictText.toRawUTF8(), strictText.getNumBytesAsUTF8()).ok);
        ProjectDoc refused;
        gc::String refusedReason;
        CHECK_FALSE (Container::load (h.fs, path, refused, nullptr, refusedReason).ok);
        CHECK (refusedReason.contains ("bank_names"));
    }

    h.dir.deleteRecursively();
}

//==============================================================================
// The shells' TWO-PHASE flow: analyze runs on one PackImporter, commit on a
// FRESH one (a new object per thread). The analyzed source state (the pack
// root / the archive bytes) must travel in the Analysis — the commit must not
// read instance members. This pins BH-1 (a fresh-instance commit used to
// refuse every shell pack import).
//==============================================================================
TEST_CASE ("story 16a: analyze and commit on different instances (the shells' two-phase flow)")
{
    SmokeHarness h ("twophase");
    gc::String reason;
    PackImporter::Analysis analysis;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (h.fixture.dir), analysis, reason).ok, reason);

    PackImporter fresh (h.fs, h.importer);   // a DIFFERENT object, same source port
    PackImporter::Commit commit;
    REQUIRE_MESSAGE (fresh.commit (analysis, { 0, 1 }, h.index, commit, reason).ok, reason);
    CHECK (commit.kitsImported == 2);
    CHECK (commit.wavsImported == 3);
    CHECK (h.index.size() == 3);

    // The archive variant: the port-read .xpa bytes travel in the Analysis too.
    const auto xpaFile = h.dir.getChildFile (gc::toolkitText ("Two Phase.xpa"));
    {
        std::vector<std::pair<juce::File, gc::String>> entries;
        const auto addEntry = [&entries, &h] (const char* name)
        {
            entries.emplace_back (h.fixture.dir.getChildFile (gc::toolkitText (name)), gc::String (name));
        };
        addEntry ("Expansion.xml");
        addEntry ("Cache.json");
        addEntry ("TagsCache.json");
        addEntry ("Alpha Kit.xpm");
        addEntry ("Beta Kit.xpm");
        for (const auto& name : h.fixture.wavNames)
            entries.emplace_back (h.fixture.dir.getChildFile (gc::toolkitText (name)), name);
        REQUIRE (writeZip (xpaFile, entries));
    }

    PackImporter::Analysis archiveAnalysis;
    gc::String archiveReason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (xpaFile), archiveAnalysis, archiveReason).ok, archiveReason);
    PackImporter freshArchive (h.fs, h.importer);
    PackImporter::Commit archiveCommit;
    REQUIRE_MESSAGE (freshArchive.commit (archiveAnalysis, { 0, 1 }, h.index, archiveCommit, archiveReason).ok,
                     archiveReason);
    CHECK (archiveCommit.kitsImported == 2);
    CHECK (archiveCommit.wavsImported + archiveCommit.wavsReused == 3);
    CHECK (h.index.size() == 3);   // idempotent: the same hashes

    h.dir.deleteRecursively();
}

//==============================================================================
// D7: a re-import preserves the user's tags (the index's idempotent re-import
// contract — the pack's TagsCache tags land only on entries NEW to the index).
//==============================================================================
TEST_CASE ("story 16a: a re-import preserves the user's tags")
{
    SmokeHarness h ("tags");
    gc::String reason;
    PackImporter::Analysis analysis;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (h.fixture.dir), analysis, reason).ok, reason);
    PackImporter::Commit first;
    REQUIRE_MESSAGE (h.pack.commit (analysis, { 0, 1 }, h.index, first, reason).ok, reason);
    REQUIRE (h.index.size() == 3);

    const auto entries = h.index.entries();
    REQUIRE_FALSE (entries.empty());
    const auto hash = entries.front().hashHex;
    REQUIRE (h.index.setTags (hash, gc::StringArray { "user-tag" }).ok);

    // The re-import on a fresh instance (the shells' flow): the pack's tags
    // must not overwrite the user's tag.
    PackImporter fresh (h.fs, h.importer);
    PackImporter::Commit second;
    REQUIRE_MESSAGE (fresh.commit (analysis, { 0, 1 }, h.index, second, reason).ok, reason);

    bool found = false;
    for (const auto& entry : h.index.entries())
        if (entry.hashHex == hash)
        {
            found = true;
            CHECK (entry.tags.contains ("user-tag"));
        }
    CHECK (found);

    h.dir.deleteRecursively();
}

//==============================================================================
// The .xpm's duplicate instrument number maps two instruments onto one
// (bank, pad) slot: refused at analysis, naming the number (EC).
//==============================================================================
TEST_CASE ("story 16a: a duplicate instrument number refuses at analysis")
{
    SmokeHarness h ("dup");
    const auto dup = h.dir.getChildFile (gc::toolkitText ("dup"));
    dup.createDirectory();
    auto fs = PlainFsAdapter();
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dup.getChildFile (gc::toolkitText ("Expansion.xml"))),
                                         gc::String ("<expansion><identifier>x</identifier><title>Dup</title></expansion>")));
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dup.getChildFile (gc::toolkitText ("Cache.json"))),
                                         gc::String ("{ \"value0\": { \"programs\": [ \"Dup Kit.xpm\" ], "
                                                       "\"samples\": [ \"Kick One.WAV\" ] } }")));
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dup.getChildFile (gc::toolkitText ("Dup Kit.xpm"))),
                                         gc::String ("<MPCVObject><Program type=\"Drum\"><ProgramName>Dup Kit</ProgramName>"
                                                       "<Instrument number=\"1\"><MuteGroup>0</MuteGroup><Layers>"
                                                       "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                       "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                       "<SampleName>Kick One</SampleName></Layer></Layers></Instrument>"
                                                       "<Instrument number=\"1\"><MuteGroup>0</MuteGroup><Layers>"
                                                       "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                       "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                       "<SampleName>Kick One</SampleName></Layer></Layers></Instrument>"
                                                       "</Program></MPCVObject>")));
    const auto kick = wavBytes (4800);
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (dup.getChildFile (gc::toolkitText ("Kick One.WAV"))), kick.data(), kick.size()));

    PackImporter::Analysis analysis;
    gc::String reason;
    CHECK_FALSE (h.pack.analyze (gc::toolkitFullPath (dup), analysis, reason).ok);
    CHECK (reason.contains ("duplicate instrument number"));

    h.dir.deleteRecursively();
}

//==============================================================================
// A .xpm SampleName that carries the file extension resolves by its bare name
// (counted — D4: stated, never silent), not a kit-mapping refusal.
//==============================================================================
TEST_CASE ("story 16a: a SampleName carrying the file extension resolves by its bare name (counted)")
{
    SmokeHarness h ("extension");
    const auto ext = h.dir.getChildFile (gc::toolkitText ("ext"));
    ext.createDirectory();
    auto fs = PlainFsAdapter();
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (ext.getChildFile (gc::toolkitText ("Expansion.xml"))),
                                         gc::String ("<expansion><identifier>x</identifier><title>Ext</title></expansion>")));
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (ext.getChildFile (gc::toolkitText ("Cache.json"))),
                                         gc::String ("{ \"value0\": { \"programs\": [ \"Ext Kit.xpm\" ], "
                                                       "\"samples\": [ \"Kick One.WAV\" ] } }")));
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (ext.getChildFile (gc::toolkitText ("Ext Kit.xpm"))),
                                         gc::String ("<MPCVObject><Program type=\"Drum\"><ProgramName>Ext Kit</ProgramName>"
                                                       "<Instrument number=\"1\"><MuteGroup>0</MuteGroup><Layers>"
                                                       "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                       "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                       "<SampleName>Kick One.WAV</SampleName></Layer></Layers></Instrument>"
                                                       "</Program></MPCVObject>")));
    const auto kick = wavBytes (4800);
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (ext.getChildFile (gc::toolkitText ("Kick One.WAV"))), kick.data(), kick.size()));

    PackImporter::Analysis analysis;
    gc::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (ext), analysis, reason).ok, reason);
    PackImporter::Commit commit;
    REQUIRE_MESSAGE (h.pack.commit (analysis, { 0 }, h.index, commit, reason).ok, reason);
    CHECK (h.index.size() == 1);
    bool normalised = false;
    for (const auto& kind : commit.unsupported)
        if (kind.kind.startsWith ("sample-name extension normalisation"))
            normalised = true;
    CHECK (normalised);

    h.dir.deleteRecursively();
}

//==============================================================================
// The composite command's refusal paths (the loader's mirrored rules): an
// out-of-range slot, a duplicate (bank, pad) slot and a before-program whose
// own bank/pad disagree with its slot — all refused, no doc change.
//==============================================================================
TEST_CASE ("story 16a: the composite command refuses malformed slots")
{
    ProjectDoc doc;
    UndoStack stack (doc);
    const gc::String hash = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";   // 64 hex
    project::PadProgram program;
    program.bank = 0;
    program.pad = 0;
    program.kind = kPadProgramKindDrum;
    program.outputTrackId = kNoTrackId;
    project::PadLayer layer;
    layer.hashHex = hash;
    program.layers.push_back (layer);
    const std::vector<project::AssetRef> assets { { hash } };
    const std::array<gc::String, kPadBanks> names {};

    ImportPadKitCommand::Slot slot;
    slot.bank = 0;
    slot.pad = 0;
    slot.afterPresent = true;
    slot.after = program;

    // Out-of-range slot.
    {
        auto bad = slot;
        bad.bank = kPadBanks;
        CHECK_FALSE (stack.push (std::make_unique<ImportPadKitCommand> (assets, std::vector<ImportPadKitCommand::Slot> { bad },
                                                                        names, names)).ok);
    }
    // Duplicate (bank, pad) slots.
    CHECK_FALSE (stack.push (std::make_unique<ImportPadKitCommand> (
                                 assets, std::vector<ImportPadKitCommand::Slot> { slot, slot }, names, names)).ok);
    // A before-program that names a different bank than its slot.
    {
        auto mismatched = slot;
        mismatched.beforePresent = true;
        mismatched.before = program;
        mismatched.before.bank = 1;
        CHECK_FALSE (stack.push (std::make_unique<ImportPadKitCommand> (
                                     assets, std::vector<ImportPadKitCommand::Slot> { mismatched }, names, names)).ok);
    }
    CHECK (doc == ProjectDoc {});   // no refusal landed anything
}

//==============================================================================
// MPC 2.x nested layout regression: real .xpm files wrap the pad instruments
// in <Instruments>, and the sample file's name carries a trailing space before
// the extension while the .xpm's SampleName is trimmed. The old parser only
// scanned direct children of <Program> (0 kits); the old map key kept the
// file's trailing space (refused the layer). Both are pinned here.
//==============================================================================
TEST_CASE ("story 16a regression: MPC 2.x nested Instruments layout and trailing-space sample-name mapping")
{
    SmokeHarness h ("nested-trailing");
    const auto nested = h.dir.getChildFile (gc::toolkitText ("nested"));
    nested.createDirectory();
    auto fs = PlainFsAdapter();

    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (nested.getChildFile (gc::toolkitText ("Expansion.xml"))),
                                         gc::String ("<expansion><identifier>x</identifier><title>Nested Pack</title></expansion>")));
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (nested.getChildFile (gc::toolkitText ("Cache.json"))),
                                         gc::String ("{ \"value0\": { \"programs\": [ \"Nested Kit.xpm\" ], "
                                                       "\"samples\": [ \"Kick .WAV\" ] } }")));
    // MPC 2.x shape: <Instruments><Instrument number="1"><Layers><Layer ...
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (nested.getChildFile (gc::toolkitText ("Nested Kit.xpm"))),
                                         gc::String ("<?xml version=\"1.0\"?>\n"
                                                       "<MPCVObject><Program type=\"Drum\">"
                                                       "<ProgramName>Nested Kit</ProgramName>"
                                                       "<Instruments>"
                                                       "<Instrument number=\"1\"><MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>"
                                                       "<Layers>"
                                                       "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                       "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                       "<SampleName>Kick</SampleName></Layer>"
                                                       "</Layers></Instrument>"
                                                       "</Instruments>"
                                                       "</Program></MPCVObject>")));
    // The file's bare name has a trailing space before the extension: "Kick .WAV".
    const auto kick = wavBytes (4800);
    gc::ignoreUnused (writeAtomically (fs, gc::toolkitFullPath (nested.getChildFile (gc::toolkitText ("Kick .WAV"))),
                                         kick.data(), kick.size()));

    PackImporter::Analysis analysis;
    gc::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (nested), analysis, reason).ok, reason);

    // The nested layout must produce the same kit as the flat fixture: 1 kit,
    // 1 pad, 1 layer mapping SampleName "Kick".
    REQUIRE (analysis.kits.size() == 1);
    CHECK (analysis.kits[0].programName == "Nested Kit");
    REQUIRE (analysis.kits[0].pads.size() == 1);
    REQUIRE (analysis.kits[0].pads[0].layers.size() == 1);
    CHECK (analysis.kits[0].pads[0].layers[0].sampleName == "Kick");
    REQUIRE (analysis.wavFiles.size() == 1);
    CHECK (analysis.wavFiles[0].endsWith ("Kick .WAV"));

    // The commit must map the trimmed SampleName onto the trailing-space file
    // (the old map key retained the space, so the lookup refused).
    PackImporter::Commit commit;
    REQUIRE_MESSAGE (h.pack.commit (analysis, { 0 }, h.index, commit, reason).ok, reason);
    CHECK (commit.kitsImported == 1);
    CHECK (commit.wavsImported == 1);
    REQUIRE (commit.programs.size() == 1);
    REQUIRE (commit.programs[0].layers.size() == 1);
    CHECK (commit.programs[0].layers[0].hashHex.isNotEmpty());
    CHECK (h.index.size() == 1);

    h.dir.deleteRecursively();
}

//==============================================================================
// Story 43: gc::ZipReader / gc::ZipWriter (miniz) - the story-40 zip fixture,
// the writer round trip, bounded and damaged reads, and a deflated .xpa commit.
//==============================================================================

std::string readEpic3Fixture (const char* set, const char* name)
{
    const std::string path = std::string (GC_EPIC3_FIXTURES_DIR) + "/" + set + "/" + name;
    std::ifstream in (path, std::ios::binary);
    REQUIRE (in.good());
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

std::size_t findLocalDataOffset (const std::vector<char>& archive, std::size_t searchFrom)
{
    const auto byteAt = [&archive] (std::size_t index) { return static_cast<unsigned char> (archive[index]); };
    const auto le16 = [&byteAt] (std::size_t index) { return static_cast<std::size_t> (byteAt (index)) | (static_cast<std::size_t> (byteAt (index + 1)) << 8); };
    for (std::size_t i = searchFrom; i + 30 <= archive.size(); ++i)
        if (byteAt (i) == 0x50 && byteAt (i + 1) == 0x4b && byteAt (i + 2) == 0x03 && byteAt (i + 3) == 0x04)
            return i + 30 + le16 (i + 26) + le16 (i + 28);
    return 0;
}

TEST_CASE ("story 43: the story-40 zip fixture reads back with the recorded metadata and content")
{
    const std::string archiveBytes = readEpic3Fixture ("zip", "archive.zip");
    gc::ZipReader reader (archiveBytes.data(), archiveBytes.size());
    REQUIRE (reader.getNumEntries() == 2);

    std::string stored;
    for (int i = 0; i < 120; ++i)
        stored += "row " + std::to_string (i) + ": the quick brown fox jumps over the lazy dog\n";
    std::string deflated;
    for (int i = 0; i < 240; ++i)
        deflated += "row " + std::to_string (i) + ": " + std::string (static_cast<std::size_t> (i % 17 + 1), 'a')
                    + " and a repeated tail that deflate will compress well\n";

    CHECK (stored.size() == 6250);
    CHECK (deflated.size() == 16915);

    const auto* storedEntry = reader.getEntry (0);
    REQUIRE (storedEntry != nullptr);
    CHECK (storedEntry->filename == "stored/note.txt");
    CHECK (storedEntry->uncompressedSize == 6250);
    CHECK (storedEntry->compressionMethod == 0);
    CHECK_FALSE (storedEntry->isSymbolicLink);
    CHECK_FALSE (storedEntry->isDirectory);
    CHECK (storedEntry->externalFileAttributes == 0);
    CHECK (storedEntry->fileTimeMs == 315532800000LL);

    const auto* deflatedEntry = reader.getEntry (1);
    REQUIRE (deflatedEntry != nullptr);
    CHECK (deflatedEntry->filename == "deflated/note.txt");
    CHECK (deflatedEntry->uncompressedSize == 16915);
    CHECK (deflatedEntry->compressionMethod == 8);
    CHECK_FALSE (deflatedEntry->isSymbolicLink);
    CHECK_FALSE (deflatedEntry->isDirectory);
    CHECK (deflatedEntry->externalFileAttributes == 0);
    CHECK (deflatedEntry->fileTimeMs == 315532800000LL);

    CHECK (reader.getEntry (gc::String ("deflated/note.txt")) == deflatedEntry);
    CHECK (reader.getEntry (gc::String ("missing")) == nullptr);
    CHECK (reader.getEntry (2) == nullptr);
    CHECK (reader.getEntry (-1) == nullptr);

    std::vector<char> content;
    REQUIRE (reader.readEntry (0, content, 1u << 20) == gc::ZipReader::ReadStatus::ok);
    CHECK (std::string (content.begin(), content.end()) == stored);
    REQUIRE (reader.readEntry (1, content, 1u << 20) == gc::ZipReader::ReadStatus::ok);
    CHECK (std::string (content.begin(), content.end()) == deflated);

    CHECK (reader.readEntry (0, content, 6249) == gc::ZipReader::ReadStatus::tooLarge);
    CHECK (content.empty());
    CHECK (reader.readEntry (1, content, 16914) == gc::ZipReader::ReadStatus::tooLarge);
    CHECK (content.empty());
    CHECK (reader.readEntry (9, content, 1u << 20) == gc::ZipReader::ReadStatus::notFound);
}

TEST_CASE ("story 43: ZipWriter and ZipReader round trip stored and deflated entries; damaged archives refuse")
{
    const std::string storedPayload = "stored payload 0123456789 repeated repeated repeated";
    std::string deflatedPayload;
    for (int i = 0; i < 200; ++i)
        deflatedPayload += "line " + std::to_string (i) + " aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\n";

    gc::ZipWriter writer;
    REQUIRE (writer.addEntry ("stored.txt", storedPayload.data(), storedPayload.size(), 0));
    REQUIRE (writer.addEntry ("deflated.txt", deflatedPayload.data(), deflatedPayload.size(), 6));
    REQUIRE (writer.addEntry ("folder/", nullptr, 0, 0));
    std::vector<char> archive;
    REQUIRE (writer.finish (archive));
    REQUIRE (archive.size() > 100);

    gc::ZipReader reader (archive.data(), archive.size());
    REQUIRE (reader.getNumEntries() == 3);
    CHECK (reader.getEntry (0)->filename == "stored.txt");
    CHECK (reader.getEntry (1)->filename == "deflated.txt");
    CHECK (reader.getEntry (2)->filename == "folder/");
    CHECK (reader.getEntry (2)->isDirectory);
    CHECK (reader.getEntry (gc::String ("deflated.txt")) == reader.getEntry (1));
    CHECK (reader.getEntry (0)->compressionMethod == 0);
    CHECK (reader.getEntry (1)->compressionMethod == 8);
    CHECK (reader.getEntry (0)->fileTimeMs == 315532800000LL);
    CHECK (reader.getEntry (1)->fileTimeMs == 315532800000LL);

    std::vector<char> content;
    REQUIRE (reader.readEntry (0, content, 1024) == gc::ZipReader::ReadStatus::ok);
    CHECK (std::string (content.begin(), content.end()) == storedPayload);

    CHECK (reader.readEntry (1, content, deflatedPayload.size() - 1) == gc::ZipReader::ReadStatus::tooLarge);
    CHECK (content.empty());
    REQUIRE (reader.readEntry (1, content, deflatedPayload.size()) == gc::ZipReader::ReadStatus::ok);
    CHECK (std::string (content.begin(), content.end()) == deflatedPayload);

    // A damaged stored entry (a flipped payload byte) fails its CRC: never ok.
    {
        std::vector<char> damaged = archive;
        const std::size_t dataOffset = findLocalDataOffset (damaged, 0);
        REQUIRE (dataOffset + 3 < damaged.size());
        damaged[dataOffset + 3] ^= 0x5a;
        gc::ZipReader damagedReader (damaged.data(), damaged.size());
        REQUIRE (damagedReader.getNumEntries() == 3);
        CHECK (damagedReader.readEntry (0, content, 1024) != gc::ZipReader::ReadStatus::ok);
        CHECK (content.empty());
    }

    // A damaged deflated stream is corrupt too.
    {
        std::vector<char> damaged = archive;
        const std::size_t storedDataOffset = findLocalDataOffset (damaged, 0);
        const std::size_t deflatedHeaderSearch = storedDataOffset + storedPayload.size();
        const std::size_t deflatedDataOffset = findLocalDataOffset (damaged, deflatedHeaderSearch);
        REQUIRE (deflatedDataOffset > 0);
        REQUIRE (deflatedDataOffset + 2 < damaged.size());
        damaged[deflatedDataOffset + 2] ^= 0xff;
        gc::ZipReader damagedReader (damaged.data(), damaged.size());
        REQUIRE (damagedReader.getNumEntries() == 3);
        CHECK (damagedReader.readEntry (1, content, 1u << 20) != gc::ZipReader::ReadStatus::ok);
        CHECK (content.empty());
    }

    // Not a zip, a truncated archive and an empty buffer hold zero entries.
    const std::string garbage = "not a zip archive at all, just some bytes";
    gc::ZipReader garbageReader (garbage.data(), garbage.size());
    CHECK (garbageReader.getNumEntries() == 0);
    CHECK (garbageReader.getEntry (0) == nullptr);
    CHECK (garbageReader.readEntry (0, content, 1024) == gc::ZipReader::ReadStatus::notFound);

    std::vector<char> truncated (archive.begin(), archive.begin() + static_cast<std::ptrdiff_t> (archive.size() / 2));
    gc::ZipReader truncatedReader (truncated.data(), truncated.size());
    CHECK (truncatedReader.getNumEntries() == 0);

    gc::ZipReader emptyReader (nullptr, 0);
    CHECK (emptyReader.getNumEntries() == 0);
}

TEST_CASE ("story 43: a .xpa built with deflated entries analyses and commits identically")
{
    SmokeHarness h ("xpa-deflated");
    const auto xpaFile = h.dir.getChildFile (gc::toolkitText ("Deflated Pack.xpa"));
    {
        std::vector<std::pair<juce::File, gc::String>> entries;
        const auto addEntry = [&entries, &h] (const char* name)
        {
            entries.emplace_back (h.fixture.dir.getChildFile (gc::toolkitText (name)), gc::String (name));
        };
        addEntry ("Expansion.xml");
        addEntry ("Cache.json");
        addEntry ("TagsCache.json");
        addEntry ("Alpha Kit.xpm");
        addEntry ("Beta Kit.xpm");
        addEntry ("Alpha Kit.mpcpattern");
        for (const auto& name : h.fixture.wavNames)
            entries.emplace_back (h.fixture.dir.getChildFile (gc::toolkitText (name)), name);
        REQUIRE (writeZip (xpaFile, entries, 6));
    }

    PackImporter::Analysis analysis;
    gc::String reason;
    REQUIRE_MESSAGE (h.pack.analyze (gc::toolkitFullPath (xpaFile), analysis, reason).ok, reason);
    CHECK (analysis.fromArchive);
    CHECK (analysis.packTitle == "Test Pack");
    CHECK (analysis.kits.size() == 2);
    CHECK (analysis.wavFiles.size() == 3);
    CHECK (analysis.recognizedPatterns.size() == 1);

    PackImporter::Commit commit;
    REQUIRE_MESSAGE (h.pack.commit (analysis, { 0, 1 }, h.index, commit, reason).ok, reason);
    CHECK (commit.kitsImported == 2);
    CHECK (commit.wavsImported == 3);
    CHECK (h.index.size() == 3);
    REQUIRE (commit.programs.size() == 4);
    CHECK (commit.programs[0].layers.size() == 2);

    h.dir.deleteRecursively();
}

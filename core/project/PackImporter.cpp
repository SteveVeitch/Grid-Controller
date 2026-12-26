#include "project/PackImporter.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "Constants.h"
#include "io/PortStatus.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Path.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::core::project
{
namespace
{
// The shared clamp counter: one UnsupportedKind per kind, appended-or-incremented.
void countKind (std::vector<PackImporter::UnsupportedKind>& list, const gc::String& kind, int count)
{
    for (auto& entry : list)
        if (entry.kind == kind)
        {
            entry.count += count;
            return;
        }
    list.push_back ({ kind, count });
}

int clampCounted (int value, int low, int high, std::vector<PackImporter::UnsupportedKind>& list,
                  const gc::String& kind)
{
    if (value < low || value > high)
        countKind (list, kind, 1);
    return gc::clamp (low, high, value);
}

gc::String childText (const juce::XmlElement& scope, const char* name, const gc::String& fallback)
{
    const auto* element = scope.getChildByName (name);
    return element != nullptr ? fromToolkitText (element->getAllSubText().trim()) : fallback;
}

double doubleField (const juce::XmlElement& scope, const char* name, double fallback)
{
    const auto* element = scope.getChildByName (name);
    return element != nullptr ? element->getAllSubText().getDoubleValue() : fallback;
}

int intField (const juce::XmlElement& scope, const char* name, int fallback)
{
    const auto* element = scope.getChildByName (name);
    return element != nullptr ? element->getAllSubText().getIntValue() : fallback;
}

bool isAudioExtension (const gc::String& nameLower)
{
    return nameLower.endsWith (".wav") || nameLower.endsWith (".aif") || nameLower.endsWith (".aiff")
        || nameLower.endsWith (".mp3");
}

bool isPatternExtension (const gc::String& nameLower)
{
    return nameLower.endsWith (".mpcpattern") || nameLower.endsWith (".sxq");
}

bool isProgramExtension (const gc::String& nameLower)
{
    return nameLower.endsWith (".xpm");
}

// A pack entry inside [Previews] is never enumerated, never imported (D2 —
// previews are not content). The match is case-insensitive: a provider may
// hand back "[previews]" and the skip must still hold.
bool isPreviewsSegment (const gc::String& segment)
{
    return segment.equalsIgnoreCase ("[Previews]");
}

bool insidePreviews (const gc::String& name)
{
    const auto normalised = name.replaceCharacter ('\\', '/');
    const auto segments = gc::StringArray::fromTokens (normalised, "/", "");
    for (const auto& segment : segments)
        if (isPreviewsSegment (segment))
            return true;
    return false;
}

// The folder enumeration's own skip: a root entry named "[Previews]" (any
// case) is never walked.
bool startsWithPreviews (const gc::String& name)
{
    return isPreviewsSegment (name.upToFirstOccurrenceOf ("/", false, false)
                                  .upToFirstOccurrenceOf ("\\", false, false));
}

gc::String sansExtension (const gc::String& name)
{
    const int dot = name.lastIndexOfChar ('.');
    return dot > 0 ? name.substring (0, dot) : name;
}

gc::String bareNameOf (const gc::String& pathOrEntry)
{
    const int slash = std::max (pathOrEntry.lastIndexOfChar ('/'), pathOrEntry.lastIndexOfChar ('\\'));
    return slash >= 0 ? pathOrEntry.substring (slash + 1) : pathOrEntry;
}

// The flat tag set of one TagsCache item: the value0..5 tag slots concatenated
// (empty slots contribute nothing — the Implementation Notes' rule).
gc::StringArray tagsOfItem (const juce::DynamicObject* tagsObject)
{
    gc::StringArray tags;
    if (tagsObject == nullptr)
        return tags;
    for (const auto& property : tagsObject->getProperties())
    {
        const auto* slotTags = property.value.getArray();
        if (slotTags == nullptr)
            continue;
        for (const auto& tagVar : *slotTags)
        {
            const auto tag = fromToolkitText (tagVar.toString().trim());
            if (tag.isNotEmpty() && ! tags.contains (tag, true))
                tags.add (tag);
        }
    }
    return tags;
}

gc::String joinedEntryPath (const gc::String& root, const gc::String& name)
{
    return gc::Path (root).getChildFile (name).getFullPathName();
}
} // namespace

PackImporter::PackImporter (io::IFileAccessPort& sourceFs, Importer& importer)
    : sourceFs_ (sourceFs), importer_ (importer) {}

std::vector<int> PackImporter::freeBanksLowestFirst (const ProjectDoc& doc)
{
    std::vector<int> freeBanks;
    for (int bank = 0; bank < gc::core::kPadBanks; ++bank)
    {
        bool assigned = false;
        for (const auto& program : doc.pads)
            if (program.bank == bank)
            {
                assigned = true;
                break;
            }
        if (! assigned)
            freeBanks.push_back (bank);
    }
    return freeBanks;   // ascending — lowest first, in pack order (D5)
}

gc::String PackImporter::truncateBankName (const gc::String& name)
{
    if ((int) name.getNumBytesAsUTF8() <= gc::core::kMaxBankNameChars)
        return name;
    // Byte-truncate (the codec's byte rule): drop whole characters until the
    // UTF-8 byte count fits the bound — a continuation byte is never left
    // dangling.
    gc::String truncated = name;
    while (! truncated.isEmpty() && (int) truncated.getNumBytesAsUTF8() > gc::core::kMaxBankNameChars)
        truncated = truncated.substring (0, truncated.length() - 1);
    return truncated;
}

bool PackImporter::bankNameNeedsTruncation (const gc::String& name)
{
    return (int) name.getNumBytesAsUTF8() > gc::core::kMaxBankNameChars;
}

io::PortStatus PackImporter::readFileThroughPort (const gc::String& logicalPath,
                                                  std::vector<char>& outBytes, gc::String& outReason)
{
    io::FileHandle handle = io::kInvalidFileHandle;
    if (auto s = sourceFs_.open (logicalPath, io::FileAccessMode::read, handle); ! s.ok)
    {
        outReason = "could not open '" + logicalPath + "' read-only: " + s.reason;
        return io::PortStatus::failure (outReason);
    }

    std::vector<char> bytes;
    char chunk[8192];
    for (;;)
    {
        std::size_t got = 0;
        if (auto s = sourceFs_.read (handle, chunk, sizeof (chunk), got); ! s.ok)
        {
            gc::ignoreUnused (sourceFs_.close (handle));
            outReason = "read of '" + logicalPath + "' failed: " + s.reason;
            return io::PortStatus::failure (outReason);
        }
        if (got == 0)
            break;
        bytes.insert (bytes.end(), chunk, chunk + got);
        // The kMaxImportBytes treatment on the manifest/zip reads (D10): the
        // refusal names the bound and the path.
        if (bytes.size() > gc::core::kMaxImportBytes)
        {
            gc::ignoreUnused (sourceFs_.close (handle));
            outReason = "'" + logicalPath + "' is " + gc::String ((std::int64_t) bytes.size())
                            + " bytes, above the " + gc::String ((std::int64_t) gc::core::kMaxImportBytes)
                            + "-byte read budget";
            return io::PortStatus::failure (outReason);
        }
    }
    gc::ignoreUnused (sourceFs_.close (handle));

    outBytes = std::move (bytes);
    return io::PortStatus::success();
}

io::PortStatus PackImporter::readArchiveBytes (const gc::String& logicalPath,
                                               std::vector<char>& outBytes, gc::String& outReason)
{
    if (! logicalPath.toLowerCase().endsWith (".xpa"))
    {
        outReason = "an .xpa pick is expected for the archive path (got '" + logicalPath + "')";
        return io::PortStatus::failure (outReason);
    }
    return readFileThroughPort (logicalPath, outBytes, outReason);
}

//==============================================================================
// THE one .xpm parse (both layouts share it — one format, one code path).
//==============================================================================
io::PortStatus PackImporter::parseProgramBytes (const gc::String& programName,
                                                const std::vector<char>& bytes,
                                                Kit& outKit, gc::String& outReason)
{
    outKit = Kit {};

    const gc::String programText = gc::String::fromUTF8 (bytes.data(), (int) bytes.size());
    const auto xml = juce::XmlDocument::parse (toolkitText (programText));
    const juce::XmlElement* programElement = nullptr;
    if (xml != nullptr)
    {
        if (xml->getTagName() == "Program")
            programElement = xml.get();
        else
            programElement = xml->getChildByName ("Program");
    }
    if (programElement == nullptr)
    {
        outReason = "pack analysis: '" + programName + "' is not a readable .xpm program"
                        + gc::String (" (") + gc::String ((int) bytes.size()) + gc::String (" bytes: ")
                                            + programText.substring (0, gc::minOf (120, programText.length())) + gc::String (")");
        return io::PortStatus::failure (outReason);
    }
    outKit.programName = childText (*programElement, "ProgramName", programName);
    if (outKit.programName.isEmpty())
        outKit.programName = programName;

    std::vector<PackImporter::UnsupportedKind> unsupported;

    // The program-level inserts (declared unsupported, counted once per
    // program when present; the program-level sends are the same statement).
    if (programElement->getChildByName ("Insert1") != nullptr
        || programElement->getChildByName ("InsertEnable1") != nullptr)
        countKind (unsupported, "program inserts (not mapped; re-add in the Mix pane)", 1);

    std::set<int> seenInstruments;

    // MPC 2.x nests the pad instruments under <Instruments>; older fixtures
    // (and some exporters) put them directly under <Program>. Accept both -
    // the same per-instrument parse, one code path.
    const juce::XmlElement* instrumentsElement = programElement->getChildByName ("Instruments");
    if (instrumentsElement == nullptr)
        instrumentsElement = programElement;

    for (const auto* instrumentElement : instrumentsElement->getChildIterator())
    {
        if (instrumentElement == nullptr || instrumentElement->getTagName() != "Instrument")
            continue;
        const int instrumentNumber = instrumentElement->getIntAttribute ("number");
        if (instrumentNumber < 1 || instrumentNumber > gc::core::kMaxPackInstrumentsPerKit)
        {
            outReason = "pack analysis: '" + programName + "' carries instrument number "
                            + gc::String (instrumentNumber) + ", outside 1.."
                            + gc::String (gc::core::kMaxPackInstrumentsPerKit)
                            + " (the MPC pad count)";
            return io::PortStatus::failure (outReason);
        }
        // A duplicate instrument number would map two instruments onto one
        // (bank, pad) slot — refuse at analysis, naming the number (the
        // command's duplicate-slot refusal would otherwise fire only after
        // every WAV had already been imported).
        if (! seenInstruments.insert (instrumentNumber).second)
        {
            outReason = "pack analysis: '" + programName + "' carries duplicate instrument number "
                            + gc::String (instrumentNumber) + " (each instrument maps one pad slot)";
            return io::PortStatus::failure (outReason);
        }
        const int padIndex = instrumentNumber - 1;

        // The declared-unsupported per-instrument fields (D4: counted and
        // stated, never silently dropped).
        int simultaneousTargets = 0;
        for (int t = 1; t <= 4; ++t)
            if (intField (*instrumentElement, (gc::String ("SimultTarget") + gc::String (t)).toRawUTF8(), 0) != 0)
                ++simultaneousTargets;
        if (simultaneousTargets > 0)
            countKind (unsupported, "Simultaneous-choke targets (not mapped)", simultaneousTargets);
        if (intField (*instrumentElement, "Polyphony", 1) > 1)
            countKind (unsupported, "per-instrument polyphony (the app's voices decide)", 1);
        int sends = 0;
        for (int s2 = 1; s2 <= 4; ++s2)
            if (std::fabs (doubleField (*instrumentElement, (gc::String ("Send") + gc::String (s2)).toRawUTF8(), 0.0)) > 1.0e-9)
                ++sends;
        if (sends > 0)
            countKind (unsupported, "per-instrument sends (the app routes pads to tracks)", sends);

        // The instrument's choke group (D4: MuteGroup→choke, 1..8 clamped and
        // the clamps counted).
        const int muteGroup = intField (*instrumentElement, "MuteGroup", 0);
        int chokeGroup = 0;
        if (muteGroup > 0)
            chokeGroup = clampCounted (muteGroup, 1, gc::core::kChokeGroups, unsupported,
                                       "MuteGroup clamp (the app holds 1..8 choke groups)");

        // The instrument's LAYERS (≤ kMaxLayersPerPad land; the overflow is
        // the declared per-pad layer budget's stated count).
        std::vector<PackImporter::KitLayer> layers;
        const auto* layersElement = instrumentElement->getChildByName ("Layers");
        if (layersElement != nullptr)
        {
            int layerOverflow = 0;
            for (const auto* layerElement : layersElement->getChildIterator())
            {
                if (layerElement == nullptr || layerElement->getTagName() != "Layer")
                    continue;
                if (childText (*layerElement, "Active", "False").equalsIgnoreCase ("false"))
                    continue;
                const gc::String sampleName = childText (*layerElement, "SampleName", gc::String());
                if (sampleName.isEmpty())
                    continue;
                if ((int) layers.size() >= gc::core::kMaxLayersPerPad)
                {
                    ++layerOverflow;
                    continue;
                }
                PackImporter::KitLayer layer;
                layer.sampleName = sampleName;
                const double volume = doubleField (*layerElement, "Volume", 1.0);
                layer.level = clampCounted ((int) std::lround (volume * 1000.0), gc::core::kMinLevel,
                                            gc::core::kMaxLevel, unsupported, "layer volume clamp (0..1000)");
                const double pan01 = doubleField (*layerElement, "Pan", 0.5);
                layer.pan = clampCounted ((int) std::lround ((pan01 - 0.5) * 200.0), gc::core::kMinPan,
                                          gc::core::kMaxPan, unsupported, "layer pan clamp (-100..100)");
                layer.tune = clampCounted (intField (*layerElement, "TuneCoarse", 0), gc::core::kMinTune,
                                           gc::core::kMaxTune, unsupported,
                                           "layer tune clamp (+/-24 semitones)");
                if (intField (*layerElement, "TuneFine", 0) != 0)
                    countKind (unsupported, "TuneFine cents (the app tunes in whole semitones)", 1);
                const int velStart = intField (*layerElement, "VelStart", gc::core::kDefaultBandLow - 1);
                const int velEnd = intField (*layerElement, "VelEnd", gc::core::kDefaultBandHigh);
                layer.bandLow = clampCounted (gc::minOf (velStart, velEnd), gc::core::kMinBandVelocity,
                                              gc::core::kMaxBandVelocity, unsupported,
                                              "velocity band clamp (1..127)");
                layer.bandHigh = clampCounted (gc::maxOf (velStart, velEnd), gc::core::kMinBandVelocity,
                                               gc::core::kMaxBandVelocity, unsupported,
                                               "velocity band clamp (1..127)");
                layer.chokeGroup = chokeGroup;
                // The declared per-layer start/loop points.
                int pointFields = 0;
                for (const auto* field : { "SampleStart", "SampleEnd", "LoopStart", "LoopEnd", "LoopCrossfadeLength" })
                    if (intField (*layerElement, field, 0) != 0)
                        ++pointFields;
                if (pointFields > 0)
                    countKind (unsupported, "per-layer start/loop points (the app plays one-shots)", pointFields);
                layers.push_back (std::move (layer));
            }
            if (layerOverflow > 0)
                countKind (unsupported, "layer overflow (the app stacks 4 layers per pad)", layerOverflow);
        }

        if (layers.empty())
            continue;   // an unpopulated instrument slot maps to nothing

        PackImporter::KitPad pad;
        pad.bankOffset = padIndex / gc::core::kPadsPerBank;
        pad.pad = padIndex % gc::core::kPadsPerBank;
        pad.layers = std::move (layers);
        outKit.pads.push_back (std::move (pad));
    }

    if (outKit.pads.empty())
    {
        outReason = "pack analysis: '" + programName + "' carries no populated instrument "
                        "(a kit with no mapped pads is not imported)";
        return io::PortStatus::failure (outReason);
    }

    // The banks cover the HIGHEST populated instrument (a spill kit whose
    // only populated pad sits on slot 17 still needs the consecutive bank):
    // highest = max (bankOffset, pad)+1, banks = ceil (highest / kPadsPerBank).
    int highestInstrument = 0;
    for (const auto& pad : outKit.pads)
    {
        const int index = pad.bankOffset * gc::core::kPadsPerBank + pad.pad;
        highestInstrument = gc::maxOf (highestInstrument, index + 1);
    }
    outKit.banksNeeded = (highestInstrument + gc::core::kPadsPerBank - 1) / gc::core::kPadsPerBank;
    outKit.unsupported = std::move (unsupported);
    return io::PortStatus::success();
}
void PackImporter::parseTagsCacheBytes (const std::vector<char>& bytes,
                                        std::map<gc::String, gc::StringArray>& outTags)
{
    const auto parsed = juce::JSON::parse (toolkitText (gc::String::fromUTF8 (bytes.data(), (int) bytes.size())));
    const auto* root = parsed.getDynamicObject();
    if (root == nullptr)
        return;
    for (const auto& property : root->getProperties())
    {
        const auto* block = property.value.getDynamicObject();
        if (block == nullptr)
            continue;
        const auto* items = block->getProperty ("items").getArray();
        if (items == nullptr)
            continue;
        for (const auto& itemVar : *items)
        {
            const auto* item = itemVar.getDynamicObject();
            if (item == nullptr)
                continue;
            const gc::String fileName = fromToolkitText (item->getProperty ("fileName").toString());
            if (fileName.isEmpty())
                continue;
            const auto tags = tagsOfItem (item->getProperty ("tags").getDynamicObject());
            if (! tags.isEmpty())
                outTags[sansExtension (bareNameOf (fileName)).toUpperCase()] = tags;
        }
        break;   // the first cache block owns the items
    }
}

//==============================================================================
// The analysis: enumeration + manifest parse (Expansion.xml, Cache.json,
// TagsCache.json, .xpm — and the zip inventory for the archive), through the
// file port (AD-11).
//==============================================================================

io::PortStatus PackImporter::analyze (const gc::String& rootLogicalPath, Analysis& out,
                                      gc::String& outReason)
{
    out = Analysis {};

    io::EntryType rootType = io::EntryType::none;
    if (auto s = sourceFs_.entryType (rootLogicalPath, rootType); ! s.ok)
    {
        outReason = "pack analysis of '" + rootLogicalPath + "': " + s.reason;
        return io::PortStatus::failure (outReason);
    }

    if (rootType == io::EntryType::directory)
        return analyzeFolder (rootLogicalPath, out, outReason);
    if (rootType == io::EntryType::file && rootLogicalPath.toLowerCase().endsWith (".xpa"))
        return analyzeArchive (rootLogicalPath, out, outReason);

    outReason = "pack analysis of '" + rootLogicalPath
                    + "': the pick is neither a pack folder nor an .xpa archive";
    return io::PortStatus::failure (outReason);
}
io::PortStatus PackImporter::analyzeFolder (const gc::String& rootLogicalPath, Analysis& out,
                                            gc::String& outReason)
{
    // The F9 layout nests the pack one level deep ("…V2.44/F9 Trinity Kits
    // Standalone/F9 Trinity Kits"): a root without Expansion.xml whose
    // subdirectory carries exactly one nested pack root is descended into
    // (stated, never guessed when ambiguous).
    gc::String packRoot = rootLogicalPath;
    {
        std::vector<char> expansionProbe;
        gc::String probeReason;
        const auto probeStatus = readFileThroughPort (joinedEntryPath (packRoot, "Expansion.xml"),
                                                      expansionProbe, probeReason);
        if (! probeStatus.ok)
        {
            std::vector<gc::String> entries;
            if (auto s = sourceFs_.enumerate (rootLogicalPath, entries); ! s.ok)
            {
                outReason = "pack analysis of '" + rootLogicalPath + "': " + s.reason;
                return io::PortStatus::failure (outReason);
            }
            gc::String nested;
            for (const auto& entry : entries)
            {
                if (startsWithPreviews (entry))
                    continue;   // [Previews] is never enumerated (D2)
                io::EntryType type = io::EntryType::none;
                if (auto s = sourceFs_.entryType (joinedEntryPath (rootLogicalPath, entry), type); ! s.ok
                    || type != io::EntryType::directory)
                    continue;
                std::vector<char> nestedProbe;
                if (readFileThroughPort (joinedEntryPath (joinedEntryPath (rootLogicalPath, entry), "Expansion.xml"),
                                         nestedProbe, probeReason).ok)
                {
                    if (nested.isNotEmpty())
                    {
                        outReason = "pack analysis of '" + rootLogicalPath
                                        + "': no Expansion.xml at the picked folder, and more than one "
                                          "subdirectory carries one — pick the pack folder itself";
                        return io::PortStatus::failure (outReason);
                    }
                    nested = entry;
                }
            }
            if (nested.isEmpty())
            {
                outReason = "pack analysis of '" + rootLogicalPath
                                + "': no Expansion.xml at the picked folder or one level below it "
                                  "(a kit pack needs its expansion manifest)";
                return io::PortStatus::failure (outReason);
            }
            packRoot = joinedEntryPath (rootLogicalPath, nested);
        }
    }
    out.packRoot = packRoot;

    // ---- the inventory (bounded; [Previews] skipped) ----
    std::vector<gc::String> rootEntries;
    if (auto s = sourceFs_.enumerate (packRoot, rootEntries); ! s.ok)
    {
        outReason = "pack analysis of '" + packRoot + "': " + s.reason;
        return io::PortStatus::failure (outReason);
    }
    if ((int) rootEntries.size() > gc::core::kMaxPackFilesPerImport)
    {
        outReason = "pack analysis of '" + packRoot + "': the folder holds " + gc::String ((int) rootEntries.size())
                        + " entries, above the " + gc::String (gc::core::kMaxPackFilesPerImport)
                        + "-file import budget";
        return io::PortStatus::failure (outReason);
    }

    gc::StringArray programs, samples, patterns;
    for (const auto& entry : rootEntries)
    {
        if (startsWithPreviews (entry))
            continue;   // [Previews] is skipped by enumeration (D2)
        io::EntryType type = io::EntryType::none;
        if (auto s = sourceFs_.entryType (joinedEntryPath (packRoot, entry), type); ! s.ok)
        {
            outReason = "pack analysis of '" + joinedEntryPath (packRoot, entry) + "': " + s.reason;
            return io::PortStatus::failure (outReason);
        }
        if (type != io::EntryType::file)
        {
            out.folderHadSubdirectories = true;   // the flat-layout hint (a subfolder exists)
            continue;
        }
        const gc::String lower = entry.toLowerCase();
        if (isProgramExtension (lower))
            programs.add (entry);
        else if (isAudioExtension (lower))
            samples.add (entry);
        else if (isPatternExtension (lower))
            patterns.add (entry);   // recognized, never parsed (F4)
    }

    if (programs.isEmpty())
    {
        outReason = "pack analysis of '" + packRoot + "': no .xpm drum program was found "
                        "(a kit pack needs at least one named program)";
        return io::PortStatus::failure (outReason);
    }
    if (programs.size() > gc::core::kMaxKitsPerPackImport)
    {
        outReason = "pack analysis of '" + packRoot + "': the pack carries " + gc::String (programs.size())
                        + " .xpm programs, above the " + gc::String (gc::core::kMaxKitsPerPackImport)
                        + "-kit import budget";
        return io::PortStatus::failure (outReason);
    }

    // ---- Expansion.xml: the pack's title + identifier ----
    {
        std::vector<char> bytes;
        gc::String reason;
        if (auto s = readFileThroughPort (joinedEntryPath (packRoot, "Expansion.xml"), bytes, reason); ! s.ok)
        {
            outReason = "pack analysis of '" + packRoot + "': the expansion manifest is missing: " + reason;
            return io::PortStatus::failure (outReason);
        }
        const auto xml = juce::XmlDocument::parse (toolkitText (gc::String::fromUTF8 (bytes.data(), (int) bytes.size())));
        if (xml == nullptr || xml->getTagName() != "expansion")
        {
            outReason = "pack analysis of '" + packRoot + "': Expansion.xml is not a readable expansion manifest";
            return io::PortStatus::failure (outReason);
        }
        out.packTitle = childText (*xml, "title", gc::String());
        out.packIdentifier = childText (*xml, "identifier", gc::String());
    }

    // ---- Cache.json: the pack's own program/sample inventory (the
    // authoritative order when present; the enumeration above is the
    // fallback) ----
    {
        std::vector<char> bytes;
        gc::String reason;
        if (readFileThroughPort (joinedEntryPath (packRoot, "Cache.json"), bytes, reason).ok)
        {
            const auto parsed = juce::JSON::parse (toolkitText (gc::String::fromUTF8 (bytes.data(), (int) bytes.size())));
            const auto* root = parsed.getDynamicObject();
            if (root != nullptr)
                for (const auto& property : root->getProperties())
                {
                    const auto* block = property.value.getDynamicObject();
                    if (block == nullptr)
                        continue;
                    if (const auto* programList = block->getProperty ("programs").getArray())
                        if (programList->size() > 0)
                        {
                            programs.clear();
                            for (const auto& programVar : *programList)
                                if (isProgramExtension (fromToolkitText (programVar.toString().toLowerCase())))
                                    programs.add (fromToolkitText (programVar.toString()));
                        }
                    if (const auto* sampleList = block->getProperty ("samples").getArray())
                        if (sampleList->size() > 0)
                        {
                            samples.clear();
                            for (const auto& sampleVar : *sampleList)
                                if (isAudioExtension (fromToolkitText (sampleVar.toString().toLowerCase())))
                                    samples.add (fromToolkitText (sampleVar.toString()));
                        }
                    break;   // the first cache block owns the inventory
                }
        }
    }

    // ---- TagsCache.json: the sample tags (D7; a missing cache contributes
    // nothing) ----
    {
        std::vector<char> bytes;
        gc::String reason;
        if (readFileThroughPort (joinedEntryPath (packRoot, "TagsCache.json"), bytes, reason).ok)
            parseTagsCacheBytes (bytes, out.sampleTags);
    }

    out.wavFiles = samples;
    out.recognizedPatterns = patterns;

    // ---- the .xpm programs (bounded by the kit cap) ----
    for (const auto& programName : programs)
    {
        if (out.kits.size() >= (std::size_t) gc::core::kMaxKitsPerPackImport)
            break;   // the enumeration cap held above; belt and braces
        std::vector<char> bytes;
        gc::String reason;
        if (auto s = readFileThroughPort (joinedEntryPath (packRoot, programName), bytes, reason); ! s.ok)
        {
            outReason = "pack analysis: the program '" + programName + "' could not be read: " + reason;
            return io::PortStatus::failure (outReason);
        }
        PackImporter::Kit kit;
        if (! parseProgramBytes (programName, bytes, kit, outReason).ok)
            return io::PortStatus::failure (outReason);
        out.kits.push_back (std::move (kit));
    }

    return io::PortStatus::success();
}

io::PortStatus PackImporter::analyzeArchive (const gc::String& logicalPath, Analysis& out,
                                             gc::String& outReason)
{
    if (auto s = readArchiveBytes (logicalPath, out.archiveBytes, outReason); ! s.ok)
    {
        outReason = "pack analysis of '" + logicalPath + "': " + outReason;
        return io::PortStatus::failure (outReason);
    }
    out.archivePath = logicalPath;

    // The zip parse runs over the port-read bytes (AD-11: never a raw path);
    // a corrupt/foreign archive refuses here naming the path and the stage.
    juce::ZipFile zip (std::make_unique<juce::MemoryInputStream> (out.archiveBytes.data(), out.archiveBytes.size(), false));
    if (zip.getNumEntries() <= 0)
    {
        outReason = "pack analysis of '" + logicalPath + "': the archive holds no readable entries "
                        "(a corrupt or foreign zip refuses at the archive stage)";
        return io::PortStatus::failure (outReason);
    }

    const int entryCount = zip.getNumEntries();
    if (entryCount > gc::core::kMaxPackFilesPerImport)
    {
        outReason = "pack analysis of '" + logicalPath + "': the archive holds " + gc::String (entryCount)
                        + " entries, above the " + gc::String (gc::core::kMaxPackFilesPerImport)
                        + "-file import budget";
        return io::PortStatus::failure (outReason);
    }

    // The inventory: entry names only (bounded; [Previews] skipped).
    gc::StringArray programs, samples, patterns;
    for (int i = 0; i < entryCount; ++i)
    {
        const auto* entry = zip.getEntry (i);
        if (entry == nullptr || entry->filename.endsWithChar ('/'))
            continue;
        if (insidePreviews (fromToolkitText (entry->filename)) || isPreviewsSegment (bareNameOf (fromToolkitText (entry->filename))))
            continue;   // [Previews] is skipped by enumeration (D2)
        const gc::String bare = bareNameOf (fromToolkitText (entry->filename));
        const gc::String lower = fromToolkitText (entry->filename.toLowerCase());
        if (isProgramExtension (lower))
            programs.addIfNotAlreadyThere (bare);
        else if (isAudioExtension (lower))
            samples.addIfNotAlreadyThere (bare);
        else if (isPatternExtension (lower))
            patterns.addIfNotAlreadyThere (bare);
    }

    if (programs.isEmpty())
    {
        outReason = "pack analysis of '" + logicalPath
                        + "': no .xpm drum program was found inside the archive (the archive stage)";
        return io::PortStatus::failure (outReason);
    }
    if (programs.size() > gc::core::kMaxKitsPerPackImport)
    {
        outReason = "pack analysis of '" + logicalPath + "': the archive carries " + gc::String (programs.size())
                        + " .xpm programs, above the " + gc::String (gc::core::kMaxKitsPerPackImport)
                        + "-kit import budget";
        return io::PortStatus::failure (outReason);
    }

    // The archive's entry bytes by bare name (the manifest/program reads).
    // The DECOMPRESSED read is bounded: a small archive can expand without
    // limit (a zip bomb), so each entry is read at most one byte past the
    // budget and refused (named) if it exceeds it.
    const auto readEntryByName = [&] (const gc::String& bareName, std::vector<char>& bytes,
                                      gc::String& entryReason) -> bool
    {
        for (int i = 0; i < entryCount; ++i)
        {
            const auto* entry = zip.getEntry (i);
            if (entry == nullptr)
                continue;
            if (! bareNameOf (fromToolkitText (entry->filename)).equalsIgnoreCase (bareName))
                continue;
            auto entryStream = std::unique_ptr<juce::InputStream> (zip.createStreamForEntry (i));
            if (entryStream == nullptr)
            {
                entryReason = "the archive entry could not be opened";
                return false;
            }
            juce::MemoryOutputStream sink;
            sink.writeFromInputStream (*entryStream, (std::int64_t) gc::core::kMaxImportBytes + 1);
            if ((std::size_t) sink.getDataSize() > gc::core::kMaxImportBytes)
            {
                entryReason = "'" + bareName + "' expands past the "
                                  + gc::String ((std::int64_t) gc::core::kMaxImportBytes)
                                  + "-byte read budget";
                return false;
            }
            bytes.assign ((const char*) sink.getData(), (const char*) sink.getData() + sink.getDataSize());
            return true;
        }
        entryReason = "the archive holds no such entry";
        return false;
    };

    // ---- Expansion.xml ----
    {
        std::vector<char> bytes;
        gc::String entryReason;
        if (! readEntryByName ("Expansion.xml", bytes, entryReason))
        {
            outReason = "pack analysis of '" + logicalPath + "': " + entryReason
                            + " (a kit pack needs its expansion manifest)";
            return io::PortStatus::failure (outReason);
        }
        const auto xml = juce::XmlDocument::parse (toolkitText (gc::String::fromUTF8 (bytes.data(), (int) bytes.size())));
        if (xml == nullptr || xml->getTagName() != "expansion")
        {
            outReason = "pack analysis of '" + logicalPath
                            + "': Expansion.xml inside the archive is not a readable manifest";
            return io::PortStatus::failure (outReason);
        }
        out.packTitle = childText (*xml, "title", gc::String());
        out.packIdentifier = childText (*xml, "identifier", gc::String());
    }

    // ---- Cache.json (the inventory when present) + TagsCache.json ----
    {
        std::vector<char> bytes;
        gc::String entryReason;
        if (readEntryByName ("Cache.json", bytes, entryReason))
        {
            const auto parsed = juce::JSON::parse (toolkitText (gc::String::fromUTF8 (bytes.data(), (int) bytes.size())));
            const auto* root = parsed.getDynamicObject();
            if (root != nullptr)
                for (const auto& property : root->getProperties())
                {
                    const auto* block = property.value.getDynamicObject();
                    if (block == nullptr)
                        continue;
                    if (const auto* programList = block->getProperty ("programs").getArray())
                        if (programList->size() > 0)
                        {
                            programs.clear();
                            for (const auto& programVar : *programList)
                                if (isProgramExtension (fromToolkitText (programVar.toString().toLowerCase())))
                                    programs.addIfNotAlreadyThere (bareNameOf (fromToolkitText (programVar.toString())));
                        }
                    if (const auto* sampleList = block->getProperty ("samples").getArray())
                        if (sampleList->size() > 0)
                        {
                            samples.clear();
                            for (const auto& sampleVar : *sampleList)
                                if (isAudioExtension (fromToolkitText (sampleVar.toString().toLowerCase())))
                                    samples.addIfNotAlreadyThere (bareNameOf (fromToolkitText (sampleVar.toString())));
                        }
                    break;
                }
        }
        if (readEntryByName ("TagsCache.json", bytes, entryReason))
            parseTagsCacheBytes (bytes, out.sampleTags);
    }

    out.wavFiles = samples;
    out.recognizedPatterns = patterns;
    out.fromArchive = true;

    // ---- the .xpm programs (the shared parse; bounded by the kit cap) ----
    for (const auto& programName : programs)
    {
        if (out.kits.size() >= (std::size_t) gc::core::kMaxKitsPerPackImport)
            break;
        std::vector<char> bytes;
        gc::String entryReason;
        if (! readEntryByName (programName, bytes, entryReason))
        {
            outReason = "pack analysis: the program '" + programName
                            + "' could not be read from the archive: " + entryReason;
            return io::PortStatus::failure (outReason);
        }
        PackImporter::Kit kit;
        if (! parseProgramBytes (programName, bytes, kit, outReason).ok)
            return io::PortStatus::failure (outReason);
        out.kits.push_back (std::move (kit));
    }

    return io::PortStatus::success();
}

//==============================================================================
// The commit: every WAV through the ONE importer (AD-9), the kit layers'
// hashes resolved, the program slots assembled for the caller-chosen target
// banks. A mid-pack refusal aborts: no partial project state (the caller
// pushes nothing), the already-registered entries stay.
//==============================================================================
io::PortStatus PackImporter::commit (const Analysis& analysis, const std::vector<int>& targetBanks,
                                     LibraryIndex& index, Commit& out, gc::String& outReason,
                                     const std::function<void (int filesDone, int filesTotal)>& onProgress)
{
    out = Commit {};

    if ((int) analysis.kits.size() > gc::core::kMaxKitsPerPackImport)
    {
        outReason = "pack commit refused: the analysis carries " + gc::String ((int) analysis.kits.size())
                        + " kits, above the " + gc::String (gc::core::kMaxKitsPerPackImport) + "-kit budget";
        return io::PortStatus::failure (outReason);
    }
    if (targetBanks.size() != analysis.kits.size())
    {
        outReason = "pack commit refused: the caller targets " + gc::String ((int) targetBanks.size())
                        + " banks for " + gc::String ((int) analysis.kits.size()) + " kits";
        return io::PortStatus::failure (outReason);
    }
    for (std::size_t i = 0; i < targetBanks.size(); ++i)
    {
        const int banksNeeded = analysis.kits[i].banksNeeded;
        if (targetBanks[i] < 0 || targetBanks[i] + banksNeeded - 1 >= gc::core::kPadBanks)
        {
            outReason = "pack commit refused: kit " + gc::String ((int) i) + " ('" + analysis.kits[i].programName
                            + "') targets bank " + gc::String (targetBanks[i]) + " and needs "
                            + gc::String (banksNeeded) + " bank(s), past the last bank ("
                            + gc::String (gc::core::kPadBanks - 1) + ")";
            return io::PortStatus::failure (outReason);
        }
        for (std::size_t j = 0; j < i; ++j)
            for (int b = 0; b < analysis.kits[j].banksNeeded; ++b)
                for (int b2 = 0; b2 < banksNeeded; ++b2)
                    if (targetBanks[j] + b == targetBanks[i] + b2)
                    {
                        outReason = "pack commit refused: kits " + gc::String ((int) j) + " and "
                                        + gc::String ((int) i) + " both target bank "
                                        + gc::String (targetBanks[i] + b2);
                        return io::PortStatus::failure (outReason);
                    }
    }

    const int filesTotal = analysis.wavFiles.size();
    int filesDone = 0;

    // ---- pass 1: import every WAV through the ONE importer (AD-9) ----
    std::map<gc::String, gc::String> sampleNameToHash;   // upper(bare sample name) → hash
    for (const auto& wav : analysis.wavFiles)
    {
        if (onProgress != nullptr)
            onProgress (filesDone, filesTotal);

        const gc::String bareName = bareNameOf (wav);
        const gc::String displayName = sansExtension (bareName);

        std::vector<char> bytes;
        if (analysis.fromArchive)
        {
            // The .xpa path: the entry's bytes from the port-read archive —
            // they enter through the ONE importer's in-memory entry (the
            // same hash, decode, blob and index path, AD-9/AD-11). The
            // archive bytes ride the ANALYSIS (the shells commit on a fresh
            // importer instance).
            juce::ZipFile zip (std::make_unique<juce::MemoryInputStream> (analysis.archiveBytes.data(), analysis.archiveBytes.size(), false));
            bool found = false;
            for (int i = 0; i < zip.getNumEntries(); ++i)
            {
                const auto* entry = zip.getEntry (i);
                if (entry == nullptr)
                    continue;
                if (! bareNameOf (fromToolkitText (entry->filename)).equalsIgnoreCase (bareName))
                    continue;
                auto entryStream = std::unique_ptr<juce::InputStream> (zip.createStreamForEntry (i));
                if (entryStream == nullptr)
                {
                    out.refusals.push_back ({ bareName, "wav import", "the archive entry could not be opened" });
                    outReason = "pack commit refused at the wav-import stage: '" + bareName
                                    + "' — the archive entry could not be opened; the command did not land";
                    return io::PortStatus::failure (outReason);
                }
                juce::MemoryOutputStream sink;
                // The DECOMPRESSED read is bounded (a zip bomb refuses, named).
                sink.writeFromInputStream (*entryStream, (std::int64_t) gc::core::kMaxImportBytes + 1);
                if ((std::size_t) sink.getDataSize() > gc::core::kMaxImportBytes)
                {
                    out.refusals.push_back ({ bareName, "wav import", "the entry expands past the read budget" });
                    outReason = "pack commit refused at the wav-import stage: '" + bareName
                                    + "' — the entry expands past the "
                                    + gc::String ((std::int64_t) gc::core::kMaxImportBytes)
                                    + "-byte read budget; the command did not land";
                    return io::PortStatus::failure (outReason);
                }
                bytes.assign ((const char*) sink.getData(), (const char*) sink.getData() + sink.getDataSize());
                found = true;
                break;
            }
            if (! found)
            {
                out.refusals.push_back ({ bareName, "wav import", "the archive holds no such entry" });
                outReason = "pack commit refused at the wav-import stage: '" + bareName
                                + "' — the archive holds no such entry; the command did not land";
                return io::PortStatus::failure (outReason);
            }
        }
        else
        {
            // The folder path: the bare names resolve against the analyzed
            // pack root (the loose layout — the smoke legs verify).
            gc::String reason;
            if (auto s = readFileThroughPort (joinedEntryPath (analysis.packRoot, bareName), bytes, reason); ! s.ok)
            {
                out.refusals.push_back ({ bareName, "wav import", reason });
                outReason = "pack commit refused at the wav-import stage: '" + bareName
                                + "' — " + reason + "; the command did not land";
                return io::PortStatus::failure (outReason);
            }
        }

        Importer::Result imported;
        const gc::String description = analysis.fromArchive
                                             ? gc::String (analysis.archivePath + " :: " + bareName)
                                             : joinedEntryPath (analysis.packRoot, bareName);
        const io::PortStatus status = analysis.fromArchive
                                          ? importer_.importBytes (description, bytes, displayName, index, imported)
                                          : importer_.import (description, displayName, index, imported);
        if (! status.ok)
        {
            out.refusals.push_back ({ bareName, "wav import", status.reason });
            outReason = "pack commit refused at the wav-import stage: '" + bareName
                            + "' — " + status.reason + "; the command did not land";
            return io::PortStatus::failure (outReason);
        }

        sampleNameToHash[displayName.trim().toUpperCase()] = imported.hashHex;
        AssetRef asset { imported.hashHex };
        bool known = false;
        for (const auto& existing : out.assets)
            if (existing.hashHex == asset.hashHex)
            {
                known = true;
                break;
            }
        if (! known)
            out.assets.push_back (asset);
        if (imported.alreadyInIndex)
            ++out.wavsReused;
        else
            ++out.wavsImported;

        // The pack's tags land at import (D7) — only on NEWLY-CREATED entries
        // (a re-import preserves the user's tags; the idempotent contract).
        if (! imported.alreadyInIndex)
        {
            gc::StringArray tags;
            if (analysis.packTitle.isNotEmpty())
                tags.add (analysis.packTitle);
            const auto cacheTags = sampleTagsOf (analysis, displayName.toUpperCase());
            for (const auto& tag : cacheTags)
                if (! tags.contains (tag, true))
                    tags.add (tag);
            // A tag-registration failure is STATED (the import itself stands;
            // the summary names the hash and the reason) — never a silent
            // fallback.
            if (auto tagStatus = index.setTags (imported.hashHex, tags); ! tagStatus.ok)
                out.refusals.push_back ({ displayName, "tag registration", tagStatus.reason });
        }

        ++filesDone;
        if (filesDone > gc::core::kMaxPackFilesPerImport)
        {
            outReason = "pack commit refused: the inventory walks past the "
                            + gc::String (gc::core::kMaxPackFilesPerImport) + "-file import budget";
            return io::PortStatus::failure (outReason);
        }
    }
    if (onProgress != nullptr)
        onProgress (filesDone, filesTotal);

    // ---- pass 2: resolve every kit layer's hash and assemble the slots ----
    for (std::size_t kitIndex = 0; kitIndex < analysis.kits.size(); ++kitIndex)
    {
        const auto& kit = analysis.kits[kitIndex];
        const int baseBank = targetBanks[kitIndex];

        // The bank display name: the kit's ProgramName, truncated to the byte
        // bound — the truncation count is STATED (D10).
        const gc::String bankName = truncateBankName (kit.programName);
        if (bankNameNeedsTruncation (kit.programName))
            ++out.nameTruncations;
        for (int offset = 0; offset < kit.banksNeeded; ++offset)
        {
            out.banksNamed.push_back (baseBank + offset);
            out.bankNames.push_back (bankName);
        }

        for (const auto& pad : kit.pads)
        {
            PadProgram program;
            program.bank = baseBank + pad.bankOffset;
            program.pad = pad.pad;
            program.outputTrackId = gc::core::kNoTrackId;   // hashes only, master routing (AD-9)
            program.kind = gc::core::kPadProgramKindDrum;
            for (const auto& layer : pad.layers)
            {
                auto hashIt = sampleNameToHash.find (layer.sampleName.trim().toUpperCase());
                if (hashIt == sampleNameToHash.end())
                {
                    // The .xpm's SampleName may carry the file extension (or
                    // otherwise not match the stripped display name): retry the
                    // extension-stripped form before refusing, and count the
                    // normalisation (D4: stated, never silent).
                    hashIt = sampleNameToHash.find (sansExtension (layer.sampleName).trim().toUpperCase());
                    if (hashIt != sampleNameToHash.end())
                        countKind (out.unsupported, "sample-name extension normalisation (matched by bare name)", 1);
                }
                if (hashIt == sampleNameToHash.end())
                {
                    gc::String detail = "the sample is not in the pack's inventory";
                    if (! analysis.fromArchive && analysis.folderHadSubdirectories)
                        detail << " (the pack layout must be flat — samples beside the manifests)";
                    out.refusals.push_back ({ layer.sampleName, "kit mapping", detail });
                    outReason = "pack commit refused at the kit-mapping stage: '" + layer.sampleName
                                    + "' — " + detail + "; the command did not land";
                    return io::PortStatus::failure (outReason);
                }
                PadLayer mapped;
                mapped.hashHex = hashIt->second;
                mapped.level = layer.level;
                mapped.pan = layer.pan;
                mapped.tune = layer.tune;
                mapped.bandLow = layer.bandLow;
                mapped.bandHigh = layer.bandHigh;
                mapped.chokeGroup = layer.chokeGroup;
                program.layers.push_back (std::move (mapped));
            }
            gc::String validatorReason;
            if (! isValidPadProgram (program, validatorReason))
            {
                out.refusals.push_back ({ kit.programName, "kit mapping", validatorReason });
                outReason = "pack commit refused at the kit-mapping stage: '" + kit.programName
                                + "' — " + validatorReason + "; the command did not land";
                return io::PortStatus::failure (outReason);
            }
            out.programs.push_back (std::move (program));
        }

        for (const auto& unsupported : kit.unsupported)
            countKind (out.unsupported, unsupported.kind, unsupported.count);
        ++out.kitsImported;
        out.banksTargeted += kit.banksNeeded;
    }

    return io::PortStatus::success();
}
} // namespace gc::core::project

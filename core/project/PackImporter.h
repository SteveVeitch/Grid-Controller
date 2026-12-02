#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "Constants.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/ProjectDoc.h"

namespace gc::core::project
{
//==============================================================================
// Story 16a (D2/D3/D4/D10): the kit-pack importer — MPC-style drum-kit packs
// (Expansion.xml + Cache.json + TagsCache.json + .xpm programs + WAVs, loose
// or .xpa-zipped) received as NAMED, playable pad banks.
//
// It COMPOSES; it never reimplements (AD-9): every WAV enters through the ONE
// importer (Importer::import for loose files, Importer::importBytes for the
// entries inside a port-read .xpa — one hash, one blob, one index entry,
// idempotent). Pack metadata is LIBRARY metadata (AD-26): the pack title, kit
// names and TagsCache tags land as index tags and the samples' display names;
// the pack importer never writes a path, a manifest field or a kit structure
// into the project doc — the shells assemble the ONE composite command
// (DocCommands.h's ImportPadKitCommand) from the commit result, carrying pad
// programs (hash refs only) and bank display names.
//
// Every file read/write goes through the file port (AD-11); SAF sources stay
// read-only. Manifest/zip parsing is bounded by the kMaxImportBytes treatment
// on the archive/manifest reads; the enumeration is bounded by
// kMaxPackFilesPerImport (the caps live once in Constants.h's story-16a
// section, AD-8). Every refusal is a PortStatus naming the path and the stage
// — never a silent fallback. The work runs off the RT thread (AD-3/AD-27):
// the caller invokes it from the shells' message/background side; the
// per-file commit loop reports progress through the caller's callback so a
// 512-file import shows the busy state (D8) and never wedges the UI thread
// indefinitely.
//
// Pattern files (.mpcpattern/.sxq) are RECOGNIZED and REPORTED in the
// summary as "sequence content deferred" (F4) — never parsed into events.
//
// Field mapping (D4): .xpm instrument n (1..kMaxPackInstrumentsPerKit) maps to
// (bankOffset, pad) = ((n-1) / kPadsPerBank, (n-1) % kPadsPerBank); layer
// SampleName→hash (resolved at commit), Volume→level, Pan→pan,
// TuneCoarse→tune, VelStart/VelEnd→band, the instrument's
// MuteGroup→choke group (1..8, clamped and the clamps counted). The
// declared-unsupported fields (TuneFine cents, SimultTarget, per-instrument
// polyphony, per-layer start/loop points, program inserts/sends) are counted
// and STATED — never silently dropped.
//==============================================================================
class PackImporter
{
public:
    // One counted unsupported-field kind (the summary's "stated" list). The
    // kind strings are code-owned (the shape binds; the shells render them
    // verbatim).
    struct UnsupportedKind
    {
        juce::String kind;
        int count = 0;

        bool operator== (const UnsupportedKind&) const = default;
    };

    // One mapped layer of one kit pad (the commit turns sampleName into the
    // imported hash; level/pan/tune/band/choke carry the D4 mapping).
    struct KitLayer
    {
        juce::String sampleName;                 // the .xpm <SampleName> — display name + lookup key
        int level = gc::core::kDefaultLevel;     // layer Volume ×1000, clamped 0..1000
        int pan = gc::core::kDefaultPan;         // layer Pan (0..1, 0.5 centre) → -100..100
        int tune = gc::core::kDefaultTune;       // layer TuneCoarse, clamped ±24
        int bandLow = gc::core::kDefaultBandLow;    // VelStart, clamped 1..127
        int bandHigh = gc::core::kDefaultBandHigh;  // VelEnd, clamped 1..127
        int chokeGroup = 0;                      // the instrument's MuteGroup, clamped 0..8

        bool operator== (const KitLayer&) const = default;
    };

    struct KitPad
    {
        int bankOffset = 0;              // instrument-1 → bankOffset = /kPadsPerBank
        int pad = 0;                     // …and pad = %kPadsPerBank
        std::vector<KitLayer> layers;    // ≤ kMaxLayersPerPad (the pad's stacking)

        bool operator== (const KitPad&) const = default;
    };

    struct Kit
    {
        juce::String programName;        // the .xpm <ProgramName> — the bank's display name
        int banksNeeded = 1;             // ceil(populatedInstruments / kPadsPerBank)
        std::vector<KitPad> pads;
        std::vector<UnsupportedKind> unsupported;   // this kit's stated counts

        bool operator== (const Kit&) const = default;
    };

    // The analysis result (the Design Notes' shape, code-owned field names).
    struct Analysis
    {
        juce::String packTitle;          // Expansion.xml <title>
        juce::String packIdentifier;     // Expansion.xml <identifier>
        std::vector<Kit> kits;           // ≤ kMaxKitsPerPackImport
        juce::StringArray wavFiles;      // the samples to import (excluding [Previews])
        juce::StringArray recognizedPatterns;   // .mpcpattern/.sxq filenames (deferred, F4)
        // The TagsCache tags, keyed by the bare sample name's uppercase form
        // (the commit lands them on newly-created entries — D7).
        std::map<juce::String, juce::StringArray> sampleTags;
        bool fromArchive = false;        // the .xpa zip path (the commit resolves bytes from it)

        // The analyzed source state the commit needs, CARRIED IN THE ANALYSIS
        // (not on the importer instance): the shells run the analyze and the
        // commit on two DIFFERENT PackImporter objects (a fresh one per thread),
        // so the pack root / archive bytes must travel with the result.
        juce::String packRoot;                       // folder mode: the resolved pack root
        std::vector<char> archiveBytes;              // archive mode: the port-read .xpa bytes
        juce::String archivePath;                    // archive mode: the .xpa logical path
        bool folderHadSubdirectories = false;        // folder mode: a subdir exists (the flat-layout hint)
    };

    // One per-file refusal (the error state's list: path + stage + reason).
    struct FileRefusal
    {
        juce::String path;
        juce::String stage;
        juce::String reason;

        bool operator== (const FileRefusal&) const = default;
    };

    // The commit result: the shells assemble ONE ImportPadKitCommand from
    // (assets, programs, bank names) and the summary from the counts.
    struct Commit
    {
        std::vector<AssetRef> assets;            // every pack sample's hash (lowercase)
        std::vector<PadProgram> programs;        // one per (bank, pad) slot — hash refs only
        std::vector<int> banksNamed;             // the banks whose display name is set
        std::vector<juce::String> bankNames;     // parallel to banksNamed
        int kitsImported = 0;
        int banksTargeted = 0;
        int wavsImported = 0;
        int wavsReused = 0;
        std::vector<UnsupportedKind> unsupported;   // aggregated across kits
        std::vector<FileRefusal> refusals;          // empty on success
        int nameTruncations = 0;                    // ProgramNames truncated to the byte bound

        bool operator== (const Commit&) const = default;
    };

    // sourceFs reads the pack (folder or .xpa) read-only; importer is the ONE
    // importer the commit routes every WAV through (AD-9).
    PackImporter (io::IFileAccessPort& sourceFs, Importer& importer);

    // Analyses a pack root: a logical directory (the loose layout) or an .xpa
    // file (the zip layout, read through the port — never a raw path).
    // Refusals name what is missing (no Expansion.xml / no .xpm), the caps
    // (kits, files, instruments), and the corrupt/foreign archive stage.
    [[nodiscard]] io::PortStatus analyze (const juce::String& rootLogicalPath, Analysis& out,
                                          juce::String& outReason);

    // Commits the analysed pack: imports every WAV through the ONE importer
    // (tags: pack title + TagsCache tags on newly-created entries; existing
    // entries keep the user's tags — the idempotent re-import contract),
    // resolves every kit layer's hash, and assembles the program slots for the
    // caller-chosen target banks (targetBanks holds ONE bank per kit — the
    // kit's first; its spill banks follow consecutively). A mid-pack WAV
    // refusal ABORTS the command: the caller pushes nothing (no partial
    // project state), the already-registered library entries stay (hash-keyed,
    // idempotent), and the refusal summary names the file and the stage.
    // `onProgress` (filesDone, filesTotal) fires per WAV — the busy state's
    // feed (D8); it may be null.
    [[nodiscard]] io::PortStatus commit (const Analysis& analysis, const std::vector<int>& targetBanks,
                                         LibraryIndex& index, Commit& out, juce::String& outReason,
                                         const std::function<void (int filesDone, int filesTotal)>& onProgress = {});

    // The overwrite-targeting helper (D5 — the shells call it before the
    // confirmation): the banks with NO assigned pad programs, lowest first.
    [[nodiscard]] static std::vector<int> freeBanksLowestFirst (const ProjectDoc& doc);

    // Truncates a bank display name to the byte bound (D10: truncation is
    // STATED — the caller counts the truncations this helper performs).
    [[nodiscard]] static juce::String truncateBankName (const juce::String& name);

    // True when the name needed truncating (the shell states the count).
    [[nodiscard]] static bool bankNameNeedsTruncation (const juce::String& name);

private:
    // The .xpa path: the archive's bytes (bounded by kMaxImportBytes, read
    // through the port) held in the Analysis between analyze and commit; the
    // commit resolves zip entry bytes from them. The folder path holds the
    // analyzed pack root in the Analysis (the commit resolves the cache's bare
    // names against it).
    [[nodiscard]] io::PortStatus readArchiveBytes (const juce::String& logicalPath,
                                                   std::vector<char>& outBytes, juce::String& outReason);

    [[nodiscard]] io::PortStatus analyzeFolder (const juce::String& rootLogicalPath, Analysis& out,
                                                juce::String& outReason);
    [[nodiscard]] io::PortStatus analyzeArchive (const juce::String& logicalPath, Analysis& out,
                                                 juce::String& outReason);

    [[nodiscard]] io::PortStatus readFileThroughPort (const juce::String& logicalPath,
                                                      std::vector<char>& outBytes,
                                                      juce::String& outReason);

    // THE one .xpm parse (both layouts share it): one program's bytes → one
    // Kit. Refusals name the program and the field/stage.
    [[nodiscard]] static io::PortStatus parseProgramBytes (const juce::String& programName,
                                                           const std::vector<char>& bytes,
                                                           Kit& outKit, juce::String& outReason);

    // The TagsCache parse (both layouts share it): the cache's bytes → the
    // fileName→flat-tags map (the value0..5 slots concatenated).
    static void parseTagsCacheBytes (const std::vector<char>& bytes,
                                     std::map<juce::String, juce::StringArray>& outTags);

    io::IFileAccessPort& sourceFs_;
    Importer& importer_;

    // The TagsCache tags for one sample (the commit's helper — the analysis
    // carries the map; empty when the cache has none).
    [[nodiscard]] juce::StringArray sampleTagsOf (const Analysis& analysis,
                                                  const juce::String& upperSampleName) const
    {
        const auto it = analysis.sampleTags.find (upperSampleName);
        return it != analysis.sampleTags.end() ? it->second : juce::StringArray();
    }
};
} // namespace gc::core::project

#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"

namespace gc::core::project
{
// AD-26: the sample library index is core-owned, app-scoped, content-hash keyed
// and versioned like the container, and it is touched only through the file port
// (AD-11). Tags and search metadata live here, never in project files — project
// containers reference hashes only. Entries never carry paths: the hash is the
// identity (AD-9: no absolute paths anywhere).
//
// Format v2 (story 4): every entry carries display name, tags and decoded
// format metadata. A v1 file (name-only entries, story 3) migrates in place on
// load — entries kept, tags empty, metadata defaulted; an unknown newer version
// refuses visibly.
//
// Format v3 (story 11): every entry carries a recorded-origin marking ("import"
// for a file import, "capture" for a microphone take) — the CAP-2/CAP-3 rows'
// recorded-source chip's one home. A v1 file (name-only entries, story 3) and a
// v2 file (tags + metadata, story 4) migrate in place on load — entries kept,
// tags empty / metadata defaulted per vintage, origin defaulted "import"; an
// unknown newer version refuses visibly.
class LibraryIndex
{
public:
    // The recorded-origin markings (AD-26/AD-9): the entry's birth record,
    // set at first registration and never rewritten — a mint (trim/normalise)
    // inherits its source's marking.
    static constexpr const char* kOriginImport = "import";
    static constexpr const char* kOriginCapture = "capture";
    // Decoded format metadata the importer extracts (bounded defensive decode).
    // A defaulted meta (all zeros) marks an entry migrated from a v1 index.
    struct FormatMeta
    {
        juce::String format;             // "wav" | "aiff" | "mp3" (importer-detected)
        int sampleRate = 0;              // Hz
        int channels = 0;
        int bits = 0;                    // bits per sample as the container stores it
        std::int64_t lengthSamples = 0;  // per channel

        bool operator== (const FormatMeta&) const = default;
    };

    struct Entry
    {
        juce::String hashHex;
        juce::String name;   // display name only, never a path
        juce::StringArray tags;   // search metadata (AD-26); never in project files
        FormatMeta meta;
        bool hasMeta = false;         // false for entries migrated from a v1 index
        juce::String origin = "import";   // v3 recorded-origin marking (import | capture)

        bool operator== (const Entry&) const = default;
    };

    // Registers (or renames) an entry. The hash is opaque hex here. When the
    // entry already exists the display name is overwritten and the tags and
    // metadata are preserved (the idempotent re-import contract).
    [[nodiscard]] io::PortStatus registerHash (const juce::String& hashHex, const juce::String& name);

    // Registers an imported entry with its decoded metadata. Same rename
    // semantics as registerHash: the display name and metadata update, the tags
    // are preserved (they are the user's data, not the importer's).
    // `origin` is the v3 recorded-origin marking ("import" default; the
    // capture commit passes "capture"; a mint passes its source's origin).
    // The marking is set at FIRST registration and never rewritten.
    [[nodiscard]] io::PortStatus registerImported (const juce::String& hashHex, const juce::String& name,
                                                   const FormatMeta& meta,
                                                   const juce::String& origin = juce::String (kOriginImport));

    [[nodiscard]] bool lookup (const juce::String& hashHex) const;

    [[nodiscard]] juce::String nameFor (const juce::String& hashHex) const;

    // The entry's recorded-origin marking ("import" when the entry is absent —
    // the migration default; the shells only render indexed entries).
    [[nodiscard]] juce::String originFor (const juce::String& hashHex) const;

    // The entry for `hashHex`, or nullptr when absent. The pointer refers into
    // the index's own storage and stays valid until the index is mutated — use
    // THIS for the row's fields. entries() returns a COPY, so a pointer taken
    // into its result dangles the moment the temporary dies (the shell UAF that
    // ASan found on 2026-12-10); never derive a row pointer from entries().
    [[nodiscard]] const Entry* find (const juce::String& hashHexIn) const;

    [[nodiscard]] std::size_t size() const { return entries_.size(); }

    // Replaces the tag set of an entry (trimmed, deduplicated, order kept).
    // Refused visibly for an unknown hash.
    [[nodiscard]] io::PortStatus setTags (const juce::String& hashHex, const juce::StringArray& tags);

    // Removes one tag (case-insensitive). Refused visibly for an unknown hash;
    // removing a tag the entry does not carry is a visible no-op.
    [[nodiscard]] io::PortStatus removeTag (const juce::String& hashHex, const juce::String& tag);

    // Search (CAP-2): entries whose display name contains `nameQuery`
    // (case-insensitive substring) and, when `tag` is non-empty, whose tag set
    // contains that tag (case-insensitive). Empty nameQuery matches every name.
    [[nodiscard]] std::vector<Entry> search (const juce::String& nameQuery, const juce::String& tag) const;

    // Entry iteration in hash order (the map's canonical order).
    [[nodiscard]] std::vector<Entry> entries() const;

    // Versioned persistence through the file port; saved atomically like the
    // container (AD-9). The index has its own format_version field, versioned
    // like the container per AD-26 (its own count, starting at 1; story 4 is
    // 2; story 11's recorded-origin marking is 3).
    [[nodiscard]] io::PortStatus save (io::IFileAccessPort& fs, const juce::String& logicalPath) const;

    // Version-gated load; a missing file is a visible refusal (the caller — the
    // controller — decides what an absent index means for its open path). A v1
    // file migrates to v2 and a v2 file to v3 in place (origin defaulted
    // "import"); an unknown newer version refuses visibly.
    [[nodiscard]] io::PortStatus load (io::IFileAccessPort& fs, const juce::String& logicalPath);

private:
    // The index is versioned like the container (AD-26); its version counts its
    // own format independently. Story 3 wrote v1 (name-only entries); story 4
    // reads v1 (migration) and wrote v2; story 11 reads v1/v2 (origin
    // defaulted) and writes v3.
    static constexpr int kIndexFormatVersion = 3;

    // AD-26 convention: hex content hashes are lowercase canonical — a hash's
    // case is never identity.
    [[nodiscard]] static juce::String canonicalHash (const juce::String& hashHex) { return hashHex.toLowerCase(); }

    // Tag identity is case-insensitive; the first spelling a user gave wins.
    [[nodiscard]] static juce::String canonicalTag (const juce::String& tag) { return tag.trim(); }

    std::map<juce::String, Entry> entries_;
};
} // namespace gc::core::project

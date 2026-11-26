#pragma once

#include <juce_core/juce_core.h>

#include <cstddef>
#include <map>
#include <string>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"

namespace gc::core::project
{
// AD-26: the sample library index is core-owned, app-scoped, content-hash keyed
// and versioned like the container, and it is touched only through the file port
// (AD-11). Tags and search metadata stay in story 4 — story 3 needs register +
// lookup so a container's asset references relink by hash. Entries never carry
// paths: the hash is the identity (AD-9: no absolute paths anywhere).
class LibraryIndex
{
public:
    struct Entry
    {
        juce::String hashHex;
        juce::String name;   // display name only, never a path
    };

    // Registers (or renames) an entry. The hash is opaque hex here — the
    // import/decode/hash-computation pipeline arrives with story 4.
    [[nodiscard]] io::PortStatus registerHash (const juce::String& hashHex, const juce::String& name);

    [[nodiscard]] bool lookup (const juce::String& hashHex) const;

    [[nodiscard]] juce::String nameFor (const juce::String& hashHex) const;

    [[nodiscard]] std::size_t size() const { return entries_.size(); }

    // Versioned persistence through the file port; saved atomically like the
    // container (AD-9). The index has its own format_version field, versioned
    // like the container per AD-26 (its own count, also starting at 1).
    [[nodiscard]] io::PortStatus save (io::IFileAccessPort& fs, const juce::String& logicalPath) const;

    // Version-gated load; a missing file is a visible refusal (the caller — the
    // controller — decides what an absent index means for its open path).
    [[nodiscard]] io::PortStatus load (io::IFileAccessPort& fs, const juce::String& logicalPath);

private:
    // The index is versioned like the container (AD-26); its version counts its
    // own format independently (both start at 1).
    static constexpr int kIndexFormatVersion = 1;

    // AD-26 convention: hex content hashes are lowercase canonical — a hash's
    // case is never identity. Story 4's import pipeline must store the same
    // canonical form.
    [[nodiscard]] static juce::String canonicalHash (const juce::String& hashHex) { return hashHex.toLowerCase(); }

    std::map<juce::String, Entry> entries_;
};
} // namespace gc::core::project

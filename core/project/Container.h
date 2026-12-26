#pragma once

#include <juce_core/juce_core.h>

#include <vector>

#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"
#include "project/ProjectDoc.h"
#include "base/String.h"

namespace gc::core::undo
{
class UndoStack;
}

namespace gc::core::project
{
class LibraryIndex;

// AD-9: the one core serializer for the one versioned project container. A
// project file is UTF-8 JSON — the doc plus the persisted bounded inverse-diff
// undo history (owner decision, 2026-11-26) — saved atomically (temp file +
// flush-with-status + rename). No absolute paths, no platform-proprietary
// fields; assets are hex hashes resolved through the library index (AD-26).
class Container
{
public:
    // AD-9/AD-26 relink: resolved-or-missing, hashes only (never path-edited).
    struct RelinkReport
    {
        std::vector<gc::String> resolvedHashes;
        std::vector<gc::String> missingHashes;

        bool operator== (const RelinkReport&) const = default;
    };

    Container() = delete;

    // The one serializer output (UTF-8 JSON, single line; AD-9). The two-phase
    // reset (epic-1 retro A5) stages + commits this text itself.
    [[nodiscard]] static gc::String serialise (const ProjectDoc& doc, const undo::UndoStack* undoHistory);

    // Atomic save. The caller captures the doc + undo boundary at a quiescent
    // point (AD-17); `undoHistory` may be null for a doc without stack.
    [[nodiscard]] static io::PortStatus save (io::IFileAccessPort& fs,
                                              const gc::String& logicalPath,
                                              const ProjectDoc& doc,
                                              const undo::UndoStack* undoHistory);

    // Version-gated load: an unknown format_version is refused with a visible
    // reason naming found vs supported; a partial temp beside the target is
    // ignored (and cleaned up by the caller's stale-temp pass). `outUndoHistory`
    // (may be null) receives the persisted inverse-diff history var, if the file
    // carries one — restoring it into a stack is the caller's move, because a
    // stack binds to its doc.
    [[nodiscard]] static io::PortStatus load (io::IFileAccessPort& fs,
                                              const gc::String& logicalPath,
                                              ProjectDoc& outDoc,
                                              juce::var* outUndoHistory,
                                              gc::String& outReason);

    // Every asset hash in the doc is looked up in the index; open still succeeds
    // with missing entries — the report is surfaced visibly.
    [[nodiscard]] static RelinkReport resolveAssets (const ProjectDoc& doc, const LibraryIndex& index);
};
} // namespace gc::core::project
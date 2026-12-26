#pragma once

#include <juce_core/juce_core.h>

#include <memory>

#include "project/ProjectDoc.h"
#include "base/String.h"

namespace gc::core::undo
{
// AD-10: every project mutation is a command executed by the core and pushed to
// a multi-level undo stack that stores inverse diffs — never a replay log. A
// command applies itself to the doc and hands back the exact inverse (the object
// that restores the pre-application state); the stack stores that inverse.
// Applying an inverse hands the forward command back, so one virtual drives undo
// and redo symmetrically and the doc stays the single source of truth.
class UndoCommand
{
public:
    virtual ~UndoCommand() = default;

    // Visible text for logs and UIs.
    [[nodiscard]] virtual gc::String label() const = 0;

    // Stable type tag; also the tag of the persisted inverse-diff record.
    [[nodiscard]] virtual gc::String op() const = 0;

    // The command's data as a JSON record — the persisted inverse-diff payload.
    // Reconstructing the command (and its inverse) from this record must not
    // touch the doc; applying is apply()'s job only.
    [[nodiscard]] virtual juce::var record() const = 0;

    // Applies the mutation to the doc and returns the inverse diff. Returns
    // null with a visible outReason when the diff does not apply cleanly (the
    // recorded pre-state no longer matches — never guess, never drift silently).
    [[nodiscard]] virtual std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) = 0;
};
} // namespace gc::core::undo
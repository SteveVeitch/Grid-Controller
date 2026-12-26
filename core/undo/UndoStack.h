#pragma once

#include <juce_core/juce_core.h>

#include <cstdint>
#include <deque>
#include <memory>

#include "Constants.h"
#include "io/PortStatus.h"
#include "project/ProjectDoc.h"
#include "undo/DocCommands.h"
#include "undo/QuiescenceGate.h"
#include "undo/UndoCommand.h"
#include "base/String.h"
#include "ToolkitTextBridge.h"

namespace gc::core::undo
{
// AD-10: a bounded multi-level undo stack of inverse diffs over one project doc.
// The doc is the single source of truth; serialization always writes post-command
// state (AD-17 gates when that may happen).
//
// Each entry holds a stable forward/inverse command pair: undo applies the
// inverse, redo applies the forward, and each apply hands the other side back —
// the same pair just swaps sides. The bound is kMaxUndoDepth: pushing past it
// drops the OLDEST entry (bounded multi-level, never unbounded growth).
class UndoStack
{
public:
    explicit UndoStack (project::ProjectDoc& docRef)
        : doc (docRef) {}

    // Applies the command to the doc and stores its inverse. Clears the redo
    // side (a new mutation invalidates it). Holding the quiescence gate for the
    // application is what makes the AD-17 gate real.
    [[nodiscard]] io::PortStatus push (std::unique_ptr<UndoCommand> command)
    {
        if (command == nullptr)
            return io::PortStatus::failure ("undo stack: refused a null command");

        QuiescenceGate::ScopedCommand scope (gate_);
        gc::String reason;
        auto inverse = command->apply (doc, reason);
        if (inverse == nullptr)
            return io::PortStatus::failure ("command refused: " + reason);

        redoEntries_.clear();
        undoEntries_.emplace_back (std::move (command), std::move (inverse), ++totalCommands_);

        if ((int) undoEntries_.size() > gc::core::kMaxUndoDepth)
            undoEntries_.pop_front(); // bound: drop the oldest, stay bounded

        return io::PortStatus::success();
    }

    // No-op with a visible reason at the empty side; the doc is untouched.
    [[nodiscard]] io::PortStatus undo()
    {
        if (undoEntries_.empty())
            return io::PortStatus::failure ("nothing to undo (the undo side is empty)");

        QuiescenceGate::ScopedCommand scope (gate_);
        auto& entry = undoEntries_.back();
        gc::String reason;
        auto forwardBack = entry.inverse->apply (doc, reason);
        if (forwardBack == nullptr)
            return io::PortStatus::failure ("undo of '" + entry.inverse->label() + "' refused: " + reason);

        redoEntries_.emplace_back (std::move (entry.forward), std::move (entry.inverse), entry.sequence);
        undoEntries_.pop_back();
        return io::PortStatus::success();
    }

    [[nodiscard]] io::PortStatus redo()
    {
        if (redoEntries_.empty())
            return io::PortStatus::failure ("nothing to redo (the redo side is empty)");

        QuiescenceGate::ScopedCommand scope (gate_);
        auto& entry = redoEntries_.back();
        gc::String reason;
        auto inverseBack = entry.forward->apply (doc, reason);
        if (inverseBack == nullptr)
            return io::PortStatus::failure ("redo of '" + entry.forward->label() + "' refused: " + reason);

        undoEntries_.emplace_back (std::move (entry.forward), std::move (entry.inverse), entry.sequence);
        redoEntries_.pop_back();
        return io::PortStatus::success();
    }

    [[nodiscard]] bool canUndo() const { return ! undoEntries_.empty(); }
    [[nodiscard]] bool canRedo() const { return ! redoEntries_.empty(); }
    [[nodiscard]] int depth() const { return (int) undoEntries_.size(); }
    [[nodiscard]] int redoDepth() const { return (int) redoEntries_.size(); }

    // Monotonic push count — superseded by revision() for dirty tracking.
    [[nodiscard]] std::uint64_t totalCommands() const { return totalCommands_; }

    // The doc's revision: pushes minus the redo depth. Moves UP on push and redo,
    // DOWN on undo, and is consistent after restoreHistory — a doc diverged by
    // undo gets a revision that differs from what was last written, which a bare
    // push count (invariant under undo) cannot express.
    [[nodiscard]] std::int64_t revision() const
    {
        return (std::int64_t) totalCommands_ - (std::int64_t) redoEntries_.size();
    }

    // Empties both sides (a controller calls this before restoring a history or
    // opening a fresh doc into the same stack).
    void clear()
    {
        undoEntries_.clear();
        redoEntries_.clear();
        totalCommands_ = 0;
    }

    [[nodiscard]] QuiescenceGate& gate() { return gate_; }

    //==========================================================================
    // Persisted bounded inverse-diff history (owner decision, 2026-11-26): the
    // container carries the stack, so a crash-restore keeps undo working and a
    // restored autosave is a complete, undo-consistent state (AD-17).
    //==========================================================================

    [[nodiscard]] juce::var historyToVar() const
    {
        auto* object = new juce::DynamicObject();

        juce::Array<juce::var> undoArray;
        for (const auto& entry : undoEntries_)
            undoArray.add (entryToVar (entry));
        object->setProperty ("entries", undoArray);

        juce::Array<juce::var> redoArray;
        for (const auto& entry : redoEntries_)
            redoArray.add (entryToVar (entry));
        object->setProperty ("redo", redoArray);

        return juce::var (object);
    }

    // Rebuilds the stack from a persisted history. Reconstructing a pair never
    // touches the doc; an unknown op or a malformed record is a visible refusal.
    // The depth bound applies (the oldest entries beyond it are dropped).
    [[nodiscard]] io::PortStatus restoreHistory (const juce::var& historyVar, gc::String& outReason)
    {
        auto* object = historyVar.getDynamicObject();
        if (object == nullptr)
        {
            outReason = "the undo history is not a JSON object";
            return io::PortStatus::failure ("undo history restore: " + outReason);
        }

        const auto entriesVar = object->getProperty ("entries");
        const auto redoVar = object->getProperty ("redo");
        if (! entriesVar.isArray() || ! redoVar.isArray())
        {
            outReason = "the undo history lacks the entries/redo arrays";
            return io::PortStatus::failure ("undo history restore: " + outReason);
        }

        std::deque<Entry> restoredUndo;
        for (const auto& entryVar : *entriesVar.getArray())
        {
            Entry entry;
            if (! entryFromVar (entryVar, entry, outReason))
            {
                outReason = "undo history restore: " + outReason;
                return io::PortStatus::failure (outReason);
            }
            restoredUndo.emplace_back (std::move (entry));
            if ((int) restoredUndo.size() > gc::core::kMaxUndoDepth)
                restoredUndo.pop_front();
        }

        std::deque<Entry> restoredRedo;
        for (const auto& entryVar : *redoVar.getArray())
        {
            Entry entry;
            if (! entryFromVar (entryVar, entry, outReason))
            {
                outReason = "undo history restore: " + outReason;
                return io::PortStatus::failure (outReason);
            }
            restoredRedo.emplace_back (std::move (entry));
            if ((int) restoredRedo.size() > gc::core::kMaxUndoDepth)
                restoredRedo.pop_front();
        }

        undoEntries_ = std::move (restoredUndo);
        redoEntries_ = std::move (restoredRedo);
        totalCommands_ = (std::uint64_t) undoEntries_.size();
        return io::PortStatus::success();
    }

private:
    struct Entry
    {
        std::unique_ptr<UndoCommand> forward;
        std::unique_ptr<UndoCommand> inverse;
        std::uint64_t sequence = 0;

        Entry() = default;
        Entry (std::unique_ptr<UndoCommand> forwardIn, std::unique_ptr<UndoCommand> inverseIn, std::uint64_t sequenceIn)
            : forward (std::move (forwardIn)), inverse (std::move (inverseIn)), sequence (sequenceIn) {}
    };

    [[nodiscard]] static juce::var entryToVar (const Entry& entry)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("op", toolkitText (entry.forward->op()));
        object->setProperty ("record", entry.forward->record());
        return juce::var (object);
    }

    [[nodiscard]] static bool entryFromVar (const juce::var& entryVar, Entry& outEntry, gc::String& outReason)
    {
        auto* object = entryVar.getDynamicObject();
        const gc::String op = object != nullptr ? fromToolkitText (object->getProperty ("op").toString()) : gc::String();
        if (op.isEmpty())
        {
            outReason = "a history entry has no op tag";
            return false;
        }

        CommandPair pair;
        if (! makeCommandPairFromRecord (op, object->getProperty ("record"), pair, outReason))
            return false;

        outEntry.forward = std::move (pair.forward);
        outEntry.inverse = std::move (pair.inverse);
        return true;
    }

    project::ProjectDoc& doc;
    QuiescenceGate gate_;
    std::deque<Entry> undoEntries_;
    std::deque<Entry> redoEntries_;
    std::uint64_t totalCommands_ = 0;
};
} // namespace gc::core::undo

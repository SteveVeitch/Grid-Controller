#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "undo/UndoCommand.h"

// Transport commands: tempo (story 3) and the capture tier (story 8).

namespace gc::core::undo
{
// Story 3 commands over the project doc: tempo, mixer move, track add/remove.
// Story 4 adds the asset add/remove pair. Story 8 adds the capture tier's
// SetCaptureTierCommand (the SetTempoCommand clone). Each carries the
// pre/post slice it mutates — an inverse diff, not a replay log — and
// serialises that slice for the persisted history (the container carries the
// bounded stack so a crash-restore keeps undo working).
//
// Every apply() verifies that the doc still matches the recorded pre-state and
// refuses visibly otherwise: the doc is the single source of truth and a diff
// that no longer applies must never guess.
class SetTempoCommand final : public UndoCommand
{
public:
    SetTempoCommand (int beforeMilliBpm, int afterMilliBpm)
        : before (beforeMilliBpm), after (afterMilliBpm) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String::formatted ("set tempo to %d.%03d BPM", after / 1000, after % 1000);
    }

    [[nodiscard]] juce::String op() const override { return "setTempo"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (doc.tempoMilliBpm != before)
        {
            outReason = juce::String ("the doc's tempo (") + juce::String (doc.tempoMilliBpm) + ") no longer matches the recorded pre-state (" + juce::String (before) + ")";
            return nullptr;
        }
        if (after < kMinPersistedTempoMilliBpm)
        {
            outReason = juce::String ("refused tempo ") + juce::String (after) + ": the persisted tempo must be a positive integer";
            return nullptr;
        }
        doc.tempoMilliBpm = after;
        return std::make_unique<SetTempoCommand> (after, before); // the exact inverse
    }

private:
    int before;
    int after;
};

//==============================================================================
// Story 8 (AD-10/AD-22): the capture tier's ONE undoable command — a
// SetTempoCommand clone: explicit before/after, pre-state verification, the
// tier-set check through the loader's ONE rule (isValidCaptureVelocity —
// refusals name the locked tiers), and the exact inverse. It never moves
// project state beyond the tier field (changing the tier never alters
// anything recorded — velocity-model.md §1).
//==============================================================================
class SetCaptureTierCommand final : public UndoCommand
{
public:
    SetCaptureTierCommand (int beforeVelocity, int afterVelocity)
        : before (beforeVelocity), after (afterVelocity) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set capture tier to ") + juce::String (after);
    }

    [[nodiscard]] juce::String op() const override { return "setCaptureTier"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (doc.captureVelocity != before)
        {
            outReason = juce::String ("the doc's capture tier (") + juce::String (doc.captureVelocity)
                            + ") no longer matches the recorded pre-state (" + juce::String (before) + ")";
            return nullptr;
        }
        if (! project::isValidCaptureVelocity (after, outReason))
        {
            outReason = "refused capture tier: " + outReason;
            return nullptr;
        }
        doc.captureVelocity = after;
        return std::make_unique<SetCaptureTierCommand> (after, before); // the exact inverse
    }

private:
    int before;
    int after;
};
} // namespace gc::core::undo

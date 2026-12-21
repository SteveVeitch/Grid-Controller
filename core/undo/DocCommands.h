#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "undo/UndoCommand.h"

namespace gc::core::undo
{
namespace
{
// The persisted-value ranges the load codec enforces (ProjectDoc) — commands and
// restored records must enforce the very same ones, or a command could produce a
// doc this build's own loader refuses.
constexpr int kMinTempoMilliBpm = 1;      // tempo is a positive integer
constexpr int kMinLevelPercent = 0;       // level 0..1000
constexpr int kMaxLevelPercent = 1000;
constexpr int kMinPan = -100;             // pan -100..100
constexpr int kMaxPan = 100;
} // namespace

// The lenient rebuild version used by the persisted-history factory and the
// story-20 preset state codec: absent story-12 keys read the migrated defaults;
// present keys parse strictly.
constexpr int kHistoryRecordLenientVersion = 6;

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
        if (after < kMinTempoMilliBpm)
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

//==============================================================================
// Story 9 (AD-10/AD-22/AD-24): the pattern's commands — steps, the velocity
// lane, pattern length and swing are PROJECT state (doc + container v5). Every
// gesture is exactly ONE undoable command: an explicit target end-state, the
// pre-state verified on apply, the exact inverse, and the persisted-range
// rules through the ONE pattern validators (ProjectDoc.h's
// isValidPatternStep/isValidPattern — the same rules the loader enforces, so a
// command can never produce a doc this build's own loader refuses). An
// identity edit is refused (the SetPadProgramCommand precedent).
//
// Story 12 (CAP-7): the command's record identity is (bank, pad, step, NOTE)
// — a chord on one pad is several note-keyed records on the same slot, and a
// note-qualified command moves exactly one of them. A drum record's note is
// the kNoteUnset sentinel. The canonical insertion order extends with the
// note (step, bank, pad, note), so a removal's undo is state-identical.
//==============================================================================
class SetStepCommand final : public UndoCommand
{
public:
    // One step slot: present + the authored record, or absent (the slot is
    // empty — no record persists for it).
    struct Slot
    {
        bool present = false;
        project::PatternStep step;

        bool operator== (const Slot& other) const
        {
            return present == other.present && (! present || step == other.step);
        }
    };

    // The factory constructor: the record identity's note. The before/after
    // records must carry the same note (the command moves ONE note-qualified
    // record) — the apply verifies it.
    SetStepCommand (int bankIn, int padIn, int stepIndexIn, int noteIn, Slot beforeSlotIn, Slot afterSlotIn)
        : bank (bankIn), pad (padIn), stepIndex (stepIndexIn), note (noteIn),
          before (std::move (beforeSlotIn)), after (std::move (afterSlotIn)) {}

    // The drum-path convenience form (the story-9 signature, unchanged call
    // shape): the note is the kNoteUnset sentinel — the records must then
    // carry the sentinel too (apply refuses a mismatch, so a drum command can
    // never move a note-keyed record).
    SetStepCommand (int bankIn, int padIn, int stepIndexIn, Slot beforeSlotIn, Slot afterSlotIn)
        : SetStepCommand (bankIn, padIn, stepIndexIn, gc::core::kNoteUnset, std::move (beforeSlotIn), std::move (afterSlotIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set step ") + juce::String (bank) + "/" + juce::String (pad)
             + " step " + juce::String (stepIndex) + " note " + juce::String (note)
             + (after.present ? juce::String (" (velocity ") + juce::String (after.step.velocity) + juce::String (")")
                              : juce::String (" (removed)"));
    }

    [[nodiscard]] juce::String op() const override { return "setStep"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("bank", bank);
        object->setProperty ("pad", pad);
        object->setProperty ("step", stepIndex);
        object->setProperty ("note", note);
        // Absent slots write NO key (the empty slot's reading); present slots
        // carry the full step record.
        if (before.present)
            object->setProperty ("before", project::patternStepToVar (before.step));
        if (after.present)
            object->setProperty ("after", project::patternStepToVar (after.step));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank
            || stepIndex < 0 || stepIndex >= gc::core::kMaxPatternLength)
        {
            outReason = juce::String ("refused step: bank/pad/step ") + juce::String (bank) + "/"
                            + juce::String (pad) + "/" + juce::String (stepIndex)
                            + " is outside 0.." + juce::String (gc::core::kPadBanks - 1)
                            + "/0.." + juce::String (gc::core::kPadsPerBank - 1)
                            + "/0.." + juce::String (gc::core::kMaxPatternLength - 1);
            return nullptr;
        }
        if (note != gc::core::kNoteUnset && (note < gc::core::kMinNote || note > gc::core::kMaxNote))
        {
            outReason = juce::String ("refused step: note ") + juce::String (note)
                            + " is neither the drum sentinel (" + juce::String (gc::core::kNoteUnset)
                            + ") nor a key inside " + juce::String (gc::core::kMinNote) + ".." + juce::String (gc::core::kMaxNote);
            return nullptr;
        }
        if (after.present && ! project::isValidPatternStep (after.step, outReason))
        {
            outReason = "refused step: " + outReason;
            return nullptr;
        }
        // The records must carry the command's OWN note (a note-qualified
        // command moves one note-keyed record; a mismatched record would
        // apply a foreign note).
        for (const auto* slot : { &before, &after })
            if (slot->present && slot->step.note != note)
            {
                outReason = juce::String ("refused step: the record's note (") + juce::String (slot->step.note)
                                + ") does not match the command's note (" + juce::String (note) + ")";
                return nullptr;
            }
        // An identity command (before == after, including absent == absent) is
        // refused before anything moves: re-tapping a programmed slot must not
        // push a no-op undo entry or persist a no-op record (the
        // SetPadProgramCommand precedent).
        if (before == after)
        {
            outReason = juce::String ("refused step: bank ") + juce::String (bank) + " pad " + juce::String (pad)
                            + " step " + juce::String (stepIndex) + " note " + juce::String (note)
                            + ": the before and after steps are identical (a no-op is not a command)";
            return nullptr;
        }

        // Pre-state verification: the slot's NOTE-QUALIFIED record must match
        // the recorded one (both absent = the slot carries no record for this
        // note). A duplicate record for one note-qualified key is malformed
        // too — the doc invariant is at most one record per (bank, pad, step,
        // note) (the ONE validator maintains it; belt and braces here).
        int currentIndex = -1;
        int duplicateCount = 0;
        auto& steps = doc.pattern.steps;
        for (std::size_t i = 0; i < steps.size(); ++i)
            if (steps[i].bank == bank && steps[i].pad == pad && steps[i].step == stepIndex
                && steps[i].note == note)
            {
                if (currentIndex >= 0)
                    ++duplicateCount;
                else
                    currentIndex = (int) i;
            }
        if (duplicateCount > 0)
        {
            outReason = juce::String ("the doc carries duplicate step records for bank ") + juce::String (bank)
                            + " pad " + juce::String (pad) + " step " + juce::String (stepIndex)
                            + " note " + juce::String (note);
            return nullptr;
        }
        const bool currentPresent = currentIndex >= 0;
        if (currentPresent != before.present
            || (currentPresent && ! (steps[(std::size_t) currentIndex] == before.step)))
        {
            outReason = juce::String ("step ") + juce::String (bank) + "/" + juce::String (pad)
                            + " step " + juce::String (stepIndex) + " note " + juce::String (note)
                            + " no longer matches the recorded pre-state";
            return nullptr;
        }

        // The persisted step-record budget: adding a record to a full pattern
        // is refused with the numbers (AD-5), before anything moves.
        if (after.present && ! currentPresent && steps.size() >= (std::size_t) gc::core::kMaxPatternSteps)
        {
            outReason = juce::String ("refused step: the pattern carries ")
                            + juce::String ((int) steps.size()) + " step records, at the "
                            + juce::String ((int) gc::core::kMaxPatternSteps) + "-record budget";
            return nullptr;
        }

        // The mutation: erase / replace / insert in the doc's canonical
        // (step, bank, pad, note) order — a removal's undo is state-identical,
        // not just entry-identical.
        if (currentPresent)
            steps.erase (steps.begin() + currentIndex);
        if (after.present)
        {
            auto insertionPoint = steps.begin();
            while (insertionPoint != steps.end()
                   && (insertionPoint->step < stepIndex
                       || (insertionPoint->step == stepIndex
                           && (insertionPoint->bank < bank
                               || (insertionPoint->bank == bank
                                   && (insertionPoint->pad < pad
                                       || (insertionPoint->pad == pad && insertionPoint->note < note)))))))
                ++insertionPoint;
            steps.insert (insertionPoint, after.step);
        }

        return std::make_unique<SetStepCommand> (bank, pad, stepIndex, note, after, before);   // the exact inverse
    }

private:
    int bank;
    int pad;
    int stepIndex;
    int note;       // story 12: the record identity's note (kNoteUnset for drums)
    Slot before;    // the verified pre-state (absent = the slot is empty)
    Slot after;     // the target end-state (absent = the slot is empty)
};

//==============================================================================
// SetStepNoteCommand (epic-1 retro A1 / F11): a melodic record's NOTE MOVE.
// The record identity is (bank, pad, step, note), so a move changes the
// identity itself: one SetStepCommand cannot express it (its slots carry ONE
// note) and two would be two undo entries. ONE command: the record is read at
// apply time (every authored field carried verbatim), the source key must be
// present and the target key absent (the doc's uniqueness rule), and the
// exact inverse swaps the two notes.
//==============================================================================
class SetStepNoteCommand final : public UndoCommand
{
public:
    SetStepNoteCommand (int bankIn, int padIn, int stepIndexIn, int noteIn, int newNoteIn)
        : bank (bankIn), pad (padIn), stepIndex (stepIndexIn), note (noteIn), newNote (newNoteIn) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("move step ") + juce::String (bank) + "/" + juce::String (pad)
             + " step " + juce::String (stepIndex) + " note " + juce::String (note)
             + " -> " + juce::String (newNote);
    }

    [[nodiscard]] juce::String op() const override { return "setStepNote"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("bank", bank);
        object->setProperty ("pad", pad);
        object->setProperty ("step", stepIndex);
        object->setProperty ("note", note);        // the source key
        object->setProperty ("newNote", newNote);  // the target key
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank
            || stepIndex < 0 || stepIndex >= gc::core::kMaxPatternLength)
        {
            outReason = juce::String ("refused note move: bank/pad/step ") + juce::String (bank) + "/"
                            + juce::String (pad) + "/" + juce::String (stepIndex)
                            + " is outside 0.." + juce::String (gc::core::kPadBanks - 1)
                            + "/0.." + juce::String (gc::core::kPadsPerBank - 1)
                            + "/0.." + juce::String (gc::core::kMaxPatternLength - 1);
            return nullptr;
        }
        for (const int which : { note, newNote })
            if (which < gc::core::kMinNote || which > gc::core::kMaxNote)
            {
                outReason = juce::String ("refused note move: note ") + juce::String (which)
                                + " is not a key inside " + juce::String (gc::core::kMinNote)
                                + ".." + juce::String (gc::core::kMaxNote)
                                + " (a drum record has no note to move)";
                return nullptr;
            }
        if (note == newNote)
        {
            outReason = juce::String ("refused note move: bank ") + juce::String (bank) + " pad " + juce::String (pad)
                            + " step " + juce::String (stepIndex) + " note " + juce::String (note)
                            + " -> " + juce::String (newNote)
                            + ": the source and target notes are identical (a no-op is not a command)";
            return nullptr;
        }

        auto& steps = doc.pattern.steps;
        int sourceIndex = -1;
        int duplicateCount = 0;
        bool targetExists = false;
        for (std::size_t i = 0; i < steps.size(); ++i)
        {
            if (steps[i].bank == bank && steps[i].pad == pad && steps[i].step == stepIndex)
            {
                if (steps[i].note == note)
                {
                    if (sourceIndex >= 0)
                        ++duplicateCount;
                    else
                        sourceIndex = (int) i;
                }
                else if (steps[i].note == newNote)
                {
                    targetExists = true;
                }
            }
        }
        if (duplicateCount > 0)
        {
            outReason = juce::String ("the doc carries duplicate step records for bank ") + juce::String (bank)
                            + " pad " + juce::String (pad) + " step " + juce::String (stepIndex)
                            + " note " + juce::String (note);
            return nullptr;
        }
        if (sourceIndex < 0)
        {
            outReason = juce::String ("step ") + juce::String (bank) + "/" + juce::String (pad)
                            + " step " + juce::String (stepIndex) + " note " + juce::String (note)
                            + " no longer matches the recorded pre-state (no record at the source note)";
            return nullptr;
        }
        if (targetExists)
        {
            outReason = juce::String ("refused note move: the key ") + juce::String (newNote)
                            + " already carries a record at step " + juce::String (stepIndex);
            return nullptr;
        }

        auto moved = steps[(std::size_t) sourceIndex];
        moved.note = newNote;
        if (! project::isValidPatternStep (moved, outReason))
        {
            outReason = "refused note move: " + outReason;
            return nullptr;
        }

        steps.erase (steps.begin() + sourceIndex);
        auto insertionPoint = steps.begin();
        while (insertionPoint != steps.end()
               && (insertionPoint->step < stepIndex
                   || (insertionPoint->step == stepIndex
                       && (insertionPoint->bank < bank
                           || (insertionPoint->bank == bank
                               && (insertionPoint->pad < pad
                                   || (insertionPoint->pad == pad && insertionPoint->note < newNote)))))))
            ++insertionPoint;
        steps.insert (insertionPoint, moved);

        return std::make_unique<SetStepNoteCommand> (bank, pad, stepIndex, newNote, note);   // the exact inverse
    }

private:
    int bank;
    int pad;
    int stepIndex;
    int note;       // the source key's note
    int newNote;    // the target key's note
};

//==============================================================================
// SetPatternLengthCommand / SetSwingCommand (AD-10): the pattern-shape pair —
// SetTempoCommand clones over the ONE persisted ranges (1..64 steps, 50..100
// %). Neither command touches step records: a slot ≥ the new length is a
// dormant record (the per-step rule validates the persisted slot range), so a
// length change never loses authored data.
//==============================================================================
class SetPatternLengthCommand final : public UndoCommand
{
public:
    SetPatternLengthCommand (int beforeSteps, int afterSteps)
        : before (beforeSteps), after (afterSteps) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set pattern length to ") + juce::String (after);
    }

    [[nodiscard]] juce::String op() const override { return "setPatternLength"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (doc.pattern.length != before)
        {
            outReason = juce::String ("the doc's pattern length (") + juce::String (doc.pattern.length)
                            + ") no longer matches the recorded pre-state (" + juce::String (before) + ")";
            return nullptr;
        }
        if (after < gc::core::kMinPatternLength || after > gc::core::kMaxPatternLength)
        {
            outReason = juce::String ("refused pattern length ") + juce::String (after)
                            + ": the persisted length must be inside "
                            + juce::String (gc::core::kMinPatternLength) + ".." + juce::String (gc::core::kMaxPatternLength);
            return nullptr;
        }
        doc.pattern.length = after;
        return std::make_unique<SetPatternLengthCommand> (after, before);   // the exact inverse
    }

private:
    int before;
    int after;
};

class SetSwingCommand final : public UndoCommand
{
public:
    SetSwingCommand (int beforePercent, int afterPercent)
        : before (beforePercent), after (afterPercent) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set pattern swing to ") + juce::String (after) + "%";
    }

    [[nodiscard]] juce::String op() const override { return "setSwing"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (doc.pattern.swing != before)
        {
            outReason = juce::String ("the doc's pattern swing (") + juce::String (doc.pattern.swing)
                            + ") no longer matches the recorded pre-state (" + juce::String (before) + ")";
            return nullptr;
        }
        if (after < gc::core::kMinSwingPercent || after > gc::core::kMaxSwingPercent)
        {
            outReason = juce::String ("refused swing ") + juce::String (after)
                            + ": the persisted swing must be inside "
                            + juce::String (gc::core::kMinSwingPercent) + ".." + juce::String (gc::core::kMaxSwingPercent);
            return nullptr;
        }
        doc.pattern.swing = after;
        return std::make_unique<SetSwingCommand> (after, before);   // the exact inverse
    }

private:
    int before;
    int after;
};

//==============================================================================
// Story 10 (AD-10/AD-22): the count-in bars and the quantise strength — the
// capture-tier per-field template (SetTempo/SetSwing clones over the ONE
// persisted ranges in Constants.h's story-10 section, read directly here the
// SetPatternLength/SetSwing precedent: one persisted range, one home in
// Constants.h, read everywhere). Neither command touches anything else.
//==============================================================================
class SetCountInBarsCommand final : public UndoCommand
{
public:
    SetCountInBarsCommand (int beforeBars, int afterBars)
        : before (beforeBars), after (afterBars) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set count-in bars to ") + juce::String (after);
    }

    [[nodiscard]] juce::String op() const override { return "setCountInBars"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (doc.countInBars != before)
        {
            outReason = juce::String ("the doc's count-in bars (") + juce::String (doc.countInBars)
                            + ") no longer matches the recorded pre-state (" + juce::String (before) + ")";
            return nullptr;
        }
        if (after < gc::core::kMinCountInBars || after > gc::core::kMaxCountInBars)
        {
            outReason = juce::String ("refused count-in bars ") + juce::String (after)
                            + ": the persisted count-in must be inside "
                            + juce::String (gc::core::kMinCountInBars) + ".." + juce::String (gc::core::kMaxCountInBars);
            return nullptr;
        }
        // An identity command (before == after) is refused before anything
        // moves: no no-op undo entry, no no-op persisted record (the
        // SetStepCommand's identity rule).
        if (before == after)
        {
            outReason = juce::String ("refused count-in bars ") + juce::String (after)
                            + ": the before and after values are identical (a no-op is not a command)";
            return nullptr;
        }
        doc.countInBars = after;
        return std::make_unique<SetCountInBarsCommand> (after, before);   // the exact inverse
    }

private:
    int before;
    int after;
};

class SetQuantiseStrengthCommand final : public UndoCommand
{
public:
    SetQuantiseStrengthCommand (int beforePercent, int afterPercent)
        : before (beforePercent), after (afterPercent) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set quantise strength to ") + juce::String (after) + "%";
    }

    [[nodiscard]] juce::String op() const override { return "setQuantiseStrength"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (doc.quantiseStrength != before)
        {
            outReason = juce::String ("the doc's quantise strength (") + juce::String (doc.quantiseStrength)
                            + ") no longer matches the recorded pre-state (" + juce::String (before) + ")";
            return nullptr;
        }
        if (after < gc::core::kMinQuantiseStrength || after > gc::core::kMaxQuantiseStrength)
        {
            outReason = juce::String ("refused quantise strength ") + juce::String (after)
                            + ": the persisted strength must be inside "
                            + juce::String (gc::core::kMinQuantiseStrength) + ".." + juce::String (gc::core::kMaxQuantiseStrength);
            return nullptr;
        }
        // An identity command (before == after) is refused before anything
        // moves: no no-op undo entry, no no-op persisted record (the
        // SetStepCommand's identity rule).
        if (before == after)
        {
            outReason = juce::String ("refused quantise strength ") + juce::String (after)
                            + ": the before and after values are identical (a no-op is not a command)";
            return nullptr;
        }
        doc.quantiseStrength = after;
        return std::make_unique<SetQuantiseStrengthCommand> (after, before);   // the exact inverse
    }

private:
    int before;
    int after;
};

//==============================================================================
// Story 10 (AD-10): the take commit — ONE undoable command carrying every
// recorded hit's slot transition (create or replace). The engine's take
// commit builds the entries from its bounded take table and pushes this once
// on the engine thread (the single doc mutator while running); the commit is
// all-or-nothing against the persisted step-record budget (AD-5: refused with
// the numbers), each after record passes the ONE validator, the pre-state of
// every touched slot is verified, and the exact inverse restores every slot
// simultaneously (a re-hit's replaced record and a new hit's created record
// come back exactly).
//==============================================================================
class CommitTakeCommand final : public UndoCommand
{
public:
    // One recorded slot: the verified pre-state (absent = the slot is empty)
    // and the target end-state (always present — a recorded hit re-arms `on`).
    struct Entry
    {
        int bank = 0;
        int pad = 0;
        int stepIndex = 0;
        int note = gc::core::kNoteUnset;   // story 12: the record identity's note
        SetStepCommand::Slot before;
        SetStepCommand::Slot after;
    };

    explicit CommitTakeCommand (std::vector<Entry> entriesIn)
        : entries (std::move (entriesIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("commit take (") + juce::String ((int) entries.size()) + " record(s))";
    }

    [[nodiscard]] juce::String op() const override { return "commitTake"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        juce::Array<juce::var> entryArray;
        for (const auto& entry : entries)
        {
            auto* entryObject = new juce::DynamicObject();
            entryObject->setProperty ("bank", entry.bank);
            entryObject->setProperty ("pad", entry.pad);
            entryObject->setProperty ("step", entry.stepIndex);
            entryObject->setProperty ("note", entry.note);   // story 12: the record identity's note
            if (entry.before.present)
                entryObject->setProperty ("before", project::patternStepToVar (entry.before.step));
            if (entry.after.present)
                entryObject->setProperty ("after", project::patternStepToVar (entry.after.step));
            entryArray.add (juce::var (entryObject));
        }
        object->setProperty ("entries", entryArray);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        // Ranges + the ONE validator + the entries' own slot identities (the
        // setStep record's discipline: a rebuilt command can never produce a
        // doc this build's loader refuses). Story 12: the note joins the
        // identity.
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            const auto& entry = entries[i];
            if (entry.bank < 0 || entry.bank >= gc::core::kPadBanks || entry.pad < 0 || entry.pad >= gc::core::kPadsPerBank
                || entry.stepIndex < 0 || entry.stepIndex >= gc::core::kMaxPatternLength)
            {
                outReason = juce::String ("refused take entry: bank/pad/step ") + juce::String (entry.bank)
                                + "/" + juce::String (entry.pad) + "/" + juce::String (entry.stepIndex)
                                + " is outside 0.." + juce::String (gc::core::kPadBanks - 1)
                                + "/0.." + juce::String (gc::core::kPadsPerBank - 1)
                                + "/0.." + juce::String (gc::core::kMaxPatternLength - 1);
                return nullptr;
            }
            if (entry.note != gc::core::kNoteUnset && (entry.note < gc::core::kMinNote || entry.note > gc::core::kMaxNote))
            {
                outReason = juce::String ("refused take entry: note ") + juce::String (entry.note)
                                + " is neither the drum sentinel (" + juce::String (gc::core::kNoteUnset)
                                + ") nor a key inside " + juce::String (gc::core::kMinNote) + ".." + juce::String (gc::core::kMaxNote);
                return nullptr;
            }
            if (! entry.after.present && ! entry.before.present)
            {
                outReason = juce::String ("refused take entry: bank ") + juce::String (entry.bank)
                                + " pad " + juce::String (entry.pad) + " step " + juce::String (entry.stepIndex)
                                + " carries neither side (an entry must move something)";
                return nullptr;
            }
            for (const auto* side : { &entry.before, &entry.after })
                if (side->present && (side->step.bank != entry.bank || side->step.pad != entry.pad
                                      || side->step.step != entry.stepIndex || side->step.note != entry.note))
                {
                    outReason = juce::String ("the take entry names bank ") + juce::String (side->step.bank)
                                    + " pad " + juce::String (side->step.pad) + " step " + juce::String (side->step.step)
                                    + " note " + juce::String (side->step.note) + " but targets bank "
                                    + juce::String (entry.bank) + " pad " + juce::String (entry.pad)
                                    + " step " + juce::String (entry.stepIndex) + " note " + juce::String (entry.note);
                    return nullptr;
                }
            if (! project::isValidPatternStep (entry.after.step, outReason))
            {
                outReason = "refused take entry: " + outReason;
                return nullptr;
            }
            // An identity entry is a no-op — the engine's commit builder filters
            // these (a re-hit that lands identically); a record that still
            // carries one is malformed.
            if (entry.before == entry.after)
            {
                outReason = juce::String ("refused take entry: bank ") + juce::String (entry.bank)
                                + " pad " + juce::String (entry.pad) + " step " + juce::String (entry.stepIndex)
                                + ": the before and after steps are identical (a no-op is not a command)";
                return nullptr;
            }
            for (std::size_t j = 0; j < i; ++j)
                if (entries[j].bank == entry.bank && entries[j].pad == entry.pad
                    && entries[j].stepIndex == entry.stepIndex && entries[j].note == entry.note)
                {
                    outReason = juce::String ("the take record carries a duplicate entry for bank ")
                                    + juce::String (entry.bank) + " pad " + juce::String (entry.pad)
                                    + " step " + juce::String (entry.stepIndex) + " note " + juce::String (entry.note);
                    return nullptr;
                }
        }

        // Pre-state verification + the all-or-nothing budget: the mutation
        // happens only after every entry's before is confirmed and the whole
        // commit fits the persisted budget (AD-5, refused with the numbers).
        int adds = 0;
        for (const auto& entry : entries)
        {
            const int currentIndex = findSlotIndex (doc, entry.bank, entry.pad, entry.stepIndex, entry.note);
            const bool currentPresent = currentIndex >= 0;
            if (currentPresent != entry.before.present
                || (currentPresent && ! (doc.pattern.steps[(std::size_t) currentIndex] == entry.before.step)))
            {
                outReason = juce::String ("slot ") + juce::String (entry.bank) + "/" + juce::String (entry.pad)
                                + " step " + juce::String (entry.stepIndex)
                                + " no longer matches the recorded pre-state";
                return nullptr;
            }
            if (! entry.before.present)
                ++adds;
        }
        if ((int) doc.pattern.steps.size() + adds > (int) gc::core::kMaxPatternSteps)
        {
            outReason = juce::String ("refused take commit: the pattern carries ")
                            + juce::String ((int) doc.pattern.steps.size()) + " records and the take would add "
                            + juce::String (adds) + ", above the "
                            + juce::String ((int) gc::core::kMaxPatternSteps) + "-record budget";
            return nullptr;
        }

        // The mutation: erase every touched slot's current record, then insert
        // the afters in the doc's canonical (step, bank, pad, note) order —
        // the inverse is state-identical, not just entry-identical.
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            const int currentIndex = findSlotIndex (doc, entries[i].bank, entries[i].pad, entries[i].stepIndex, entries[i].note);
            if (currentIndex >= 0)
                doc.pattern.steps.erase (doc.pattern.steps.begin() + currentIndex);
        }
        std::vector<const Entry*> ordered;
        ordered.reserve (entries.size());
        for (const auto& entry : entries)
            ordered.push_back (&entry);
        for (std::size_t i = 1; i < ordered.size(); ++i)   // insertion sort (entries ≤ 512)
            for (std::size_t j = i; j > 0; --j)
            {
                const Entry* a = ordered[j - 1];
                const Entry* b = ordered[j];
                if (a->stepIndex < b->stepIndex
                    || (a->stepIndex == b->stepIndex
                        && (a->bank < b->bank || (a->bank == b->bank
                                                  && (a->pad < b->pad
                                                      || (a->pad == b->pad && a->note <= b->note))))))
                    break;
                std::swap (ordered[j - 1], ordered[j]);
            }
        for (const Entry* entry : ordered)
        {
            if (! entry->after.present)
                continue;   // the inverse's removal side: the slot ends empty
            auto insertionPoint = doc.pattern.steps.begin();
            while (insertionPoint != doc.pattern.steps.end()
                   && (insertionPoint->step < entry->stepIndex
                       || (insertionPoint->step == entry->stepIndex
                           && (insertionPoint->bank < entry->bank
                               || (insertionPoint->bank == entry->bank
                                   && (insertionPoint->pad < entry->pad
                                       || (insertionPoint->pad == entry->pad && insertionPoint->note < entry->note)))))))
                ++insertionPoint;
            doc.pattern.steps.insert (insertionPoint, entry->after.step);
        }

        // The exact inverse: every slot's opposite transition, in one command.
        std::vector<Entry> inverseEntries;
        inverseEntries.reserve (entries.size());
        for (const auto& entry : entries)
        {
            Entry inverseEntry;
            inverseEntry.bank = entry.bank;
            inverseEntry.pad = entry.pad;
            inverseEntry.stepIndex = entry.stepIndex;
            inverseEntry.note = entry.note;
            inverseEntry.before = entry.after;
            inverseEntry.after = entry.before;
            inverseEntries.push_back (std::move (inverseEntry));
        }
        return std::make_unique<CommitTakeCommand> (std::move (inverseEntries));
    }

private:
    // The doc's current record's index for one note-qualified slot (-1 =
    // empty). The erase-by-index keeps the mutation order-agnostic.
    static int findSlotIndex (project::ProjectDoc& doc, int bank, int pad, int stepIndex, int note)
    {
        for (std::size_t i = 0; i < doc.pattern.steps.size(); ++i)
            if (doc.pattern.steps[i].bank == bank && doc.pattern.steps[i].pad == pad
                && doc.pattern.steps[i].step == stepIndex && doc.pattern.steps[i].note == note)
                return (int) i;
        return -1;
    }

    std::vector<Entry> entries;
};

//==============================================================================
// Story 20 (CAP-16, post-v1): apply a genre/subgenre step preset.
//
// ONE undoable command writes the preset's length, swing, native tempo and the
// SELECTED bank's pattern records. It is deliberately not a chain of four
// existing commands (that would be four history entries). The command carries
// the exact before/after slice it mutates — an inverse diff, never a replay
// log — and verifies the pre-state on apply: the doc's length/swing/tempo and
// the target bank's records must still match. Owner decision 2026-12-14: the
// bank's records include note-keyed (melodic) records — a preset resets the
// WHOLE selected bank's pattern (its per-step LEN/offsets included), so stale
// recorded melodic records cannot outlive the preset. Every other bank is
// preserved by construction.
//
// Epic-1 retro A6 (F5): a state's records are bounded by the ONE per-step rule
// (isValidPatternStep: the PERSISTED slot range 0..kMaxPatternLength-1), never
// by the state's own length. Either state may hold DORMANT records (slot >= the
// state's length — legal doc state): the before-state because the bank carried
// them, the after-state because the inverse restores them. The preset OUTPUT's
// containment (step < preset.length) is the table's build gate, not this rule.
//==============================================================================
class ApplyStepPresetCommand final : public UndoCommand
{
public:
    struct State
    {
        int length = gc::core::kDefaultPatternLength;
        int swing = gc::core::kDefaultSwingPercent;
        int tempoMilliBpm = gc::core::kDefaultTempoMilliBpm;
        std::vector<project::PatternStep> bankSteps;   // ALL target-bank records (drum + note-keyed), doc order

        bool operator== (const State&) const = default;
    };

    ApplyStepPresetCommand (int bankIn, State beforeIn, State afterIn)
        : bank (bankIn), before (std::move (beforeIn)), after (std::move (afterIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("apply step preset to bank ") + juce::String (bank)
               + " (" + juce::String ((int) after.bankSteps.size()) + " step(s), "
               + juce::String (after.tempoMilliBpm / 1000) + "." + juce::String::formatted ("%03d", after.tempoMilliBpm % 1000)
               + " BPM)";
    }

    [[nodiscard]] juce::String op() const override { return "applyStepPreset"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("bank", bank);
        object->setProperty ("before", stateToVar (before));
        object->setProperty ("after", stateToVar (after));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks)
        {
            outReason = juce::String ("refused step preset: bank ") + juce::String (bank)
                            + " is outside 0.." + juce::String (gc::core::kPadBanks - 1);
            return nullptr;
        }
        if (! validScalars (after, outReason) || ! validScalars (before, outReason))
        {
            outReason = "refused step preset: " + outReason;
            return nullptr;
        }
        if (! validBankSteps (bank, after, outReason) || ! validBankSteps (bank, before, outReason))
        {
            outReason = "refused step preset: " + outReason;
            return nullptr;
        }
        if (before == after)
        {
            outReason = "refused step preset: the recorded before and after states are identical (a no-op is not a command)";
            return nullptr;
        }

        // The pre-state: the doc must still be exactly what the command recorded.
        if (doc.pattern.length != before.length || doc.pattern.swing != before.swing
            || doc.tempoMilliBpm != before.tempoMilliBpm)
        {
            outReason = juce::String ("refused step preset: the pattern's length/swing or the tempo no longer matches the recorded pre-state");
            return nullptr;
        }
        std::vector<project::PatternStep> currentBank;
        for (const auto& step : doc.pattern.steps)
            if (step.bank == bank)
                currentBank.push_back (step);
        // The shell's mirror is append-ordered (commitStep pushes), the doc is
        // canonical; the pre-state is a SET comparison, so sort copies.
        auto sortCanonical = [] (std::vector<project::PatternStep>& steps)
        {
            std::sort (steps.begin(), steps.end(), [] (const project::PatternStep& a, const project::PatternStep& b)
            {
                if (a.step != b.step) return a.step < b.step;
                if (a.bank != b.bank) return a.bank < b.bank;
                if (a.pad != b.pad) return a.pad < b.pad;
                return a.note < b.note;
            });
        };
        auto currentSorted = currentBank;
        auto beforeSorted = before.bankSteps;
        sortCanonical (currentSorted);
        sortCanonical (beforeSorted);
        if (currentSorted != beforeSorted)
        {
            outReason = juce::String ("refused step preset: bank ") + juce::String (bank)
                            + "'s step records no longer match the recorded pre-state";
            return nullptr;
        }

        // All-or-nothing budget before anything moves (AD-5).
        const int afterTotal = (int) doc.pattern.steps.size() - (int) before.bankSteps.size()
                               + (int) after.bankSteps.size();
        if (afterTotal > (int) gc::core::kMaxPatternSteps)
        {
            outReason = juce::String ("refused step preset: the pattern would carry ") + juce::String (afterTotal)
                            + " records, above the " + juce::String ((int) gc::core::kMaxPatternSteps) + "-record budget";
            return nullptr;
        }

        // The mutation: drop ALL the target bank's records (drum and
        // note-keyed alike), insert the preset's records, and keep the doc's
        // canonical (step, bank, pad, note) order. Every other bank survives
        // untouched.
        std::vector<project::PatternStep> merged;
        merged.reserve ((std::size_t) afterTotal);
        for (const auto& step : doc.pattern.steps)
            if (step.bank != bank)
                merged.push_back (step);
        for (const auto& step : after.bankSteps)
            merged.push_back (step);
        std::sort (merged.begin(), merged.end(), [] (const project::PatternStep& a, const project::PatternStep& b)
        {
            if (a.step != b.step) return a.step < b.step;
            if (a.bank != b.bank) return a.bank < b.bank;
            if (a.pad != b.pad) return a.pad < b.pad;
            return a.note < b.note;
        });
        doc.pattern.steps = std::move (merged);
        doc.pattern.length = after.length;
        doc.pattern.swing = after.swing;
        doc.tempoMilliBpm = after.tempoMilliBpm;

        return std::make_unique<ApplyStepPresetCommand> (bank, after, before);   // the exact inverse
    }

    static juce::var stateToVar (const State& state)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("length", state.length);
        object->setProperty ("swing", state.swing);
        object->setProperty ("tempo", state.tempoMilliBpm);
        juce::Array<juce::var> steps;
        for (const auto& step : state.bankSteps)
            steps.add (project::patternStepToVar (step));
        object->setProperty ("steps", steps);
        return juce::var (object);
    }

    static bool stateFromVar (const juce::var& v, State& out, juce::String& outReason)
    {
        auto* object = v.getDynamicObject();
        if (object == nullptr
            || ! project::detail::varToInt (object->getProperty ("length"), out.length)
            || ! project::detail::varToInt (object->getProperty ("swing"), out.swing)
            || ! project::detail::varToInt (object->getProperty ("tempo"), out.tempoMilliBpm))
        {
            outReason = "the state lacks its integer length/swing/tempo fields";
            return false;
        }
        if (! validScalars (out, outReason))
            return false;
        auto* steps = object->getProperty ("steps").getArray();
        if (steps == nullptr)
        {
            outReason = "the state lacks a steps array";
            return false;
        }
        out.bankSteps.clear();
        out.bankSteps.reserve ((std::size_t) steps->size());
        for (const auto& stepVar : *steps)
        {
            project::PatternStep step;
            if (! project::patternStepFromVar (stepVar, step, outReason, kHistoryRecordLenientVersion))
                return false;
            if (! project::isValidPatternStep (step, outReason))
                return false;
            // Epic-1 retro A6 (F5): records are bounded by the ONE per-step rule
            // (isValidPatternStep: the persisted slot range 0..kMaxPatternLength-1),
            // never by the state's own length — a dormant record (step >= length)
            // is legal doc state and must round-trip through history restore.
            for (const auto& prior : out.bankSteps)
                if (prior.pad == step.pad && prior.step == step.step && prior.note == step.note)
                {
                    outReason = juce::String ("the preset state carries duplicate pad/step/note ")
                                    + juce::String (step.pad) + "/" + juce::String (step.step)
                                    + "/" + juce::String (step.note);
                    return false;
                }
            out.bankSteps.push_back (step);
        }
        return true;
    }

private:
    static bool validScalars (const State& state, juce::String& outReason)
    {
        if (state.length < gc::core::kMinPatternLength || state.length > gc::core::kMaxPatternLength)
        {
            outReason = juce::String ("the length ") + juce::String (state.length) + " is outside "
                            + juce::String (gc::core::kMinPatternLength) + ".." + juce::String (gc::core::kMaxPatternLength);
            return false;
        }
        if (state.swing < gc::core::kMinSwingPercent || state.swing > gc::core::kMaxSwingPercent)
        {
            outReason = juce::String ("the swing ") + juce::String (state.swing) + " is outside "
                            + juce::String (gc::core::kMinSwingPercent) + ".." + juce::String (gc::core::kMaxSwingPercent);
            return false;
        }
        if (state.tempoMilliBpm < kMinTempoMilliBpm)
        {
            outReason = juce::String ("the tempo ") + juce::String (state.tempoMilliBpm)
                            + " is not a positive integer";
            return false;
        }
        return true;
    }

    static bool validBankSteps (int bank, const State& state, juce::String& outReason)
    {
        for (const auto& step : state.bankSteps)
        {
            if (! project::isValidPatternStep (step, outReason))
                return false;
            if (step.bank != bank)
            {
                outReason = juce::String ("a preset step names bank ") + juce::String (step.bank)
                                + " but the command targets bank " + juce::String (bank);
                return false;
            }
            // The slot bound is the ONE per-step rule above (isValidPatternStep:
            // 0..kMaxPatternLength-1), not the state's own length: either state
            // may hold DORMANT records (step >= length), which are legal doc
            // state (epic-1 retro A6 / F5).
            for (const auto& prior : state.bankSteps)
                if (&prior != &step && prior.step == step.step && prior.pad == step.pad && prior.note == step.note)
                {
                    outReason = juce::String ("the preset state carries duplicate pad/step/note ")
                                    + juce::String (step.pad) + "/" + juce::String (step.step)
                                    + "/" + juce::String (step.note);
                    return false;
                }
        }
        return true;
    }

    int bank;
    State before;
    State after;
};

//==============================================================================
// Story 10 (AD-10, CAP-9's success signal): quantise — ONE undoable command
// moving EVERY record's offset proportionally toward its slot's grid line:
// offset → offset × (1 − strength/100), the strength the doc holds at apply
// time (the owner's quantise-now gesture quantises with the CURRENT strength;
// the command captures it so undo/redo are exact whatever changes later). The
// rounding is divFloor (toward earlier — the swing formula's documented
// rounding), so a 50 % strength sits the note exactly halfway to its line.
// Undo restores the pre-quantise offsets EXACTLY (the lists travel with the
// command, both directions — no recomputation, no drift).
//==============================================================================
class QuantiseCommand final : public UndoCommand
{
public:
    // The fresh forward: apply() reads the doc's strength and current offsets.
    QuantiseCommand() = default;
    // The inverse / the factory-rebuilt form: the exact captured lists (one
    // entry per pattern step record, in the doc's vector order).
    QuantiseCommand (std::vector<std::int64_t> beforeOffsetsIn, std::vector<std::int64_t> afterOffsetsIn, int strengthIn)
        : before (std::move (beforeOffsetsIn)), after (std::move (afterOffsetsIn)), strength (strengthIn) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("quantise (strength ") + juce::String (strength) + "%)";
    }

    [[nodiscard]] juce::String op() const override { return "quantise"; }

    [[nodiscard]] juce::var record() const override
    {
        // record() runs post-apply (the stack serialises pushed commands), so
        // the fresh forward's captured lists are what persist.
        auto* object = new juce::DynamicObject();
        object->setProperty ("strength", strength);
        juce::Array<juce::var> beforeArray;
        for (const auto offset : before)
            beforeArray.add ((juce::int64) offset);
        object->setProperty ("before", beforeArray);
        juce::Array<juce::var> afterArray;
        for (const auto offset : after)
            afterArray.add ((juce::int64) offset);
        object->setProperty ("after", afterArray);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        auto& steps = doc.pattern.steps;
        if (before.empty() && after.empty())
        {
            // The fresh forward: the doc's CURRENT strength and offsets are the
            // command's exact subject (the engine thread is the doc mutator;
            // this reads the committed state).
            strength = doc.quantiseStrength;
            if (strength < gc::core::kMinQuantiseStrength || strength > gc::core::kMaxQuantiseStrength)
            {
                outReason = juce::String ("refused quantise: strength ") + juce::String (strength)
                                + " is outside " + juce::String (gc::core::kMinQuantiseStrength)
                                + ".." + juce::String (gc::core::kMaxQuantiseStrength);
                return nullptr;
            }
            before.resize (steps.size());
            after.resize (steps.size());
            for (std::size_t i = 0; i < steps.size(); ++i)
            {
                before[i] = steps[i].offset;
                // offset → offset × (1 − strength/100), divFloor (toward
                // earlier — the swing formula's rounding, documented once;
                // divFloor handles the negative offsets directly).
                after[i] = divFloor (steps[i].offset * (std::int64_t) (100 - strength), 100);
            }
            bool moved = false;
            for (std::size_t i = 0; i < steps.size(); ++i)
                if (before[i] != after[i])
                {
                    moved = true;
                    break;
                }
            if (! moved)
            {
                // AD-10's identity refusal: strength 0 or no nonzero offset
                // would move nothing — never a no-op undo entry.
                outReason = juce::String ("refused quantise: strength ") + juce::String (strength)
                                + " over " + juce::String ((int) steps.size())
                                + " record(s) would move no offset";
                return nullptr;
            }
        }
        else
        {
            // The inverse / the rebuilt forward: the doc must still carry
            // exactly the recorded pre-state (the same step count, each
            // offset where the capture says it was) — never guessed.
            if (steps.size() != before.size())
            {
                outReason = juce::String ("refused quantise: the pattern carries ")
                                + juce::String ((int) steps.size()) + " records, the recorded pre-state has "
                                + juce::String ((int) before.size());
                return nullptr;
            }
            for (std::size_t i = 0; i < steps.size(); ++i)
                if (steps[i].offset != before[i])
                {
                    outReason = juce::String ("refused quantise: record ") + juce::String ((int) i)
                                    + "'s offset (" + juce::String ((juce::int64) steps[i].offset)
                                    + ") no longer matches the recorded pre-state ("
                                    + juce::String ((juce::int64) before[i]) + ")";
                    return nullptr;
                }
        }

        for (std::size_t i = 0; i < steps.size(); ++i)
            steps[i].offset = after[i];

        auto inverse = std::make_unique<QuantiseCommand> (after, before, strength);   // the exact inverse
        return inverse;
    }

private:
    [[nodiscard]] static std::int64_t divFloor (std::int64_t numerator, std::int64_t denominator) noexcept
    {
        const std::int64_t quotient = numerator / denominator;
        if ((numerator % denominator) != 0 && ((numerator < 0) != (denominator < 0)))
            return quotient - 1;
        return quotient;
    }

    std::vector<std::int64_t> before;   // the pre-quantise offsets (the exact inverse's restore list)
    std::vector<std::int64_t> after;    // the target offsets
    int strength = 0;
};

class SetTrackMixerCommand final : public UndoCommand
{
public:
    SetTrackMixerCommand (std::int64_t trackId, int levelBeforeIn, int panBeforeIn, int levelAfterIn, int panAfterIn)
        : id (trackId), levelBefore (levelBeforeIn), panBefore (panBeforeIn), levelAfter (levelAfterIn), panAfter (panAfterIn) {}

    [[nodiscard]] juce::String label() const override
    {
        return "mixer move on track " + juce::String ((juce::int64) id)
             + " (level " + juce::String (levelBefore) + " -> " + juce::String (levelAfter)
             + ", pan " + juce::String (panBefore) + " -> " + juce::String (panAfter) + ")";
    }

    [[nodiscard]] juce::String op() const override { return "setTrackMixer"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", (juce::int64) id);
        object->setProperty ("level_before", levelBefore);
        object->setProperty ("pan_before", panBefore);
        object->setProperty ("level_after", levelAfter);
        object->setProperty ("pan_after", panAfter);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        for (auto& track : doc.tracks)
        {
            if (track.id != id)
                continue;
            if (track.level != levelBefore || track.pan != panBefore)
            {
                outReason = juce::String ("track ") + juce::String ((juce::int64) id) + " no longer matches the recorded pre-state";
                return nullptr;
            }
            if (levelAfter < kMinLevelPercent || levelAfter > kMaxLevelPercent || panAfter < kMinPan || panAfter > kMaxPan)
            {
                outReason = juce::String ("refused mixer move on track ") + juce::String ((juce::int64) id)
                                + ": level " + juce::String (levelAfter) + " is outside " + juce::String (kMinLevelPercent) + ".." + juce::String (kMaxLevelPercent)
                                + " or pan " + juce::String (panAfter) + " is outside " + juce::String (kMinPan) + ".." + juce::String (kMaxPan);
                return nullptr;
            }
            track.level = levelAfter;
            track.pan = panAfter;
            return std::make_unique<SetTrackMixerCommand> (id, levelAfter, panAfter, levelBefore, panBefore);
        }
        outReason = juce::String ("no track with id ") + juce::String ((juce::int64) id);
        return nullptr;
    }

private:
    std::int64_t id;
    int levelBefore, panBefore, levelAfter, panAfter;
};

//==============================================================================
// Story 13 (AD-10/AD-24): the mixer/effect/routing commands — PROJECT state
// (container v8). Every gesture is exactly ONE undoable command: an explicit
// target end-state, the pre-state verified on apply, the exact inverse, and
// the ONE insert validator (isValidInsertSlot) the loader also enforces. The
// routing change reuses SetPadProgramCommand (the doc's program record IS the
// route's one home); the track-id allocator and the "Track N" name stay the
// shell's derivation (D1/D8) — AddTrackCommand carries the finished track.
//==============================================================================

// The master insert command's target sentinel: the same kNoTrackId the routing
// model uses (a doc track id is never negative, so the target is total).
class SetInsertCommand final : public UndoCommand{
public:
    // target = a doc track id, or kNoTrackId for the master's slots (D6).
    SetInsertCommand (std::int64_t target, int slot, project::InsertSlot beforeIn, project::InsertSlot afterIn)
        : target (target), slot (slot), before (std::move (beforeIn)), after (std::move (afterIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set insert on ") + (target == gc::core::kNoTrackId ? juce::String ("master") : juce::String ("track ") + juce::String ((juce::int64) target))
             + " slot " + juce::String (slot) + " to type " + juce::String (after.type);
    }

    [[nodiscard]] juce::String op() const override { return "setInsert"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("target", (juce::int64) target);
        object->setProperty ("slot", slot);
        object->setProperty ("before", project::insertToVar (before));
        object->setProperty ("after", project::insertToVar (after));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (slot < 0)
        {
            outReason = juce::String ("refused insert: slot ") + juce::String (slot) + " is negative";
            return nullptr;
        }
        project::MasterBus* master = nullptr;
        project::Track* track = nullptr;
        if (target == gc::core::kNoTrackId)
        {
            master = &doc.master;
            if (slot >= gc::core::kMaxMasterInserts)
            {
                outReason = juce::String ("refused insert: master slot ") + juce::String (slot) + " is outside 0.."
                                + juce::String (gc::core::kMaxMasterInserts - 1) + " (the "
                                + juce::String (gc::core::kMaxMasterInserts) + "-slot master budget)";
                return nullptr;
            }
        }
        else
        {
            for (auto& existing : doc.tracks)
                if (existing.id == target)
                {
                    track = &existing;
                    break;
                }
            if (track == nullptr)
            {
                outReason = juce::String ("refused insert: no track with id ") + juce::String ((juce::int64) target);
                return nullptr;
            }
            if (slot >= gc::core::kMaxInsertsPerTrack)
            {
                outReason = juce::String ("refused insert: track slot ") + juce::String (slot) + " is outside 0.."
                                + juce::String (gc::core::kMaxInsertsPerTrack - 1) + " (the "
                                + juce::String (gc::core::kMaxInsertsPerTrack) + "-slot budget)";
                return nullptr;
            }
            // The loader canonicalises the four-slot row; a directly-constructed
            // doc may carry the empty vector — grow it to the budget (the
            // empty slots are the row's untouched defaults).
            while (track->inserts.size() < (std::size_t) gc::core::kMaxInsertsPerTrack)
                track->inserts.push_back (project::InsertSlot {});
        }
        const bool masterSlot = master != nullptr;
        if (! project::isValidInsertSlot (after, masterSlot, outReason)
            || ! project::isValidInsertSlot (before, masterSlot, outReason))
        {
            outReason = "refused insert: " + outReason;
            return nullptr;
        }
        // An identity command (before == after) is refused before anything
        // moves: no no-op undo entry, no no-op persisted record (the
        // SetStepCommand's identity rule).
        if (before == after)
        {
            outReason = "refused insert: the before and after slots are identical (a no-op is not a command)";
            return nullptr;
        }

        project::InsertSlot& current = masterSlot ? master->inserts[(std::size_t) slot] : track->inserts[(std::size_t) slot];
        if (! (current == before))
        {
            outReason = juce::String ("the insert slot ") + juce::String (slot) + " no longer matches the recorded pre-state";
            return nullptr;
        }
        current = after;
        return std::make_unique<SetInsertCommand> (target, slot, after, before);   // the exact inverse
    }

private:
    std::int64_t target;
    int slot;
    project::InsertSlot before;
    project::InsertSlot after;
};

class SetMasterMixerCommand final : public UndoCommand
{
public:
    SetMasterMixerCommand (int beforeLevel, int afterLevel)
        : before (beforeLevel), after (afterLevel) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set master level ") + juce::String (before) + " -> " + juce::String (after);
    }

    [[nodiscard]] juce::String op() const override { return "setMasterMixer"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (doc.master.level != before)
        {
            outReason = juce::String ("the doc's master level (") + juce::String (doc.master.level)
                            + ") no longer matches the recorded pre-state (" + juce::String (before) + ")";
            return nullptr;
        }
        if (after < kMinLevelPercent || after > kMaxLevelPercent)
        {
            outReason = juce::String ("refused master level ") + juce::String (after) + ": outside "
                            + juce::String (kMinLevelPercent) + ".." + juce::String (kMaxLevelPercent);
            return nullptr;
        }
        if (before == after)
        {
            outReason = "refused master level: the before and after values are identical (a no-op is not a command)";
            return nullptr;
        }
        doc.master.level = after;
        return std::make_unique<SetMasterMixerCommand> (after, before);   // the exact inverse
    }

private:
    int before;
    int after;
};

class SetSendCommand final : public UndoCommand
{
public:
    SetSendCommand (std::int64_t trackId, int bus, int beforeAmount, int afterAmount)
        : id (trackId), bus (bus), before (beforeAmount), after (afterAmount) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set send ") + juce::String (bus) + " on track " + juce::String ((juce::int64) id)
             + " " + juce::String (before) + " -> " + juce::String (after);
    }

    [[nodiscard]] juce::String op() const override { return "setSend"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", (juce::int64) id);
        object->setProperty ("bus", bus);
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (bus < 1 || bus > gc::core::kMaxSendBuses)
        {
            outReason = juce::String ("refused send: bus ") + juce::String (bus) + " is outside 1.."
                            + juce::String (gc::core::kMaxSendBuses);
            return nullptr;
        }
        if (after < 0 || after > 127)
        {
            outReason = juce::String ("refused send: amount ") + juce::String (after) + " is outside 0..127";
            return nullptr;
        }
        if (before == after)
        {
            outReason = "refused send: the before and after amounts are identical (a no-op is not a command)";
            return nullptr;
        }
        for (auto& track : doc.tracks)
        {
            if (track.id != id)
                continue;
            // The pre-state: the track's current send entry for this bus must
            // match the recorded one (absent = amount 0). The bus's entry is
            // the doc's one send home; the amount is the only send control (D2).
            int currentAmount = 0;
            int currentIndex = -1;
            for (std::size_t i = 0; i < track.sends.size(); ++i)
                if (track.sends[i].bus == bus)
                {
                    currentIndex = (int) i;
                    currentAmount = track.sends[i].amount;
                    break;
                }
            if (currentAmount != before)
            {
                outReason = juce::String ("track ") + juce::String ((juce::int64) id) + " send bus " + juce::String (bus)
                                + " no longer matches the recorded pre-state";
                return nullptr;
            }
            if (after == 0)
            {
                // Amount 0 means "no send": the entry leaves the doc (the
                // loader's canonical shape — a zero entry never persists).
                if (currentIndex >= 0)
                    track.sends.erase (track.sends.begin() + currentIndex);
            }
            else if (currentIndex >= 0)
            {
                track.sends[(std::size_t) currentIndex].amount = after;
            }
            else
            {
                // Insert in bus order (the doc's canonical send shape).
                auto insertionPoint = track.sends.begin();
                while (insertionPoint != track.sends.end() && insertionPoint->bus < bus)
                    ++insertionPoint;
                track.sends.insert (insertionPoint, project::Send { bus, after });
            }
            return std::make_unique<SetSendCommand> (id, bus, after, before);   // the exact inverse
        }
        outReason = juce::String ("no track with id ") + juce::String ((juce::int64) id);
        return nullptr;
    }

private:
    std::int64_t id;
    int bus;
    int before;
    int after;
};

// The add/remove pair: each is the other's inverse diff, carrying the whole
// track (the exact slice that comes back on undo). AddTrackCommand::apply is
// defined out-of-line below: it mints a RemoveTrackCommand, which must be a
// complete type there (the derived-to-base unique_ptr conversion needs it).
//
// Story 13 (D7): the removal carries the ROUTED pads — every pad whose program
// names the removed track's id as its output falls back to master INSIDE the
// same command, and the single undo restores the track AND its routes exactly
// (removal is never refused for routing reasons). The routes travel as whole
// program records (the pre-removal, still-routed form); the add side restores
// them after the track is back. A record without routed programs (a legacy
// story-3 shape, or a removal with nothing routed) behaves exactly as before.
// The canonical insertion (the CommitTake canonical-order precedent): clips
// id-ascending, spans (startBar, clipId, endBar)-ascending — every mutation
// keeps the doc's vectors canonically ordered, so a command's undo restores
// the EXACT prior state (AD-10; the doc equality is order-sensitive by
// design).
inline void insertClipCanonical (std::vector<project::Clip>& clips, const project::Clip& clip)
{
    auto point = clips.begin();
    while (point != clips.end() && point->id < clip.id)
        ++point;
    clips.insert (point, clip);
}

inline void insertSpanCanonical (std::vector<project::ArrangementSpan>& spans, const project::ArrangementSpan& span)
{
    auto point = spans.begin();
    while (point != spans.end()
           && (point->startBar < span.startBar
               || (point->startBar == span.startBar
                   && (point->clipId < span.clipId
                       || (point->clipId == span.clipId && point->endBar < span.endBar)))))
        ++point;
    spans.insert (point, span);
}

// Story 15 (D1/D11): the regions' canonical order (id-ascending — the clip
// precedent) and the auto-name helper (assign names "Region N" with the
// LOWEST FREE index across all tracks, the D7/D8 clip/track naming
// precedents; the shells call this before constructing AddRegionCommand).
inline void insertRegionCanonical (std::vector<project::AudioRegion>& regions, const project::AudioRegion& region)
{
    auto point = regions.begin();
    while (point != regions.end() && point->id < region.id)
        ++point;
    regions.insert (point, region);
}

[[nodiscard]] inline juce::String nextRegionAutoName (const project::ProjectDoc& doc)
{
    for (int n = 1;; ++n)
    {
        const juce::String candidate = juce::String ("Region ") + juce::String (n);
        bool taken = false;
        for (const auto& region : doc.regions)
            if (region.name == candidate)
            {
                taken = true;
                break;
            }
        if (! taken)
            return candidate;
    }
}

// The assign flow's placement helper (D9 — the pure helpers the shells call,
// the SessionGrid tap-target precedent): the source's stored-rate length →
// project-rate frames (the shared rule's FLOOR — the mint's own conversion),
// and that duration rounded UP to whole bars at the current tempo (a bar =
// 16 sixteenths = floor(rate·240'000 / tempo) samples, the ONE bar-grid
// helper's barStartSamples(1) — no second bar math anywhere).
[[nodiscard]] inline std::int64_t regionSourceFramesAtProjectRate (std::int64_t storedFrames,
                                                                   int storedRateHz, int projectRateHz)
{
    if (storedFrames <= 0 || storedRateHz <= 0 || projectRateHz <= 0)
        return 0;
    return storedFrames * (std::int64_t) projectRateHz / (std::int64_t) storedRateHz;
}

[[nodiscard]] inline int regionLengthBarsForSource (std::int64_t projectRateFrames,
                                                    int rateHz, int tempoMilliBpm)
{
    if (projectRateFrames <= 0 || rateHz <= 0 || tempoMilliBpm <= 0)
        return gc::core::kMinRegionLengthBars;
    const std::int64_t barFrames = ((std::int64_t) rateHz * 240000) / (std::int64_t) tempoMilliBpm;
    if (barFrames <= 0)
        return gc::core::kMinRegionLengthBars;
    return (int) std::min<std::int64_t> ((projectRateFrames + barFrames - 1) / barFrames,
                                         (std::int64_t) gc::core::kMaxArrangementBars);
}

class AddTrackCommand final : public UndoCommand
{
public:
    AddTrackCommand (project::Track trackIn, std::vector<project::PadProgram> routedProgramsIn = {},
                     std::vector<project::Clip> removedClipsIn = {},
                     std::vector<project::ArrangementSpan> removedSpansIn = {},
                     std::vector<project::AudioRegion> removedRegionsIn = {})
        : track (std::move (trackIn)), routedPrograms (std::move (routedProgramsIn)),
          removedClips (std::move (removedClipsIn)), removedSpans (std::move (removedSpansIn)),
          removedRegions (std::move (removedRegionsIn)) {}

    [[nodiscard]] juce::String label() const override { return "add track '" + track.name + "'"; }
    [[nodiscard]] juce::String op() const override { return "addTrack"; }

    [[nodiscard]] juce::var record() const override
    {
        // The story-3 shape when nothing is routed (the legacy reading); the
        // D7 shape wraps it with the routed programs; the story-14 shape adds
        // the clip/span cascade restore; the story-15 shape adds the region
        // cascade restore.
        if (routedPrograms.empty() && removedClips.empty() && removedSpans.empty() && removedRegions.empty())
            return project::trackToVar (track);
        auto* object = new juce::DynamicObject();
        object->setProperty ("track", project::trackToVar (track));
        juce::Array<juce::var> routed;
        for (const auto& program : routedPrograms)
            routed.add (project::programToVar (program));
        object->setProperty ("routedPrograms", routed);
        juce::Array<juce::var> clipArray;
        for (const auto& clip : removedClips)
            clipArray.add (project::clipToVar (clip));
        object->setProperty ("removedClips", clipArray);
        juce::Array<juce::var> spanArray;
        for (const auto& span : removedSpans)
            spanArray.add (project::arrangementSpanToVar (span));
        object->setProperty ("removedSpans", spanArray);
        juce::Array<juce::var> regionArray;
        for (const auto& region : removedRegions)
            regionArray.add (project::regionToVar (region));
        object->setProperty ("removedRegions", regionArray);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    project::Track track;
    std::vector<project::PadProgram> routedPrograms;   // the D7 re-route's restored routes
    std::vector<project::Clip> removedClips;           // story 14: the cascaded clips' restore
    std::vector<project::ArrangementSpan> removedSpans;   // story 14: the cascaded spans' restore
    std::vector<project::AudioRegion> removedRegions;   // story 15: the cascaded regions' restore
};

class RemoveTrackCommand final : public UndoCommand
{
public:
    RemoveTrackCommand (project::Track trackIn, std::vector<project::PadProgram> routedProgramsIn = {},
                        std::vector<project::Clip> removedClipsIn = {},
                        std::vector<project::ArrangementSpan> removedSpansIn = {},
                        std::vector<project::AudioRegion> removedRegionsIn = {})
        : track (std::move (trackIn)), routedPrograms (std::move (routedProgramsIn)),
          removedClips (std::move (removedClipsIn)), removedSpans (std::move (removedSpansIn)),
          removedRegions (std::move (removedRegionsIn)) {}

    [[nodiscard]] juce::String label() const override { return "remove track '" + track.name + "'"; }
    [[nodiscard]] juce::String op() const override { return "removeTrack"; }

    [[nodiscard]] juce::var record() const override
    {
        if (routedPrograms.empty() && removedClips.empty() && removedSpans.empty() && removedRegions.empty())
            return project::trackToVar (track);
        auto* object = new juce::DynamicObject();
        object->setProperty ("track", project::trackToVar (track));
        juce::Array<juce::var> routed;
        for (const auto& program : routedPrograms)
            routed.add (project::programToVar (program));
        object->setProperty ("routedPrograms", routed);
        // Story 14 (D8): the clip/span cascade rides the SAME record — the
        // undo restores track, routes, clips and spans in one command.
        // Story 15 (D11): the track's REGIONS cascade in the same record too.
        juce::Array<juce::var> clipArray;
        for (const auto& clip : removedClips)
            clipArray.add (project::clipToVar (clip));
        object->setProperty ("removedClips", clipArray);
        juce::Array<juce::var> spanArray;
        for (const auto& span : removedSpans)
            spanArray.add (project::arrangementSpanToVar (span));
        object->setProperty ("removedSpans", spanArray);
        juce::Array<juce::var> regionArray;
        for (const auto& region : removedRegions)
            regionArray.add (project::regionToVar (region));
        object->setProperty ("removedRegions", regionArray);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        for (auto it = doc.tracks.begin(); it != doc.tracks.end(); ++it)
        {
            if (it->id != track.id)
                continue;
            if (! (*it == track))
            {
                outReason = juce::String ("track ") + juce::String ((juce::int64) track.id) + " no longer matches the recorded pre-state";
                return nullptr;
            }
            // D7: the routed pads fall back to master in the SAME command. The
            // scan is state-agnostic about WHY (removal is never refused for
            // routing reasons); the pre-removal programs travel with the
            // inverse so one undo restores track + routes exactly.
            std::vector<project::PadProgram> routed;
            for (auto& program : doc.pads)
                if (program.outputTrackId == track.id)
                {
                    routed.push_back (program);
                    program.outputTrackId = gc::core::kNoTrackId;
                }
            // Story 14 (D8): the track's clips and their arrangement spans
            // cascade in the SAME command; the inverse restores all.
            std::vector<project::Clip> clips;
            for (auto clipIt = doc.clips.begin(); clipIt != doc.clips.end();)
            {
                if (clipIt->trackId == track.id)
                {
                    clips.push_back (*clipIt);
                    clipIt = doc.clips.erase (clipIt);
                }
                else
                    ++clipIt;
            }
            std::vector<project::ArrangementSpan> spans;
            for (auto spanIt = doc.arrangement.begin(); spanIt != doc.arrangement.end();)
            {
                bool orphaned = false;
                for (const auto& clip : clips)
                    if (clip.id == spanIt->clipId)
                    {
                        orphaned = true;
                        break;
                    }
                if (orphaned)
                {
                    spans.push_back (*spanIt);
                    spanIt = doc.arrangement.erase (spanIt);
                }
                else
                    ++spanIt;
            }
            // Story 15 (D11): the track's regions cascade in the SAME command;
            // the inverse restores all in one step.
            std::vector<project::AudioRegion> regions;
            for (auto regionIt = doc.regions.begin(); regionIt != doc.regions.end();)
            {
                if (regionIt->trackId == track.id)
                {
                    regions.push_back (*regionIt);
                    regionIt = doc.regions.erase (regionIt);
                }
                else
                    ++regionIt;
            }
            doc.tracks.erase (it);
            // The collected cascade travels with THIS command too: record()
            // runs on the pushed forward (the stack serialises it), so the
            // wrapped record carries the routes/clips/spans/regions the
            // removal collected — the factory rebuild restores all of them.
            routedPrograms = std::move (routed);
            removedClips = std::move (clips);
            removedSpans = std::move (spans);
            removedRegions = std::move (regions);
            return std::make_unique<AddTrackCommand> (track, routedPrograms, removedClips, removedSpans, removedRegions);
        }
        outReason = juce::String ("no track with id ") + juce::String ((juce::int64) track.id);
        return nullptr;
    }

private:
    project::Track track;
    std::vector<project::PadProgram> routedPrograms;   // the D7 re-route's restored routes
    std::vector<project::Clip> removedClips;           // story 14: the cascaded clips
    std::vector<project::ArrangementSpan> removedSpans;   // story 14: the cascaded spans
    std::vector<project::AudioRegion> removedRegions;   // story 15: the cascaded regions
};

inline std::unique_ptr<UndoCommand> AddTrackCommand::apply (project::ProjectDoc& doc, juce::String& outReason)
{
    for (const auto& existing : doc.tracks)
        if (existing.id == track.id)
        {
            outReason = juce::String ("a track with id ") + juce::String ((juce::int64) track.id) + " already exists";
            return nullptr;
        }
    doc.tracks.push_back (track);
    // The D7 routes restore after the track is back (the inverse's pad scans
    // need the track to exist — routing to it was refused while it did not).
    // The post-removal shape is the fallback (outputTrackId = kNoTrackId); the
    // doc must still carry it, then the route comes back.
    for (const auto& routed : routedPrograms)
    {
        auto fallback = routed;
        fallback.outputTrackId = gc::core::kNoTrackId;
        bool found = false;
        for (auto& program : doc.pads)
            if (program.bank == routed.bank && program.pad == routed.pad)
            {
                if (! (program == fallback))
                {
                    outReason = juce::String ("pad ") + juce::String (routed.bank) + "/" + juce::String (routed.pad)
                                    + " no longer matches the recorded post-removal shape; the doc diverged from the recorded pre-state";
                    return nullptr;
                }
                program.outputTrackId = track.id;
                found = true;
                break;
            }
        if (! found)
        {
            outReason = juce::String ("the D7 record names pad ") + juce::String (routed.bank) + "/" + juce::String (routed.pad)
                            + " which carries no doc program";
            return nullptr;
        }
    }
    // Story 14 (D8): the cascaded clips and spans restore after the track is
    // back (their ids must be absent — the removal took them with the
    // track). The restore budgets are checked FIRST, all-or-nothing (AD-5,
    // named with the numbers): the doc must be able to hold the restored
    // clips and spans.
    {
        int trackClips = 0;
        for (const auto& existing : doc.clips)
            if (existing.trackId == track.id)
                ++trackClips;
        if ((int) doc.clips.size() + (int) removedClips.size() > gc::core::kMaxClipsTotal)
        {
            outReason = juce::String ("refused track restore: the doc carries ")
                            + juce::String ((int) doc.clips.size()) + " clips and the restore would add "
                            + juce::String ((int) removedClips.size()) + ", above the "
                            + juce::String (gc::core::kMaxClipsTotal) + "-clip budget (all-or-nothing)";
            return nullptr;
        }
        if (trackClips + (int) removedClips.size() > gc::core::kMaxClipsPerTrack)
        {
            outReason = juce::String ("refused track restore: track id ")
                            + juce::String ((juce::int64) track.id) + " carries "
                            + juce::String (trackClips) + " clips and the restore would add "
                            + juce::String ((int) removedClips.size()) + ", above the "
                            + juce::String (gc::core::kMaxClipsPerTrack) + "-slot budget (all-or-nothing)";
            return nullptr;
        }
        if ((int) doc.arrangement.size() + (int) removedSpans.size() > gc::core::kMaxArrangementSpans)
        {
            outReason = juce::String ("refused track restore: the arrangement carries ")
                            + juce::String ((int) doc.arrangement.size()) + " spans and the restore would add "
                            + juce::String ((int) removedSpans.size()) + ", above the "
                            + juce::String (gc::core::kMaxArrangementSpans) + "-span budget (all-or-nothing)";
            return nullptr;
        }
        // Story 15 (D11): the regions' restore budget — all-or-nothing.
        {
            int trackRegions = 0;
            for (const auto& existing : doc.regions)
                if (existing.trackId == track.id)
                    ++trackRegions;
            if ((int) doc.regions.size() + (int) removedRegions.size() > gc::core::kMaxRegionsTotal)
            {
                outReason = juce::String ("refused track restore: the doc carries ")
                                + juce::String ((int) doc.regions.size()) + " regions and the restore would add "
                                + juce::String ((int) removedRegions.size()) + ", above the "
                                + juce::String (gc::core::kMaxRegionsTotal) + "-region budget (all-or-nothing)";
                return nullptr;
            }
            if (trackRegions + (int) removedRegions.size() > gc::core::kMaxRegionsPerTrack)
            {
                outReason = juce::String ("refused track restore: track id ")
                                + juce::String ((juce::int64) track.id) + " carries "
                                + juce::String (trackRegions) + " regions and the restore would add "
                                + juce::String ((int) removedRegions.size()) + ", above the "
                                + juce::String (gc::core::kMaxRegionsPerTrack) + "-region budget (all-or-nothing)";
                return nullptr;
            }
        }
    }
    for (const auto& clip : removedClips)
    {
        for (const auto& existing : doc.clips)
            if (existing.id == clip.id)
            {
                outReason = juce::String ("the track-restore record's clip id ")
                                + juce::String ((juce::int64) clip.id) + " already exists";
                return nullptr;
            }
        insertClipCanonical (doc.clips, clip);
    }
    for (const auto& span : removedSpans)
    {
        bool namesRestoredClip = false;
        for (const auto& clip : removedClips)
            if (clip.id == span.clipId)
            {
                namesRestoredClip = true;
                break;
            }
        if (! namesRestoredClip)
        {
            outReason = juce::String ("the track-restore record's span names clip id ")
                            + juce::String ((juce::int64) span.clipId)
                            + ", which is not one of the record's clips";
            return nullptr;
        }
        for (const auto& existing : doc.arrangement)
            if (existing == span)
            {
                outReason = juce::String ("the track-restore record's span (bars ")
                                + juce::String (span.startBar) + ".." + juce::String (span.endBar)
                                + ") already exists in the arrangement";
                return nullptr;
            }
        insertSpanCanonical (doc.arrangement, span);
    }
    // Story 15 (D11): the cascaded regions restore after the track is back
    // (their ids must be absent — the removal took them with the track; their
    // hashes are doc assets the asset removal path never touched). One undo
    // restores the track + routes + clips + spans + regions exactly.
    for (const auto& region : removedRegions)
    {
        for (const auto& existing : doc.regions)
            if (existing.id == region.id)
            {
                outReason = juce::String ("the track-restore record's region id ")
                                + juce::String ((juce::int64) region.id) + " already exists";
                return nullptr;
            }
        insertRegionCanonical (doc.regions, region);
    }
    return std::make_unique<RemoveTrackCommand> (track, routedPrograms, removedClips, removedSpans, removedRegions);
}

//==============================================================================
// Story 4 asset commands (AD-10): every doc asset mutation goes through the
// stack. The pair follows the track pair exactly — each is the other's inverse
// diff, the pre-state is verified on apply, and duplicates / missing targets are
// refused visibly (the doc is the single source of truth, never guessed).
//
// Story 7 (AD-10): RemoveAssetCommand's cascade extends to LAYERS — removing an
// asset clears every layer referencing its hash, in one command whose single
// inverse restores both. A pad program whose EVERY layer referenced the hash is
// removed whole (restored by sorted re-insert); one whose SOME layers
// referenced it survives with the rest (restored as an exact from/to patch with
// the pre-state verified). No orphaned layer hash can ever persist. The
// persisted record grows an { asset, whole, patches } shape; the legacy
// { asset, pads } shape still rebuilds through the factory (translated to
// one-layer documented-default programs — see makeCommandPairFromRecord).
//==============================================================================

// One partial-cascade restore: the pad's program before the layer removal
// (`from`) and the reduced program after it (`to`). The undo verifies the doc's
// current entry still equals `to` (the patched shape) before restoring `from`.
struct ProgramPatch
{
    int bank = 0;
    int pad = 0;
    project::PadProgram from;
    project::PadProgram to;

    bool operator== (const ProgramPatch&) const = default;
};

class AddAssetCommand final : public UndoCommand
{
public:
    explicit AddAssetCommand (project::AssetRef assetIn,
                              std::vector<project::PadProgram> wholeProgramsIn = {},
                              std::vector<ProgramPatch> patchesIn = {},
                              std::vector<project::AudioRegion> removedRegionsIn = {})
        : asset (std::move (assetIn)),
          wholePrograms (std::move (wholeProgramsIn)),
          patches (std::move (patchesIn)),
          removedRegions (std::move (removedRegionsIn))
    {
        asset.hashHex = asset.hashHex.toLowerCase(); // AD-9 canonical form at the mutation boundary
        for (auto& program : wholePrograms)
        {
            for (auto& layer : program.layers)
                layer.hashHex = layer.hashHex.toLowerCase();
            for (auto& zone : program.zones)
                zone.hashHex = zone.hashHex.toLowerCase();
        }
        // The patch sides carry layer hashes too: the same canonical form —
        // an uppercase patch hash would fail the pre-state compares below.
        for (auto& patch : patches)
            for (auto* side : { &patch.from, &patch.to })
            {
                for (auto& layer : side->layers)
                    layer.hashHex = layer.hashHex.toLowerCase();
                for (auto& zone : side->zones)
                    zone.hashHex = zone.hashHex.toLowerCase();
            }
    }

    [[nodiscard]] juce::String label() const override
    {
        juce::String text = "add asset '" + asset.hashHex + "'";
        if (! wholePrograms.empty() || ! patches.empty() || ! removedRegions.empty())
            text << " (restores " << (int) wholePrograms.size() << " whole pad programs and "
                 << (int) patches.size() << " layer patches and "
                 << (int) removedRegions.size() << " region(s))";
        return text;
    }

    [[nodiscard]] juce::String op() const override { return "addAsset"; }

    [[nodiscard]] juce::var record() const override
    {
        if (wholePrograms.empty() && patches.empty() && removedRegions.empty())
            return project::assetToVar (asset);   // the story-4 shape, unchanged

        auto* object = new juce::DynamicObject();
        object->setProperty ("asset", project::assetToVar (asset));
        juce::Array<juce::var> whole;
        for (const auto& program : wholePrograms)
            whole.add (project::programToVar (program));
        object->setProperty ("whole", whole);
        juce::Array<juce::var> patchArray;
        for (const auto& patch : patches)
        {
            auto* patchObject = new juce::DynamicObject();
            patchObject->setProperty ("bank", patch.bank);
            patchObject->setProperty ("pad", patch.pad);
            patchObject->setProperty ("from", project::programToVar (patch.from));
            patchObject->setProperty ("to", project::programToVar (patch.to));
            patchArray.add (juce::var (patchObject));
        }
        object->setProperty ("patches", patchArray);
        // Story 15 (D11): the region cascade rides the SAME record — every
        // region referencing the hash was cleared by the removal; the undo
        // restores asset + regions in one command.
        juce::Array<juce::var> regionArray;
        for (const auto& region : removedRegions)
            regionArray.add (project::regionToVar (region));
        object->setProperty ("removedRegions", regionArray);
        return juce::var (object);
    }

    // Defined out-of-line below: it mints a RemoveAssetCommand, which must be
    // a complete type there (the derived-to-base unique_ptr conversion needs it).
    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    static project::PadProgram* findPad (project::ProjectDoc& doc, int bank, int pad)
    {
        for (auto& existing : doc.pads)
            if (existing.bank == bank && existing.pad == pad)
                return &existing;
        return nullptr;
    }

    project::AssetRef asset;
    std::vector<project::PadProgram> wholePrograms;   // empty for a plain asset add
    std::vector<ProgramPatch> patches;
    std::vector<project::AudioRegion> removedRegions;   // story 15: the cleared regions' restore
};

class RemoveAssetCommand final : public UndoCommand
{
public:
    explicit RemoveAssetCommand (project::AssetRef assetIn)
        : asset (std::move (assetIn))
    {
        asset.hashHex = asset.hashHex.toLowerCase(); // AD-9 canonical form at the mutation boundary
    }

    [[nodiscard]] juce::String label() const override
    {
        juce::String text = "remove asset '" + asset.hashHex + "'";
        if (! wholeProgramsCleared.empty() || ! patchesCleared.empty() || ! regionsCleared.empty())
            text << " (clears " << (int) wholeProgramsCleared.size() << " whole pad programs and "
                 << (int) patchesCleared.size() << " layer patches and "
                 << (int) regionsCleared.size() << " region(s))";
        return text;
    }

    [[nodiscard]] juce::String op() const override { return "removeAsset"; }

    // record() runs post-apply (the stack serialises pushed commands), so the
    // entries apply() cleared are what gets persisted and restored.
    [[nodiscard]] juce::var record() const override
    {
        if (wholeProgramsCleared.empty() && patchesCleared.empty() && regionsCleared.empty())
            return project::assetToVar (asset);   // the story-4 shape, unchanged

        auto* object = new juce::DynamicObject();
        object->setProperty ("asset", project::assetToVar (asset));
        juce::Array<juce::var> whole;
        for (const auto& program : wholeProgramsCleared)
            whole.add (project::programToVar (program));
        object->setProperty ("whole", whole);
        juce::Array<juce::var> patchArray;
        for (const auto& patch : patchesCleared)
        {
            auto* patchObject = new juce::DynamicObject();
            patchObject->setProperty ("bank", patch.bank);
            patchObject->setProperty ("pad", patch.pad);
            patchObject->setProperty ("from", project::programToVar (patch.from));
            patchObject->setProperty ("to", project::programToVar (patch.to));
            patchArray.add (juce::var (patchObject));
        }
        object->setProperty ("patches", patchArray);
        // Story 15 (D11): the region cascade rides the SAME record — the undo
        // restores asset + regions in one command.
        juce::Array<juce::var> regionArray;
        for (const auto& region : regionsCleared)
            regionArray.add (project::regionToVar (region));
        object->setProperty ("removedRegions", regionArray);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        bool found = false;
        for (auto it = doc.assets.begin(); it != doc.assets.end(); ++it)
        {
            if (it->hashHex != asset.hashHex)
                continue;
            if (! (*it == asset))
            {
                outReason = "asset '" + asset.hashHex + "' no longer matches the recorded pre-state";
                return nullptr;
            }
            doc.assets.erase (it);
            found = true;
            break;
        }
        if (! found)
        {
            outReason = "no asset with hash '" + asset.hashHex + "'";
            return nullptr;
        }

        // The layer cascade: every layer referencing the hash clears in the
        // SAME command. A program whose every layer referenced the hash is
        // removed whole; one whose some layers did survives with the rest (an
        // exact from/to patch). The one inverse restores asset + programs
        // together — layer indices and parameters come back exactly.
        //
        // Story 12: the cascade extends to ZONES — a melodic program whose
        // every zone referenced the hash is removed whole; one whose some
        // zones did survives with the rest (the same patch shape; the patch's
        // sides carry the kind + zones through the program codec). No
        // orphaned zone hash can ever persist.
        wholeProgramsCleared.clear();
        patchesCleared.clear();
        // Story 15 (D11): every region referencing the hash is cleared in the
        // SAME command; the one inverse restores asset + regions together.
        regionsCleared.clear();
        for (auto regionIt = doc.regions.begin(); regionIt != doc.regions.end();)
        {
            if (regionIt->hashHex == asset.hashHex)
            {
                regionsCleared.push_back (*regionIt);
                regionIt = doc.regions.erase (regionIt);
            }
            else
                ++regionIt;
        }
        for (auto it = doc.pads.begin(); it != doc.pads.end();)
        {
            std::size_t referenced = 0;
            for (const auto& layer : it->layers)
                if (layer.hashHex == asset.hashHex)
                    ++referenced;
            for (const auto& zone : it->zones)
                if (zone.hashHex == asset.hashHex)
                    ++referenced;
            const std::size_t payloadCount = it->layers.size() + it->zones.size();
            if (referenced == 0)
            {
                ++it;
                continue;
            }
            if (referenced == payloadCount)
            {
                wholeProgramsCleared.push_back (*it);
                it = doc.pads.erase (it);
            }
            else
            {
                ProgramPatch patch;
                patch.bank = it->bank;
                patch.pad = it->pad;
                patch.from = *it;                 // the exact pre-state (the patched shape restores from it)
                patch.to = *it;
                patch.to.layers.erase (
                    std::remove_if (patch.to.layers.begin(), patch.to.layers.end(),
                                    [this] (const project::PadLayer& layer) { return layer.hashHex == asset.hashHex; }),
                    patch.to.layers.end());
                patch.to.zones.erase (
                    std::remove_if (patch.to.zones.begin(), patch.to.zones.end(),
                                    [this] (const project::InstrumentZone& zone) { return zone.hashHex == asset.hashHex; }),
                    patch.to.zones.end());
                patchesCleared.push_back (patch);
                *it = patch.to;
                ++it;
            }
        }
        return std::make_unique<AddAssetCommand> (asset, wholeProgramsCleared, patchesCleared, regionsCleared);
    }

private:
    project::AssetRef asset;
    std::vector<project::PadProgram> wholeProgramsCleared;   // filled by apply; persisted through record()
    std::vector<ProgramPatch> patchesCleared;
    std::vector<project::AudioRegion> regionsCleared;   // story 15: the cleared regions
};

inline std::unique_ptr<UndoCommand> AddAssetCommand::apply (project::ProjectDoc& doc, juce::String& outReason)
{
    for (const auto& existing : doc.assets)
        if (existing.hashHex == asset.hashHex)
        {
            outReason = "asset '" + asset.hashHex + "' already exists (duplicate add refused)";
            return nullptr;
        }

    // Pre-state for the restored WHOLE entries: each (bank, pad) must still be
    // free — a doc diverged from the recorded pre-state is refused, never
    // guessed. Duplicates within the record itself are malformed too.
    for (std::size_t i = 0; i < wholePrograms.size(); ++i)
    {
        const auto& entry = wholePrograms[i];
        for (std::size_t j = 0; j < i; ++j)
            if (wholePrograms[j].bank == entry.bank && wholePrograms[j].pad == entry.pad)
            {
                outReason = juce::String ("the asset record carries duplicate whole programs for bank ")
                                + juce::String (entry.bank) + " pad " + juce::String (entry.pad);
                return nullptr;
            }
        for (const auto& existing : doc.pads)
            if (existing.bank == entry.bank && existing.pad == entry.pad)
            {
                outReason = juce::String ("pad ") + juce::String (entry.bank) + "/" + juce::String (entry.pad)
                                + " is occupied; the doc no longer matches the recorded pre-state";
                return nullptr;
            }
    }

    // Pre-state for the restored PATCHES: the pad's current program must equal
    // the patch's `to` (the exact post-removal shape the record captured)
    // before `from` is restored over it.
    for (const auto& patch : patches)
    {
        const project::PadProgram* current = findPad (doc, patch.bank, patch.pad);
        if (current == nullptr || ! (*current == patch.to))
        {
            outReason = juce::String ("pad ") + juce::String (patch.bank) + "/" + juce::String (patch.pad)
                            + " no longer matches the recorded post-removal shape; the doc diverged from the recorded pre-state";
            return nullptr;
        }
    }

    doc.assets.push_back (asset);

    // The restored whole entries insert in (bank, pad) order, so a cascade
    // undo restores not just the entries but the doc's sparse order — a
    // removal's undo is state-identical, not just entry-identical.
    for (const auto& entry : wholePrograms)
    {
        auto insertionPoint = doc.pads.begin();
        while (insertionPoint != doc.pads.end()
               && (insertionPoint->bank < entry.bank
                   || (insertionPoint->bank == entry.bank && insertionPoint->pad < entry.pad)))
            ++insertionPoint;
        doc.pads.insert (insertionPoint, entry);
    }

    // The patches restore the exact pre-removal programs (layer indices and
    // parameters come back exactly).
    for (const auto& patch : patches)
        if (auto* current = findPad (doc, patch.bank, patch.pad); current != nullptr)
            *current = patch.from;

    // Story 15 (D11): the cleared regions restore — against the CURRENT doc
    // (the budgets and the D6 overlap rule re-checked; a restored region
    // colliding with a doc entry added after the removal refuses naming both,
    // so the doc never lands in a state the loader refuses). Their ids must
    // be absent — the removal took them with the asset; the canonical
    // id-ascending insertion restores the doc's sparse order exactly.
    for (std::size_t i = 0; i < removedRegions.size(); ++i)
    {
        const auto& region = removedRegions[i];
        for (const auto& existing : doc.regions)
            if (existing.id == region.id)
            {
                outReason = juce::String ("the asset record's region id ")
                                + juce::String ((juce::int64) region.id) + " already exists";
                return nullptr;
            }
        for (std::size_t j = 0; j < i; ++j)
            if (removedRegions[j].id == region.id)
            {
                outReason = juce::String ("the asset record carries a duplicate region id ")
                                + juce::String ((juce::int64) region.id);
                return nullptr;
            }
        // The budgets (all-or-nothing, AD-5, named with the numbers).
        int trackRegions = 0;
        for (const auto& existing : doc.regions)
            if (existing.trackId == region.trackId)
                ++trackRegions;
        for (std::size_t j = 0; j < i; ++j)
            if (removedRegions[j].trackId == region.trackId)
                ++trackRegions;
        if (trackRegions + 1 > gc::core::kMaxRegionsPerTrack)
        {
            outReason = juce::String ("refused region restore: track id ")
                            + juce::String ((juce::int64) region.trackId) + " carries "
                            + juce::String (trackRegions) + " regions and the restore would add one, above the "
                            + juce::String (gc::core::kMaxRegionsPerTrack) + "-region budget";
            return nullptr;
        }
        if (doc.regions.size() + i + 1 > (std::size_t) gc::core::kMaxRegionsTotal)
        {
            outReason = juce::String ("refused region restore: the doc carries ")
                            + juce::String ((int) doc.regions.size()) + " regions and the restore would add "
                            + juce::String ((int) (i + 1)) + ", above the "
                            + juce::String (gc::core::kMaxRegionsTotal) + "-region budget";
            return nullptr;
        }
        // The D6 overlap rule vs the current doc AND the batch's earlier entries.
        for (const auto& existing : doc.regions)
        {
            if (existing.trackId != region.trackId)
                continue;
            if (existing.startBar < region.startBar + region.lengthBars
                && region.startBar < existing.startBar + existing.lengthBars)
            {
                outReason = juce::String ("refused region restore: '") + existing.name + "' (bars "
                                + juce::String (existing.startBar) + ".."
                                + juce::String (existing.startBar + existing.lengthBars) + ") and '"
                                + region.name + "' (bars " + juce::String (region.startBar) + ".."
                                + juce::String (region.startBar + region.lengthBars)
                                + ") would overlap on one track";
                return nullptr;
            }
        }
        for (std::size_t j = 0; j < i; ++j)
        {
            const auto& other = removedRegions[j];
            if (other.trackId != region.trackId)
                continue;
            if (other.startBar < region.startBar + region.lengthBars
                && region.startBar < other.startBar + other.lengthBars)
            {
                outReason = juce::String ("refused region restore: '") + other.name + "' (bars "
                                + juce::String (other.startBar) + ".."
                                + juce::String (other.startBar + other.lengthBars) + ") and '"
                                + region.name + "' (bars " + juce::String (region.startBar) + ".."
                                + juce::String (region.startBar + region.lengthBars)
                                + ") would overlap on one track";
                return nullptr;
            }
        }
        insertRegionCanonical (doc.regions, region);
    }

    return std::make_unique<RemoveAssetCommand> (asset);
}

//==============================================================================
// Story 7 pad program (AD-10/AD-24): authoring a pad's program is a project
// mutation through the stack — inverse diffs, pre-state verification, the
// hashes canonicalised lowercase at the boundary, and the ONE whole-record rule
// (isValidPadProgram) the loader also enforces. The command carries the pad's
// full before/after programs; an absent program slot means the pad carries no
// doc entry (unassigned). A program edit never removes assets — removal is the
// explicit RemoveAssetCommand.
//
// The assignment⇔asset invariant EXTENDS to layers: every layer hash is ALWAYS
// a project asset (the engine's pool keep-set is the doc's asset list — an
// asset-less layer would be reclaimed on every doc revision and re-hydrate on
// its first hit). So apply() adds each missing AssetRef IN THE SAME COMMAND,
// and the single inverse removes exactly the assets THIS command added — and
// only those, only after verifying no other pad's layer still references them
// and that they are still present. The inverse-role bit and the added-asset
// list travel through the inverse construction AND the persisted record, so
// the factory rebuilds both directions faithfully.
//==============================================================================
class SetPadProgramCommand final : public UndoCommand
{
public:
    // One pad-program slot: present + program, or absent (the pad carries no
    // doc entry — unassigned).
    struct Slot
    {
        bool present = false;
        project::PadProgram program;

        bool operator== (const Slot& other) const
        {
            return present == other.present && (! present || program == other.program);
        }
    };

    // Forward role (what shells and tests construct): move the pad from
    // `beforeSlot` to `afterSlot` (absent = unassigned); apply() ensures every
    // assigned layer hash is a project asset.
    SetPadProgramCommand (int bankIn, int padIn, Slot beforeSlotIn, Slot afterSlotIn)
        : bank (bankIn), pad (padIn), before (normalise (std::move (beforeSlotIn))),
          after (normalise (std::move (afterSlotIn))) {}

    // Inverse role (what apply() constructs): same pad motion, plus the
    // remove-if-added list = the assets the forward added, so undoing removes
    // exactly those (and only when the doc still matches the recorded history).
    static std::unique_ptr<SetPadProgramCommand> inverseOf (int bankIn, int padIn,
                                                            Slot fromSlotIn, Slot toSlotIn,
                                                            std::vector<juce::String> addedAssetsIn)
    {
        auto command = std::make_unique<SetPadProgramCommand> (bankIn, padIn, std::move (fromSlotIn), std::move (toSlotIn));
        command->inverseRole = true;
        command->removeAssetsIfAdded = std::move (addedAssetsIn);
        return command;
    }

    [[nodiscard]] juce::String label() const override
    {
        const bool melodic = after.present && after.program.kind == gc::core::kPadProgramKindMelodic;
        return juce::String ("set pad program ") + juce::String (bank) + "/" + juce::String (pad)
             + (melodic ? juce::String (" (") + juce::String ((int) after.program.zones.size()) + " zones)"
                        : juce::String (" (") + juce::String ((int) after.program.layers.size()) + " layers)");
    }

    [[nodiscard]] juce::String op() const override { return "setPadProgram"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("bank", bank);
        object->setProperty ("pad", pad);
        // Absent slots write NO key (the legacy "unassigned" reading); present
        // slots carry the full program record.
        if (before.present)
            object->setProperty ("before", project::programToVar (before.program));
        if (after.present)
            object->setProperty ("after", project::programToVar (after.program));
        // The assets the forward added (the invariant's remove-if-added fact),
        // persisted so the factory's inverse removes them on undo exactly when
        // the runtime forward added them.
        juce::Array<juce::var> added;
        for (const auto& hash : removeAssetsIfAdded)
            added.add (hash);
        object->setProperty ("addedAssets", added);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
        {
            outReason = juce::String ("refused pad program: bank/pad ") + juce::String (bank) + "/" + juce::String (pad)
                            + " is outside 0.." + juce::String (gc::core::kPadBanks - 1)
                            + "/0.." + juce::String (gc::core::kPadsPerBank - 1);
            return nullptr;
        }
        if (after.present)
        {
            const std::vector<std::int64_t> knownTrackIds = docTrackIds (doc);
            if (! project::isValidPadProgram (after.program, outReason, knownTrackIds.data(), (int) knownTrackIds.size()))
            {
                outReason = "refused pad program: " + outReason;
                return nullptr;
            }
        }
        // An identity command (before == after, including absent == absent) is
        // refused before anything moves: re-picking the assigned program must
        // not push a no-op undo entry or persist a no-op record — and a
        // corrupt identity record carrying an added-asset list would otherwise
        // let the inverse remove assets the pad still references.
        if (before == after)
        {
            outReason = juce::String ("refused pad program: bank ") + juce::String (bank) + " pad " + juce::String (pad)
                            + ": the before and after programs are identical (a no-op is not a command)";
            return nullptr;
        }

        // Pre-state verification: the pad's current program must equal the
        // recorded one (both absent = unassigned).
        int currentIndex = -1;
        for (std::size_t i = 0; i < doc.pads.size(); ++i)
            if (doc.pads[i].bank == bank && doc.pads[i].pad == pad)
            {
                currentIndex = (int) i;
                break;
            }
        const bool currentPresent = currentIndex >= 0;
        if (currentPresent != before.present
            || (currentPresent && ! (doc.pads[(std::size_t) currentIndex] == before.program)))
        {
            outReason = juce::String ("pad ") + juce::String (bank) + "/" + juce::String (pad)
                            + " no longer matches the recorded pre-state";
            return nullptr;
        }

        // The assets a REMOVE must drop: what the forward added (only
        // meaningful in the inverse role). The reference/asset-presence scans
        // run BEFORE the pad mutation and the asset adds — a refused undo in a
        // drift scenario must leave the doc untouched (no half-applied pad
        // mutation with no reverse entry).
        //
        // Story 12: the scan extends to ZONES (a melodic program's zone hash
        // references the same asset pool — another pad's zone still carrying
        // the hash blocks the removal exactly like a layer would).
        if (inverseRole && ! removeAssetsIfAdded.empty())
        {
            for (const auto& hash : removeAssetsIfAdded)
            {
                // The removal must never orphan a reference: if another pad's
                // layer (or zone) still carries the hash, the doc diverged
                // from the linear history this inverse encodes — refuse
                // visibly, never guess.
                for (const auto& existing : doc.pads)
                {
                    if (existing.bank == bank && existing.pad == pad)
                        continue;
                    for (const auto& layer : existing.layers)
                        if (layer.hashHex == hash)
                        {
                            outReason = juce::String ("cannot undo: pad ") + juce::String (existing.bank) + "/"
                                            + juce::String (existing.pad) + " still references '" + hash
                                            + "'; the doc no longer matches the recorded history";
                            return nullptr;
                        }
                    for (const auto& zone : existing.zones)
                        if (zone.hashHex == hash)
                        {
                            outReason = juce::String ("cannot undo: pad ") + juce::String (existing.bank) + "/"
                                            + juce::String (existing.pad) + " still references '" + hash
                                            + "' (a zone); the doc no longer matches the recorded history";
                            return nullptr;
                        }
                }
                bool assetPresent = false;
                for (const auto& existing : doc.assets)
                    if (existing.hashHex == hash)
                    {
                        assetPresent = true;
                        break;
                    }
                if (! assetPresent)
                {
                    outReason = "cannot undo: asset '" + hash
                                    + "' the command added is no longer in the doc";
                    return nullptr;
                }
            }
        }

        // Pad mutation (the exact inverse pair): erase / replace / insert in
        // the doc's sparse (bank, pad) order.
        if (! after.present)
        {
            if (currentPresent)
                doc.pads.erase (doc.pads.begin() + currentIndex);
        }
        else if (currentPresent)
        {
            doc.pads[(std::size_t) currentIndex] = after.program;
        }
        else
        {
            auto insertionPoint = doc.pads.begin();
            while (insertionPoint != doc.pads.end()
                   && (insertionPoint->bank < bank
                       || (insertionPoint->bank == bank && insertionPoint->pad < pad)))
                ++insertionPoint;
            doc.pads.insert (insertionPoint, after.program);
        }

        // The assignment⇔asset invariant, extended to layers (story 7) and
        // zones (story 12): every assigned hash is a project asset. Forward
        // role: absent → added by THIS command (the inverse removes it on
        // undo). Inverse role: normally a no-op (the invariant already held
        // for the revert target); if the doc somehow diverged, this restores
        // the invariant instead of persisting a violation.
        std::vector<juce::String> addedAssetsThisApply;
        if (after.present)
        {
            for (const auto& hash : zoneAndLayerHashes (after.program))
            {
                bool assetPresent = false;
                for (const auto& existing : doc.assets)
                    if (existing.hashHex == hash)
                    {
                        assetPresent = true;
                        break;
                    }
                if (! assetPresent)
                {
                    doc.assets.push_back ({ hash });
                    addedAssetsThisApply.push_back (hash);
                }
            }
        }

        if (inverseRole && ! removeAssetsIfAdded.empty())
            for (const auto& hash : removeAssetsIfAdded)
                for (auto it = doc.assets.begin(); it != doc.assets.end(); ++it)
                    if (it->hashHex == hash)
                    {
                        doc.assets.erase (it);
                        break;
                    }

        // The exact opposite-direction command. Forward → the inverse carries
        // the assets THIS apply added; inverse → the forward carries the fact
        // through for record() (it recomputes it on its own apply). The stack
        // serialises THIS object's record() across undo/redo cycles (it keeps
        // the pushed pair, not the apply-returned diffs), so the forward role
        // also remembers the fact on itself — otherwise the persisted history
        // would lose the remove-if-added fact.
        if (! inverseRole)
            removeAssetsIfAdded = addedAssetsThisApply;
        auto opposite = std::make_unique<SetPadProgramCommand> (bank, pad, after, before);
        opposite->inverseRole = ! inverseRole;
        opposite->removeAssetsIfAdded = inverseRole ? removeAssetsIfAdded : addedAssetsThisApply;
        return opposite;
    }

private:
    // The doc's track ids in doc order (the routing validator's input — ONE
    // authority, built from the live doc on every program command).
    [[nodiscard]] static std::vector<std::int64_t> docTrackIds (const project::ProjectDoc& doc)
    {
        std::vector<std::int64_t> ids;
        ids.reserve (doc.tracks.size());
        for (const auto& track : doc.tracks)
            ids.push_back (track.id);
        return ids;
    }

    static Slot normalise (Slot slot)
    {
        // AD-9's canonical form at the mutation boundary: every layer (and
        // story-12 zone) hash is lowercase hex before anything compares or
        // persists it.
        if (slot.present)
        {
            for (auto& layer : slot.program.layers)
                layer.hashHex = layer.hashHex.toLowerCase();
            for (auto& zone : slot.program.zones)
                zone.hashHex = zone.hashHex.toLowerCase();
        }
        return slot;
    }

    // The program's hash references in doc order: layers then zones (the
    // invariant walk's subject — a melodic program carries zones only, a drum
    // program layers only, but the walk reads both so a kind transition
    // command can never skip a side).
    [[nodiscard]] static std::vector<juce::String> zoneAndLayerHashes (const project::PadProgram& program)
    {
        std::vector<juce::String> hashes;
        hashes.reserve (program.layers.size() + program.zones.size());
        for (const auto& layer : program.layers)
            hashes.push_back (layer.hashHex);
        for (const auto& zone : program.zones)
            hashes.push_back (zone.hashHex);
        return hashes;
    }

    int bank;
    int pad;
    Slot before;    // the verified pre-state (absent = unassigned)
    Slot after;     // the target end-state (absent = unassigned)
    bool inverseRole = false;                 // set only on apply()-constructed inverses
    std::vector<juce::String> removeAssetsIfAdded;   // the assets the forward added
};

//==============================================================================
// Story 14 (AD-10/AD-22/AD-24): the clip and arrangement commands — clips and
// spans are PROJECT state (container v9). Every gesture is exactly ONE
// undoable command: an explicit target end-state, the pre-state verified on
// apply, the exact inverse, and the persisted-range rules through the ONE
// clip/span validators (ProjectDoc.h's isValidClip / isValidArrangementSpan /
// isValidClipsAndArrangement — the same rules the loader enforces, so a
// command can never produce a doc this build's own loader refuses). Clip ids
// come from the doc's max+1 allocator (unique, nonzero, never recycled); an
// identity edit is refused (the SetStepCommand precedent).
//==============================================================================
class AddClipCommand final : public UndoCommand
{
public:
    // The fresh capture (D7): the shell names the clip ("Clip N", the lowest
    // free index across ALL tracks); the pads/steps snapshot is computed AT
    // APPLY from the doc's routing and the ONE pattern (the capture is atomic
    // against the doc it reads). The rebuilt/restore form carries the full
    // clip plus the spans its removal cascaded (the RemoveClipCommand
    // inverse).
    AddClipCommand (std::int64_t trackIdIn, juce::String nameIn)
        : fresh (true), trackId (trackIdIn), name (std::move (nameIn)) {}

    AddClipCommand (project::Clip clipIn, std::vector<project::ArrangementSpan> spansIn = {})
        : clip (std::move (clipIn)), spans (std::move (spansIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("add clip '") + clip.name + "' (track " + juce::String ((juce::int64) clip.trackId)
                   + ", " + juce::String (clip.lengthBars) + " bar(s))";
    }

    [[nodiscard]] juce::String op() const override { return "addClip"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("clip", project::clipToVar (clip));
        juce::Array<juce::var> spanArray;
        for (const auto& span : spans)
            spanArray.add (project::arrangementSpanToVar (span));
        object->setProperty ("spans", spanArray);
        return juce::var (object);
    }

    // Defined out-of-line below: it mints a RemoveClipCommand, which must be
    // a complete type there (the derived-to-base unique_ptr conversion needs
    // it — the AddAssetCommand precedent).
    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    bool fresh = false;          // the fresh capture computes the snapshot at apply
    std::int64_t trackId = 0;    // the fresh capture's target track
    juce::String name;           // the fresh capture's "Clip N" name
    project::Clip clip;
    std::vector<project::ArrangementSpan> spans;   // the cascade restore's spans
};

class SetClipCommand final : public UndoCommand
{
public:
    // The editor card's field edits (D7): name, lengthBars and follow ride the
    // whole-clip before/after (one command per commit; the id and the track
    // are the identity and must match).
    SetClipCommand (project::Clip beforeIn, project::Clip afterIn)
        : before (std::move (beforeIn)), after (std::move (afterIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set clip ") + juce::String ((juce::int64) after.id) + " ('"
                   + after.name + "', " + juce::String (after.lengthBars) + " bar(s))";
    }

    [[nodiscard]] juce::String op() const override { return "setClip"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", project::clipToVar (before));
        object->setProperty ("after", project::clipToVar (after));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (before.id != after.id || before.trackId != after.trackId)
        {
            outReason = juce::String ("refused clip edit: the before/after sides name different identities (")
                            + juce::String ((juce::int64) before.id) + " on track "
                            + juce::String ((juce::int64) before.trackId) + " vs "
                            + juce::String ((juce::int64) after.id) + " on track "
                            + juce::String ((juce::int64) after.trackId) + ")";
            return nullptr;
        }
        if (before == after)
        {
            outReason = juce::String ("refused clip edit: the before and after clips are identical (a no-op is not a command)");
            return nullptr;
        }
        juce::String validatorReason;
        std::int64_t knownIds[gc::core::kMaxTracks] {};
        int knownCount = 0;
        for (const auto& track : doc.tracks)
            if (knownCount < gc::core::kMaxTracks)
                knownIds[knownCount++] = track.id;
        if (! project::isValidClip (after, validatorReason, knownIds, knownCount))
        {
            outReason = "refused clip edit: " + validatorReason;
            return nullptr;
        }
        for (auto it = doc.clips.begin(); it != doc.clips.end(); ++it)
        {
            if (it->id != after.id)
                continue;
            if (! (*it == before))
            {
                outReason = juce::String ("clip id ") + juce::String ((juce::int64) after.id)
                                + " no longer matches the recorded pre-state";
                return nullptr;
            }
            *it = after;
            return std::make_unique<SetClipCommand> (after, before);   // the exact inverse
        }
        outReason = juce::String ("no clip with id ") + juce::String ((juce::int64) after.id);
        return nullptr;
    }

private:
    project::Clip before;
    project::Clip after;
};

class RemoveClipCommand final : public UndoCommand
{
public:
    // The cascade removal (D7): the clip AND every arrangement span naming it
    // go in ONE command; the undo restores all. The fresh form carries the
    // clip only (the cascade is computed at apply); the rebuilt form carries
    // both sides.
    explicit RemoveClipCommand (project::Clip clipIn)
        : clip (std::move (clipIn)), spansKnown (false) {}

    RemoveClipCommand (project::Clip clipIn, std::vector<project::ArrangementSpan> spansIn)
        : clip (std::move (clipIn)), spans (std::move (spansIn)), spansKnown (true) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("remove clip '") + clip.name + "' (and " + juce::String ((int) spans.size())
                   + " arrangement span(s))";
    }

    [[nodiscard]] juce::String op() const override { return "removeClip"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("clip", project::clipToVar (clip));
        juce::Array<juce::var> spanArray;
        for (const auto& span : spans)
            spanArray.add (project::arrangementSpanToVar (span));
        object->setProperty ("spans", spanArray);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        for (auto clipIt = doc.clips.begin(); clipIt != doc.clips.end(); ++clipIt)
        {
            if (clipIt->id != clip.id)
                continue;
            if (! (*clipIt == clip))
            {
                outReason = juce::String ("clip id ") + juce::String ((juce::int64) clip.id)
                                + " no longer matches the recorded pre-state";
                return nullptr;
            }
            // The cascade: every span naming this clip (the rebuilt record's
            // spans must match exactly — never guess).
            std::vector<project::ArrangementSpan> collected;
            for (auto spanIt = doc.arrangement.begin(); spanIt != doc.arrangement.end();)
            {
                if (spanIt->clipId == clip.id)
                {
                    collected.push_back (*spanIt);
                    spanIt = doc.arrangement.erase (spanIt);
                }
                else
                    ++spanIt;
            }
            if (spansKnown && collected.size() != spans.size())
            {
                outReason = juce::String ("the removal record expects ") + juce::String ((int) spans.size())
                                + " cascaded span(s) but the doc carries " + juce::String ((int) collected.size());
                return nullptr;
            }
            if (spansKnown)
            {
                for (const auto& expected : spans)
                {
                    bool found = false;
                    for (const auto& got : collected)
                        if (got == expected)
                        {
                            found = true;
                            break;
                        }
                    if (! found)
                    {
                        outReason = juce::String ("the removal record's span (bars ")
                                        + juce::String (expected.startBar) + ".." + juce::String (expected.endBar)
                                        + ") no longer matches the recorded pre-state";
                        return nullptr;
                    }
                }
            }
            doc.clips.erase (clipIt);
            return std::make_unique<AddClipCommand> (clip, std::move (collected));
        }
        outReason = juce::String ("no clip with id ") + juce::String ((juce::int64) clip.id);
        return nullptr;
    }

private:
    project::Clip clip;
    std::vector<project::ArrangementSpan> spans;   // the cascaded spans (the undo restores them)
    bool spansKnown = false;
};
// The out-of-line apply (the AddAssetCommand precedent): the inverse mints a
// RemoveClipCommand, which must be a complete type here.
[[nodiscard]] inline std::unique_ptr<UndoCommand> AddClipCommand::apply (project::ProjectDoc& doc, juce::String& outReason)
    {
        if (fresh)
        {
            // The capture reads the doc's routing and the ONE pattern: the
            // pads routed to the track (D7 — a track with no routed pads
            // refuses naming it) and the pattern's current records for those
            // pads (D1/D9 — the clip is a snapshot of the global rows).
            const project::Track* track = nullptr;
            for (const auto& candidate : doc.tracks)
                if (candidate.id == trackId)
                {
                    track = &candidate;
                    break;
                }
            if (track == nullptr)
            {
                outReason = juce::String ("refused clip capture: track id ")
                                + juce::String ((juce::int64) trackId) + " is not a doc track";
                return nullptr;
            }
            std::vector<int> routed;
            for (const auto& program : doc.pads)
                if (program.outputTrackId == trackId)
                    routed.push_back (program.bank * gc::core::kPadsPerBank + program.pad);
            if (routed.empty())
            {
                outReason = juce::String ("refused clip capture on track '") + track->name
                                + "': it has no routed pads to capture (route a pad to it first)";
                return nullptr;
            }
            clip = project::Clip {};
            clip.trackId = trackId;
            clip.name = name;
            clip.lengthBars = gc::core::kMinClipLengthBars;
            clip.follow = gc::core::kClipFollowNone;
            clip.pads = routed;
            for (const auto& step : doc.pattern.steps)
                for (const int padId : clip.pads)
                    if (padId == step.bank * gc::core::kPadsPerBank + step.pad)
                    {
                        clip.steps.push_back (step);
                        break;
                    }
            // The max+1 allocator: the highest existing id + 1 (1 when empty).
            std::int64_t highest = 0;
            for (const auto& existing : doc.clips)
                highest = std::max (highest, existing.id);
            clip.id = highest + 1;
            fresh = false;
        }

        // The ONE validator + the budgets (all-or-nothing before any mutation).
        juce::String validatorReason;
        std::int64_t knownIds[gc::core::kMaxTracks] {};
        int knownCount = 0;
        for (const auto& track : doc.tracks)
            if (knownCount < gc::core::kMaxTracks)
                knownIds[knownCount++] = track.id;
        if (! project::isValidClip (clip, validatorReason, knownIds, knownCount))
        {
            outReason = "refused clip: " + validatorReason;
            return nullptr;
        }
        for (const auto& existing : doc.clips)
            if (existing.id == clip.id)
            {
                outReason = juce::String ("refused clip: id ") + juce::String ((juce::int64) clip.id)
                                + " already exists (ids are unique and never recycled)";
                return nullptr;
            }
        int trackClips = 0;
        for (const auto& existing : doc.clips)
        {
            if (existing.trackId == clip.trackId)
                ++trackClips;
        }
        if (trackClips >= gc::core::kMaxClipsPerTrack)
        {
            outReason = juce::String ("refused clip: track id ") + juce::String ((juce::int64) clip.trackId)
                            + " already carries " + juce::String (trackClips) + " clips, at the "
                            + juce::String (gc::core::kMaxClipsPerTrack) + "-slot budget";
            return nullptr;
        }
        if (doc.clips.size() >= (std::size_t) gc::core::kMaxClipsTotal)
        {
            outReason = juce::String ("refused clip: the doc carries ")
                            + juce::String ((int) doc.clips.size()) + " clips, at the "
                            + juce::String (gc::core::kMaxClipsTotal) + "-clip budget";
            return nullptr;
        }
        // The restore spans' AGGREGATE budget (the per-span checks below
        // validate each; this one refuses the whole when the doc cannot hold
        // them all — AD-5, named with the numbers).
        if (doc.arrangement.size() + spans.size() > (std::size_t) gc::core::kMaxArrangementSpans)
        {
            outReason = juce::String ("refused clip restore: the arrangement carries ")
                            + juce::String ((int) doc.arrangement.size()) + " spans and the restore would add "
                            + juce::String ((int) spans.size()) + ", above the "
                            + juce::String (gc::core::kMaxArrangementSpans) + "-span budget (all-or-nothing)";
            return nullptr;
        }
        for (const auto& span : spans)
        {
            if (! project::isValidArrangementSpan (span, validatorReason))
            {
                outReason = "refused clip restore span: " + validatorReason;
                return nullptr;
            }
            if (span.clipId != clip.id)
            {
                outReason = juce::String ("the clip restore span names clip id ")
                                + juce::String ((juce::int64) span.clipId) + " but the command's clip is "
                                + juce::String ((juce::int64) clip.id);
                return nullptr;
            }
            for (const auto& existing : doc.arrangement)
                if (existing == span)
                {
                    outReason = juce::String ("the clip restore span (bars ")
                                    + juce::String (span.startBar) + ".." + juce::String (span.endBar)
                                    + ") already exists in the arrangement";
                    return nullptr;
                }
        }

        // The mutation: the clip, then its restored spans (the fresh capture
        // carries none) — the canonical positions.
        insertClipCanonical (doc.clips, clip);
        for (const auto& span : spans)
            insertSpanCanonical (doc.arrangement, span);

        // The exact inverse: the clip + its spans go in one command.
        return std::make_unique<RemoveClipCommand> (clip, spans);
    }


//==============================================================================
// LoadClipCommand (D7/D10): the re-capture round-trip's LOAD-TO-LIVE leg — the
// clip's frozen steps become the global pattern's rows for its captured pads
// in ONE undoable command. The exact pre-load step list travels with the
// command (the whole vector, so the undo restores the exact prior state
// including record order — the doc equality is order-sensitive by design).
// The forward verifies the recorded pre-list (the rebuilt form) or records
// it (the fresh form); the undo verifies the doc's captured pads carry the
// clip's steps, then restores the recorded list.
//==============================================================================
class LoadClipCommand final : public UndoCommand
{
public:
    // The fresh LOAD-TO-LIVE: the pre-state is computed at apply.
    explicit LoadClipCommand (project::Clip clipIn)
        : clip (std::move (clipIn)), restore (false), preKnown (false) {}

    // The rebuilt forward (preKnown, restore=false) or the inverse (restore).
    LoadClipCommand (project::Clip clipIn, std::vector<project::PatternStep> preStepsIn, bool restoreIn)
        : clip (std::move (clipIn)), preSteps (std::move (preStepsIn)), restore (restoreIn), preKnown (true) {}

    [[nodiscard]] juce::String label() const override
    {
        return restore ? juce::String ("undo load-to-live (restore the pattern's pre-load rows for '")
                                  + clip.name + "')"
                       : juce::String ("load clip '") + clip.name + "' to the global pattern";
    }

    [[nodiscard]] juce::String op() const override { return "loadClip"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("clip", project::clipToVar (clip));
        juce::Array<juce::var> preArray;
        for (const auto& step : preSteps)
            preArray.add (project::patternStepToVar (step));
        object->setProperty ("before", preArray);
        object->setProperty ("restore", restore ? 1 : 0);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        // The ONE validator (the clip is the frozen snapshot; its steps are
        // the target records).
        juce::String validatorReason;
        if (! project::isValidClip (clip, validatorReason))
        {
            outReason = "refused load-to-live: " + validatorReason;
            return nullptr;
        }
        // The captured pads' CURRENT records (the forward's pre-state).
        std::vector<project::PatternStep> currentForPads;
        for (const auto& step : doc.pattern.steps)
            for (const int padId : clip.pads)
                if (padId == step.bank * gc::core::kPadsPerBank + step.pad)
                {
                    currentForPads.push_back (step);
                    break;
                }
        // The multiset compare (order-agnostic — the vectors' canonical order
        // is re-derived below).
        auto sortedCopy = [] (std::vector<project::PatternStep> steps)
        {
            std::sort (steps.begin(), steps.end(), [] (const project::PatternStep& a, const project::PatternStep& b)
            {
                if (a.step != b.step) return a.step < b.step;
                if (a.bank != b.bank) return a.bank < b.bank;
                if (a.pad != b.pad) return a.pad < b.pad;
                return a.note < b.note;
            });
            return steps;
        };
        if (! restore)
        {
            // The forward: the doc's captured pads must carry the recorded
            // pre-state. The rebuilt form verifies the CAPTURED-PADS SUBSET
            // of the recorded pre-vector against the doc's current records
            // for those pads (the full vector's non-captured steps belong to
            // other pads — untouched by the load; the undo still restores
            // the exact full vector below).
            if (preKnown)
            {
                std::vector<project::PatternStep> preForPads;
                for (const auto& step : preSteps)
                    for (const int padId : clip.pads)
                        if (padId == step.bank * gc::core::kPadsPerBank + step.pad)
                        {
                            preForPads.push_back (step);
                            break;
                        }
                if (sortedCopy (currentForPads) != sortedCopy (preForPads))
                {
                    outReason = "the pattern's rows for the clip's captured pads no longer match the recorded pre-state";
                    return nullptr;
                }
            }
            else
                preSteps = doc.pattern.steps;   // the exact full pre-load vector (the undo restores it)

            // Build the target vector: the captured pads' records out, the
            // clip's steps in at the canonical (step, bank, pad, note)
            // positions. The budget is all-or-nothing (AD-5).
            std::vector<project::PatternStep> target;
            target.reserve (doc.pattern.steps.size() + clip.steps.size());
            for (const auto& step : doc.pattern.steps)
            {
                bool captured = false;
                for (const int padId : clip.pads)
                    if (padId == step.bank * gc::core::kPadsPerBank + step.pad)
                    {
                        captured = true;
                        break;
                    }
                if (! captured)
                    target.push_back (step);
            }
            for (const auto& step : clip.steps)
            {
                auto insertionPoint = target.begin();
                while (insertionPoint != target.end()
                       && (insertionPoint->step < step.step
                           || (insertionPoint->step == step.step
                               && (insertionPoint->bank < step.bank
                                   || (insertionPoint->bank == step.bank
                                       && (insertionPoint->pad < step.pad
                                           || (insertionPoint->pad == step.pad && insertionPoint->note < step.note)))))))
                    ++insertionPoint;
                target.insert (insertionPoint, step);
            }
            if (target.size() > (std::size_t) gc::core::kMaxPatternSteps)
            {
                outReason = juce::String ("refused load-to-live: the load would leave ")
                                + juce::String ((int) target.size()) + " records, above the "
                                + juce::String ((int) gc::core::kMaxPatternSteps) + "-record budget";
                return nullptr;
            }
            if (target == preSteps)
            {
                outReason = "refused load-to-live: the clip's rows already match the pattern's (an identity is not a command)";
                return nullptr;
            }
            doc.pattern.steps = std::move (target);
            return std::make_unique<LoadClipCommand> (clip, preSteps, /*restore*/ true);
        }

        // The undo: the doc's captured pads must carry the clip's steps (the
        // state the forward left), then the exact prior vector returns.
        if (sortedCopy (currentForPads) != sortedCopy (clip.steps))
        {
            outReason = "the pattern's rows for the clip's captured pads no longer match the loaded clip's steps";
            return nullptr;
        }
        doc.pattern.steps = preSteps;
        return std::make_unique<LoadClipCommand> (clip, preSteps, /*restore*/ false);
    }

private:
    project::Clip clip;
    std::vector<project::PatternStep> preSteps;   // the exact full pre-load step vector
    bool restore = false;
    bool preKnown = false;
};

//==============================================================================
// CommitArrangementCommand (D4): the armed capture's take commits as ONE
// undoable command appending bar-aligned spans (the CommitTakeCommand
// pattern). The inverse removes exactly the appended spans. An empty span
// list commits nothing (the engine filters an empty take before pushing).
//==============================================================================
class CommitArrangementCommand final : public UndoCommand
{
public:
    // The fresh forward: the spans append. The rebuilt/remove form carries the
    // exact list.
    explicit CommitArrangementCommand (std::vector<project::ArrangementSpan> spansIn)
        : spans (std::move (spansIn)), remove (false) {}

    CommitArrangementCommand (std::vector<project::ArrangementSpan> spansIn, bool removeIn)
        : spans (std::move (spansIn)), remove (removeIn) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String (remove ? "remove captured spans (" : "commit arrangement take (")
                   + juce::String ((int) spans.size()) + " span(s))";
    }

    [[nodiscard]] juce::String op() const override { return "commitArrangement"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        juce::Array<juce::var> spanArray;
        for (const auto& span : spans)
            spanArray.add (project::arrangementSpanToVar (span));
        object->setProperty ("spans", spanArray);
        object->setProperty ("remove", remove ? 1 : 0);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (spans.empty())
        {
            outReason = "refused arrangement commit: the take carries no spans (an empty take commits nothing)";
            return nullptr;
        }
        for (std::size_t i = 0; i < spans.size(); ++i)
        {
            juce::String validatorReason;
            if (! project::isValidArrangementSpan (spans[i], validatorReason))
            {
                outReason = "refused arrangement commit: " + validatorReason;
                return nullptr;
            }
            for (std::size_t j = 0; j < i; ++j)
                if (spans[j] == spans[i])
                {
                    outReason = juce::String ("refused arrangement commit: the take carries a duplicate span for clip id ")
                                    + juce::String ((juce::int64) spans[i].clipId) + " bars "
                                    + juce::String (spans[i].startBar) + ".." + juce::String (spans[i].endBar);
                    return nullptr;
                }
        }

        if (! remove)
        {
            // The append: every span must name an existing clip and be new;
            // the budget is all-or-nothing (AD-5).
            for (const auto& span : spans)
            {
                bool known = false;
                for (const auto& clip : doc.clips)
                    if (clip.id == span.clipId)
                    {
                        known = true;
                        break;
                    }
                if (! known)
                {
                    outReason = juce::String ("refused arrangement commit: span names clip id ")
                                    + juce::String ((juce::int64) span.clipId) + ", which is not a doc clip";
                    return nullptr;
                }
                for (const auto& existing : doc.arrangement)
                    if (existing == span)
                    {
                        outReason = juce::String ("refused arrangement commit: span (bars ")
                                        + juce::String (span.startBar) + ".." + juce::String (span.endBar)
                                        + ") already exists in the arrangement";
                        return nullptr;
                    }
            }
            if (doc.arrangement.size() + spans.size() > (std::size_t) gc::core::kMaxArrangementSpans)
            {
                outReason = juce::String ("refused arrangement commit: the arrangement carries ")
                                + juce::String ((int) doc.arrangement.size()) + " spans and the take would add "
                                + juce::String ((int) spans.size()) + ", above the "
                                + juce::String (gc::core::kMaxArrangementSpans) + "-span budget (all-or-nothing)";
                return nullptr;
            }
            for (const auto& span : spans)
                insertSpanCanonical (doc.arrangement, span);
            return std::make_unique<CommitArrangementCommand> (spans, /*remove*/ true);
        }

        // The remove (the inverse): every span must be present, removed by
        // value — the state the forward's append produced.
        for (const auto& span : spans)
        {
            bool found = false;
            for (const auto& existing : doc.arrangement)
                if (existing == span)
                {
                    found = true;
                    break;
                }
            if (! found)
            {
                outReason = juce::String ("refused arrangement undo: span (bars ")
                                + juce::String (span.startBar) + ".." + juce::String (span.endBar)
                                + ") is no longer in the arrangement";
                return nullptr;
            }
        }
        for (const auto& span : spans)
            for (auto it = doc.arrangement.begin(); it != doc.arrangement.end(); ++it)
                if (*it == span)
                {
                    doc.arrangement.erase (it);
                    break;
                }
        return std::make_unique<CommitArrangementCommand> (spans, /*remove*/ false);
    }

private:
    std::vector<project::ArrangementSpan> spans;
    bool remove = false;
};

//==============================================================================
// SetSpanCommand (D6): the Arrange pane's place/move/resize/remove — ONE
// undoable command per gesture, the before/after span records (absent side =
// place/remove). Unchanged gestures commit nothing (the identity refusal).
//==============================================================================
class SetSpanCommand final : public UndoCommand
{
public:
    struct SpanSlot
    {
        bool present = false;
        project::ArrangementSpan span;

        bool operator== (const SpanSlot& other) const
        {
            return present == other.present && (! present || span == other.span);
        }
    };

    SetSpanCommand (SpanSlot beforeIn, SpanSlot afterIn)
        : before (std::move (beforeIn)), after (std::move (afterIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        if (! before.present && after.present)
            return juce::String ("place span for clip ") + juce::String ((juce::int64) after.span.clipId)
                       + " bars " + juce::String (after.span.startBar) + ".." + juce::String (after.span.endBar);
        if (before.present && ! after.present)
            return juce::String ("remove span for clip ") + juce::String ((juce::int64) before.span.clipId)
                       + " bars " + juce::String (before.span.startBar) + ".." + juce::String (before.span.endBar);
        return juce::String ("move/resize span for clip ") + juce::String ((juce::int64) after.span.clipId)
                   + " bars " + juce::String (before.span.startBar) + ".." + juce::String (before.span.endBar)
                   + " -> " + juce::String (after.span.startBar) + ".." + juce::String (after.span.endBar);
    }

    [[nodiscard]] juce::String op() const override { return "setSpan"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        if (before.present)
            object->setProperty ("before", project::arrangementSpanToVar (before.span));
        if (after.present)
            object->setProperty ("after", project::arrangementSpanToVar (after.span));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (before == after)
        {
            outReason = "refused span edit: the before and after sides are identical (a no-op is not a command)";
            return nullptr;
        }
        if (after.present)
        {
            juce::String validatorReason;
            if (! project::isValidArrangementSpan (after.span, validatorReason))
            {
                outReason = "refused span edit: " + validatorReason;
                return nullptr;
            }
            bool known = false;
            for (const auto& clip : doc.clips)
                if (clip.id == after.span.clipId)
                {
                    known = true;
                    break;
                }
            if (! known)
            {
                outReason = juce::String ("refused span edit: clip id ")
                                + juce::String ((juce::int64) after.span.clipId) + " is not a doc clip";
                return nullptr;
            }
        }
        // The budget (a place/resize that would exceed the persisted budget is
        // refused whole).
        const int additions = (after.present && ! before.present) ? 1 : 0;
        if ((int) doc.arrangement.size() + additions > gc::core::kMaxArrangementSpans)
        {
            outReason = juce::String ("refused span edit: the arrangement carries ")
                            + juce::String ((int) doc.arrangement.size()) + " spans, at the "
                            + juce::String (gc::core::kMaxArrangementSpans) + "-span budget";
            return nullptr;
        }

        // The pre-state: the before span (if any) must be exactly present.
        int beforeIndex = -1;
        if (before.present)
        {
            for (std::size_t i = 0; i < doc.arrangement.size(); ++i)
                if (doc.arrangement[i] == before.span)
                {
                    beforeIndex = (int) i;
                    break;
                }
            if (beforeIndex < 0)
            {
                outReason = juce::String ("the span (bars ") + juce::String (before.span.startBar)
                                + ".." + juce::String (before.span.endBar)
                                + ") no longer matches the recorded pre-state";
                return nullptr;
            }
        }
        if (after.present)
        {
            // The target must not already exist — EVERY after path (a fresh
            // place AND a move/resize: the before side differs from after by
            // the identity guard, so erasing before never frees the
            // after-match; a move/resize landing on an existing identical
            // span would otherwise create a duplicate the loader refuses →
            // an unloadable doc).
            for (const auto& existing : doc.arrangement)
                if (existing == after.span)
                {
                    outReason = juce::String ("refused span edit: span (bars ")
                                    + juce::String (after.span.startBar) + ".." + juce::String (after.span.endBar)
                                    + ") already exists in the arrangement";
                    return nullptr;
                }
        }

        if (beforeIndex >= 0)
            doc.arrangement.erase (doc.arrangement.begin() + beforeIndex);
        if (after.present)
            insertSpanCanonical (doc.arrangement, after.span);

        return std::make_unique<SetSpanCommand> (after, before);   // the exact inverse
    }

    private:
    SpanSlot before;
    SpanSlot after;
};

//==============================================================================
// Story 15 (AD-10/AD-22/AD-24): the region commands — regions are PROJECT
// state (container v10). Every gesture is exactly ONE undoable command: an
// explicit target end-state, the pre-state verified on apply, the exact
// inverse, and the persisted-range rules through the ONE region validators
// (ProjectDoc.h's isValidRegion / isValidRegions — the same rules the loader
// enforces, so a command can never produce a doc this build's own loader
// refuses). Region ids come from the doc's max+1 allocator (unique, nonzero,
// never recycled); an identity edit is refused (the SetClipCommand
// precedent). The assignment⇔asset invariant EXTENDS to regions: apply()
// adds a missing AssetRef IN THE SAME COMMAND, and the single inverse removes
// exactly the asset THIS command added (the SetPadProgramCommand pattern).
//==============================================================================
class RemoveRegionCommand;   // AddRegionCommand::apply mints it (defined below)

class AddRegionCommand final : public UndoCommand
{
public:
    // The fresh assign (D9): the shell names the region ("Region N", the
    // lowest free index across ALL tracks, via nextRegionAutoName) and places
    // it at the playhead's bar; the id is minted AT APPLY (the doc's max+1
    // allocator). The template carries id 0.
    explicit AddRegionCommand (project::AudioRegion regionTemplateIn)
        : region (std::move (regionTemplateIn))
    {
        region.hashHex = region.hashHex.toLowerCase();   // AD-9 canonical form at the mutation boundary
    }

    // The rebuilt/restore form (the RemoveRegionCommand inverse): the full
    // region plus the asset the forward added (re-added exactly when the
    // removal's inverse runs).
    explicit AddRegionCommand (project::AudioRegion regionIn, juce::String addedAssetHexIn)
        : region (std::move (regionIn)), addedAssetHex (std::move (addedAssetHexIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("add region '") + region.name + "' (track " + juce::String ((juce::int64) region.trackId)
                   + ", bar " + juce::String (region.startBar) + ", " + juce::String (region.lengthBars) + " bar(s))";
    }

    [[nodiscard]] juce::String op() const override { return "addRegion"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("region", project::regionToVar (region));
        if (addedAssetHex.isNotEmpty())
            object->setProperty ("addedAsset", addedAssetHex);
        return juce::var (object);
    }

    // Defined out-of-line below: it mints a RemoveRegionCommand, which must
    // be a complete type there (the AddAssetCommand precedent).
    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    project::AudioRegion region;
    juce::String addedAssetHex;   // filled by apply; persisted through record()
};

class SetRegionCommand final : public UndoCommand
{
public:
    // The editor card's field edits (D7): name, lengthBars, trim, fades and
    // loop ride the whole-region before/after (one command per gesture commit;
    // the id and the track are the identity and must match). An unchanged
    // gesture commits nothing (the identity refusal).
    SetRegionCommand (project::AudioRegion beforeIn, project::AudioRegion afterIn)
        : before (std::move (beforeIn)), after (std::move (afterIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("set region ") + juce::String ((juce::int64) after.id) + " ('"
                   + after.name + "', bar " + juce::String (after.startBar) + ")";
    }

    [[nodiscard]] juce::String op() const override { return "setRegion"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", project::regionToVar (before));
        object->setProperty ("after", project::regionToVar (after));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (before.id != after.id || before.trackId != after.trackId)
        {
            outReason = juce::String ("refused region edit: the before/after sides name different identities (")
                            + juce::String ((juce::int64) before.id) + " on track "
                            + juce::String ((juce::int64) before.trackId) + " vs "
                            + juce::String ((juce::int64) after.id) + " on track "
                            + juce::String ((juce::int64) after.trackId) + ")";
            return nullptr;
        }
        if (before == after)
        {
            outReason = "refused region edit: the before and after regions are identical (a no-op is not a command)";
            return nullptr;
        }
        juce::String validatorReason;
        std::int64_t knownIds[gc::core::kMaxTracks] {};
        int knownCount = 0;
        for (const auto& track : doc.tracks)
            if (knownCount < gc::core::kMaxTracks)
                knownIds[knownCount++] = track.id;
        if (! project::isValidRegion (after, validatorReason, knownIds, knownCount))
        {
            outReason = "refused region edit: " + validatorReason;
            return nullptr;
        }
        bool assetPresent = false;
        for (const auto& asset : doc.assets)
            if (asset.hashHex == after.hashHex)
            {
                assetPresent = true;
                break;
            }
        if (! assetPresent)
        {
            outReason = juce::String ("refused region edit: hash '") + after.hashHex
                            + "' is not a project asset (the assignment-asset invariant)";
            return nullptr;
        }
        for (auto it = doc.regions.begin(); it != doc.regions.end(); ++it)
        {
            if (it->id != after.id)
                continue;
            if (! (*it == before))
            {
                outReason = juce::String ("region id ") + juce::String ((juce::int64) after.id)
                                + " no longer matches the recorded pre-state";
                return nullptr;
            }
            // The D6 overlap rule, re-checked against the doc MINUS the before
            // region (the edit's own slot is freed by the swap).
            for (const auto& existing : doc.regions)
            {
                if (existing.id == after.id || existing.trackId != after.trackId)
                    continue;
                if (existing.startBar < after.startBar + after.lengthBars
                    && after.startBar < existing.startBar + existing.lengthBars)
                {
                    outReason = juce::String ("refused region edit: '") + existing.name + "' (bars "
                                    + juce::String (existing.startBar) + ".."
                                    + juce::String (existing.startBar + existing.lengthBars) + ") and '"
                                    + after.name + "' (bars " + juce::String (after.startBar) + ".."
                                    + juce::String (after.startBar + after.lengthBars)
                                    + ") would overlap on one track";
                    return nullptr;
                }
            }
            *it = after;
            return std::make_unique<SetRegionCommand> (after, before);   // the exact inverse
        }
        outReason = juce::String ("no region with id ") + juce::String ((juce::int64) after.id);
        return nullptr;
    }

private:
    project::AudioRegion before;
    project::AudioRegion after;
};

class RemoveRegionCommand final : public UndoCommand
{
public:
    // The removal: the region (and the asset THIS command's forward added —
    // the AddRegionCommand inverse carries the hash). The undo restores the
    // region (and re-adds the asset exactly when the forward added it).
    explicit RemoveRegionCommand (project::AudioRegion regionIn, juce::String removeAssetHexIn = {})
        : region (std::move (regionIn)), removeAssetHex (std::move (removeAssetHexIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("remove region '") + region.name + "'";
    }

    [[nodiscard]] juce::String op() const override { return "removeRegion"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("region", project::regionToVar (region));
        if (removeAssetHex.isNotEmpty())
            object->setProperty ("removeAsset", removeAssetHex);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        // The remove-if-added asset's presence is verified BEFORE the region
        // leaves the doc: a half-mutated doc (the region gone, the refusal
        // returned) is never handed back (the pre-state discipline).
        if (removeAssetHex.isNotEmpty())
        {
            bool assetFound = false;
            for (const auto& asset : doc.assets)
                if (asset.hashHex == removeAssetHex)
                {
                    assetFound = true;
                    break;
                }
            if (! assetFound)
            {
                outReason = juce::String ("the region's added asset '") + removeAssetHex
                                + "' is missing from the doc";
                return nullptr;
            }
        }
        for (auto it = doc.regions.begin(); it != doc.regions.end(); ++it)
        {
            if (it->id != region.id)
                continue;
            if (! (*it == region))
            {
                outReason = juce::String ("region id ") + juce::String ((juce::int64) region.id)
                                + " no longer matches the recorded pre-state";
                return nullptr;
            }
            doc.regions.erase (it);
            // The remove-if-added fact (the assignment⇔asset invariant): the
            // inverse's forward added this asset; remove it only when no
            // other doc reference still needs it.
            if (removeAssetHex.isNotEmpty())
            {
                bool stillReferenced = false;
                for (const auto& other : doc.regions)
                    if (other.hashHex == removeAssetHex)
                    {
                        stillReferenced = true;
                        break;
                    }
                for (const auto& program : doc.pads)
                {
                    for (const auto& layer : program.layers)
                        if (layer.hashHex == removeAssetHex)
                            stillReferenced = true;
                    for (const auto& zone : program.zones)
                        if (zone.hashHex == removeAssetHex)
                            stillReferenced = true;
                }
                if (! stillReferenced)
                {
                    bool removed = false;
                    for (auto assetIt = doc.assets.begin(); assetIt != doc.assets.end(); ++assetIt)
                        if (assetIt->hashHex == removeAssetHex)
                        {
                            doc.assets.erase (assetIt);
                            removed = true;
                            break;
                        }
                    if (! removed)
                    {
                        outReason = juce::String ("the region's added asset '") + removeAssetHex
                                        + "' is missing from the doc";
                        return nullptr;
                    }
                }
            }
            return std::make_unique<AddRegionCommand> (region, removeAssetHex);   // the exact inverse
        }
        outReason = juce::String ("no region with id ") + juce::String ((juce::int64) region.id);
        return nullptr;
    }

private:
    project::AudioRegion region;
    juce::String removeAssetHex;
};

inline std::unique_ptr<UndoCommand> AddRegionCommand::apply (project::ProjectDoc& doc, juce::String& outReason)
{
    // The id: the fresh form mints the doc's max+1 (unique, nonzero,
    // never recycled); the rebuilt form carries its own.
    if (region.id == 0)
    {
        std::int64_t maxId = 0;
        for (const auto& existing : doc.regions)
            maxId = std::max (maxId, existing.id);
        region.id = maxId + 1;
    }

    juce::String validatorReason;
    std::int64_t knownIds[gc::core::kMaxTracks] {};
    int knownCount = 0;
    for (const auto& track : doc.tracks)
        if (knownCount < gc::core::kMaxTracks)
            knownIds[knownCount++] = track.id;
    if (! project::isValidRegion (region, validatorReason, knownIds, knownCount))
    {
        outReason = "refused region add: " + validatorReason;
        return nullptr;
    }
    for (const auto& existing : doc.regions)
        if (existing.id == region.id)
        {
            outReason = juce::String ("a region with id ") + juce::String ((juce::int64) region.id)
                            + " already exists";
            return nullptr;
        }
    // The budgets (all-or-nothing, AD-5, named with the numbers).
    int trackRegions = 0;
    for (const auto& existing : doc.regions)
        if (existing.trackId == region.trackId)
            ++trackRegions;
    if (trackRegions + 1 > gc::core::kMaxRegionsPerTrack)
    {
        outReason = juce::String ("refused region add: track id ")
                        + juce::String ((juce::int64) region.trackId) + " carries "
                        + juce::String (trackRegions) + " regions, at the "
                        + juce::String (gc::core::kMaxRegionsPerTrack) + "-region budget";
        return nullptr;
    }
    if (doc.regions.size() + 1 > (std::size_t) gc::core::kMaxRegionsTotal)
    {
        outReason = juce::String ("refused region add: the doc carries ")
                        + juce::String ((int) doc.regions.size()) + " regions, at the "
                        + juce::String (gc::core::kMaxRegionsTotal) + "-region budget";
        return nullptr;
    }
    // The D6 overlap rule: two regions on the same track may not overlap
    // in bar time — the refusal names BOTH regions and the bars.
    for (const auto& existing : doc.regions)
    {
        if (existing.trackId != region.trackId)
            continue;
        if (existing.startBar < region.startBar + region.lengthBars
            && region.startBar < existing.startBar + existing.lengthBars)
        {
            outReason = juce::String ("refused region add: '") + existing.name + "' (bars "
                            + juce::String (existing.startBar) + ".."
                            + juce::String (existing.startBar + existing.lengthBars) + ") and '"
                            + region.name + "' (bars " + juce::String (region.startBar) + ".."
                            + juce::String (region.startBar + region.lengthBars)
                            + ") would overlap on one track";
            return nullptr;
        }
    }
    // The assignment⇔asset invariant: a missing AssetRef is added in the
    // SAME command; the inverse removes exactly the asset THIS command
    // added.
    addedAssetHex = {};
    bool assetPresent = false;
    for (const auto& asset : doc.assets)
        if (asset.hashHex == region.hashHex)
        {
            assetPresent = true;
            break;
        }
    if (! assetPresent)
    {
        doc.assets.push_back (project::AssetRef { region.hashHex });
        addedAssetHex = region.hashHex;
    }

    insertRegionCanonical (doc.regions, region);
    return std::make_unique<RemoveRegionCommand> (region, addedAssetHex);
}

//==============================================================================
// Story 16a (AD-10/AD-22/AD-24): the kit-pack import — ONE undoable composite
// command per import gesture (D6). ONE gesture = ONE command: the command
// auto-adds the pack's assets (the assignment⇔asset invariant, the
// SetPadProgramCommand pattern), replaces the targeted banks' pad programs
// (sparse (bank, pad) slots, absent side = the pad ends unassigned) and sets
// the banks' display names (container v11's project state) — the before/after
// state travels in the record, so the single undo restores the exact
// pre-import pad state and bank names in one step. The pack importer never
// writes the doc: the shells assemble THIS command from the commit result and
// push it through the ONE stack (the engine thread applies it while running).
//
// Pre-state verification on every apply (both directions); the identity
// refusal (a no-op is not a command); the inverse removes exactly the assets
// the forward added — and only when no other doc reference (another pad's
// layer/zone or a region) still needs them.
//==============================================================================
class ImportPadKitCommand final : public UndoCommand
{
public:
    // One pad-program slot transition: absent side = the pad carries no doc
    // entry (unassigned) — the SetPadProgramCommand slot's shape, one slot per
    // (bank, pad) the pack touches.
    struct Slot
    {
        int bank = 0;
        int pad = 0;
        bool beforePresent = false;
        project::PadProgram before;
        bool afterPresent = false;
        project::PadProgram after;
    };

    // The fresh forward (what the shells assemble): the pack's assets, the
    // program slots and the banks' display names before/after.
    ImportPadKitCommand (std::vector<project::AssetRef> assetsIn,
                         std::vector<Slot> slotsIn,
                         std::array<juce::String, gc::core::kPadBanks> bankNamesBeforeIn,
                         std::array<juce::String, gc::core::kPadBanks> bankNamesAfterIn)
        : assets (std::move (assetsIn)),
          slots (std::move (slotsIn)),
          bankNamesBefore (std::move (bankNamesBeforeIn)),
          bankNamesAfter (std::move (bankNamesAfterIn)) {}

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("import pad kit pack (") + juce::String ((int) slots.size())
                   + " pad slot(s), " + juce::String ((int) assets.size()) + " asset(s))";
    }

    [[nodiscard]] juce::String op() const override { return "importPadKit"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        juce::Array<juce::var> assetArray;
        for (const auto& asset : assets)
            assetArray.add (asset.hashHex);
        object->setProperty ("assets", assetArray);
        // The assets the FORWARD added on its own apply (the remove-if-added
        // fact — the factory's inverse reads it). Written only once the
        // forward has applied: an empty list is omitted, and the factory's
        // isVoid() branch treats the absent key as "nothing to remove".
        if (! addedAssetsIfForward.empty())
        {
            juce::Array<juce::var> addedArray;
            for (const auto& hash : addedAssetsIfForward)
                addedArray.add (hash);
            object->setProperty ("addedAssets", addedArray);
        }
        juce::Array<juce::var> slotArray;
        for (const auto& slot : slots)
        {
            auto* slotObject = new juce::DynamicObject();
            slotObject->setProperty ("bank", slot.bank);
            slotObject->setProperty ("pad", slot.pad);
            if (slot.beforePresent)
                slotObject->setProperty ("before", project::programToVar (slot.before));
            if (slot.afterPresent)
                slotObject->setProperty ("after", project::programToVar (slot.after));
            slotArray.add (juce::var (slotObject));
        }
        object->setProperty ("slots", slotArray);
        object->setProperty ("bankNamesBefore", project::bankNamesToVar (bankNamesBefore));
        object->setProperty ("bankNamesAfter", project::bankNamesToVar (bankNamesAfter));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        // The bank names' ONE rule (the loader's — a rebuilt command can never
        // produce a doc this build's own loader refuses).
        for (int b = 0; b < gc::core::kPadBanks; ++b)
        {
            if (! project::isValidBankName (inverseRole ? bankNamesAfter[(std::size_t) b]
                                                        : bankNamesBefore[(std::size_t) b], outReason)
                || ! project::isValidBankName (inverseRole ? bankNamesBefore[(std::size_t) b]
                                                           : bankNamesAfter[(std::size_t) b], outReason))
            {
                outReason = juce::String ("refused pack import: bank ") + juce::String (b) + ": " + outReason;
                return nullptr;
            }
        }

        // The slots' identities + the ONE program validator (the doc's track
        // ids are the routing validator's input — the command's own apply is
        // the ONE authority while running).
        const std::vector<std::int64_t> knownTrackIds = docTrackIdsOf (doc);
        for (std::size_t i = 0; i < slots.size(); ++i)
        {
            const auto& slot = slots[i];
            if (slot.bank < 0 || slot.bank >= gc::core::kPadBanks
                || slot.pad < 0 || slot.pad >= gc::core::kPadsPerBank)
            {
                outReason = juce::String ("refused pack import: slot bank/pad ")
                                + juce::String (slot.bank) + "/" + juce::String (slot.pad)
                                + " is outside 0.." + juce::String (gc::core::kPadBanks - 1)
                                + "/0.." + juce::String (gc::core::kPadsPerBank - 1);
                return nullptr;
            }
            if (slot.beforePresent
                && (slot.before.bank != slot.bank || slot.before.pad != slot.pad))
            {
                outReason = juce::String ("the pack-import record's before program names bank ")
                                + juce::String (slot.before.bank) + " pad " + juce::String (slot.before.pad)
                                + " but the slot targets bank " + juce::String (slot.bank)
                                + " pad " + juce::String (slot.pad);
                return nullptr;
            }
            if (slot.afterPresent
                && (slot.after.bank != slot.bank || slot.after.pad != slot.pad))
            {
                outReason = juce::String ("the pack-import record's after program names bank ")
                                + juce::String (slot.after.bank) + " pad " + juce::String (slot.after.pad)
                                + " but the slot targets bank " + juce::String (slot.bank)
                                + " pad " + juce::String (slot.pad);
                return nullptr;
            }
            juce::String validatorReason;
            if (slot.beforePresent && ! project::isValidPadProgram (slot.before, validatorReason,
                                                                    knownTrackIds.data(), (int) knownTrackIds.size()))
            {
                outReason = "refused pack import (before): " + validatorReason;
                return nullptr;
            }
            if (slot.afterPresent && ! project::isValidPadProgram (slot.after, validatorReason,
                                                                   knownTrackIds.data(), (int) knownTrackIds.size()))
            {
                outReason = "refused pack import (after): " + validatorReason;
                return nullptr;
            }
            // Duplicate slots for one (bank, pad) are malformed (the loader's
            // duplicate-(bank, pad) refusal mirrored): the second restore
            // would overwrite the first's.
            for (std::size_t j = 0; j < i; ++j)
                if (slots[j].bank == slot.bank && slots[j].pad == slot.pad)
                {
                    outReason = juce::String ("the pack-import record carries a duplicate slot for bank ")
                                    + juce::String (slot.bank) + " pad " + juce::String (slot.pad);
                    return nullptr;
                }
        }

        // An identity command (every slot's sides identical, every bank name
        // unchanged and nothing to add) moves nothing — never a no-op undo
        // entry (the SetStepCommand's identity rule).
        bool identity = true;
        if (inverseRole && ! removeAssetsIfAdded.empty())
            identity = false;
        for (const auto& slot : slots)
            if ((slot.beforePresent != slot.afterPresent)
                || (slot.beforePresent && ! (slot.before == slot.after)))
            {
                identity = false;
                break;
            }
        if (identity)
            for (int b = 0; b < gc::core::kPadBanks; ++b)
                if (bankNamesBefore[(std::size_t) b] != bankNamesAfter[(std::size_t) b])
                {
                    identity = false;
                    break;
                }
        if (identity && ! inverseRole)
            for (const auto& asset : assets)
            {
                bool present = false;
                for (const auto& existing : doc.assets)
                    if (existing.hashHex == asset.hashHex)
                    {
                        present = true;
                        break;
                    }
                if (! present)
                {
                    identity = false;
                    break;
                }
            }
        if (identity)
        {
            outReason = "refused pack import: the before and after states are identical (a no-op is not a command)";
            return nullptr;
        }

        // Pre-state verification: every slot's current program, every bank's
        // current name, and (inverse role) every remove-if-added asset's
        // presence — all before anything moves (no half-applied import).
        for (const auto& slot : slots)
        {
            const auto& side = slot.before;   // the members already swap on inverse construction
            const bool sidePresent = slot.beforePresent;
            project::PadProgram current;
            const int currentIndex = findPadIndex (doc, slot.bank, slot.pad);
            const bool currentPresent = currentIndex >= 0;
            if (currentPresent)
                current = doc.pads[(std::size_t) currentIndex];
            if (currentPresent != sidePresent
                || (currentPresent && ! (current == side)))
            {
                outReason = juce::String ("pad ") + juce::String (slot.bank) + "/" + juce::String (slot.pad)
                                + " no longer matches the recorded pre-state";
                return nullptr;
            }
        }
        for (int b = 0; b < gc::core::kPadBanks; ++b)
        {
            const auto& expected = bankNamesBefore[(std::size_t) b];   // the members already swap

            if (doc.bankNames[(std::size_t) b] != expected)
            {
                outReason = juce::String ("bank ") + juce::String (b)
                                + " display name no longer matches the recorded pre-state";
                return nullptr;
            }
        }
        if (inverseRole)
            for (const auto& hash : removeAssetsIfAdded)
            {
                bool present = false;
                for (const auto& existing : doc.assets)
                    if (existing.hashHex == hash)
                    {
                        present = true;
                        break;
                    }
                if (! present)
                {
                    outReason = "cannot undo: asset '" + hash
                                    + "' the command added is no longer in the doc";
                    return nullptr;
                }
                // The removal must never orphan a reference: any pad this
                // command does NOT restore still carrying the hash means the
                // doc diverged from the linear history this inverse encodes —
                // refuse visibly, never guess (the SetPadProgramCommand
                // inverse's scan, batched). The pads this command DOES restore
                // are excluded: their before-programs cannot reference an ADDED
                // hash (the forward only adds a hash absent from doc.assets,
                // and the invariant guarantees any referenced hash pre-exists).
                for (const auto& program : doc.pads)
                {
                    bool slotPad = false;
                    for (const auto& slot : slots)
                        if (slot.bank == program.bank && slot.pad == program.pad)
                        {
                            slotPad = true;
                            break;
                        }
                    if (slotPad)
                        continue;
                    for (const auto& layer : program.layers)
                        if (layer.hashHex == hash)
                        {
                            outReason = juce::String ("cannot undo: pad ") + juce::String (program.bank)
                                            + "/" + juce::String (program.pad) + " still references '" + hash
                                            + "'; the doc no longer matches the recorded history";
                            return nullptr;
                        }
                    for (const auto& zone : program.zones)
                        if (zone.hashHex == hash)
                        {
                            outReason = juce::String ("cannot undo: pad ") + juce::String (program.bank)
                                            + "/" + juce::String (program.pad) + " still references '" + hash
                                            + "' (a zone); the doc no longer matches the recorded history";
                            return nullptr;
                        }
                }
                for (const auto& region : doc.regions)
                    if (region.hashHex == hash)
                    {
                        outReason = juce::String ("cannot undo: region '") + region.name
                                        + "' still references '" + hash
                                        + "'; the doc no longer matches the recorded history";
                        return nullptr;
                    }
            }

        // The mutation: assets, slots, bank names.
        std::vector<juce::String> addedAssetsThisApply;
        if (! inverseRole)
            for (const auto& asset : assets)
            {
                bool present = false;
                for (const auto& existing : doc.assets)
                    if (existing.hashHex == asset.hashHex)
                    {
                        present = true;
                        break;
                    }
                if (! present)
                {
                    doc.assets.push_back (asset);
                    addedAssetsThisApply.push_back (asset.hashHex);
                }
            }
        for (const auto& slot : slots)
        {
            const int currentIndex = findPadIndex (doc, slot.bank, slot.pad);
            const auto& afterSide = slot.after;   // the members already swap on inverse construction
            const bool afterPresent = slot.afterPresent;
            if (! afterPresent)
            {
                if (currentIndex >= 0)
                    doc.pads.erase (doc.pads.begin() + currentIndex);
            }
            else if (currentIndex >= 0)
            {
                doc.pads[(std::size_t) currentIndex] = afterSide;
            }
            else
            {
                auto insertionPoint = doc.pads.begin();
                while (insertionPoint != doc.pads.end()
                       && (insertionPoint->bank < slot.bank
                           || (insertionPoint->bank == slot.bank && insertionPoint->pad < slot.pad)))
                    ++insertionPoint;
                doc.pads.insert (insertionPoint, afterSide);
            }
        }
        for (int b = 0; b < gc::core::kPadBanks; ++b)
            doc.bankNames[(std::size_t) b] = bankNamesAfter[(std::size_t) b];   // the members already swap


        // The inverse's remove-if-added: the assets the forward added leave
        // the doc (their orphan-refusal scan ran above, before anything
        // moved).
        if (inverseRole)
        {
            for (const auto& hash : removeAssetsIfAdded)
                for (auto it = doc.assets.begin(); it != doc.assets.end(); ++it)
                    if (it->hashHex == hash)
                    {
                        doc.assets.erase (it);
                        break;
                    }
        }
        else
        {
            // The forward remembers the fact for record() (the stack
            // serialises the pushed forward's record — the
            // SetPadProgramCommand comment's discipline).
            addedAssetsIfForward = addedAssetsThisApply;
        }

        // The exact opposite-direction command (the slots SWAP their sides:
        // the inverse's members must read the doc's current state as their
        // before, exactly like the bank names do).
        std::vector<Slot> swappedSlots;
        swappedSlots.reserve (slots.size());
        for (const auto& slot : slots)
        {
            Slot swapped;
            swapped.bank = slot.bank;
            swapped.pad = slot.pad;
            swapped.beforePresent = slot.afterPresent;
            swapped.before = slot.after;
            swapped.afterPresent = slot.beforePresent;
            swapped.after = slot.before;
            swappedSlots.push_back (std::move (swapped));
        }
        auto opposite = std::make_unique<ImportPadKitCommand> (assets, swappedSlots, bankNamesAfter, bankNamesBefore);
        if (inverseRole)
        {
            // The inverse's opposite is the fresh forward: its own apply
            // recomputes the remove-if-added list (the SetPadProgramCommand
            // pattern).
        }
        else
        {
            opposite->inverseRole = true;
            opposite->removeAssetsIfAdded = addedAssetsThisApply;
        }
        return opposite;
    }

    // The persisted-history factory's builders (the record's pre/post state):
    // the rebuild's inverse carries the record's remove-if-added list (the
    // remove-if-added fact travels through this seam).
    [[nodiscard]] static std::unique_ptr<ImportPadKitCommand> makeRebuiltForward (
        std::vector<project::AssetRef> assetsIn, std::vector<Slot> slotsIn,
        std::array<juce::String, gc::core::kPadBanks> bankNamesBeforeIn,
        std::array<juce::String, gc::core::kPadBanks> bankNamesAfterIn)
    {
        return std::make_unique<ImportPadKitCommand> (std::move (assetsIn), std::move (slotsIn),
                                                      std::move (bankNamesBeforeIn),
                                                      std::move (bankNamesAfterIn));
    }

    [[nodiscard]] static std::unique_ptr<ImportPadKitCommand> makeRebuiltInverse (
        std::vector<project::AssetRef> assetsIn, std::vector<Slot> slotsIn,
        std::array<juce::String, gc::core::kPadBanks> bankNamesBeforeIn,
        std::array<juce::String, gc::core::kPadBanks> bankNamesAfterIn,
        std::vector<juce::String> removeAssetsIfAddedIn)
    {
        auto command = std::make_unique<ImportPadKitCommand> (std::move (assetsIn), std::move (slotsIn),
                                                              std::move (bankNamesBeforeIn),
                                                              std::move (bankNamesAfterIn));
        command->inverseRole = true;
        command->removeAssetsIfAdded = std::move (removeAssetsIfAddedIn);
        return command;
    }

private:
    // The doc's track ids in doc order (the routing validator's input).
    [[nodiscard]] static std::vector<std::int64_t> docTrackIdsOf (const project::ProjectDoc& doc)
    {
        std::vector<std::int64_t> ids;
        ids.reserve (doc.tracks.size());
        for (const auto& track : doc.tracks)
            ids.push_back (track.id);
        return ids;
    }

    [[nodiscard]] static int findPadIndex (const project::ProjectDoc& doc, int bank, int pad)
    {
        for (std::size_t i = 0; i < doc.pads.size(); ++i)
            if (doc.pads[i].bank == bank && doc.pads[i].pad == pad)
                return (int) i;
        return -1;
    }

    std::vector<project::AssetRef> assets;
    std::vector<Slot> slots;
    std::array<juce::String, gc::core::kPadBanks> bankNamesBefore;
    std::array<juce::String, gc::core::kPadBanks> bankNamesAfter;
    bool inverseRole = false;                    // set only on apply()-constructed inverses
    std::vector<juce::String> removeAssetsIfAdded;   // the assets the forward added
    std::vector<juce::String> addedAssetsIfForward;  // filled by the forward's apply; persisted through record()
};

//==============================================================================
// The persisted-history factory: rebuilds the forward/inverse command pair from
// an (op, record) pair — construction only, never touching the doc. UndoStack's
// history restore routes through this; an unknown op is a visible refusal.
//
// Story 12: the program/step records rebuild through the LENIENT read (the
// story-10 precedent): a v6-era container's history records carry no kind and
// no note keys, and a v6 build's stack must still restore — so the factory
// reads with format_version 6, where absent keys read the migrated defaults
// and PRESENT keys always parse as integers. A v7-era record (this build's
// writer) carries every key, so the rebuild is still exact both directions;
// the doc's own load path keeps the strict v7 rule.
//==============================================================================
struct CommandPair
{
    std::unique_ptr<UndoCommand> forward;
    std::unique_ptr<UndoCommand> inverse;
};

[[nodiscard]] inline bool makeCommandPairFromRecord (const juce::String& op, const juce::var& record, CommandPair& outPair, juce::String& outReason)
{
    if (op == "setTempo")
    {
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before) || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = "setTempo record lacks integer before/after";
            return false;
        }
        if (before < kMinTempoMilliBpm || after < kMinTempoMilliBpm)
        {
            outReason = juce::String ("setTempo record carries a tempo outside the persisted range (must be >= ") + juce::String (kMinTempoMilliBpm) + ")";
            return false;
        }
        outPair.forward = std::make_unique<SetTempoCommand> (before, after);
        outPair.inverse = std::make_unique<SetTempoCommand> (after, before);
        return true;
    }

    if (op == "setCaptureTier")
    {
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = "setCaptureTier record lacks integer before/after";
            return false;
        }
        // Story 8: the record's tiers are validated through the LOADER'S ONE
        // rule (the :14-24 discipline — a rebuilt command must never produce a
        // doc this build's own loader refuses). Both sides must be locked
        // tier values; the refusal names them.
        juce::String tierReason;
        if (! project::isValidCaptureVelocity (before, tierReason)
            || ! project::isValidCaptureVelocity (after, tierReason))
        {
            outReason = juce::String ("setCaptureTier record carries a tier outside the locked set: ") + tierReason;
            return false;
        }
        outPair.forward = std::make_unique<SetCaptureTierCommand> (before, after);
        outPair.inverse = std::make_unique<SetCaptureTierCommand> (after, before);
        return true;
    }

    if (op == "setTrackMixer")
    {
        auto* object = record.getDynamicObject();
        std::int64_t id = 0;
        int lb = 0, pb = 0, la = 0, pa = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("id"), id)
            || ! project::detail::varToInt (object->getProperty ("level_before"), lb) || ! project::detail::varToInt (object->getProperty ("pan_before"), pb)
            || ! project::detail::varToInt (object->getProperty ("level_after"), la) || ! project::detail::varToInt (object->getProperty ("pan_after"), pa))
        {
            outReason = "setTrackMixer record lacks its integer fields";
            return false;
        }
        if (lb < kMinLevelPercent || lb > kMaxLevelPercent || la < kMinLevelPercent || la > kMaxLevelPercent
            || pb < kMinPan || pb > kMaxPan || pa < kMinPan || pa > kMaxPan)
        {
            outReason = juce::String ("setTrackMixer record carries a level outside ") + juce::String (kMinLevelPercent) + ".." + juce::String (kMaxLevelPercent)
                            + " or a pan outside " + juce::String (kMinPan) + ".." + juce::String (kMaxPan);
            return false;
        }
        outPair.forward = std::make_unique<SetTrackMixerCommand> (id, lb, pb, la, pa);
        outPair.inverse = std::make_unique<SetTrackMixerCommand> (id, la, pa, lb, pb);
        return true;
    }

    if (op == "addTrack" || op == "removeTrack")
    {
        // Story 13 (D7): the record may carry the wrapped shape
        // { track, routedPrograms } (a removal with routed pads, or the inverse
        // add) — or the legacy bare track record. The routed programs rebuild
        // through the LENIENT read (a rebuilt record's routing re-validates at
        // the command's own apply against the live doc).
        project::Track track;
        std::vector<project::PadProgram> routedPrograms;
        std::vector<project::Clip> removedClips;
        std::vector<project::ArrangementSpan> removedSpans;
        std::vector<project::AudioRegion> removedRegions;
        auto* object = record.getDynamicObject();
        const bool wrapped = object != nullptr && object->hasProperty ("track");
        if (wrapped)
        {
            if (! project::trackFromVar (object->getProperty ("track"), track, outReason))
            {
                outReason = "bad track record: " + outReason;
                return false;
            }
            const auto routedVar = object->getProperty ("routedPrograms");
            if (routedVar.isVoid() || ! routedVar.isArray())
            {
                outReason = "the wrapped addTrack/removeTrack record's 'routedPrograms' is not an array";
                return false;
            }
            for (const auto& programVar : *routedVar.getArray())
            {
                project::PadProgram program;
                if (! project::programFromVar (programVar, program, outReason, kHistoryRecordLenientVersion,
                                               nullptr, /* unchecked membership (re-validated at apply) */ -1))
                {
                    outReason = "bad routed program record: " + outReason;
                    return false;
                }
                if (program.outputTrackId != track.id)
                {
                    outReason = juce::String ("the D7 record's routed program (bank ")
                                    + juce::String (program.bank) + " pad " + juce::String (program.pad)
                                    + ") does not name the record's track id";
                    return false;
                }
                routedPrograms.push_back (std::move (program));
            }
            // Story 14 (D8): the clip/span cascade restore rides the SAME
            // record (both keys optional — the legacy wrapped shape reads
            // empty). The clips rebuild through the LENIENT read (the
            // membership re-validates at the command's own apply); every clip
            // must name the record's track, and every span one of the
            // record's clips.
            const auto clipsVar = object->getProperty ("removedClips");
            if (! clipsVar.isVoid())
            {
                if (! clipsVar.isArray())
                {
                    outReason = "the wrapped addTrack/removeTrack record's 'removedClips' is not an array";
                    return false;
                }
                for (const auto& clipVar : *clipsVar.getArray())
                {
                    project::Clip clip;
                    if (! project::clipFromVar (clipVar, clip, outReason, nullptr, -1, kHistoryRecordLenientVersion))
                    {
                        outReason = "bad removed-clip record: " + outReason;
                        return false;
                    }
                    if (clip.trackId != track.id)
                    {
                        outReason = juce::String ("the story-14 record's clip '") + clip.name
                                        + "' does not name the record's track id";
                        return false;
                    }
                    for (const auto& existing : removedClips)
                        if (existing.id == clip.id)
                        {
                            outReason = juce::String ("the story-14 record carries a duplicate clip id ")
                                            + juce::String ((juce::int64) clip.id);
                            return false;
                        }
                    removedClips.push_back (std::move (clip));
                }
            }
            const auto spansVar = object->getProperty ("removedSpans");
            if (! spansVar.isVoid())
            {
                if (! spansVar.isArray())
                {
                    outReason = "the wrapped addTrack/removeTrack record's 'removedSpans' is not an array";
                    return false;
                }
                for (const auto& spanVar : *spansVar.getArray())
                {
                    project::ArrangementSpan span;
                    if (! project::arrangementSpanFromVar (spanVar, span, outReason))
                    {
                        outReason = "bad removed-span record: " + outReason;
                        return false;
                    }
                    bool namesRecordClip = false;
                    for (const auto& clip : removedClips)
                        if (clip.id == span.clipId)
                        {
                            namesRecordClip = true;
                            break;
                        }
                    if (! namesRecordClip)
                    {
                        outReason = juce::String ("the story-14 record's span names clip id ")
                                        + juce::String ((juce::int64) span.clipId)
                                        + ", which is not one of the record's clips";
                        return false;
                    }
                    for (const auto& existing : removedSpans)
                        if (existing == span)
                        {
                            outReason = juce::String ("the story-14 record carries a duplicate span for clip id ")
                                            + juce::String ((juce::int64) span.clipId);
                            return false;
                        }
                    removedSpans.push_back (std::move (span));
                }
            }
            // Story 15 (D11): the region cascade restore rides the SAME record
            // (the legacy wrapped shape reads empty). Each region must name
            // the record's track.
            const auto regionsVar = object->getProperty ("removedRegions");
            if (! regionsVar.isVoid())
            {
                if (! regionsVar.isArray())
                {
                    outReason = "the wrapped addTrack/removeTrack record's 'removedRegions' is not an array";
                    return false;
                }
                for (const auto& regionVar : *regionsVar.getArray())
                {
                    project::AudioRegion region;
                    if (! project::regionFromVar (regionVar, region, outReason, nullptr, -1))
                    {
                        outReason = "bad removed-region record: " + outReason;
                        return false;
                    }
                    if (region.trackId != track.id)
                    {
                        outReason = juce::String ("the story-15 record's region '") + region.name
                                        + "' does not name the record's track id";
                        return false;
                    }
                    for (const auto& existing : removedRegions)
                        if (existing.id == region.id)
                        {
                            outReason = juce::String ("the story-15 record carries a duplicate region id ")
                                            + juce::String ((juce::int64) region.id);
                            return false;
                        }
                    removedRegions.push_back (std::move (region));
                }
            }
        }
        else if (! project::trackFromVar (record, track, outReason))
        {
            outReason = "bad track record: " + outReason;
            return false;
        }
        outPair.forward = std::make_unique<AddTrackCommand> (track, routedPrograms, removedClips, removedSpans, removedRegions);
        outPair.inverse = std::make_unique<RemoveTrackCommand> (track, routedPrograms, removedClips, removedSpans, removedRegions);
        if (op == "removeTrack")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    if (op == "setInsert")
    {
        // Story 13: the insert command's record — target (a track id or
        // kNoTrackId = master), slot, and the before/after typed slots through
        // the ONE validator (a rebuilt command can never produce a doc this
        // build's loader refuses).
        auto* object = record.getDynamicObject();
        std::int64_t target = 0;
        int slot = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("target"), target)
            || ! project::detail::varToInt (object->getProperty ("slot"), slot))
        {
            outReason = "setInsert record lacks its integer target/slot";
            return false;
        }
        project::InsertSlot before, after;
        if (! project::insertFromVar (object->getProperty ("before"), before, outReason)
            || ! project::insertFromVar (object->getProperty ("after"), after, outReason))
        {
            outReason = "bad setInsert slot record: " + outReason;
            return false;
        }
        const bool masterSlot = target == gc::core::kNoTrackId;
        const int slotBudget = masterSlot ? gc::core::kMaxMasterInserts : gc::core::kMaxInsertsPerTrack;
        if (target != gc::core::kNoTrackId && target < 1)
        {
            outReason = juce::String ("setInsert record carries a non-track target id ") + juce::String ((juce::int64) target);
            return false;
        }
        if (slot < 0 || slot >= slotBudget)
        {
            outReason = juce::String ("setInsert record's slot ") + juce::String (slot) + " is outside 0.."
                            + juce::String (slotBudget - 1);
            return false;
        }
        if (before == after)
        {
            outReason = "the setInsert record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetInsertCommand> (target, slot, before, after);
        outPair.inverse = std::make_unique<SetInsertCommand> (target, slot, after, before);
        return true;
    }

    if (op == "setMasterMixer")
    {
        // Story 13 (D6): the master level's record — the SetTempo clone over
        // the ONE persisted level range.
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = "setMasterMixer record lacks integer before/after";
            return false;
        }
        if (before < kMinLevelPercent || before > kMaxLevelPercent
            || after < kMinLevelPercent || after > kMaxLevelPercent)
        {
            outReason = juce::String ("setMasterMixer record carries a level outside ")
                            + juce::String (kMinLevelPercent) + ".." + juce::String (kMaxLevelPercent);
            return false;
        }
        if (before == after)
        {
            outReason = "the setMasterMixer record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetMasterMixerCommand> (before, after);
        outPair.inverse = std::make_unique<SetMasterMixerCommand> (after, before);
        return true;
    }

    if (op == "setSend")
    {
        // Story 13 (D2): the send amount's record — a track id, the fixed bus
        // 1..kMaxSendBuses and the before/after amounts inside 0..127.
        auto* object = record.getDynamicObject();
        std::int64_t id = 0;
        int bus = 0, before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("id"), id)
            || ! project::detail::varToInt (object->getProperty ("bus"), bus)
            || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = "setSend record lacks its integer id/bus/before/after";
            return false;
        }
        if (id < 1)
        {
            outReason = juce::String ("setSend record carries a non-track id ") + juce::String ((juce::int64) id);
            return false;
        }
        if (bus < 1 || bus > gc::core::kMaxSendBuses)
        {
            outReason = juce::String ("setSend record carries a bus outside 1..") + juce::String (gc::core::kMaxSendBuses);
            return false;
        }
        if (before < 0 || before > 127 || after < 0 || after > 127)
        {
            outReason = juce::String ("setSend record carries an amount outside 0..127 (")
                            + juce::String (before) + " / " + juce::String (after) + ")";
            return false;
        }
        if (before == after)
        {
            outReason = "the setSend record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetSendCommand> (id, bus, before, after);
        outPair.inverse = std::make_unique<SetSendCommand> (id, bus, after, before);
        return true;
    }

    if (op == "addAsset" || op == "removeAsset")
    {
        project::AssetRef asset;
        std::vector<project::PadProgram> wholePrograms;
        std::vector<ProgramPatch> patches;
        std::vector<project::AudioRegion> removedRegions;

        auto* object = record.getDynamicObject();
        if (object != nullptr && (object->hasProperty ("whole") || object->hasProperty ("patches")
                                  || object->hasProperty ("removedRegions")))
        {
            // Story-7 layer-cascade shape: whole programs and/or from/to
            // patches (a partial cascade with no fully-removed pad carries
            // patches only). The legacy `pads` key and this shape are mutually
            // exclusive — a record carrying BOTH would silently drop one
            // side's restores.
            if (object->hasProperty ("pads"))
            {
                outReason = "the asset record carries both the legacy 'pads' shape and the story-7 'whole'/'patches' shape; such a record is ambiguous";
                return false;
            }
            if (! project::assetFromVar (object->getProperty ("asset"), asset, outReason))
            {
                outReason = "bad asset record: " + outReason;
                return false;
            }
            // The story-7 shape's optional region cascade (story 15): a
            // PRESENT key must be an array; every region must name the
            // record's asset (the cascade that produced the record cleared
            // entries naming it).
            const auto assetRegionsVar = object->getProperty ("removedRegions");
            if (! assetRegionsVar.isVoid() && ! assetRegionsVar.isArray())
            {
                outReason = "the asset record's 'removedRegions' is not an array";
                return false;
            }
            for (const auto& regionVar : (assetRegionsVar.isVoid() ? juce::Array<juce::var>() : *assetRegionsVar.getArray()))
            {
                project::AudioRegion region;
                if (! project::regionFromVar (regionVar, region, outReason, nullptr, -1))
                {
                    outReason = "bad asset record region: " + outReason;
                    return false;
                }
                if (region.hashHex != asset.hashHex)
                {
                    outReason = juce::String ("the asset record's region '") + region.name
                                    + "' names hash '" + region.hashHex + "' but the record's asset is '"
                                    + asset.hashHex + "'";
                    return false;
                }
                for (const auto& existing : removedRegions)
                    if (existing.id == region.id)
                    {
                        outReason = juce::String ("the asset record carries a duplicate region id ")
                                        + juce::String ((juce::int64) region.id);
                        return false;
                    }
                removedRegions.push_back (std::move (region));
            }
            // The two story-7 payload keys are each optional (a cascade may
            // carry only whole entries, only patches, or both — the dispatch
            // above guaranteed at least one); a PRESENT key must be an array.
            const auto wholeVar = object->getProperty ("whole");
            if (! wholeVar.isVoid() && ! wholeVar.isArray())
            {
                outReason = "the asset record's 'whole' is not an array";
                return false;
            }
            for (const auto& programVar : (wholeVar.isVoid() ? juce::Array<juce::var>() : *wholeVar.getArray()))
            {
                project::PadProgram program;
                if (! project::programFromVar (programVar, program, outReason, kHistoryRecordLenientVersion,
                                               nullptr, -1))
                {
                    outReason = "bad whole program record: " + outReason;
                    return false;
                }
                // The restored programs reference the record's OWN asset (the
                // cascade that produced the record cleared entries naming it).
                // Story 12: the check covers the melodic zones too.
                for (const auto& layer : program.layers)
                    if (layer.hashHex != asset.hashHex)
                    {
                        outReason = juce::String ("the asset record's whole program (bank ")
                                        + juce::String (program.bank) + " pad " + juce::String (program.pad)
                                        + ") names hash '" + layer.hashHex + "' but the record's asset is '"
                                        + asset.hashHex + "'";
                        return false;
                    }
                for (const auto& zone : program.zones)
                    if (zone.hashHex != asset.hashHex)
                    {
                        outReason = juce::String ("the asset record's whole program (bank ")
                                        + juce::String (program.bank) + " pad " + juce::String (program.pad)
                                        + ") names zone hash '" + zone.hashHex + "' but the record's asset is '"
                                        + asset.hashHex + "'";
                        return false;
                    }
                wholePrograms.push_back (std::move (program));
            }
            const auto patchesVar = object->getProperty ("patches");
            if (! patchesVar.isVoid() && ! patchesVar.isArray())
            {
                outReason = "the asset record's 'patches' is not an array";
                return false;
            }
            for (const auto& patchVar : (patchesVar.isVoid() ? juce::Array<juce::var>() : *patchesVar.getArray()))
            {
                auto* patchObject = patchVar.getDynamicObject();
                ProgramPatch patch;
                if (patchObject == nullptr || ! project::detail::varToInt (patchObject->getProperty ("bank"), patch.bank)
                    || ! project::detail::varToInt (patchObject->getProperty ("pad"), patch.pad)
                    || ! project::programFromVar (patchObject->getProperty ("from"), patch.from, outReason, kHistoryRecordLenientVersion, nullptr, -1)
                    || ! project::programFromVar (patchObject->getProperty ("to"), patch.to, outReason, kHistoryRecordLenientVersion, nullptr, -1))
                {
                    outReason = "bad patch record (" + outReason + ")";
                    return false;
                }
                // Two patches for one (bank, pad) is malformed (the same
                // loader rule the whole entries mirror): the second restore
                // would overwrite the first's.
                for (const auto& existing : patches)
                    if (existing.bank == patch.bank && existing.pad == patch.pad)
                    {
                        outReason = juce::String ("the asset record carries a duplicate patch for bank ")
                                        + juce::String (patch.bank) + " pad " + juce::String (patch.pad);
                        return false;
                    }
                if (patch.bank < 0 || patch.bank >= gc::core::kPadBanks || patch.pad < 0 || patch.pad >= gc::core::kPadsPerBank)
                {
                    outReason = juce::String ("the asset record's patch carries a bank/pad outside 0..")
                                    + juce::String (gc::core::kPadBanks - 1) + "/0.."
                                    + juce::String (gc::core::kPadsPerBank - 1);
                    return false;
                }
                // The PATCHED side lost the removed hash by construction;
                // carrying it would poison the doc — refused, naming it. The
                // FROM side is the pre-cascade state and may legitimately carry
                // OTHER hashes (the surviving layers reference their own
                // assets, which the real doc already carried — the record
                // cannot and must not re-verify them against the cascade's
                // single asset). Story 12: the check covers the zones too.
                const auto& to = patch.to;
                for (const auto& layer : to.layers)
                    if (layer.hashHex == asset.hashHex)
                    {
                        outReason = juce::String ("the asset record's patched program (bank ")
                                        + juce::String (patch.bank) + " pad " + juce::String (patch.pad)
                                        + ") still references the removed hash '" + asset.hashHex + "'";
                        return false;
                    }
                for (const auto& zone : to.zones)
                    if (zone.hashHex == asset.hashHex)
                    {
                        outReason = juce::String ("the asset record's patched program (bank ")
                                        + juce::String (patch.bank) + " pad " + juce::String (patch.pad)
                                        + ") still references the removed hash '" + asset.hashHex + "' (a zone)";
                        return false;
                    }
                patches.push_back (std::move (patch));
            }
        }
        else if (object != nullptr && object->hasProperty ("asset"))
        {
            // Story-6 legacy cascade shape: the record carries the asset and
            // the single-hash pad entries the (re)move restores or clears.
            // Each entry translates to a one-layer program with the documented
            // migration defaults — exactly the shape the v2→v3 doc migration
            // produces, so a restored story-6 removal lands on a v3 doc
            // consistently.
            if (! project::assetFromVar (object->getProperty ("asset"), asset, outReason))
            {
                outReason = "bad asset record: " + outReason;
                return false;
            }
            const auto padsVar = object->getProperty ("pads");
            if (! padsVar.isArray())
            {
                outReason = "the asset record's pads is not an array";
                return false;
            }
            for (const auto& padVar : *padsVar.getArray())
            {
                auto* padObject = padVar.getDynamicObject();
                int bank = 0, pad = 0;
                if (padObject == nullptr || ! project::detail::varToInt (padObject->getProperty ("bank"), bank)
                    || ! project::detail::varToInt (padObject->getProperty ("pad"), pad))
                {
                    outReason = "bad legacy pad record: missing integer bank/pad";
                    return false;
                }
                if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
                {
                    outReason = juce::String ("the asset record carries a bank/pad outside 0..")
                                    + juce::String (gc::core::kPadBanks - 1) + "/0.."
                                    + juce::String (gc::core::kPadsPerBank - 1);
                    return false;
                }
                // The loader's duplicate-(bank, pad) refusal, mirrored (triage
                // #28): a record with two entries for one pad would poison the
                // doc — the next save writes the duplicate and the next load
                // refuses, leaving the project unloadable.
                for (const auto& existing : wholePrograms)
                    if (existing.bank == bank && existing.pad == pad)
                    {
                        outReason = juce::String ("the asset record carries a duplicate pad assignment for bank ")
                                        + juce::String (bank) + " pad " + juce::String (pad);
                        return false;
                    }
                // The restored entries reference the record's OWN asset (the
                // cascade that produced the record cleared entries naming it).
                // An entry naming another hash would rebuild a pair whose
                // inverse removes one asset while a pad still references
                // another — the assignment⇔asset invariant would break on the
                // first undo. Refused, naming both.
                const auto hash = padObject->getProperty ("hash").toString().toLowerCase();
                if (hash != asset.hashHex)
                {
                    outReason = juce::String ("the asset record's pad entry (bank ") + juce::String (bank)
                                    + " pad " + juce::String (pad) + ") names hash '" + hash
                                    + "' but the record's asset is '" + asset.hashHex + "'";
                    return false;
                }
                wholePrograms.push_back (project::migrateLegacyPadProgram (bank, pad, hash));
            }
        }
        else
        {
            // Legacy story-4 shape: a bare asset record, no cascade entries.
            if (! project::assetFromVar (record, asset, outReason))
            {
                outReason = "bad asset record: " + outReason;
                return false;
            }
        }
        outPair.forward = std::make_unique<AddAssetCommand> (asset, wholePrograms, patches, removedRegions);
        outPair.inverse = std::make_unique<RemoveAssetCommand> (asset);
        if (op == "removeAsset")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    if (op == "setPadProgram")
    {
        auto* object = record.getDynamicObject();
        int bank = 0, pad = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || ! project::detail::varToInt (object->getProperty ("pad"), pad))
        {
            outReason = "setPadProgram record lacks its integer bank/pad";
            return false;
        }
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
        {
            outReason = juce::String ("setPadProgram record carries a bank/pad outside 0..")
                            + juce::String (gc::core::kPadBanks - 1) + "/0.."
                            + juce::String (gc::core::kPadsPerBank - 1);
            return false;
        }
        SetPadProgramCommand::Slot before, after;
        if (object->hasProperty ("before"))
        {
            before.present = true;
            // The factory's leniency extends to routing (story 13): the
            // record's route re-validates at the command's own apply against
            // the live doc, so membership is unchecked here (-1).
            if (! project::programFromVar (object->getProperty ("before"), before.program, outReason, kHistoryRecordLenientVersion,
                                           nullptr, -1))
            {
                outReason = "bad before program record: " + outReason;
                return false;
            }
        }
        if (object->hasProperty ("after"))
        {
            after.present = true;
            if (! project::programFromVar (object->getProperty ("after"), after.program, outReason, kHistoryRecordLenientVersion,
                                           nullptr, -1))
            {
                outReason = "bad after program record: " + outReason;
                return false;
            }
        }
        // The records must carry the command's OWN bank/pad — a slot naming a
        // different pad would apply a foreign program to this pad (unreachable
        // except through corrupt or hand-edited history; refused loudly).
        for (const auto* slot : { &before, &after })
            if (slot->present
                && (slot->program.bank != bank || slot->program.pad != pad))
            {
                outReason = juce::String ("the setPadProgram record's program names bank ")
                                + juce::String (slot->program.bank) + " pad " + juce::String (slot->program.pad)
                                + " but the command targets bank " + juce::String (bank) + " pad " + juce::String (pad);
                return false;
            }
        // An identity record (before == after) that claims to have added
        // assets would rebuild an inverse that removes assets the pad still
        // references — refused here, loudly, instead of at undo time.
        std::vector<juce::String> addedAssets;
        const juce::var addedVar = object->getProperty ("addedAssets");
        // A PRESENT addedAssets key must be an array — a silently-skipped
        // non-array would drop the remove-if-added facts and the rebuilt
        // inverse would never remove the assets the forward added.
        if (! addedVar.isVoid() && addedVar.getArray() == nullptr)
        {
            outReason = "the setPadProgram record's addedAssets is not an array";
            return false;
        }
        if (auto* addedArray = addedVar.getArray())
            for (const auto& hashVar : *addedArray)
            {
                const auto hash = hashVar.toString().toLowerCase();
                if (! project::detail::isContentHash64 (hash))
                {
                    outReason = "the setPadProgram record's addedAssets entry is not a 64-digit lowercase hex content hash";
                    return false;
                }
                addedAssets.push_back (hash);
            }
        if (before == after && ! addedAssets.empty())
        {
            outReason = juce::String ("the setPadProgram record is an identity (before == after) yet claims it added assets; such a record would remove assets the pad still references");
            return false;
        }
        outPair.forward = std::make_unique<SetPadProgramCommand> (bank, pad, before, after);
        outPair.inverse = SetPadProgramCommand::inverseOf (bank, pad, after, before, addedAssets);
        return true;
    }

    if (op == "setStep")
    {
        auto* object = record.getDynamicObject();
        int bank = 0, pad = 0, stepIndex = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || ! project::detail::varToInt (object->getProperty ("pad"), pad)
            || ! project::detail::varToInt (object->getProperty ("step"), stepIndex))
        {
            outReason = "setStep record lacks its integer bank/pad/step";
            return false;
        }
        // Story 12: the record identity's note (the lenient read: a legacy
        // record without the key reads the drum sentinel).
        int note = gc::core::kNoteUnset;
        if (object != nullptr && ! project::detail::varToInt (object->getProperty ("note"), note))
        {
            // A PRESENT non-integer note is malformed; an ABSENT key is the
            // legacy drum record (the varToInt default above stands).
            if (! object->getProperty ("note").isVoid())
            {
                outReason = "setStep record carries a non-integer note";
                return false;
            }
        }
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank
            || stepIndex < 0 || stepIndex >= gc::core::kMaxPatternLength)
        {
            outReason = juce::String ("setStep record carries a bank/pad/step outside 0..")
                            + juce::String (gc::core::kPadBanks - 1) + "/0.."
                            + juce::String (gc::core::kPadsPerBank - 1) + "/0.."
                            + juce::String (gc::core::kMaxPatternLength - 1);
            return false;
        }
        SetStepCommand::Slot before, after;
        if (object->hasProperty ("before"))
        {
            before.present = true;
            if (! project::patternStepFromVar (object->getProperty ("before"), before.step, outReason, kHistoryRecordLenientVersion))
            {
                outReason = "bad before step record: " + outReason;
                return false;
            }
        }
        if (object->hasProperty ("after"))
        {
            after.present = true;
            if (! project::patternStepFromVar (object->getProperty ("after"), after.step, outReason, kHistoryRecordLenientVersion))
            {
                outReason = "bad after step record: " + outReason;
                return false;
            }
        }
        // The records must carry the command's OWN note-qualified slot — a
        // record naming a different (bank, pad, step, note) would apply a
        // foreign step (the setPadProgram discipline; unreachable except
        // through corrupt or hand-edited history).
        for (const auto* slot : { &before, &after })
            if (slot->present
                && (slot->step.bank != bank || slot->step.pad != pad || slot->step.step != stepIndex
                    || slot->step.note != note))
            {
                outReason = juce::String ("the setStep record names bank ")
                                + juce::String (slot->step.bank) + " pad " + juce::String (slot->step.pad)
                                + " step " + juce::String (slot->step.step) + " note " + juce::String (slot->step.note)
                                + " but the command targets bank " + juce::String (bank)
                                + " pad " + juce::String (pad) + " step " + juce::String (stepIndex)
                                + " note " + juce::String (note);
                return false;
            }
        // A rebuilt record must pass the ONE validator's per-step rule — a
        // rebuilt command can never produce a doc this build's loader refuses.
        juce::String stepReason;
        if (before.present && ! project::isValidPatternStep (before.step, stepReason))
        {
            outReason = juce::String ("setStep record's before step is outside its persisted range: ") + stepReason;
            return false;
        }
        if (after.present && ! project::isValidPatternStep (after.step, stepReason))
        {
            outReason = juce::String ("setStep record's after step is outside its persisted range: ") + stepReason;
            return false;
        }
        if (before == after)
        {
            outReason = "the setStep record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetStepCommand> (bank, pad, stepIndex, note, before, after);
        outPair.inverse = std::make_unique<SetStepCommand> (bank, pad, stepIndex, note, after, before);
        return true;
    }

    if (op == "setStepNote")
    {
        auto* object = record.getDynamicObject();
        int bank = 0, pad = 0, stepIndex = 0, note = gc::core::kNoteUnset, newNote = gc::core::kNoteUnset;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || ! project::detail::varToInt (object->getProperty ("pad"), pad)
            || ! project::detail::varToInt (object->getProperty ("step"), stepIndex)
            || ! project::detail::varToInt (object->getProperty ("note"), note)
            || ! project::detail::varToInt (object->getProperty ("newNote"), newNote))
        {
            outReason = "setStepNote record lacks its integer bank/pad/step/note/newNote";
            return false;
        }
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank
            || stepIndex < 0 || stepIndex >= gc::core::kMaxPatternLength)
        {
            outReason = juce::String ("setStepNote record carries a bank/pad/step outside 0..")
                            + juce::String (gc::core::kPadBanks - 1) + "/0.."
                            + juce::String (gc::core::kPadsPerBank - 1) + "/0.."
                            + juce::String (gc::core::kMaxPatternLength - 1);
            return false;
        }
        if (note < gc::core::kMinNote || note > gc::core::kMaxNote
            || newNote < gc::core::kMinNote || newNote > gc::core::kMaxNote)
        {
            outReason = juce::String ("setStepNote record carries a note outside ")
                            + juce::String (gc::core::kMinNote) + ".." + juce::String (gc::core::kMaxNote)
                            + " (a drum record has no note to move)";
            return false;
        }
        if (note == newNote)
        {
            outReason = "the setStepNote record is an identity (note == newNote); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetStepNoteCommand> (bank, pad, stepIndex, note, newNote);
        outPair.inverse = std::make_unique<SetStepNoteCommand> (bank, pad, stepIndex, newNote, note);
        return true;
    }

    if (op == "setPatternLength" || op == "setSwing")
    {
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = juce::String (op) + " record lacks integer before/after";
            return false;
        }
        // Both sides through the LOADER'S ONE persisted ranges (the
        // :14-24 discipline — a rebuilt command must never produce a doc this
        // build's own loader refuses). The refusal names the range.
        const bool inRange = op == "setPatternLength"
                                 ? (before >= gc::core::kMinPatternLength && before <= gc::core::kMaxPatternLength
                                    && after >= gc::core::kMinPatternLength && after <= gc::core::kMaxPatternLength)
                                 : (before >= gc::core::kMinSwingPercent && before <= gc::core::kMaxSwingPercent
                                    && after >= gc::core::kMinSwingPercent && after <= gc::core::kMaxSwingPercent);
        if (! inRange)
        {
            outReason = op == "setPatternLength"
                            ? juce::String ("setPatternLength record carries a length outside ")
                                  + juce::String (gc::core::kMinPatternLength) + ".." + juce::String (gc::core::kMaxPatternLength)
                            : juce::String ("setSwing record carries a swing outside ")
                                  + juce::String (gc::core::kMinSwingPercent) + ".." + juce::String (gc::core::kMaxSwingPercent);
            return false;
        }
        if (before == after)
        {
            outReason = juce::String (op) + " record is an identity (before == after); such a record is not a command";
            return false;
        }
        if (op == "setPatternLength")
        {
            outPair.forward = std::make_unique<SetPatternLengthCommand> (before, after);
            outPair.inverse = std::make_unique<SetPatternLengthCommand> (after, before);
        }
        else
        {
            outPair.forward = std::make_unique<SetSwingCommand> (before, after);
            outPair.inverse = std::make_unique<SetSwingCommand> (after, before);
        }
        return true;
    }

    if (op == "setCountInBars" || op == "setQuantiseStrength")
    {
        // Story 10: the settings clones' factory branch — the same shape as
        // the length/swing pair, over the ONE story-10 persisted ranges.
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = juce::String (op) + " record lacks integer before/after";
            return false;
        }
        const bool inRange = op == "setCountInBars"
                                 ? (before >= gc::core::kMinCountInBars && before <= gc::core::kMaxCountInBars
                                    && after >= gc::core::kMinCountInBars && after <= gc::core::kMaxCountInBars)
                                 : (before >= gc::core::kMinQuantiseStrength && before <= gc::core::kMaxQuantiseStrength
                                    && after >= gc::core::kMinQuantiseStrength && after <= gc::core::kMaxQuantiseStrength);
        if (! inRange)
        {
            outReason = op == "setCountInBars"
                            ? juce::String ("setCountInBars record carries a count-in outside ")
                                  + juce::String (gc::core::kMinCountInBars) + ".." + juce::String (gc::core::kMaxCountInBars)
                            : juce::String ("setQuantiseStrength record carries a strength outside ")
                                  + juce::String (gc::core::kMinQuantiseStrength) + ".." + juce::String (gc::core::kMaxQuantiseStrength);
            return false;
        }
        if (before == after)
        {
            outReason = juce::String (op) + " record is an identity (before == after); such a record is not a command";
            return false;
        }
        if (op == "setCountInBars")
        {
            outPair.forward = std::make_unique<SetCountInBarsCommand> (before, after);
            outPair.inverse = std::make_unique<SetCountInBarsCommand> (after, before);
        }
        else
        {
            outPair.forward = std::make_unique<SetQuantiseStrengthCommand> (before, after);
            outPair.inverse = std::make_unique<SetQuantiseStrengthCommand> (after, before);
        }
        return true;
    }

    if (op == "commitTake")
    {
        // Story 10: the take commit's persisted record — the entry list
        // rebuilds both directions; every rebuilt side passes the ONE
        // validator's per-step rule and the slot identities must match.
        auto* object = record.getDynamicObject();
        const auto entriesVar = object != nullptr ? object->getProperty ("entries") : juce::var();
        if (! entriesVar.isArray())
        {
            outReason = "the commitTake record's 'entries' is not an array";
            return false;
        }
        std::vector<CommitTakeCommand::Entry> forwardEntries;
        for (const auto& entryVar : *entriesVar.getArray())
        {
            auto* entryObject = entryVar.getDynamicObject();
            CommitTakeCommand::Entry entry;
            if (entryObject == nullptr || ! project::detail::varToInt (entryObject->getProperty ("bank"), entry.bank)
                || ! project::detail::varToInt (entryObject->getProperty ("pad"), entry.pad)
                || ! project::detail::varToInt (entryObject->getProperty ("step"), entry.stepIndex))
            {
                outReason = "a commitTake entry lacks its integer bank/pad/step";
                return false;
            }
            // Story 12: the entry's note (the lenient read: a legacy record
            // without the key reads the drum sentinel; a PRESENT key must be
            // an integer inside the sentinel/key range).
            const auto noteVar = entryObject->getProperty ("note");
            if (noteVar.isVoid())
                entry.note = gc::core::kNoteUnset;
            else if (! project::detail::varToInt (noteVar, entry.note)
                     || (entry.note != gc::core::kNoteUnset
                         && (entry.note < gc::core::kMinNote || entry.note > gc::core::kMaxNote)))
            {
                outReason = "the commitTake entry carries a note that is neither the drum sentinel ("
                                + juce::String (gc::core::kNoteUnset) + ") nor a key inside "
                                + juce::String (gc::core::kMinNote) + ".." + juce::String (gc::core::kMaxNote);
                return false;
            }
            if (entry.bank < 0 || entry.bank >= gc::core::kPadBanks || entry.pad < 0 || entry.pad >= gc::core::kPadsPerBank
                || entry.stepIndex < 0 || entry.stepIndex >= gc::core::kMaxPatternLength)
            {
                outReason = juce::String ("the commitTake entry carries a bank/pad/step outside 0..")
                                + juce::String (gc::core::kPadBanks - 1) + "/0.."
                                + juce::String (gc::core::kPadsPerBank - 1) + "/0.."
                                + juce::String (gc::core::kMaxPatternLength - 1);
                return false;
            }
            if (entryObject->hasProperty ("before"))
            {
                entry.before.present = true;
                if (! project::patternStepFromVar (entryObject->getProperty ("before"), entry.before.step, outReason, kHistoryRecordLenientVersion))
                {
                    outReason = "bad take before record: " + outReason;
                    return false;
                }
            }
            if (entryObject->hasProperty ("after"))
            {
                entry.after.present = true;
                if (! project::patternStepFromVar (entryObject->getProperty ("after"), entry.after.step, outReason, kHistoryRecordLenientVersion))
                {
                    outReason = "bad take after record: " + outReason;
                    return false;
                }
            }
            for (const auto* side : { &entry.before, &entry.after })
                if (side->present && (side->step.bank != entry.bank || side->step.pad != entry.pad
                                      || side->step.step != entry.stepIndex || side->step.note != entry.note))
                {
                    outReason = juce::String ("the commitTake entry names bank ")
                                    + juce::String (side->step.bank) + " pad " + juce::String (side->step.pad)
                                    + " step " + juce::String (side->step.step) + " note " + juce::String (side->step.note)
                                    + " but targets bank "
                                    + juce::String (entry.bank) + " pad " + juce::String (entry.pad)
                                    + " step " + juce::String (entry.stepIndex) + " note " + juce::String (entry.note);
                    return false;
                }
            juce::String stepReason;
            if (entry.before.present && ! project::isValidPatternStep (entry.before.step, stepReason))
            {
                outReason = juce::String ("the commitTake entry's before step is outside its persisted range: ") + stepReason;
                return false;
            }
            if (entry.after.present && ! project::isValidPatternStep (entry.after.step, stepReason))
            {
                outReason = juce::String ("the commitTake entry's after step is outside its persisted range: ") + stepReason;
                return false;
            }
            if (! entry.after.present || entry.before == entry.after)
            {
                outReason = "the commitTake entry is empty or an identity (before == after); such a record is not a command";
                return false;
            }
            for (const auto& existing : forwardEntries)
                if (existing.bank == entry.bank && existing.pad == entry.pad && existing.stepIndex == entry.stepIndex
                    && existing.note == entry.note)
                {
                    outReason = juce::String ("the commitTake record carries a duplicate entry for bank ")
                                    + juce::String (entry.bank) + " pad " + juce::String (entry.pad)
                                    + " step " + juce::String (entry.stepIndex) + " note " + juce::String (entry.note);
                    return false;
                }
            forwardEntries.push_back (std::move (entry));
        }
        if (forwardEntries.empty())
        {
            outReason = "the commitTake record carries no entries";
            return false;
        }
        std::vector<CommitTakeCommand::Entry> inverseEntries;
        inverseEntries.reserve (forwardEntries.size());
        for (const auto& entry : forwardEntries)
        {
            CommitTakeCommand::Entry inverseEntry;
            inverseEntry.bank = entry.bank;
            inverseEntry.pad = entry.pad;
            inverseEntry.stepIndex = entry.stepIndex;
            inverseEntry.note = entry.note;
            inverseEntry.before = entry.after;
            inverseEntry.after = entry.before;
            inverseEntries.push_back (std::move (inverseEntry));
        }
        outPair.forward = std::make_unique<CommitTakeCommand> (std::move (forwardEntries));
        outPair.inverse = std::make_unique<CommitTakeCommand> (std::move (inverseEntries));
        return true;
    }

    if (op == "quantise")
    {
        // Story 10: the quantise's persisted record — the exact captured
        // offset lists (one entry per pattern step record) rebuild both
        // directions; every offset passes the ONE validator's range.
        auto* object = record.getDynamicObject();
        int strength = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("strength"), strength))
        {
            outReason = "the quantise record lacks its integer strength";
            return false;
        }
        if (strength < gc::core::kMinQuantiseStrength || strength > gc::core::kMaxQuantiseStrength)
        {
            outReason = juce::String ("the quantise record carries a strength outside ")
                            + juce::String (gc::core::kMinQuantiseStrength) + ".."
                            + juce::String (gc::core::kMaxQuantiseStrength);
            return false;
        }
        const auto readList = [&] (const char* key, std::vector<std::int64_t>& out, juce::String& reason) -> bool
        {
            const auto listVar = object->getProperty (key);
            if (! listVar.isArray())
            {
                reason = juce::String ("the quantise record's '") + key + "' is not an array";
                return false;
            }
            for (const auto& offsetVar : *listVar.getArray())
            {
                std::int64_t offset = 0;
                if (! project::detail::varToInt (offsetVar, offset))
                {
                    reason = juce::String ("the quantise record's '") + key + "' carries a non-integer offset";
                    return false;
                }
                if (offset < -gc::core::kMaxStepOffsetAbsSamples || offset > gc::core::kMaxStepOffsetAbsSamples)
                {
                    reason = juce::String ("the quantise record's '") + key + "' carries offset "
                                    + juce::String ((juce::int64) offset) + " outside -"
                                    + juce::String ((juce::int64) gc::core::kMaxStepOffsetAbsSamples) + ".."
                                    + juce::String ((juce::int64) gc::core::kMaxStepOffsetAbsSamples);
                    return false;
                }
                out.push_back (offset);
            }
            return true;
        };
        std::vector<std::int64_t> before, after;
        if (! readList ("before", before, outReason) || ! readList ("after", after, outReason))
            return false;
        if (before.size() != after.size() || before.empty())
        {
            outReason = "the quantise record's before/after lists differ in size or are empty";
            return false;
        }
        bool identical = true;
        for (std::size_t i = 0; i < before.size(); ++i)
            if (before[i] != after[i])
            {
                identical = false;
                break;
            }
        if (identical)
        {
            outReason = "the quantise record is an identity (every before offset equals its after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<QuantiseCommand> (before, after, strength);
        outPair.inverse = std::make_unique<QuantiseCommand> (after, before, strength);
        return true;
    }

    if (op == "importPadKit")
    {
        // Story 16a (D6): the composite pack-import record — the assets, the
        // remove-if-added fact, the sparse program slots and the banks'
        // display names rebuild BOTH directions. The slots rebuild through
        // the LENIENT read (a rebuilt record's routing re-validates at the
        // command's own apply against the live doc); the names through the
        // ONE bank-name rule; the assets through the ONE content-hash
        // validator.
        auto* object = record.getDynamicObject();
        if (object == nullptr)
        {
            outReason = "the importPadKit record is not a JSON object";
            return false;
        }
        std::vector<project::AssetRef> assets;
        const auto assetsVar = object->getProperty ("assets");
        if (! assetsVar.isArray())
        {
            outReason = "the importPadKit record's 'assets' is not an array";
            return false;
        }
        for (const auto& hashVar : *assetsVar.getArray())
        {
            const auto hash = hashVar.toString().toLowerCase();
            if (! project::detail::isContentHash64 (hash))
            {
                outReason = "the importPadKit record's assets entry is not a 64-digit lowercase hex content hash";
                return false;
            }
            for (const auto& existing : assets)
                if (existing.hashHex == hash)
                {
                    outReason = juce::String ("the importPadKit record carries a duplicate asset '") + hash + "'";
                    return false;
                }
            assets.push_back (project::AssetRef { hash });
        }
        std::vector<juce::String> addedAssets;
        const auto addedVar = object->getProperty ("addedAssets");
        if (! addedVar.isVoid())
        {
            if (! addedVar.isArray())
            {
                outReason = "the importPadKit record's 'addedAssets' is not an array";
                return false;
            }
            for (const auto& hashVar : *addedVar.getArray())
            {
                const auto hash = hashVar.toString().toLowerCase();
                if (! project::detail::isContentHash64 (hash))
                {
                    outReason = "the importPadKit record's addedAssets entry is not a 64-digit lowercase hex content hash";
                    return false;
                }
                addedAssets.push_back (hash);
            }
        }
        std::vector<ImportPadKitCommand::Slot> slots;
        const auto slotsVar = object->getProperty ("slots");
        if (! slotsVar.isArray())
        {
            outReason = "the importPadKit record's 'slots' is not an array";
            return false;
        }
        for (const auto& slotVar : *slotsVar.getArray())
        {
            auto* slotObject = slotVar.getDynamicObject();
            ImportPadKitCommand::Slot slot;
            if (slotObject == nullptr || ! project::detail::varToInt (slotObject->getProperty ("bank"), slot.bank)
                || ! project::detail::varToInt (slotObject->getProperty ("pad"), slot.pad))
            {
                outReason = "the importPadKit record's slot lacks its integer bank/pad";
                return false;
            }
            if (slot.bank < 0 || slot.bank >= gc::core::kPadBanks
                || slot.pad < 0 || slot.pad >= gc::core::kPadsPerBank)
            {
                outReason = juce::String ("the importPadKit record's slot carries a bank/pad outside 0..")
                                + juce::String (gc::core::kPadBanks - 1) + "/0.."
                                + juce::String (gc::core::kPadsPerBank - 1);
                return false;
            }
            if (slotObject->hasProperty ("before"))
            {
                slot.beforePresent = true;
                if (! project::programFromVar (slotObject->getProperty ("before"), slot.before, outReason,
                                               kHistoryRecordLenientVersion, nullptr, -1))
                {
                    outReason = "bad importPadKit before program record: " + outReason;
                    return false;
                }
            }
            if (slotObject->hasProperty ("after"))
            {
                slot.afterPresent = true;
                if (! project::programFromVar (slotObject->getProperty ("after"), slot.after, outReason,
                                               kHistoryRecordLenientVersion, nullptr, -1))
                {
                    outReason = "bad importPadKit after program record: " + outReason;
                    return false;
                }
            }
            for (const auto& existing : slots)
                if (existing.bank == slot.bank && existing.pad == slot.pad)
                {
                    outReason = juce::String ("the importPadKit record carries a duplicate slot for bank ")
                                    + juce::String (slot.bank) + " pad " + juce::String (slot.pad);
                    return false;
                }
            slots.push_back (std::move (slot));
        }
        std::array<juce::String, gc::core::kPadBanks> namesBefore, namesAfter;
        if (! project::bankNamesFromVar (object->getProperty ("bankNamesBefore"), namesBefore,
                                         /* strict v11 */ 11, outReason)
            || ! project::bankNamesFromVar (object->getProperty ("bankNamesAfter"), namesAfter,
                                            /* strict v11 */ 11, outReason))
        {
            outReason = "bad importPadKit bank-name record: " + outReason;
            return false;
        }
        if (slots.empty())
        {
            outReason = "the importPadKit record carries no slots";
            return false;
        }
        // The inverse carries the SWAPPED slots (its members read the doc's
        // current post-import state as their before — the same convention the
        // runtime inverse uses).
        std::vector<ImportPadKitCommand::Slot> inverseSlots;
        inverseSlots.reserve (slots.size());
        for (const auto& slot : slots)
        {
            ImportPadKitCommand::Slot swapped;
            swapped.bank = slot.bank;
            swapped.pad = slot.pad;
            swapped.beforePresent = slot.afterPresent;
            swapped.before = slot.after;
            swapped.afterPresent = slot.beforePresent;
            swapped.after = slot.before;
            inverseSlots.push_back (std::move (swapped));
        }
        outPair.forward = ImportPadKitCommand::makeRebuiltForward (assets, slots, namesBefore, namesAfter);
        outPair.inverse = ImportPadKitCommand::makeRebuiltInverse (assets, inverseSlots, namesAfter, namesBefore, addedAssets);
        return true;
    }

    if (op == "setPadAssignment")
    {
        // The legacy (story-6) runtime op, persisted by v2-era builds. Both
        // directions translate to the program model: a bare single-hash
        // assignment rebuilds as a one-layer documented-default program — the
        // exact shape the v2→v3 doc migration produced for the same record —
        // so the restored pair stays consistent with the loaded doc.
        auto* object = record.getDynamicObject();
        int bank = 0, pad = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || ! project::detail::varToInt (object->getProperty ("pad"), pad))
        {
            outReason = "setPadAssignment record lacks its integer bank/pad";
            return false;
        }
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
        {
            outReason = juce::String ("setPadAssignment record carries a bank/pad outside 0..")
                            + juce::String (gc::core::kPadBanks - 1) + "/0.."
                            + juce::String (gc::core::kPadsPerBank - 1);
            return false;
        }
        const auto beforeHash = object->getProperty ("before").toString().toLowerCase();
        const auto afterHash = object->getProperty ("after").toString().toLowerCase();
        if (! (beforeHash.isEmpty() || project::detail::isContentHash64 (beforeHash))
            || ! (afterHash.isEmpty() || project::detail::isContentHash64 (afterHash)))
        {
            outReason = "setPadAssignment record carries a hash that is not a 64-digit lowercase hex content hash";
            return false;
        }
        // The remove-if-added fact (the assignment⇔asset invariant): the
        // reconstructed inverse removes the asset on undo exactly when the
        // runtime forward added it.
        int addedAsset = 0;
        project::detail::varToInt (object->getProperty ("addedAsset"), addedAsset);   // absent (legacy) → 0
        // An identity record (before == after) that claims to have added the
        // asset would rebuild an inverse that removes an asset the pad still
        // references — refused here, loudly, instead of at undo time.
        if (beforeHash == afterHash && addedAsset != 0)
        {
            outReason = juce::String ("setPadAssignment record is an identity (before == after '") + afterHash
                            + "') yet claims it added the asset; such a record would remove an asset the pad still references";
            return false;
        }
        SetPadProgramCommand::Slot before, after;
        if (beforeHash.isNotEmpty())
        {
            before.present = true;
            before.program = project::migrateLegacyPadProgram (bank, pad, beforeHash);
        }
        if (afterHash.isNotEmpty())
        {
            after.present = true;
            after.program = project::migrateLegacyPadProgram (bank, pad, afterHash);
        }
        std::vector<juce::String> addedAssets;
        if (addedAsset != 0 && afterHash.isNotEmpty())
            addedAssets.push_back (afterHash);
        outPair.forward = std::make_unique<SetPadProgramCommand> (bank, pad, before, after);
        outPair.inverse = SetPadProgramCommand::inverseOf (bank, pad, after, before, addedAssets);
        return true;
    }

    if (op == "addClip" || op == "removeClip")
    {
        // Story 14: the clip record (the lenient read — the membership
        // re-validates at the command's own apply) and, for a cascade removal
        // or its restore, the spans (each naming the record's clip).
        auto* object = record.getDynamicObject();
        project::Clip clip;
        if (object == nullptr || ! project::clipFromVar (object->getProperty ("clip"), clip, outReason, nullptr, -1,
                                                         kHistoryRecordLenientVersion))
        {
            outReason = "bad clip record: " + outReason;
            return false;
        }
        std::vector<project::ArrangementSpan> spans;
        const auto spansVar = object->getProperty ("spans");
        if (! spansVar.isVoid())
        {
            if (! spansVar.isArray())
            {
                outReason = "the clip record's 'spans' is not an array";
                return false;
            }
            for (const auto& spanVar : *spansVar.getArray())
            {
                project::ArrangementSpan span;
                if (! project::arrangementSpanFromVar (spanVar, span, outReason))
                {
                    outReason = "bad clip record span: " + outReason;
                    return false;
                }
                if (span.clipId != clip.id)
                {
                    outReason = juce::String ("the clip record's span names clip id ")
                                    + juce::String ((juce::int64) span.clipId) + " but the record's clip is "
                                    + juce::String ((juce::int64) clip.id);
                    return false;
                }
                for (const auto& existing : spans)
                    if (existing == span)
                    {
                        outReason = juce::String ("the clip record carries a duplicate span (bars ")
                                        + juce::String (span.startBar) + ".." + juce::String (span.endBar) + ")";
                        return false;
                    }
                spans.push_back (std::move (span));
            }
        }
        outPair.forward = std::make_unique<AddClipCommand> (clip, spans);
        outPair.inverse = std::make_unique<RemoveClipCommand> (clip, spans);
        if (op == "removeClip")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    if (op == "setClip")
    {
        auto* object = record.getDynamicObject();
        project::Clip before, after;
        if (object == nullptr || ! project::clipFromVar (object->getProperty ("before"), before, outReason, nullptr, -1,
                                                         kHistoryRecordLenientVersion)
            || ! project::clipFromVar (object->getProperty ("after"), after, outReason, nullptr, -1,
                                       kHistoryRecordLenientVersion))
        {
            outReason = "bad setClip record: " + outReason;
            return false;
        }
        if (before.id != after.id || before.trackId != after.trackId)
        {
            outReason = "the setClip record's before/after sides name different identities";
            return false;
        }
        if (before == after)
        {
            outReason = "the setClip record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetClipCommand> (before, after);
        outPair.inverse = std::make_unique<SetClipCommand> (after, before);
        return true;
    }

    if (op == "loadClip")
    {
        // Story 14 (D7/D10): the load-to-live record — the clip and the exact
        // pre-load step vector rebuild both directions (the rebuilt forward
        // verifies the recorded pre-state; the inverse restores it).
        auto* object = record.getDynamicObject();
        project::Clip clip;
        if (object == nullptr || ! project::clipFromVar (object->getProperty ("clip"), clip, outReason, nullptr, -1,
                                                         kHistoryRecordLenientVersion))
        {
            outReason = "bad loadClip record: " + outReason;
            return false;
        }
        int restoreFlag = 0;
        if (object != nullptr && ! project::detail::varToInt (object->getProperty ("restore"), restoreFlag)
            && ! object->getProperty ("restore").isVoid())
        {
            outReason = "the loadClip record carries a non-integer restore flag";
            return false;
        }
        std::vector<project::PatternStep> preSteps;
        const auto preVar = object != nullptr ? object->getProperty ("before") : juce::var();
        if (! preVar.isArray())
        {
            outReason = "the loadClip record's 'before' is not an array";
            return false;
        }
        // The "before" side is the FULL pre-load step vector (the fresh
        // forward records every pattern record, captured pads and others —
        // the undo restores the exact prior vector). Every entry is
        // pattern-step-validated; the captured-pad membership is NOT required
        // here (the non-captured steps are the load's untouched neighbours).
        for (const auto& stepVar : *preVar.getArray())
        {
            project::PatternStep step;
            if (! project::patternStepFromVar (stepVar, step, outReason, kHistoryRecordLenientVersion))
            {
                outReason = "bad loadClip before step: " + outReason;
                return false;
            }
            preSteps.push_back (std::move (step));
        }
        outPair.forward = std::make_unique<LoadClipCommand> (clip, preSteps, /*restore*/ false);
        outPair.inverse = std::make_unique<LoadClipCommand> (clip, preSteps, /*restore*/ true);
        return true;
    }

    if (op == "commitArrangement")
    {
        // Story 14 (D4): the take commit's record — the exact span list
        // rebuilds both directions (append / remove).
        auto* object = record.getDynamicObject();
        int removeFlag = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("remove"), removeFlag))
        {
            outReason = "the commitArrangement record lacks its integer remove flag";
            return false;
        }
        std::vector<project::ArrangementSpan> spans;
        const auto spansVar = object->getProperty ("spans");
        if (! spansVar.isArray())
        {
            outReason = "the commitArrangement record's 'spans' is not an array";
            return false;
        }
        for (const auto& spanVar : *spansVar.getArray())
        {
            project::ArrangementSpan span;
            if (! project::arrangementSpanFromVar (spanVar, span, outReason))
            {
                outReason = "bad commitArrangement span: " + outReason;
                return false;
            }
            for (const auto& existing : spans)
                if (existing == span)
                {
                    outReason = juce::String ("the commitArrangement record carries a duplicate span (bars ")
                                    + juce::String (span.startBar) + ".." + juce::String (span.endBar) + ")";
                    return false;
                }
            spans.push_back (std::move (span));
        }
        if (spans.empty())
        {
            outReason = "the commitArrangement record carries no spans";
            return false;
        }
        outPair.forward = std::make_unique<CommitArrangementCommand> (spans, removeFlag != 0);
        outPair.inverse = std::make_unique<CommitArrangementCommand> (spans, removeFlag == 0);
        return true;
    }

    if (op == "setSpan")
    {
        // Story 14 (D6): the place/move/resize/remove record — the optional
        // before/after span sides (absent = place/remove).
        auto* object = record.getDynamicObject();
        SetSpanCommand::SpanSlot before, after;
        if (object == nullptr)
        {
            outReason = "the setSpan record is not a JSON object";
            return false;
        }
        if (object->hasProperty ("before"))
        {
            before.present = true;
            if (! project::arrangementSpanFromVar (object->getProperty ("before"), before.span, outReason))
            {
                outReason = "bad setSpan before record: " + outReason;
                return false;
            }
        }
        if (object->hasProperty ("after"))
        {
            after.present = true;
            if (! project::arrangementSpanFromVar (object->getProperty ("after"), after.span, outReason))
            {
                outReason = "bad setSpan after record: " + outReason;
                return false;
            }
        }
        if (before == after)
        {
            outReason = "the setSpan record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetSpanCommand> (before, after);
        outPair.inverse = std::make_unique<SetSpanCommand> (after, before);
        return true;
    }

    if (op == "addRegion" || op == "removeRegion")
    {
        // Story 15: the region record (the lenient read — the membership
        // re-validates at the command's own apply) plus the remove-if-added
        // asset hash (the assignment⇔asset invariant's remove-if-added fact).
        auto* object = record.getDynamicObject();
        project::AudioRegion region;
        if (object == nullptr || ! project::regionFromVar (object->getProperty ("region"), region, outReason, nullptr, -1))
        {
            outReason = "bad region record: " + outReason;
            return false;
        }
        const auto addedVar = object->getProperty (op == "addRegion" ? "addedAsset" : "removeAsset");
        const juce::String addedHash = addedVar.isVoid() ? juce::String() : addedVar.toString().toLowerCase();
        if (addedHash.isNotEmpty() && ! project::detail::isContentHash64 (addedHash))
        {
            outReason = juce::String (op) + " record carries an added-asset hash that is not a 64-digit lowercase hex content hash";
            return false;
        }
        if (op == "addRegion")
        {
            outPair.forward = std::make_unique<AddRegionCommand> (region, addedHash);
            outPair.inverse = std::make_unique<RemoveRegionCommand> (region, addedHash);
        }
        else
        {
            outPair.forward = std::make_unique<RemoveRegionCommand> (region, addedHash);
            outPair.inverse = std::make_unique<AddRegionCommand> (region, addedHash);
        }
        return true;
    }

    if (op == "setRegion")
    {
        // Story 15 (D7): the place/move/trim/fade/loop/rename record — the
        // before/after whole regions (the setClip pattern; the identities
        // must match and an identity record is not a command).
        auto* object = record.getDynamicObject();
        project::AudioRegion before, after;
        if (object == nullptr || ! project::regionFromVar (object->getProperty ("before"), before, outReason, nullptr, -1)
            || ! project::regionFromVar (object->getProperty ("after"), after, outReason, nullptr, -1))
        {
            outReason = "bad setRegion record: " + outReason;
            return false;
        }
        if (before.id != after.id || before.trackId != after.trackId)
        {
            outReason = "the setRegion record's before/after sides name different identities";
            return false;
        }
        if (before == after)
        {
            outReason = "the setRegion record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetRegionCommand> (before, after);
        outPair.inverse = std::make_unique<SetRegionCommand> (after, before);
        return true;
    }

    if (op == "applyStepPreset")
    {
        auto* object = record.getDynamicObject();
        int bank = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || bank < 0 || bank >= gc::core::kPadBanks)
        {
            outReason = "the applyStepPreset record lacks a valid bank";
            return false;
        }
        ApplyStepPresetCommand::State before, after;
        if (! ApplyStepPresetCommand::stateFromVar (object->getProperty ("before"), before, outReason)
            || ! ApplyStepPresetCommand::stateFromVar (object->getProperty ("after"), after, outReason))
        {
            outReason = "bad applyStepPreset record: " + outReason;
            return false;
        }
        for (const auto* state : { &before, &after })
            for (const auto& step : state->bankSteps)
                if (step.bank != bank)
                {
                    outReason = juce::String ("the applyStepPreset record targets bank ") + juce::String (bank)
                                    + " but carries a step on bank " + juce::String (step.bank);
                    return false;
                }
        if (before == after)
        {
            outReason = "the applyStepPreset record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<ApplyStepPresetCommand> (bank, before, after);
        outPair.inverse = std::make_unique<ApplyStepPresetCommand> (bank, after, before);
        return true;
    }

    outReason = juce::String ("unknown undo op '") + op + "' in the persisted history";
    return false;
}
} // namespace gc::core::undo

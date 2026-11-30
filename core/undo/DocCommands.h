#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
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
                              : juce::String (" (off)"));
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
class AddTrackCommand final : public UndoCommand
{
public:
    AddTrackCommand (project::Track trackIn, std::vector<project::PadProgram> routedProgramsIn = {})
        : track (std::move (trackIn)), routedPrograms (std::move (routedProgramsIn)) {}

    [[nodiscard]] juce::String label() const override { return "add track '" + track.name + "'"; }
    [[nodiscard]] juce::String op() const override { return "addTrack"; }

    [[nodiscard]] juce::var record() const override
    {
        // The story-3 shape when nothing is routed (the legacy reading); the
        // D7 shape wraps it with the routed programs.
        if (routedPrograms.empty())
            return project::trackToVar (track);
        auto* object = new juce::DynamicObject();
        object->setProperty ("track", project::trackToVar (track));
        juce::Array<juce::var> routed;
        for (const auto& program : routedPrograms)
            routed.add (project::programToVar (program));
        object->setProperty ("routedPrograms", routed);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    project::Track track;
    std::vector<project::PadProgram> routedPrograms;   // the D7 re-route's restored routes
};

class RemoveTrackCommand final : public UndoCommand
{
public:
    RemoveTrackCommand (project::Track trackIn, std::vector<project::PadProgram> routedProgramsIn = {})
        : track (std::move (trackIn)), routedPrograms (std::move (routedProgramsIn)) {}

    [[nodiscard]] juce::String label() const override { return "remove track '" + track.name + "'"; }
    [[nodiscard]] juce::String op() const override { return "removeTrack"; }

    [[nodiscard]] juce::var record() const override
    {
        if (routedPrograms.empty())
            return project::trackToVar (track);
        auto* object = new juce::DynamicObject();
        object->setProperty ("track", project::trackToVar (track));
        juce::Array<juce::var> routed;
        for (const auto& program : routedPrograms)
            routed.add (project::programToVar (program));
        object->setProperty ("routedPrograms", routed);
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
            doc.tracks.erase (it);
            return std::make_unique<AddTrackCommand> (track, std::move (routed));
        }
        outReason = juce::String ("no track with id ") + juce::String ((juce::int64) track.id);
        return nullptr;
    }

private:
    project::Track track;
    std::vector<project::PadProgram> routedPrograms;   // the D7 re-route's restored routes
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
    return std::make_unique<RemoveTrackCommand> (track, routedPrograms);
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
                              std::vector<ProgramPatch> patchesIn = {})
        : asset (std::move (assetIn)),
          wholePrograms (std::move (wholeProgramsIn)),
          patches (std::move (patchesIn))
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
        if (! wholePrograms.empty() || ! patches.empty())
            text << " (restores " << (int) wholePrograms.size() << " whole pad programs and "
                 << (int) patches.size() << " layer patches)";
        return text;
    }

    [[nodiscard]] juce::String op() const override { return "addAsset"; }

    [[nodiscard]] juce::var record() const override
    {
        if (wholePrograms.empty() && patches.empty())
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
        if (! wholeProgramsCleared.empty() || ! patchesCleared.empty())
            text << " (clears " << (int) wholeProgramsCleared.size() << " whole pad programs and "
                 << (int) patchesCleared.size() << " layer patches)";
        return text;
    }

    [[nodiscard]] juce::String op() const override { return "removeAsset"; }

    // record() runs post-apply (the stack serialises pushed commands), so the
    // entries apply() cleared are what gets persisted and restored.
    [[nodiscard]] juce::var record() const override
    {
        if (wholeProgramsCleared.empty() && patchesCleared.empty())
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
        return std::make_unique<AddAssetCommand> (asset, wholeProgramsCleared, patchesCleared);
    }

private:
    project::AssetRef asset;
    std::vector<project::PadProgram> wholeProgramsCleared;   // filled by apply; persisted through record()
    std::vector<ProgramPatch> patchesCleared;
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

// The lenient rebuild version (see the comment above): absent kind/note keys
// read the migrated defaults; present keys parse strictly.
constexpr int kHistoryRecordLenientVersion = 6;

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
        }
        else if (! project::trackFromVar (record, track, outReason))
        {
            outReason = "bad track record: " + outReason;
            return false;
        }
        outPair.forward = std::make_unique<AddTrackCommand> (track, routedPrograms);
        outPair.inverse = std::make_unique<RemoveTrackCommand> (track, routedPrograms);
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

        auto* object = record.getDynamicObject();
        if (object != nullptr && (object->hasProperty ("whole") || object->hasProperty ("patches")))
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
        outPair.forward = std::make_unique<AddAssetCommand> (asset, wholePrograms, patches);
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

    outReason = juce::String ("unknown undo op '") + op + "' in the persisted history";
    return false;
}
} // namespace gc::core::undo

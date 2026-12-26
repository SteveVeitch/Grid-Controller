#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "undo/UndoCommand.h"
#include "MathOps.h"
#include "undo/DocCommandsPattern.h"
#include "undo/DocCommandsSupport.h"

// Record/quantise commands: count-in bars, quantise strength, the take commit and quantise.

namespace gc::core::undo
{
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
            beforeArray.add ((std::int64_t) offset);
        object->setProperty ("before", beforeArray);
        juce::Array<juce::var> afterArray;
        for (const auto offset : after)
            afterArray.add ((std::int64_t) offset);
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
                                    + "'s offset (" + juce::String ((std::int64_t) steps[i].offset)
                                    + ") no longer matches the recorded pre-state ("
                                    + juce::String ((std::int64_t) before[i]) + ")";
                    return nullptr;
                }
        }

        for (std::size_t i = 0; i < steps.size(); ++i)
            steps[i].offset = after[i];

        auto inverse = std::make_unique<QuantiseCommand> (after, before, strength);   // the exact inverse
        return inverse;
    }

private:
    std::vector<std::int64_t> before;   // the pre-quantise offsets (the exact inverse's restore list)
    std::vector<std::int64_t> after;    // the target offsets
    int strength = 0;
};
} // namespace gc::core::undo

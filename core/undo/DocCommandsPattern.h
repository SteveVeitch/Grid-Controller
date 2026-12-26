#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "undo/UndoCommand.h"
#include "project/PatternFile.h"
#include "project/PatternStepOrder.h"
#include "undo/DocCommandsSupport.h"
#include "base/String.h"

// Pattern commands: steps, the velocity lane, note moves, length, swing, presets and pattern import.

namespace gc::core::undo
{
//==============================================================================
// Story 9 (AD-10/AD-22/AD-24): the pattern's commands - steps, the velocity
// lane, pattern length and swing are PROJECT state (doc + container v5). Every
// gesture is exactly ONE undoable command: an explicit target end-state, the
// pre-state verified on apply, the exact inverse, and the persisted-range
// rules through the ONE pattern validators (ProjectDoc.h's
// isValidPatternStep/isValidPattern - the same rules the loader enforces, so a
// command can never produce a doc this build's own loader refuses). An
// identity edit is refused (the SetPadProgramCommand precedent).
//
// Story 12 (CAP-7): the command's record identity is (bank, pad, step, NOTE)
// - a chord on one pad is several note-keyed records on the same slot, and a
// note-qualified command moves exactly one of them. A drum record's note is
// the kNoteUnset sentinel. The canonical insertion order extends with the
// note (step, bank, pad, note), so a removal's undo is state-identical.
//==============================================================================
class SetStepCommand final : public UndoCommand
{
public:
    // One step slot: present + the authored record, or absent (the slot is
    // empty - no record persists for it).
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
    // record) - the apply verifies it.
    SetStepCommand (int bankIn, int padIn, int stepIndexIn, int noteIn, Slot beforeSlotIn, Slot afterSlotIn)
        : bank (bankIn), pad (padIn), stepIndex (stepIndexIn), note (noteIn),
          before (std::move (beforeSlotIn)), after (std::move (afterSlotIn)) {}

    // The drum-path convenience form (the story-9 signature, unchanged call
    // shape): the note is the kNoteUnset sentinel - the records must then
    // carry the sentinel too (apply refuses a mismatch, so a drum command can
    // never move a note-keyed record).
    SetStepCommand (int bankIn, int padIn, int stepIndexIn, Slot beforeSlotIn, Slot afterSlotIn)
        : SetStepCommand (bankIn, padIn, stepIndexIn, gc::core::kNoteUnset, std::move (beforeSlotIn), std::move (afterSlotIn)) {}

    [[nodiscard]] gc::String label() const override
    {
        return gc::String ("set step ") + gc::String (bank) + "/" + gc::String (pad)
             + " step " + gc::String (stepIndex) + " note " + gc::String (note)
             + (after.present ? gc::String (" (velocity ") + gc::String (after.step.velocity) + gc::String (")")
                              : gc::String (" (removed)"));
    }

    [[nodiscard]] gc::String op() const override { return "setStep"; }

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

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank
            || stepIndex < 0 || stepIndex >= gc::core::kMaxPatternLength)
        {
            outReason = gc::String ("refused step: bank/pad/step ") + gc::String (bank) + "/"
                            + gc::String (pad) + "/" + gc::String (stepIndex)
                            + " is outside 0.." + gc::String (gc::core::kPadBanks - 1)
                            + "/0.." + gc::String (gc::core::kPadsPerBank - 1)
                            + "/0.." + gc::String (gc::core::kMaxPatternLength - 1);
            return nullptr;
        }
        if (note != gc::core::kNoteUnset && (note < gc::core::kMinNote || note > gc::core::kMaxNote))
        {
            outReason = gc::String ("refused step: note ") + gc::String (note)
                            + " is neither the drum sentinel (" + gc::String (gc::core::kNoteUnset)
                            + ") nor a key inside " + gc::String (gc::core::kMinNote) + ".." + gc::String (gc::core::kMaxNote);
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
                outReason = gc::String ("refused step: the record's note (") + gc::String (slot->step.note)
                                + ") does not match the command's note (" + gc::String (note) + ")";
                return nullptr;
            }
        // An identity command (before == after, including absent == absent) is
        // refused before anything moves: re-tapping a programmed slot must not
        // push a no-op undo entry or persist a no-op record (the
        // SetPadProgramCommand precedent).
        if (before == after)
        {
            outReason = gc::String ("refused step: bank ") + gc::String (bank) + " pad " + gc::String (pad)
                            + " step " + gc::String (stepIndex) + " note " + gc::String (note)
                            + ": the before and after steps are identical (a no-op is not a command)";
            return nullptr;
        }

        // Pre-state verification: the slot's NOTE-QUALIFIED record must match
        // the recorded one (both absent = the slot carries no record for this
        // note). A duplicate record for one note-qualified key is malformed
        // too - the doc invariant is at most one record per (bank, pad, step,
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
            outReason = gc::String ("the doc carries duplicate step records for bank ") + gc::String (bank)
                            + " pad " + gc::String (pad) + " step " + gc::String (stepIndex)
                            + " note " + gc::String (note);
            return nullptr;
        }
        const bool currentPresent = currentIndex >= 0;
        if (currentPresent != before.present
            || (currentPresent && ! (steps[(std::size_t) currentIndex] == before.step)))
        {
            outReason = gc::String ("step ") + gc::String (bank) + "/" + gc::String (pad)
                            + " step " + gc::String (stepIndex) + " note " + gc::String (note)
                            + " no longer matches the recorded pre-state";
            return nullptr;
        }

        // The persisted step-record budget: adding a record to a full pattern
        // is refused with the numbers (AD-5), before anything moves.
        if (after.present && ! currentPresent && steps.size() >= (std::size_t) gc::core::kMaxPatternSteps)
        {
            outReason = gc::String ("refused step: the pattern carries ")
                            + gc::String ((int) steps.size()) + " step records, at the "
                            + gc::String ((int) gc::core::kMaxPatternSteps) + "-record budget";
            return nullptr;
        }

        // The mutation: erase / replace / insert in the doc's canonical
        // (step, bank, pad, note) order - a removal's undo is state-identical,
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

    [[nodiscard]] gc::String label() const override
    {
        return gc::String ("move step ") + gc::String (bank) + "/" + gc::String (pad)
             + " step " + gc::String (stepIndex) + " note " + gc::String (note)
             + " -> " + gc::String (newNote);
    }

    [[nodiscard]] gc::String op() const override { return "setStepNote"; }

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

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank
            || stepIndex < 0 || stepIndex >= gc::core::kMaxPatternLength)
        {
            outReason = gc::String ("refused note move: bank/pad/step ") + gc::String (bank) + "/"
                            + gc::String (pad) + "/" + gc::String (stepIndex)
                            + " is outside 0.." + gc::String (gc::core::kPadBanks - 1)
                            + "/0.." + gc::String (gc::core::kPadsPerBank - 1)
                            + "/0.." + gc::String (gc::core::kMaxPatternLength - 1);
            return nullptr;
        }
        for (const int which : { note, newNote })
            if (which < gc::core::kMinNote || which > gc::core::kMaxNote)
            {
                outReason = gc::String ("refused note move: note ") + gc::String (which)
                                + " is not a key inside " + gc::String (gc::core::kMinNote)
                                + ".." + gc::String (gc::core::kMaxNote)
                                + " (a drum record has no note to move)";
                return nullptr;
            }
        if (note == newNote)
        {
            outReason = gc::String ("refused note move: bank ") + gc::String (bank) + " pad " + gc::String (pad)
                            + " step " + gc::String (stepIndex) + " note " + gc::String (note)
                            + " -> " + gc::String (newNote)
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
            outReason = gc::String ("the doc carries duplicate step records for bank ") + gc::String (bank)
                            + " pad " + gc::String (pad) + " step " + gc::String (stepIndex)
                            + " note " + gc::String (note);
            return nullptr;
        }
        if (sourceIndex < 0)
        {
            outReason = gc::String ("step ") + gc::String (bank) + "/" + gc::String (pad)
                            + " step " + gc::String (stepIndex) + " note " + gc::String (note)
                            + " no longer matches the recorded pre-state (no record at the source note)";
            return nullptr;
        }
        if (targetExists)
        {
            outReason = gc::String ("refused note move: the key ") + gc::String (newNote)
                            + " already carries a record at step " + gc::String (stepIndex);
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
// SetPatternLengthCommand / SetSwingCommand (AD-10): the pattern-shape pair -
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

    [[nodiscard]] gc::String label() const override
    {
        return gc::String ("set pattern length to ") + gc::String (after);
    }

    [[nodiscard]] gc::String op() const override { return "setPatternLength"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (doc.pattern.length != before)
        {
            outReason = gc::String ("the doc's pattern length (") + gc::String (doc.pattern.length)
                            + ") no longer matches the recorded pre-state (" + gc::String (before) + ")";
            return nullptr;
        }
        if (after < gc::core::kMinPatternLength || after > gc::core::kMaxPatternLength)
        {
            outReason = gc::String ("refused pattern length ") + gc::String (after)
                            + ": the persisted length must be inside "
                            + gc::String (gc::core::kMinPatternLength) + ".." + gc::String (gc::core::kMaxPatternLength);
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

    [[nodiscard]] gc::String label() const override
    {
        return gc::String ("set pattern swing to ") + gc::String (after) + "%";
    }

    [[nodiscard]] gc::String op() const override { return "setSwing"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (doc.pattern.swing != before)
        {
            outReason = gc::String ("the doc's pattern swing (") + gc::String (doc.pattern.swing)
                            + ") no longer matches the recorded pre-state (" + gc::String (before) + ")";
            return nullptr;
        }
        if (after < gc::core::kMinSwingPercent || after > gc::core::kMaxSwingPercent)
        {
            outReason = gc::String ("refused swing ") + gc::String (after)
                            + ": the persisted swing must be inside "
                            + gc::String (gc::core::kMinSwingPercent) + ".." + gc::String (gc::core::kMaxSwingPercent);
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
// Story 20 (CAP-16, post-v1): apply a genre/subgenre step preset.
//
// ONE undoable command writes the preset's length, swing, native tempo and the
// SELECTED bank's pattern records. It is deliberately not a chain of four
// existing commands (that would be four history entries). The command carries
// the exact before/after slice it mutates - an inverse diff, never a replay
// log - and verifies the pre-state on apply: the doc's length/swing/tempo and
// the target bank's records must still match. Owner decision 2026-12-14: the
// bank's records include note-keyed (melodic) records - a preset resets the
// WHOLE selected bank's pattern (its per-step LEN/offsets included), so stale
// recorded melodic records cannot outlive the preset. Every other bank is
// preserved by construction.
//
// Epic-1 retro A6 (F5): a state's records are bounded by the ONE per-step rule
// (isValidPatternStep: the PERSISTED slot range 0..kMaxPatternLength-1), never
// by the state's own length. Either state may hold DORMANT records (slot >= the
// state's length - legal doc state): the before-state because the bank carried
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

    [[nodiscard]] gc::String label() const override
    {
        return gc::String ("apply step preset to bank ") + gc::String (bank)
               + " (" + gc::String ((int) after.bankSteps.size()) + " step(s), "
               + gc::String (after.tempoMilliBpm / 1000) + "." + gc::String::formatted ("%03d", after.tempoMilliBpm % 1000)
               + " BPM)";
    }

    [[nodiscard]] gc::String op() const override { return "applyStepPreset"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("bank", bank);
        object->setProperty ("before", stateToVar (before));
        object->setProperty ("after", stateToVar (after));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks)
        {
            outReason = gc::String ("refused step preset: bank ") + gc::String (bank)
                            + " is outside 0.." + gc::String (gc::core::kPadBanks - 1);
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
            outReason = gc::String ("refused step preset: the pattern's length/swing or the tempo no longer matches the recorded pre-state");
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
            project::sortStepsCanonical (steps);
        };
        auto currentSorted = currentBank;
        auto beforeSorted = before.bankSteps;
        sortCanonical (currentSorted);
        sortCanonical (beforeSorted);
        if (currentSorted != beforeSorted)
        {
            outReason = gc::String ("refused step preset: bank ") + gc::String (bank)
                            + "'s step records no longer match the recorded pre-state";
            return nullptr;
        }

        // All-or-nothing budget before anything moves (AD-5).
        const int afterTotal = (int) doc.pattern.steps.size() - (int) before.bankSteps.size()
                               + (int) after.bankSteps.size();
        if (afterTotal > (int) gc::core::kMaxPatternSteps)
        {
            outReason = gc::String ("refused step preset: the pattern would carry ") + gc::String (afterTotal)
                            + " records, above the " + gc::String ((int) gc::core::kMaxPatternSteps) + "-record budget";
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
        project::sortStepsCanonical (merged);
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

    static bool stateFromVar (const juce::var& v, State& out, gc::String& outReason)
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
        return decodeBankSteps (object->getProperty ("steps"), out.bankSteps, outReason);
    }

    // Story 38: the shared history-state step decoder/validator - the preset
    // record and the importPattern record use the same lenient step decode,
    // the ONE per-step validator and the duplicate check.
    static bool decodeBankSteps (const juce::var& stepsVar, std::vector<project::PatternStep>& outSteps,
                                 gc::String& outReason)
    {
        auto* steps = stepsVar.getArray();
        if (steps == nullptr)
        {
            outReason = "the state lacks a steps array";
            return false;
        }
        outSteps.clear();
        outSteps.reserve ((std::size_t) steps->size());
        for (const auto& stepVar : *steps)
        {
            project::PatternStep step;
            if (! project::patternStepFromVar (stepVar, step, outReason, kHistoryRecordLenientVersion))
                return false;
            if (! project::isValidPatternStep (step, outReason))
                return false;
            // Epic-1 retro A6 (F5): records are bounded by the ONE per-step rule
            // (isValidPatternStep: the persisted slot range 0..kMaxPatternLength-1),
            // never by the state's own length - a dormant record (step >= length)
            // is legal doc state and must round-trip through history restore.
            for (const auto& prior : outSteps)
                if (prior.pad == step.pad && prior.step == step.step && prior.note == step.note)
                {
                    outReason = gc::String ("the preset state carries duplicate pad/step/note ")
                                    + gc::String (step.pad) + "/" + gc::String (step.step)
                                    + "/" + gc::String (step.note);
                    return false;
                }
            outSteps.push_back (step);
        }
        return true;
    }

private:
    static bool validScalars (const State& state, gc::String& outReason)
    {
        if (state.length < gc::core::kMinPatternLength || state.length > gc::core::kMaxPatternLength)
        {
            outReason = gc::String ("the length ") + gc::String (state.length) + " is outside "
                            + gc::String (gc::core::kMinPatternLength) + ".." + gc::String (gc::core::kMaxPatternLength);
            return false;
        }
        if (state.swing < gc::core::kMinSwingPercent || state.swing > gc::core::kMaxSwingPercent)
        {
            outReason = gc::String ("the swing ") + gc::String (state.swing) + " is outside "
                            + gc::String (gc::core::kMinSwingPercent) + ".." + gc::String (gc::core::kMaxSwingPercent);
            return false;
        }
        if (state.tempoMilliBpm < kMinPersistedTempoMilliBpm)
        {
            outReason = gc::String ("the tempo ") + gc::String (state.tempoMilliBpm)
                            + " is not a positive integer";
            return false;
        }
        return true;
    }

    static bool validBankSteps (int bank, const State& state, gc::String& outReason)
    {
        for (const auto& step : state.bankSteps)
        {
            if (! project::isValidPatternStep (step, outReason))
                return false;
            if (step.bank != bank)
            {
                outReason = gc::String ("a preset step names bank ") + gc::String (step.bank)
                                + " but the command targets bank " + gc::String (bank);
                return false;
            }
            // The slot bound is the ONE per-step rule above (isValidPatternStep:
            // 0..kMaxPatternLength-1), not the state's own length: either state
            // may hold DORMANT records (step >= length), which are legal doc
            // state (epic-1 retro A6 / F5).
            for (const auto& prior : state.bankSteps)
                if (&prior != &step && prior.step == step.step && prior.pad == step.pad && prior.note == step.note)
                {
                    outReason = gc::String ("the preset state carries duplicate pad/step/note ")
                                    + gc::String (step.pad) + "/" + gc::String (step.step)
                                    + "/" + gc::String (step.note);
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
// Story 38 (D38-a..D38-e): the pattern file import - ONE undoable command,
// modelled on ApplyStepPresetCommand: it replaces the target bank's records
// (drum and note-keyed alike, the whole-bank rule) and sets the pattern length
// and swing (never the tempo). All-or-nothing against the 512-record budget;
// identity refused; every refusal happens before any mutation; the inverse is
// an ImportPatternCommand built from the captured before-state.
//==============================================================================
class ImportPatternCommand final : public UndoCommand
{
public:
    struct State
    {
        int length = gc::core::kDefaultPatternLength;
        int swing = gc::core::kDefaultSwingPercent;
        std::vector<project::PatternStep> bankSteps;   // ALL target-bank records (drum + note-keyed)

        bool operator== (const State&) const = default;
    };

    ImportPatternCommand (int bankIn, const project::PatternFileData& fileIn)
        : bank (bankIn), file (fileIn), fromFile (true) {}

    ImportPatternCommand (int bankIn, State beforeIn, State afterIn)
        : bank (bankIn), before (std::move (beforeIn)), after (std::move (afterIn)), fromFile (false) {}

    [[nodiscard]] gc::String label() const override
    {
        return "import pattern";
    }

    [[nodiscard]] gc::String op() const override { return "importPattern"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("bank", bank);
        object->setProperty ("before", stateToVar (before));
        object->setProperty ("after", stateToVar (after));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks)
        {
            outReason = gc::String ("refused pattern import: bank ") + gc::String (bank)
                            + " is outside 0.." + gc::String (gc::core::kPadBanks - 1);
            return nullptr;
        }

        // Build and validate the target state from the file (or take the
        // concrete before/after pair on an undo/redo/restored-command apply).
        State target;
        if (fromFile)
        {
            target.length = file.length;
            target.swing = file.swing;
            target.bankSteps.reserve (file.steps.size());
            for (const auto& step : file.steps)
                target.bankSteps.push_back (step.toPatternStep (bank));
            if (! validScalars (target.length, target.swing, outReason)
                || ! validBankSteps (bank, target, outReason))
            {
                outReason = "refused pattern import: " + outReason;
                return nullptr;
            }
            project::sortStepsCanonical (target.bankSteps);
        }
        else
        {
            if (! validScalars (before.length, before.swing, outReason)
                || ! validScalars (after.length, after.swing, outReason)
                || ! validBankSteps (bank, before, outReason)
                || ! validBankSteps (bank, after, outReason))
            {
                outReason = "refused pattern import: " + outReason;
                return nullptr;
            }
            target = after;
            project::sortStepsCanonical (target.bankSteps);
        }

        // The doc's current target-bank state (canonical set shape).
        State current;
        current.length = doc.pattern.length;
        current.swing = doc.pattern.swing;
        for (const auto& step : doc.pattern.steps)
            if (step.bank == bank)
                current.bankSteps.push_back (step);
        project::sortStepsCanonical (current.bankSteps);

        // A concrete command must still sit on its recorded pre-state.
        if (! fromFile)
        {
            State expectedBefore = before;
            project::sortStepsCanonical (expectedBefore.bankSteps);
            if (! (current == expectedBefore))
            {
                outReason = gc::String ("refused pattern import: the pattern's length/swing or bank ")
                                + gc::String (bank) + "'s step records no longer match the recorded pre-state";
                return nullptr;
            }
        }

        if (current == target)
        {
            outReason = "refused pattern import: the bank already holds this pattern";
            return nullptr;
        }

        // All-or-nothing budget before anything moves (AD-5).
        const int afterTotal = (int) doc.pattern.steps.size() - (int) current.bankSteps.size()
                               + (int) target.bankSteps.size();
        if (afterTotal > (int) gc::core::kMaxPatternSteps)
        {
            outReason = gc::String ("refused pattern import: the pattern would carry ") + gc::String (afterTotal)
                            + " step records (the budget is " + gc::String ((int) gc::core::kMaxPatternSteps) + ")";
            return nullptr;
        }

        // The mutation: drop ALL the target bank's records (drum and
        // note-keyed alike), insert the file's records, keep the doc's
        // canonical (step, bank, pad, note) order; every other bank survives.
        std::vector<project::PatternStep> merged;
        merged.reserve ((std::size_t) afterTotal);
        for (const auto& step : doc.pattern.steps)
            if (step.bank != bank)
                merged.push_back (step);
        for (const auto& step : target.bankSteps)
            merged.push_back (step);
        project::sortStepsCanonical (merged);
        doc.pattern.steps = std::move (merged);
        doc.pattern.length = target.length;
        doc.pattern.swing = target.swing;

        // The exact inverse: an ImportPatternCommand built from the before-state.
        before = current;
        after = target;
        fromFile = false;
        return std::make_unique<ImportPatternCommand> (bank, target, current);
    }

    static juce::var stateToVar (const State& state)
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("length", state.length);
        object->setProperty ("swing", state.swing);
        juce::Array<juce::var> steps;
        for (const auto& step : state.bankSteps)
            steps.add (project::patternStepToVar (step));
        object->setProperty ("steps", steps);
        return juce::var (object);
    }

    static bool stateFromVar (const juce::var& v, State& out, gc::String& outReason)
    {
        auto* object = v.getDynamicObject();
        if (object == nullptr
            || ! project::detail::varToInt (object->getProperty ("length"), out.length)
            || ! project::detail::varToInt (object->getProperty ("swing"), out.swing))
        {
            outReason = "the state lacks its integer length/swing fields";
            return false;
        }
        if (! validScalars (out.length, out.swing, outReason))
            return false;
        return ApplyStepPresetCommand::decodeBankSteps (object->getProperty ("steps"), out.bankSteps, outReason);
    }

private:
    static bool validScalars (int length, int swing, gc::String& outReason)
    {
        if (length < gc::core::kMinPatternLength || length > gc::core::kMaxPatternLength)
        {
            outReason = gc::String ("the length ") + gc::String (length) + " is outside "
                            + gc::String (gc::core::kMinPatternLength) + ".." + gc::String (gc::core::kMaxPatternLength);
            return false;
        }
        if (swing < gc::core::kMinSwingPercent || swing > gc::core::kMaxSwingPercent)
        {
            outReason = gc::String ("the swing ") + gc::String (swing) + " is outside "
                            + gc::String (gc::core::kMinSwingPercent) + ".." + gc::String (gc::core::kMaxSwingPercent);
            return false;
        }
        return true;
    }

    static bool validBankSteps (int bank, const State& state, gc::String& outReason)
    {
        for (const auto& step : state.bankSteps)
        {
            if (! project::isValidPatternStep (step, outReason))
                return false;
            if (step.bank != bank)
            {
                outReason = gc::String ("a pattern step names bank ") + gc::String (step.bank)
                                + " but the command targets bank " + gc::String (bank);
                return false;
            }
            for (const auto& prior : state.bankSteps)
                if (&prior != &step && prior.step == step.step && prior.pad == step.pad && prior.note == step.note)
                {
                    outReason = gc::String ("the state carries duplicate pad/step/note ")
                                    + gc::String (step.pad) + "/" + gc::String (step.step)
                                    + "/" + gc::String (step.note);
                    return false;
                }
        }
        return true;
    }

    int bank;
    project::PatternFileData file;
    State before;
    State after;
    bool fromFile = false;
};
} // namespace gc::core::undo

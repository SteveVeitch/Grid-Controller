#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "undo/UndoCommand.h"
#include "undo/DocCommandsSupport.h"
#include "base/String.h"

// Mixer commands: track level/pan, inserts (track and master), sends and the master level.

namespace gc::core::undo
{
class SetTrackMixerCommand final : public UndoCommand
{
public:
    SetTrackMixerCommand (std::int64_t trackId, int levelBeforeIn, int panBeforeIn, int levelAfterIn, int panAfterIn)
        : id (trackId), levelBefore (levelBeforeIn), panBefore (panBeforeIn), levelAfter (levelAfterIn), panAfter (panAfterIn) {}

    [[nodiscard]] gc::String label() const override
    {
        return "mixer move on track " + gc::String ((std::int64_t) id)
             + " (level " + gc::String (levelBefore) + " -> " + gc::String (levelAfter)
             + ", pan " + gc::String (panBefore) + " -> " + gc::String (panAfter) + ")";
    }

    [[nodiscard]] gc::String op() const override { return "setTrackMixer"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", (std::int64_t) id);
        object->setProperty ("level_before", levelBefore);
        object->setProperty ("pan_before", panBefore);
        object->setProperty ("level_after", levelAfter);
        object->setProperty ("pan_after", panAfter);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        for (auto& track : doc.tracks)
        {
            if (track.id != id)
                continue;
            if (track.level != levelBefore || track.pan != panBefore)
            {
                outReason = gc::String ("track ") + gc::String ((std::int64_t) id) + " no longer matches the recorded pre-state";
                return nullptr;
            }
            if (levelAfter < kMinLevel || levelAfter > kMaxLevel || panAfter < kMinPan || panAfter > kMaxPan)
            {
                outReason = gc::String ("refused mixer move on track ") + gc::String ((std::int64_t) id)
                                + ": level " + gc::String (levelAfter) + " is outside " + gc::String (kMinLevel) + ".." + gc::String (kMaxLevel)
                                + " or pan " + gc::String (panAfter) + " is outside " + gc::String (kMinPan) + ".." + gc::String (kMaxPan);
                return nullptr;
            }
            track.level = levelAfter;
            track.pan = panAfter;
            return std::make_unique<SetTrackMixerCommand> (id, levelAfter, panAfter, levelBefore, panBefore);
        }
        outReason = gc::String ("no track with id ") + gc::String ((std::int64_t) id);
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

    [[nodiscard]] gc::String label() const override
    {
        return gc::String ("set insert on ") + (target == gc::core::kNoTrackId ? gc::String ("master") : gc::String ("track ") + gc::String ((std::int64_t) target))
             + " slot " + gc::String (slot) + " to type " + gc::String (after.type);
    }

    [[nodiscard]] gc::String op() const override { return "setInsert"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("target", (std::int64_t) target);
        object->setProperty ("slot", slot);
        object->setProperty ("before", project::insertToVar (before));
        object->setProperty ("after", project::insertToVar (after));
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (slot < 0)
        {
            outReason = gc::String ("refused insert: slot ") + gc::String (slot) + " is negative";
            return nullptr;
        }
        project::MasterBus* master = nullptr;
        project::Track* track = nullptr;
        if (target == gc::core::kNoTrackId)
        {
            master = &doc.master;
            if (slot >= gc::core::kMaxMasterInserts)
            {
                outReason = gc::String ("refused insert: master slot ") + gc::String (slot) + " is outside 0.."
                                + gc::String (gc::core::kMaxMasterInserts - 1) + " (the "
                                + gc::String (gc::core::kMaxMasterInserts) + "-slot master budget)";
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
                outReason = gc::String ("refused insert: no track with id ") + gc::String ((std::int64_t) target);
                return nullptr;
            }
            if (slot >= gc::core::kMaxInsertsPerTrack)
            {
                outReason = gc::String ("refused insert: track slot ") + gc::String (slot) + " is outside 0.."
                                + gc::String (gc::core::kMaxInsertsPerTrack - 1) + " (the "
                                + gc::String (gc::core::kMaxInsertsPerTrack) + "-slot budget)";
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
            outReason = gc::String ("the insert slot ") + gc::String (slot) + " no longer matches the recorded pre-state";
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

    [[nodiscard]] gc::String label() const override
    {
        return gc::String ("set master level ") + gc::String (before) + " -> " + gc::String (after);
    }

    [[nodiscard]] gc::String op() const override { return "setMasterMixer"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (doc.master.level != before)
        {
            outReason = gc::String ("the doc's master level (") + gc::String (doc.master.level)
                            + ") no longer matches the recorded pre-state (" + gc::String (before) + ")";
            return nullptr;
        }
        if (after < kMinLevel || after > kMaxLevel)
        {
            outReason = gc::String ("refused master level ") + gc::String (after) + ": outside "
                            + gc::String (kMinLevel) + ".." + gc::String (kMaxLevel);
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

    [[nodiscard]] gc::String label() const override
    {
        return gc::String ("set send ") + gc::String (bus) + " on track " + gc::String ((std::int64_t) id)
             + " " + gc::String (before) + " -> " + gc::String (after);
    }

    [[nodiscard]] gc::String op() const override { return "setSend"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("id", (std::int64_t) id);
        object->setProperty ("bus", bus);
        object->setProperty ("before", before);
        object->setProperty ("after", after);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (bus < 1 || bus > gc::core::kMaxSendBuses)
        {
            outReason = gc::String ("refused send: bus ") + gc::String (bus) + " is outside 1.."
                            + gc::String (gc::core::kMaxSendBuses);
            return nullptr;
        }
        if (after < 0 || after > 127)
        {
            outReason = gc::String ("refused send: amount ") + gc::String (after) + " is outside 0..127";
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
                outReason = gc::String ("track ") + gc::String ((std::int64_t) id) + " send bus " + gc::String (bus)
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
        outReason = gc::String ("no track with id ") + gc::String ((std::int64_t) id);
        return nullptr;
    }

private:
    std::int64_t id;
    int bus;
    int before;
    int after;
};
} // namespace gc::core::undo

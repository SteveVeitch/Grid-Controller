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
#include "ToolkitTextBridge.h"

// Program command: SetPadProgramCommand (the pad program editor's one command, routing included).

namespace gc::core::undo
{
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
                                                            std::vector<gc::String> addedAssetsIn)
    {
        auto command = std::make_unique<SetPadProgramCommand> (bankIn, padIn, std::move (fromSlotIn), std::move (toSlotIn));
        command->inverseRole = true;
        command->removeAssetsIfAdded = std::move (addedAssetsIn);
        return command;
    }

    [[nodiscard]] gc::String label() const override
    {
        const bool melodic = after.present && after.program.kind == gc::core::kPadProgramKindMelodic;
        return gc::String ("set pad program ") + gc::String (bank) + "/" + gc::String (pad)
             + (melodic ? gc::String (" (") + gc::String ((int) after.program.zones.size()) + " zones)"
                        : gc::String (" (") + gc::String ((int) after.program.layers.size()) + " layers)");
    }

    [[nodiscard]] gc::String op() const override { return "setPadProgram"; }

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
            added.add (toolkitText (hash));
        object->setProperty ("addedAssets", added);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, gc::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
        {
            outReason = gc::String ("refused pad program: bank/pad ") + gc::String (bank) + "/" + gc::String (pad)
                            + " is outside 0.." + gc::String (gc::core::kPadBanks - 1)
                            + "/0.." + gc::String (gc::core::kPadsPerBank - 1);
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
            outReason = gc::String ("refused pad program: bank ") + gc::String (bank) + " pad " + gc::String (pad)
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
            outReason = gc::String ("pad ") + gc::String (bank) + "/" + gc::String (pad)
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
                            outReason = gc::String ("cannot undo: pad ") + gc::String (existing.bank) + "/"
                                            + gc::String (existing.pad) + " still references '" + hash
                                            + "'; the doc no longer matches the recorded history";
                            return nullptr;
                        }
                    for (const auto& zone : existing.zones)
                        if (zone.hashHex == hash)
                        {
                            outReason = gc::String ("cannot undo: pad ") + gc::String (existing.bank) + "/"
                                            + gc::String (existing.pad) + " still references '" + hash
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
        std::vector<gc::String> addedAssetsThisApply;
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
    [[nodiscard]] static std::vector<gc::String> zoneAndLayerHashes (const project::PadProgram& program)
    {
        std::vector<gc::String> hashes;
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
    std::vector<gc::String> removeAssetsIfAdded;   // the assets the forward added
};
} // namespace gc::core::undo

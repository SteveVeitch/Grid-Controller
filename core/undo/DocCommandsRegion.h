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

// Region commands: add/set/remove over the audio regions (story 15).

namespace gc::core::undo
{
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
        return juce::String ("add region '") + region.name + "' (track " + juce::String ((std::int64_t) region.trackId)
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
        return juce::String ("set region ") + juce::String ((std::int64_t) after.id) + " ('"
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
                            + juce::String ((std::int64_t) before.id) + " on track "
                            + juce::String ((std::int64_t) before.trackId) + " vs "
                            + juce::String ((std::int64_t) after.id) + " on track "
                            + juce::String ((std::int64_t) after.trackId) + ")";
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
                outReason = juce::String ("region id ") + juce::String ((std::int64_t) after.id)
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
        outReason = juce::String ("no region with id ") + juce::String ((std::int64_t) after.id);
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
                outReason = juce::String ("region id ") + juce::String ((std::int64_t) region.id)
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
        outReason = juce::String ("no region with id ") + juce::String ((std::int64_t) region.id);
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
            outReason = juce::String ("a region with id ") + juce::String ((std::int64_t) region.id)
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
                        + juce::String ((std::int64_t) region.trackId) + " carries "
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
} // namespace gc::core::undo

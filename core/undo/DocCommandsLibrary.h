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

// Library commands: the asset add/remove pair (with the layer cascade) and the kit-pack import.

namespace gc::core::undo
{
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
                                + juce::String ((std::int64_t) region.id) + " already exists";
                return nullptr;
            }
        for (std::size_t j = 0; j < i; ++j)
            if (removedRegions[j].id == region.id)
            {
                outReason = juce::String ("the asset record carries a duplicate region id ")
                                + juce::String ((std::int64_t) region.id);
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
                            + juce::String ((std::int64_t) region.trackId) + " carries "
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
} // namespace gc::core::undo

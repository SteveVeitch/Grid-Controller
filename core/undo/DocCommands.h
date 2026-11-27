#pragma once

#include <juce_core/juce_core.h>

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
// Story 4 adds the asset add/remove pair. Each carries the pre/post slice it
// mutates — an inverse diff, not a replay log — and serialises that slice for
// the persisted history (the container carries the bounded stack so a
// crash-restore keeps undo working).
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

// The add/remove pair: each is the other's inverse diff, carrying the whole
// track (the exact slice that comes back on undo). AddTrackCommand::apply is
// defined out-of-line below: it mints a RemoveTrackCommand, which must be a
// complete type there (the derived-to-base unique_ptr conversion needs it).
class AddTrackCommand final : public UndoCommand
{
public:
    explicit AddTrackCommand (project::Track trackIn)
        : track (std::move (trackIn)) {}

    [[nodiscard]] juce::String label() const override { return "add track '" + track.name + "'"; }
    [[nodiscard]] juce::String op() const override { return "addTrack"; }

    [[nodiscard]] juce::var record() const override { return project::trackToVar (track); }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    project::Track track;
};

class RemoveTrackCommand final : public UndoCommand
{
public:
    explicit RemoveTrackCommand (project::Track trackIn)
        : track (std::move (trackIn)) {}

    [[nodiscard]] juce::String label() const override { return "remove track '" + track.name + "'"; }
    [[nodiscard]] juce::String op() const override { return "removeTrack"; }

    [[nodiscard]] juce::var record() const override { return project::trackToVar (track); }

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
            doc.tracks.erase (it);
            return std::make_unique<AddTrackCommand> (track);
        }
        outReason = juce::String ("no track with id ") + juce::String ((juce::int64) track.id);
        return nullptr;
    }

private:
    project::Track track;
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
    return std::make_unique<RemoveTrackCommand> (track);
}

//==============================================================================
// Story 4 asset commands (AD-10): every doc asset mutation goes through the
// stack. The pair follows the track pair exactly — each is the other's inverse
// diff, the pre-state is verified on apply, and duplicates / missing targets are
// refused visibly (the doc is the single source of truth, never guessed).
//
// Story 6 (AD-10): RemoveAssetCommand CASCADES — removing an asset also clears
// every pad entry referencing its hash, in one command whose single inverse
// restores both. No orphaned doc references can ever render. The inverse-diff
// pair carries the pad entries on both sides; the persisted record grows an
// { asset, pads } shape (legacy bare-asset records still rebuild — see the
// factory below).
//==============================================================================

class AddAssetCommand final : public UndoCommand
{
public:
    explicit AddAssetCommand (project::AssetRef assetIn, std::vector<project::PadAssignment> padEntriesIn = {})
        : asset (std::move (assetIn)), padEntries (std::move (padEntriesIn))
    {
        asset.hashHex = asset.hashHex.toLowerCase(); // AD-9 canonical form at the mutation boundary
        for (auto& entry : padEntries)
            entry.hashHex = entry.hashHex.toLowerCase();
    }

    [[nodiscard]] juce::String label() const override
    {
        juce::String text = "add asset '" + asset.hashHex + "'";
        if (! padEntries.empty())
            text << " (restores " << (int) padEntries.size() << " pad entries)";
        return text;
    }

    [[nodiscard]] juce::String op() const override { return "addAsset"; }

    [[nodiscard]] juce::var record() const override
    {
        if (padEntries.empty())
            return project::assetToVar (asset);   // the story-4 shape, unchanged

        auto* object = new juce::DynamicObject();
        object->setProperty ("asset", project::assetToVar (asset));
        juce::Array<juce::var> pads;
        for (const auto& entry : padEntries)
            pads.add (project::padToVar (entry));
        object->setProperty ("pads", pads);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    project::AssetRef asset;
    std::vector<project::PadAssignment> padEntries;   // empty for a plain asset add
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
        if (! padEntriesCleared.empty())
            text << " (clears " << (int) padEntriesCleared.size() << " pad entries)";
        return text;
    }

    [[nodiscard]] juce::String op() const override { return "removeAsset"; }

    // record() runs post-apply (the stack serialises pushed commands), so the
    // entries apply() cleared are what gets persisted and restored.
    [[nodiscard]] juce::var record() const override
    {
        if (padEntriesCleared.empty())
            return project::assetToVar (asset);   // the story-4 shape, unchanged

        auto* object = new juce::DynamicObject();
        object->setProperty ("asset", project::assetToVar (asset));
        juce::Array<juce::var> pads;
        for (const auto& entry : padEntriesCleared)
            pads.add (project::padToVar (entry));
        object->setProperty ("pads", pads);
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

        // The cascade: every pad entry referencing the hash clears in the SAME
        // command, and the one inverse restores asset + assignments together.
        padEntriesCleared.clear();
        for (auto it = doc.pads.begin(); it != doc.pads.end();)
        {
            if (it->hashHex == asset.hashHex)
            {
                padEntriesCleared.push_back (*it);
                it = doc.pads.erase (it);
            }
            else
            {
                ++it;
            }
        }
        return std::make_unique<AddAssetCommand> (asset, padEntriesCleared);
    }

private:
    project::AssetRef asset;
    std::vector<project::PadAssignment> padEntriesCleared;   // filled by apply; persisted through record()
};

inline std::unique_ptr<UndoCommand> AddAssetCommand::apply (project::ProjectDoc& doc, juce::String& outReason)
{
    for (const auto& existing : doc.assets)
        if (existing.hashHex == asset.hashHex)
        {
            outReason = "asset '" + asset.hashHex + "' already exists (duplicate add refused)";
            return nullptr;
        }

    // Pre-state for the restored pad entries: each (bank, pad) must still be
    // free — a doc diverged from the recorded pre-state is refused, never guessed.
    for (const auto& entry : padEntries)
        for (const auto& existing : doc.pads)
            if (existing.bank == entry.bank && existing.pad == entry.pad)
            {
                outReason = juce::String ("pad ") + juce::String (entry.bank) + "/" + juce::String (entry.pad)
                                + " is occupied; the doc no longer matches the recorded pre-state";
                return nullptr;
            }

    doc.assets.push_back (asset);
    // The restored pad entries insert in (bank, pad) order, so a cascade undo
    // restores not just the entries but the doc's sparse order — a removal's
    // undo is state-identical, not just entry-identical.
    for (const auto& entry : padEntries)
    {
        auto insertionPoint = doc.pads.begin();
        while (insertionPoint != doc.pads.end()
               && (insertionPoint->bank < entry.bank
                   || (insertionPoint->bank == entry.bank && insertionPoint->pad < entry.pad)))
            ++insertionPoint;
        doc.pads.insert (insertionPoint, entry);
    }
    return std::make_unique<RemoveAssetCommand> (asset);
}

//==============================================================================
// Story 6 pad assignment (AD-10/AD-24): assigning a sample to a pad is a
// project mutation through the stack — inverse diffs, pre-state verification,
// the hash canonicalised lowercase at the boundary, and the same bank/pad and
// hash ranges the loader enforces (the constants in Constants.h). An empty
// hash means unassigned.
//
// The assignment⇔asset invariant (loopback-1 design, triage #4/#27): a pad's
// assigned hash is ALWAYS a project asset, because the engine's pool keep-set
// is the doc's asset list — an asset-less pad entry would be reclaimed on every
// doc revision and re-hydrate (decode+resample) on its first hit after each
// edit. So apply() adds the AssetRef when absent, IN THE SAME COMMAND, and the
// single inverse restores the prior pad hash and removes the asset ONLY IF this
// command added it (an asset that existed before — added by AddAssetCommand or
// an earlier assignment — survives the undo). The inverse-role bit and the
// remove-if-added fact travel through the inverse construction AND the
// persisted record, so the factory rebuilds both directions faithfully.
//==============================================================================
class SetPadAssignmentCommand final : public UndoCommand
{
public:
    // Forward role (what shells and tests construct): move the pad from
    // beforeHash to afterHash (empty = unassigned); apply() ensures the
    // assigned hash is a project asset.
    SetPadAssignmentCommand (int bankIn, int padIn, juce::String beforeHashIn, juce::String afterHashIn)
        : bank (bankIn), pad (padIn),
          beforeHash (beforeHashIn.toLowerCase()), afterHash (afterHashIn.toLowerCase()) {}

    // Inverse role (what apply() constructs): same pad motion, plus the
    // remove-if-added fact. `removeAssetIfAddedIn` = the forward added the
    // asset it assigned, so undoing must remove it.
    static std::unique_ptr<SetPadAssignmentCommand> inverseOf (int bankIn, int padIn,
                                                               juce::String fromHashIn, juce::String toHashIn,
                                                               bool removeAssetIfAddedIn)
    {
        auto command = std::make_unique<SetPadAssignmentCommand> (bankIn, padIn, std::move (fromHashIn), std::move (toHashIn));
        command->inverseRole = true;
        command->removeAssetIfAdded = removeAssetIfAddedIn;
        return command;
    }

    [[nodiscard]] juce::String label() const override
    {
        return juce::String ("assign pad ") + juce::String (bank) + "/" + juce::String (pad) + ": '"
             + (beforeHash.isEmpty() ? juce::String ("unassigned") : beforeHash) + "' -> '"
             + (afterHash.isEmpty() ? juce::String ("unassigned") : afterHash) + "'";
    }

    [[nodiscard]] juce::String op() const override { return "setPadAssignment"; }

    [[nodiscard]] juce::var record() const override
    {
        auto* object = new juce::DynamicObject();
        object->setProperty ("bank", bank);
        object->setProperty ("pad", pad);
        object->setProperty ("before", beforeHash);
        object->setProperty ("after", afterHash);
        // The remove-if-added fact, persisted so the factory's inverse removes
        // the asset on undo exactly when the runtime forward added it. Absent
        // in legacy (pre-loopback) records — read as false there, which matches
        // what those commands did (they never added assets).
        object->setProperty ("addedAsset", removeAssetIfAdded ? 1 : 0);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
        {
            outReason = juce::String ("refused pad assignment: bank/pad ") + juce::String (bank) + "/" + juce::String (pad)
                            + " is outside 0.." + juce::String (gc::core::kPadBanks - 1)
                            + "/0.." + juce::String (gc::core::kPadsPerBank - 1);
            return nullptr;
        }
        if (! afterHash.isEmpty() && ! project::detail::isContentHash64 (afterHash))
        {
            outReason = "refused pad assignment: '" + afterHash
                            + "' is not a 64-digit lowercase hex content hash";
            return nullptr;
        }
        // An identity command (before == after, including empty == empty) is
        // refused before anything moves: re-picking the assigned entry must
        // not push a no-op undo entry or persist a no-op record — and a
        // corrupt identity record carrying the remove-if-added fact would
        // otherwise let the inverse remove an asset the pad still references.
        if (beforeHash == afterHash)
        {
            outReason = juce::String ("refused pad assignment: bank ") + juce::String (bank) + " pad " + juce::String (pad)
                            + ": the before and after hashes are identical (a no-op is not a command)";
            return nullptr;
        }

        // Pre-state verification: the pad's current assignment must equal the
        // recorded one (both empty = unassigned).
        project::PadAssignment* current = nullptr;
        for (auto& existing : doc.pads)
            if (existing.bank == bank && existing.pad == pad)
            {
                current = &existing;
                break;
            }
        const juce::String currentHash = current != nullptr ? current->hashHex : juce::String();
        if (currentHash != beforeHash)
        {
            const juce::String currentLabel = currentHash.isEmpty() ? juce::String ("unassigned") : currentHash;
            const juce::String recordedLabel = beforeHash.isEmpty() ? juce::String ("unassigned") : beforeHash;
            outReason = juce::String ("pad ") + juce::String (bank) + "/" + juce::String (pad)
                            + " no longer matches the recorded pre-state (found '"
                            + currentLabel + "', recorded '" + recordedLabel + "')";
            return nullptr;
        }

        // The asset that a REMOVE must drop: what the forward role assigned =
        // this object's beforeHash (only meaningful in the inverse role).
        const bool mustRemoveForwardAsset = inverseRole && removeAssetIfAdded && ! beforeHash.isEmpty();
        if (mustRemoveForwardAsset)
        {
            // The removal must never orphan a reference: if another pad still
            // carries the hash, the doc diverged from the linear history this
            // inverse encodes — refuse visibly, never guess.
            for (const auto& existing : doc.pads)
                if (existing.hashHex == beforeHash && !(existing.bank == bank && existing.pad == pad))
                {
                    outReason = juce::String ("cannot undo: pad ") + juce::String (existing.bank) + "/"
                                    + juce::String (existing.pad) + " still references '" + beforeHash
                                    + "'; the doc no longer matches the recorded history";
                    return nullptr;
                }
            bool assetPresent = false;
            for (const auto& existing : doc.assets)
                if (existing.hashHex == beforeHash)
                {
                    assetPresent = true;
                    break;
                }
            if (! assetPresent)
            {
                outReason = "cannot undo: asset '" + beforeHash
                                + "' the command added is no longer in the doc";
                return nullptr;
            }
        }

        // Pad mutation (the exact inverse pair).
        if (afterHash.isEmpty())
        {
            if (current != nullptr)
                for (auto it = doc.pads.begin(); it != doc.pads.end(); ++it)
                    if (it->bank == bank && it->pad == pad)
                    {
                        doc.pads.erase (it);
                        break;
                    }
        }
        else if (current != nullptr)
        {
            current->hashHex = afterHash;
        }
        else
        {
            doc.pads.push_back ({ bank, pad, afterHash });
        }

        // The assignment⇔asset invariant: the assigned hash is a project asset.
        // Forward role: absent → added by THIS command (the inverse removes it
        // on undo). Inverse role: normally a no-op (the invariant already held
        // for the revert target); if the doc somehow diverged, this restores
        // the invariant instead of persisting a violation.
        bool addedAssetThisApply = false;
        if (! afterHash.isEmpty())
        {
            bool assetPresent = false;
            for (const auto& existing : doc.assets)
                if (existing.hashHex == afterHash)
                {
                    assetPresent = true;
                    break;
                }
            if (! assetPresent)
            {
                doc.assets.push_back ({ afterHash });
                addedAssetThisApply = true;
            }
        }

        if (mustRemoveForwardAsset)
            for (auto it = doc.assets.begin(); it != doc.assets.end(); ++it)
                if (it->hashHex == beforeHash)
                {
                    doc.assets.erase (it);
                    break;
                }

        // The exact opposite-direction command. Forward → the inverse carries
        // whether THIS apply added the asset; inverse → the forward carries the
        // fact through for record() (it recomputes it on its own apply).
        // The stack serialises THIS object's record() across undo/redo cycles
        // (it keeps the pushed pair, not the apply-returned diffs), so the
        // forward role also remembers the fact on itself — otherwise the
        // persisted history would lose the remove-if-added fact.
        if (! inverseRole)
            removeAssetIfAdded = addedAssetThisApply;
        auto opposite = std::make_unique<SetPadAssignmentCommand> (bank, pad, afterHash, beforeHash);
        opposite->inverseRole = ! inverseRole;
        opposite->removeAssetIfAdded = inverseRole ? removeAssetIfAdded : addedAssetThisApply;
        return opposite;
    }

private:
    int bank;
    int pad;
    juce::String beforeHash;    // the verified pre-state (empty = unassigned)
    juce::String afterHash;     // the target end-state (empty = unassigned)
    bool inverseRole = false;         // set only on apply()-constructed inverses
    bool removeAssetIfAdded = false;  // the forward added the asset it assigned
};

//==============================================================================
// The persisted-history factory: rebuilds the forward/inverse command pair from
// an (op, record) pair — construction only, never touching the doc. UndoStack's
// history restore routes through this; an unknown op is a visible refusal.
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
        project::Track track;
        if (! project::trackFromVar (record, track, outReason))
        {
            outReason = "bad track record: " + outReason;
            return false;
        }
        outPair.forward = std::make_unique<AddTrackCommand> (track);
        outPair.inverse = std::make_unique<RemoveTrackCommand> (track);
        if (op == "removeTrack")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    if (op == "addAsset" || op == "removeAsset")
    {
        project::AssetRef asset;
        std::vector<project::PadAssignment> pads;

        auto* object = record.getDynamicObject();
        if (object != nullptr && object->hasProperty ("asset"))
        {
            // Story-6 cascade shape: the record carries the asset and the pad
            // entries the (re)move restores or clears.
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
                project::PadAssignment pad;
                if (! project::padFromVar (padVar, pad, outReason))
                {
                    outReason = "bad pad record: " + outReason;
                    return false;
                }
                // The loader's duplicate-(bank, pad) refusal, mirrored (triage
                // #28): a record with two entries for one pad would poison the
                // doc — the next save writes the duplicate and the next load
                // refuses, leaving the project unloadable.
                for (const auto& existing : pads)
                    if (existing.bank == pad.bank && existing.pad == pad.pad)
                    {
                        outReason = juce::String ("the asset record carries a duplicate pad assignment for bank ")
                                        + juce::String (pad.bank) + " pad " + juce::String (pad.pad);
                        return false;
                    }
                // The restored entries reference the record's OWN asset (the
                // cascade that produced the record cleared entries naming it).
                // An entry naming another hash would rebuild a pair whose
                // inverse removes one asset while a pad still references
                // another — the assignment⇔asset invariant would break on the
                // first undo. Refused, naming both.
                if (pad.hashHex != asset.hashHex)
                {
                    outReason = juce::String ("the asset record's pad entry (bank ") + juce::String (pad.bank)
                                    + " pad " + juce::String (pad.pad) + ") names hash '" + pad.hashHex
                                    + "' but the record's asset is '" + asset.hashHex + "'";
                    return false;
                }
                pads.push_back (std::move (pad));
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
        outPair.forward = std::make_unique<AddAssetCommand> (asset, pads);
        outPair.inverse = std::make_unique<RemoveAssetCommand> (asset);
        if (op == "removeAsset")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    if (op == "setPadAssignment")
    {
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
        const auto before = object->getProperty ("before").toString().toLowerCase();
        const auto after = object->getProperty ("after").toString().toLowerCase();
        if (! (before.isEmpty() || project::detail::isContentHash64 (before))
            || ! (after.isEmpty() || project::detail::isContentHash64 (after)))
        {
            outReason = "setPadAssignment record carries a hash that is not a 64-digit lowercase hex content hash";
            return false;
        }
        // The remove-if-added fact (the assignment⇔asset invariant): the
        // reconstructed inverse removes the asset on undo exactly when the
        // runtime forward added it. Legacy records (pre-loopback) lack the key
        // — read as false, matching what those commands did.
        int addedAsset = 0;
        project::detail::varToInt (object->getProperty ("addedAsset"), addedAsset);   // absent (legacy) → 0
        // An identity record (before == after) that claims to have added the
        // asset would rebuild an inverse that removes an asset the pad still
        // references — refused here, loudly, instead of at undo time.
        if (before == after && addedAsset != 0)
        {
            outReason = juce::String ("setPadAssignment record is an identity (before == after '") + after
                            + "') yet claims it added the asset; such a record would remove an asset the pad still references";
            return false;
        }
        outPair.forward = std::make_unique<SetPadAssignmentCommand> (bank, pad, before, after);
        outPair.inverse = SetPadAssignmentCommand::inverseOf (bank, pad, after, before, addedAsset != 0);
        return true;
    }

    outReason = juce::String ("unknown undo op '") + op + "' in the persisted history";
    return false;
}
} // namespace gc::core::undo

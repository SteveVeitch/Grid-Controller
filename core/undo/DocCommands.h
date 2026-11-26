#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <utility>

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
//==============================================================================

class AddAssetCommand final : public UndoCommand
{
public:
    explicit AddAssetCommand (project::AssetRef assetIn)
        : asset (std::move (assetIn))
    {
        asset.hashHex = asset.hashHex.toLowerCase(); // AD-9 canonical form at the mutation boundary
    }

    [[nodiscard]] juce::String label() const override { return "add asset '" + asset.hashHex + "'"; }
    [[nodiscard]] juce::String op() const override { return "addAsset"; }

    [[nodiscard]] juce::var record() const override { return project::assetToVar (asset); }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    project::AssetRef asset;
};

class RemoveAssetCommand final : public UndoCommand
{
public:
    explicit RemoveAssetCommand (project::AssetRef assetIn)
        : asset (std::move (assetIn))
    {
        asset.hashHex = asset.hashHex.toLowerCase(); // AD-9 canonical form at the mutation boundary
    }

    [[nodiscard]] juce::String label() const override { return "remove asset '" + asset.hashHex + "'"; }
    [[nodiscard]] juce::String op() const override { return "removeAsset"; }

    [[nodiscard]] juce::var record() const override { return project::assetToVar (asset); }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override
    {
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
            return std::make_unique<AddAssetCommand> (asset);
        }
        outReason = "no asset with hash '" + asset.hashHex + "'";
        return nullptr;
    }

private:
    project::AssetRef asset;
};

inline std::unique_ptr<UndoCommand> AddAssetCommand::apply (project::ProjectDoc& doc, juce::String& outReason)
{
    for (const auto& existing : doc.assets)
        if (existing.hashHex == asset.hashHex)
        {
            outReason = "asset '" + asset.hashHex + "' already exists (duplicate add refused)";
            return nullptr;
        }
    doc.assets.push_back (asset);
    return std::make_unique<RemoveAssetCommand> (asset);
}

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
        if (! project::assetFromVar (record, asset, outReason))
        {
            outReason = "bad asset record: " + outReason;
            return false;
        }
        outPair.forward = std::make_unique<AddAssetCommand> (asset);
        outPair.inverse = std::make_unique<RemoveAssetCommand> (asset);
        if (op == "removeAsset")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    outReason = juce::String ("unknown undo op '") + op + "' in the persisted history";
    return false;
}
} // namespace gc::core::undo

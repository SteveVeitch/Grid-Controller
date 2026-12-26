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

// Clip and arrangement commands: clips, the load gesture, the arrangement capture and spans.

namespace gc::core::undo
{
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
        return juce::String ("add clip '") + clip.name + "' (track " + juce::String ((std::int64_t) clip.trackId)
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
        return juce::String ("set clip ") + juce::String ((std::int64_t) after.id) + " ('"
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
                            + juce::String ((std::int64_t) before.id) + " on track "
                            + juce::String ((std::int64_t) before.trackId) + " vs "
                            + juce::String ((std::int64_t) after.id) + " on track "
                            + juce::String ((std::int64_t) after.trackId) + ")";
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
                outReason = juce::String ("clip id ") + juce::String ((std::int64_t) after.id)
                                + " no longer matches the recorded pre-state";
                return nullptr;
            }
            *it = after;
            return std::make_unique<SetClipCommand> (after, before);   // the exact inverse
        }
        outReason = juce::String ("no clip with id ") + juce::String ((std::int64_t) after.id);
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
                outReason = juce::String ("clip id ") + juce::String ((std::int64_t) clip.id)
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
        outReason = juce::String ("no clip with id ") + juce::String ((std::int64_t) clip.id);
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
                                + juce::String ((std::int64_t) trackId) + " is not a doc track";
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
                outReason = juce::String ("refused clip: id ") + juce::String ((std::int64_t) clip.id)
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
            outReason = juce::String ("refused clip: track id ") + juce::String ((std::int64_t) clip.trackId)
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
                                + juce::String ((std::int64_t) span.clipId) + " but the command's clip is "
                                + juce::String ((std::int64_t) clip.id);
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
            project::sortStepsCanonical (steps);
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
                                    + juce::String ((std::int64_t) spans[i].clipId) + " bars "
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
                                    + juce::String ((std::int64_t) span.clipId) + ", which is not a doc clip";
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
            return juce::String ("place span for clip ") + juce::String ((std::int64_t) after.span.clipId)
                       + " bars " + juce::String (after.span.startBar) + ".." + juce::String (after.span.endBar);
        if (before.present && ! after.present)
            return juce::String ("remove span for clip ") + juce::String ((std::int64_t) before.span.clipId)
                       + " bars " + juce::String (before.span.startBar) + ".." + juce::String (before.span.endBar);
        return juce::String ("move/resize span for clip ") + juce::String ((std::int64_t) after.span.clipId)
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
                                + juce::String ((std::int64_t) after.span.clipId) + " is not a doc clip";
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
} // namespace gc::core::undo

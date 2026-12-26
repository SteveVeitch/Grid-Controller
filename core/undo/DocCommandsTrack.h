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

// Track commands: the add/remove pair (with the D7 routing and clip/span/region cascades).

namespace gc::core::undo
{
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
    AddTrackCommand (project::Track trackIn, std::vector<project::PadProgram> routedProgramsIn = {},
                     std::vector<project::Clip> removedClipsIn = {},
                     std::vector<project::ArrangementSpan> removedSpansIn = {},
                     std::vector<project::AudioRegion> removedRegionsIn = {})
        : track (std::move (trackIn)), routedPrograms (std::move (routedProgramsIn)),
          removedClips (std::move (removedClipsIn)), removedSpans (std::move (removedSpansIn)),
          removedRegions (std::move (removedRegionsIn)) {}

    [[nodiscard]] juce::String label() const override { return "add track '" + track.name + "'"; }
    [[nodiscard]] juce::String op() const override { return "addTrack"; }

    [[nodiscard]] juce::var record() const override
    {
        // The story-3 shape when nothing is routed (the legacy reading); the
        // D7 shape wraps it with the routed programs; the story-14 shape adds
        // the clip/span cascade restore; the story-15 shape adds the region
        // cascade restore.
        if (routedPrograms.empty() && removedClips.empty() && removedSpans.empty() && removedRegions.empty())
            return project::trackToVar (track);
        auto* object = new juce::DynamicObject();
        object->setProperty ("track", project::trackToVar (track));
        juce::Array<juce::var> routed;
        for (const auto& program : routedPrograms)
            routed.add (project::programToVar (program));
        object->setProperty ("routedPrograms", routed);
        juce::Array<juce::var> clipArray;
        for (const auto& clip : removedClips)
            clipArray.add (project::clipToVar (clip));
        object->setProperty ("removedClips", clipArray);
        juce::Array<juce::var> spanArray;
        for (const auto& span : removedSpans)
            spanArray.add (project::arrangementSpanToVar (span));
        object->setProperty ("removedSpans", spanArray);
        juce::Array<juce::var> regionArray;
        for (const auto& region : removedRegions)
            regionArray.add (project::regionToVar (region));
        object->setProperty ("removedRegions", regionArray);
        return juce::var (object);
    }

    [[nodiscard]] std::unique_ptr<UndoCommand> apply (project::ProjectDoc& doc, juce::String& outReason) override;

private:
    project::Track track;
    std::vector<project::PadProgram> routedPrograms;   // the D7 re-route's restored routes
    std::vector<project::Clip> removedClips;           // story 14: the cascaded clips' restore
    std::vector<project::ArrangementSpan> removedSpans;   // story 14: the cascaded spans' restore
    std::vector<project::AudioRegion> removedRegions;   // story 15: the cascaded regions' restore
};

class RemoveTrackCommand final : public UndoCommand
{
public:
    RemoveTrackCommand (project::Track trackIn, std::vector<project::PadProgram> routedProgramsIn = {},
                        std::vector<project::Clip> removedClipsIn = {},
                        std::vector<project::ArrangementSpan> removedSpansIn = {},
                        std::vector<project::AudioRegion> removedRegionsIn = {})
        : track (std::move (trackIn)), routedPrograms (std::move (routedProgramsIn)),
          removedClips (std::move (removedClipsIn)), removedSpans (std::move (removedSpansIn)),
          removedRegions (std::move (removedRegionsIn)) {}

    [[nodiscard]] juce::String label() const override { return "remove track '" + track.name + "'"; }
    [[nodiscard]] juce::String op() const override { return "removeTrack"; }

    [[nodiscard]] juce::var record() const override
    {
        if (routedPrograms.empty() && removedClips.empty() && removedSpans.empty() && removedRegions.empty())
            return project::trackToVar (track);
        auto* object = new juce::DynamicObject();
        object->setProperty ("track", project::trackToVar (track));
        juce::Array<juce::var> routed;
        for (const auto& program : routedPrograms)
            routed.add (project::programToVar (program));
        object->setProperty ("routedPrograms", routed);
        // Story 14 (D8): the clip/span cascade rides the SAME record — the
        // undo restores track, routes, clips and spans in one command.
        // Story 15 (D11): the track's REGIONS cascade in the same record too.
        juce::Array<juce::var> clipArray;
        for (const auto& clip : removedClips)
            clipArray.add (project::clipToVar (clip));
        object->setProperty ("removedClips", clipArray);
        juce::Array<juce::var> spanArray;
        for (const auto& span : removedSpans)
            spanArray.add (project::arrangementSpanToVar (span));
        object->setProperty ("removedSpans", spanArray);
        juce::Array<juce::var> regionArray;
        for (const auto& region : removedRegions)
            regionArray.add (project::regionToVar (region));
        object->setProperty ("removedRegions", regionArray);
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
                outReason = juce::String ("track ") + juce::String ((std::int64_t) track.id) + " no longer matches the recorded pre-state";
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
            // Story 14 (D8): the track's clips and their arrangement spans
            // cascade in the SAME command; the inverse restores all.
            std::vector<project::Clip> clips;
            for (auto clipIt = doc.clips.begin(); clipIt != doc.clips.end();)
            {
                if (clipIt->trackId == track.id)
                {
                    clips.push_back (*clipIt);
                    clipIt = doc.clips.erase (clipIt);
                }
                else
                    ++clipIt;
            }
            std::vector<project::ArrangementSpan> spans;
            for (auto spanIt = doc.arrangement.begin(); spanIt != doc.arrangement.end();)
            {
                bool orphaned = false;
                for (const auto& clip : clips)
                    if (clip.id == spanIt->clipId)
                    {
                        orphaned = true;
                        break;
                    }
                if (orphaned)
                {
                    spans.push_back (*spanIt);
                    spanIt = doc.arrangement.erase (spanIt);
                }
                else
                    ++spanIt;
            }
            // Story 15 (D11): the track's regions cascade in the SAME command;
            // the inverse restores all in one step.
            std::vector<project::AudioRegion> regions;
            for (auto regionIt = doc.regions.begin(); regionIt != doc.regions.end();)
            {
                if (regionIt->trackId == track.id)
                {
                    regions.push_back (*regionIt);
                    regionIt = doc.regions.erase (regionIt);
                }
                else
                    ++regionIt;
            }
            doc.tracks.erase (it);
            // The collected cascade travels with THIS command too: record()
            // runs on the pushed forward (the stack serialises it), so the
            // wrapped record carries the routes/clips/spans/regions the
            // removal collected — the factory rebuild restores all of them.
            routedPrograms = std::move (routed);
            removedClips = std::move (clips);
            removedSpans = std::move (spans);
            removedRegions = std::move (regions);
            return std::make_unique<AddTrackCommand> (track, routedPrograms, removedClips, removedSpans, removedRegions);
        }
        outReason = juce::String ("no track with id ") + juce::String ((std::int64_t) track.id);
        return nullptr;
    }

private:
    project::Track track;
    std::vector<project::PadProgram> routedPrograms;   // the D7 re-route's restored routes
    std::vector<project::Clip> removedClips;           // story 14: the cascaded clips
    std::vector<project::ArrangementSpan> removedSpans;   // story 14: the cascaded spans
    std::vector<project::AudioRegion> removedRegions;   // story 15: the cascaded regions
};

inline std::unique_ptr<UndoCommand> AddTrackCommand::apply (project::ProjectDoc& doc, juce::String& outReason)
{
    for (const auto& existing : doc.tracks)
        if (existing.id == track.id)
        {
            outReason = juce::String ("a track with id ") + juce::String ((std::int64_t) track.id) + " already exists";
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
    // Story 14 (D8): the cascaded clips and spans restore after the track is
    // back (their ids must be absent — the removal took them with the
    // track). The restore budgets are checked FIRST, all-or-nothing (AD-5,
    // named with the numbers): the doc must be able to hold the restored
    // clips and spans.
    {
        int trackClips = 0;
        for (const auto& existing : doc.clips)
            if (existing.trackId == track.id)
                ++trackClips;
        if ((int) doc.clips.size() + (int) removedClips.size() > gc::core::kMaxClipsTotal)
        {
            outReason = juce::String ("refused track restore: the doc carries ")
                            + juce::String ((int) doc.clips.size()) + " clips and the restore would add "
                            + juce::String ((int) removedClips.size()) + ", above the "
                            + juce::String (gc::core::kMaxClipsTotal) + "-clip budget (all-or-nothing)";
            return nullptr;
        }
        if (trackClips + (int) removedClips.size() > gc::core::kMaxClipsPerTrack)
        {
            outReason = juce::String ("refused track restore: track id ")
                            + juce::String ((std::int64_t) track.id) + " carries "
                            + juce::String (trackClips) + " clips and the restore would add "
                            + juce::String ((int) removedClips.size()) + ", above the "
                            + juce::String (gc::core::kMaxClipsPerTrack) + "-slot budget (all-or-nothing)";
            return nullptr;
        }
        if ((int) doc.arrangement.size() + (int) removedSpans.size() > gc::core::kMaxArrangementSpans)
        {
            outReason = juce::String ("refused track restore: the arrangement carries ")
                            + juce::String ((int) doc.arrangement.size()) + " spans and the restore would add "
                            + juce::String ((int) removedSpans.size()) + ", above the "
                            + juce::String (gc::core::kMaxArrangementSpans) + "-span budget (all-or-nothing)";
            return nullptr;
        }
        // Story 15 (D11): the regions' restore budget — all-or-nothing.
        {
            int trackRegions = 0;
            for (const auto& existing : doc.regions)
                if (existing.trackId == track.id)
                    ++trackRegions;
            if ((int) doc.regions.size() + (int) removedRegions.size() > gc::core::kMaxRegionsTotal)
            {
                outReason = juce::String ("refused track restore: the doc carries ")
                                + juce::String ((int) doc.regions.size()) + " regions and the restore would add "
                                + juce::String ((int) removedRegions.size()) + ", above the "
                                + juce::String (gc::core::kMaxRegionsTotal) + "-region budget (all-or-nothing)";
                return nullptr;
            }
            if (trackRegions + (int) removedRegions.size() > gc::core::kMaxRegionsPerTrack)
            {
                outReason = juce::String ("refused track restore: track id ")
                                + juce::String ((std::int64_t) track.id) + " carries "
                                + juce::String (trackRegions) + " regions and the restore would add "
                                + juce::String ((int) removedRegions.size()) + ", above the "
                                + juce::String (gc::core::kMaxRegionsPerTrack) + "-region budget (all-or-nothing)";
                return nullptr;
            }
        }
    }
    for (const auto& clip : removedClips)
    {
        for (const auto& existing : doc.clips)
            if (existing.id == clip.id)
            {
                outReason = juce::String ("the track-restore record's clip id ")
                                + juce::String ((std::int64_t) clip.id) + " already exists";
                return nullptr;
            }
        insertClipCanonical (doc.clips, clip);
    }
    for (const auto& span : removedSpans)
    {
        bool namesRestoredClip = false;
        for (const auto& clip : removedClips)
            if (clip.id == span.clipId)
            {
                namesRestoredClip = true;
                break;
            }
        if (! namesRestoredClip)
        {
            outReason = juce::String ("the track-restore record's span names clip id ")
                            + juce::String ((std::int64_t) span.clipId)
                            + ", which is not one of the record's clips";
            return nullptr;
        }
        for (const auto& existing : doc.arrangement)
            if (existing == span)
            {
                outReason = juce::String ("the track-restore record's span (bars ")
                                + juce::String (span.startBar) + ".." + juce::String (span.endBar)
                                + ") already exists in the arrangement";
                return nullptr;
            }
        insertSpanCanonical (doc.arrangement, span);
    }
    // Story 15 (D11): the cascaded regions restore after the track is back
    // (their ids must be absent — the removal took them with the track; their
    // hashes are doc assets the asset removal path never touched). One undo
    // restores the track + routes + clips + spans + regions exactly.
    for (const auto& region : removedRegions)
    {
        for (const auto& existing : doc.regions)
            if (existing.id == region.id)
            {
                outReason = juce::String ("the track-restore record's region id ")
                                + juce::String ((std::int64_t) region.id) + " already exists";
                return nullptr;
            }
        insertRegionCanonical (doc.regions, region);
    }
    return std::make_unique<RemoveTrackCommand> (track, routedPrograms, removedClips, removedSpans, removedRegions);
}
} // namespace gc::core::undo

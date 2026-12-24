#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "undo/UndoCommand.h"
#include "project/ProjectDoc.h"
#include "undo/UndoCommand.h"

// The shared pieces every domain header uses: the lenient history-record
// version, the canonical insertion helpers for clips/spans/regions, the region
// auto-name and placement helpers, and CommandPair (the factory's output shape).
// Split from DocCommands.h by domain (Epic 1 retro A11, story 26.2) - text moved verbatim.

namespace gc::core::undo
{
// The persisted-value ranges the load codec enforces (ProjectDoc) — commands and
// restored records must enforce the very same ones, or a command could produce a
// doc this build's own loader refuses. They live in Constants.h (Epic 1 retro
// A11 / F13): kMinPersistedTempoMilliBpm (the 1 milli-BPM floor),
// kMinLevel / kMaxLevel (0..1000) and kMinPan / kMaxPan (-100..100).

// The lenient rebuild version used by the persisted-history factory and the
// story-20 preset state codec: absent story-12 keys read the migrated defaults;
// present keys parse strictly.
constexpr int kHistoryRecordLenientVersion = 6;

// The canonical insertion (the CommitTake canonical-order precedent): clips
// id-ascending, spans (startBar, clipId, endBar)-ascending — every mutation
// keeps the doc's vectors canonically ordered, so a command's undo restores
// the EXACT prior state (AD-10; the doc equality is order-sensitive by
// design).
inline void insertClipCanonical (std::vector<project::Clip>& clips, const project::Clip& clip)
{
    auto point = clips.begin();
    while (point != clips.end() && point->id < clip.id)
        ++point;
    clips.insert (point, clip);
}

inline void insertSpanCanonical (std::vector<project::ArrangementSpan>& spans, const project::ArrangementSpan& span)
{
    auto point = spans.begin();
    while (point != spans.end()
           && (point->startBar < span.startBar
               || (point->startBar == span.startBar
                   && (point->clipId < span.clipId
                       || (point->clipId == span.clipId && point->endBar < span.endBar)))))
        ++point;
    spans.insert (point, span);
}

// Story 15 (D1/D11): the regions' canonical order (id-ascending — the clip
// precedent) and the auto-name helper (assign names "Region N" with the
// LOWEST FREE index across all tracks, the D7/D8 clip/track naming
// precedents; the shells call this before constructing AddRegionCommand).
inline void insertRegionCanonical (std::vector<project::AudioRegion>& regions, const project::AudioRegion& region)
{
    auto point = regions.begin();
    while (point != regions.end() && point->id < region.id)
        ++point;
    regions.insert (point, region);
}

[[nodiscard]] inline juce::String nextRegionAutoName (const project::ProjectDoc& doc)
{
    for (int n = 1;; ++n)
    {
        const juce::String candidate = juce::String ("Region ") + juce::String (n);
        bool taken = false;
        for (const auto& region : doc.regions)
            if (region.name == candidate)
            {
                taken = true;
                break;
            }
        if (! taken)
            return candidate;
    }
}

// The assign flow's placement helper (D9 — the pure helpers the shells call,
// the SessionGrid tap-target precedent): the source's stored-rate length →
// project-rate frames (the shared rule's FLOOR — the mint's own conversion),
// and that duration rounded UP to whole bars at the current tempo (a bar =
// 16 sixteenths = floor(rate·240'000 / tempo) samples, the ONE bar-grid
// helper's barStartSamples(1) — no second bar math anywhere).
[[nodiscard]] inline std::int64_t regionSourceFramesAtProjectRate (std::int64_t storedFrames,
                                                                   int storedRateHz, int projectRateHz)
{
    if (storedFrames <= 0 || storedRateHz <= 0 || projectRateHz <= 0)
        return 0;
    return storedFrames * (std::int64_t) projectRateHz / (std::int64_t) storedRateHz;
}

[[nodiscard]] inline int regionLengthBarsForSource (std::int64_t projectRateFrames,
                                                    int rateHz, int tempoMilliBpm)
{
    if (projectRateFrames <= 0 || rateHz <= 0 || tempoMilliBpm <= 0)
        return gc::core::kMinRegionLengthBars;
    const std::int64_t barFrames = ((std::int64_t) rateHz * 240000) / (std::int64_t) tempoMilliBpm;
    if (barFrames <= 0)
        return gc::core::kMinRegionLengthBars;
    return (int) std::min<std::int64_t> ((projectRateFrames + barFrames - 1) / barFrames,
                                         (std::int64_t) gc::core::kMaxArrangementBars);
}

struct CommandPair
{
    std::unique_ptr<UndoCommand> forward;
    std::unique_ptr<UndoCommand> inverse;
};
} // namespace gc::core::undo

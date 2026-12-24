#pragma once

// DocCommands.h - the ONE entry point for the project-doc command classes
// (stories 3..20). The commands themselves live in per-domain headers under
// core/undo/ (Epic 1 retro A11, story 26.2); this umbrella includes them all so
// every existing `#include "undo/DocCommands.h"` keeps working, and it carries
// the persisted-history factory makeCommandPairFromRecord (its per-op records
// live in DocCommandFactory.h/.cpp since story 26.3).

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>
#include <vector>

#include "undo/DocCommandsSupport.h"
#include "undo/DocCommandsTransport.h"
#include "undo/DocCommandsPattern.h"
#include "undo/DocCommandsRecord.h"
#include "undo/DocCommandsMixer.h"
#include "undo/DocCommandsTrack.h"
#include "undo/DocCommandsLibrary.h"
#include "undo/DocCommandsProgram.h"
#include "undo/DocCommandsClip.h"
#include "undo/DocCommandsRegion.h"

namespace gc::core::undo
{
//==============================================================================
// The persisted-history factory: rebuilds the forward/inverse command pair from
// an (op, record) pair — construction only, never touching the doc. UndoStack's
// history restore routes through this; an unknown op is a visible refusal.
//
// Story 12: the program/step records rebuild through the LENIENT read (the
// story-10 precedent): a v6-era container's history records carry no kind and
// no note keys, and a v6 build's stack must still restore — so the factory
// reads with format_version 6, where absent keys read the migrated defaults
// and PRESENT keys always parse as integers. A v7-era record (this build's
// writer) carries every key, so the rebuild is still exact both directions;
// the doc's own load path keeps the strict v7 rule.
//==============================================================================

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
        if (before < kMinPersistedTempoMilliBpm || after < kMinPersistedTempoMilliBpm)
        {
            outReason = juce::String ("setTempo record carries a tempo outside the persisted range (must be >= ") + juce::String (kMinPersistedTempoMilliBpm) + ")";
            return false;
        }
        outPair.forward = std::make_unique<SetTempoCommand> (before, after);
        outPair.inverse = std::make_unique<SetTempoCommand> (after, before);
        return true;
    }

    if (op == "setCaptureTier")
    {
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = "setCaptureTier record lacks integer before/after";
            return false;
        }
        // Story 8: the record's tiers are validated through the LOADER'S ONE
        // rule (the :14-24 discipline — a rebuilt command must never produce a
        // doc this build's own loader refuses). Both sides must be locked
        // tier values; the refusal names them.
        juce::String tierReason;
        if (! project::isValidCaptureVelocity (before, tierReason)
            || ! project::isValidCaptureVelocity (after, tierReason))
        {
            outReason = juce::String ("setCaptureTier record carries a tier outside the locked set: ") + tierReason;
            return false;
        }
        outPair.forward = std::make_unique<SetCaptureTierCommand> (before, after);
        outPair.inverse = std::make_unique<SetCaptureTierCommand> (after, before);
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
        if (lb < kMinLevel || lb > kMaxLevel || la < kMinLevel || la > kMaxLevel
            || pb < kMinPan || pb > kMaxPan || pa < kMinPan || pa > kMaxPan)
        {
            outReason = juce::String ("setTrackMixer record carries a level outside ") + juce::String (kMinLevel) + ".." + juce::String (kMaxLevel)
                            + " or a pan outside " + juce::String (kMinPan) + ".." + juce::String (kMaxPan);
            return false;
        }
        outPair.forward = std::make_unique<SetTrackMixerCommand> (id, lb, pb, la, pa);
        outPair.inverse = std::make_unique<SetTrackMixerCommand> (id, la, pa, lb, pb);
        return true;
    }

    if (op == "addTrack" || op == "removeTrack")
    {
        // Story 13 (D7): the record may carry the wrapped shape
        // { track, routedPrograms } (a removal with routed pads, or the inverse
        // add) — or the legacy bare track record. The routed programs rebuild
        // through the LENIENT read (a rebuilt record's routing re-validates at
        // the command's own apply against the live doc).
        project::Track track;
        std::vector<project::PadProgram> routedPrograms;
        std::vector<project::Clip> removedClips;
        std::vector<project::ArrangementSpan> removedSpans;
        std::vector<project::AudioRegion> removedRegions;
        auto* object = record.getDynamicObject();
        const bool wrapped = object != nullptr && object->hasProperty ("track");
        if (wrapped)
        {
            if (! project::trackFromVar (object->getProperty ("track"), track, outReason))
            {
                outReason = "bad track record: " + outReason;
                return false;
            }
            const auto routedVar = object->getProperty ("routedPrograms");
            if (routedVar.isVoid() || ! routedVar.isArray())
            {
                outReason = "the wrapped addTrack/removeTrack record's 'routedPrograms' is not an array";
                return false;
            }
            for (const auto& programVar : *routedVar.getArray())
            {
                project::PadProgram program;
                if (! project::programFromVar (programVar, program, outReason, kHistoryRecordLenientVersion,
                                               nullptr, /* unchecked membership (re-validated at apply) */ -1))
                {
                    outReason = "bad routed program record: " + outReason;
                    return false;
                }
                if (program.outputTrackId != track.id)
                {
                    outReason = juce::String ("the D7 record's routed program (bank ")
                                    + juce::String (program.bank) + " pad " + juce::String (program.pad)
                                    + ") does not name the record's track id";
                    return false;
                }
                routedPrograms.push_back (std::move (program));
            }
            // Story 14 (D8): the clip/span cascade restore rides the SAME
            // record (both keys optional — the legacy wrapped shape reads
            // empty). The clips rebuild through the LENIENT read (the
            // membership re-validates at the command's own apply); every clip
            // must name the record's track, and every span one of the
            // record's clips.
            const auto clipsVar = object->getProperty ("removedClips");
            if (! clipsVar.isVoid())
            {
                if (! clipsVar.isArray())
                {
                    outReason = "the wrapped addTrack/removeTrack record's 'removedClips' is not an array";
                    return false;
                }
                for (const auto& clipVar : *clipsVar.getArray())
                {
                    project::Clip clip;
                    if (! project::clipFromVar (clipVar, clip, outReason, nullptr, -1, kHistoryRecordLenientVersion))
                    {
                        outReason = "bad removed-clip record: " + outReason;
                        return false;
                    }
                    if (clip.trackId != track.id)
                    {
                        outReason = juce::String ("the story-14 record's clip '") + clip.name
                                        + "' does not name the record's track id";
                        return false;
                    }
                    for (const auto& existing : removedClips)
                        if (existing.id == clip.id)
                        {
                            outReason = juce::String ("the story-14 record carries a duplicate clip id ")
                                            + juce::String ((juce::int64) clip.id);
                            return false;
                        }
                    removedClips.push_back (std::move (clip));
                }
            }
            const auto spansVar = object->getProperty ("removedSpans");
            if (! spansVar.isVoid())
            {
                if (! spansVar.isArray())
                {
                    outReason = "the wrapped addTrack/removeTrack record's 'removedSpans' is not an array";
                    return false;
                }
                for (const auto& spanVar : *spansVar.getArray())
                {
                    project::ArrangementSpan span;
                    if (! project::arrangementSpanFromVar (spanVar, span, outReason))
                    {
                        outReason = "bad removed-span record: " + outReason;
                        return false;
                    }
                    bool namesRecordClip = false;
                    for (const auto& clip : removedClips)
                        if (clip.id == span.clipId)
                        {
                            namesRecordClip = true;
                            break;
                        }
                    if (! namesRecordClip)
                    {
                        outReason = juce::String ("the story-14 record's span names clip id ")
                                        + juce::String ((juce::int64) span.clipId)
                                        + ", which is not one of the record's clips";
                        return false;
                    }
                    for (const auto& existing : removedSpans)
                        if (existing == span)
                        {
                            outReason = juce::String ("the story-14 record carries a duplicate span for clip id ")
                                            + juce::String ((juce::int64) span.clipId);
                            return false;
                        }
                    removedSpans.push_back (std::move (span));
                }
            }
            // Story 15 (D11): the region cascade restore rides the SAME record
            // (the legacy wrapped shape reads empty). Each region must name
            // the record's track.
            const auto regionsVar = object->getProperty ("removedRegions");
            if (! regionsVar.isVoid())
            {
                if (! regionsVar.isArray())
                {
                    outReason = "the wrapped addTrack/removeTrack record's 'removedRegions' is not an array";
                    return false;
                }
                for (const auto& regionVar : *regionsVar.getArray())
                {
                    project::AudioRegion region;
                    if (! project::regionFromVar (regionVar, region, outReason, nullptr, -1))
                    {
                        outReason = "bad removed-region record: " + outReason;
                        return false;
                    }
                    if (region.trackId != track.id)
                    {
                        outReason = juce::String ("the story-15 record's region '") + region.name
                                        + "' does not name the record's track id";
                        return false;
                    }
                    for (const auto& existing : removedRegions)
                        if (existing.id == region.id)
                        {
                            outReason = juce::String ("the story-15 record carries a duplicate region id ")
                                            + juce::String ((juce::int64) region.id);
                            return false;
                        }
                    removedRegions.push_back (std::move (region));
                }
            }
        }
        else if (! project::trackFromVar (record, track, outReason))
        {
            outReason = "bad track record: " + outReason;
            return false;
        }
        outPair.forward = std::make_unique<AddTrackCommand> (track, routedPrograms, removedClips, removedSpans, removedRegions);
        outPair.inverse = std::make_unique<RemoveTrackCommand> (track, routedPrograms, removedClips, removedSpans, removedRegions);
        if (op == "removeTrack")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    if (op == "setInsert")
    {
        // Story 13: the insert command's record — target (a track id or
        // kNoTrackId = master), slot, and the before/after typed slots through
        // the ONE validator (a rebuilt command can never produce a doc this
        // build's loader refuses).
        auto* object = record.getDynamicObject();
        std::int64_t target = 0;
        int slot = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("target"), target)
            || ! project::detail::varToInt (object->getProperty ("slot"), slot))
        {
            outReason = "setInsert record lacks its integer target/slot";
            return false;
        }
        project::InsertSlot before, after;
        if (! project::insertFromVar (object->getProperty ("before"), before, outReason)
            || ! project::insertFromVar (object->getProperty ("after"), after, outReason))
        {
            outReason = "bad setInsert slot record: " + outReason;
            return false;
        }
        const bool masterSlot = target == gc::core::kNoTrackId;
        const int slotBudget = masterSlot ? gc::core::kMaxMasterInserts : gc::core::kMaxInsertsPerTrack;
        if (target != gc::core::kNoTrackId && target < 1)
        {
            outReason = juce::String ("setInsert record carries a non-track target id ") + juce::String ((juce::int64) target);
            return false;
        }
        if (slot < 0 || slot >= slotBudget)
        {
            outReason = juce::String ("setInsert record's slot ") + juce::String (slot) + " is outside 0.."
                            + juce::String (slotBudget - 1);
            return false;
        }
        if (before == after)
        {
            outReason = "the setInsert record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetInsertCommand> (target, slot, before, after);
        outPair.inverse = std::make_unique<SetInsertCommand> (target, slot, after, before);
        return true;
    }

    if (op == "setMasterMixer")
    {
        // Story 13 (D6): the master level's record — the SetTempo clone over
        // the ONE persisted level range.
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = "setMasterMixer record lacks integer before/after";
            return false;
        }
        if (before < kMinLevel || before > kMaxLevel
            || after < kMinLevel || after > kMaxLevel)
        {
            outReason = juce::String ("setMasterMixer record carries a level outside ")
                            + juce::String (kMinLevel) + ".." + juce::String (kMaxLevel);
            return false;
        }
        if (before == after)
        {
            outReason = "the setMasterMixer record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetMasterMixerCommand> (before, after);
        outPair.inverse = std::make_unique<SetMasterMixerCommand> (after, before);
        return true;
    }

    if (op == "setSend")
    {
        // Story 13 (D2): the send amount's record — a track id, the fixed bus
        // 1..kMaxSendBuses and the before/after amounts inside 0..127.
        auto* object = record.getDynamicObject();
        std::int64_t id = 0;
        int bus = 0, before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("id"), id)
            || ! project::detail::varToInt (object->getProperty ("bus"), bus)
            || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = "setSend record lacks its integer id/bus/before/after";
            return false;
        }
        if (id < 1)
        {
            outReason = juce::String ("setSend record carries a non-track id ") + juce::String ((juce::int64) id);
            return false;
        }
        if (bus < 1 || bus > gc::core::kMaxSendBuses)
        {
            outReason = juce::String ("setSend record carries a bus outside 1..") + juce::String (gc::core::kMaxSendBuses);
            return false;
        }
        if (before < 0 || before > 127 || after < 0 || after > 127)
        {
            outReason = juce::String ("setSend record carries an amount outside 0..127 (")
                            + juce::String (before) + " / " + juce::String (after) + ")";
            return false;
        }
        if (before == after)
        {
            outReason = "the setSend record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetSendCommand> (id, bus, before, after);
        outPair.inverse = std::make_unique<SetSendCommand> (id, bus, after, before);
        return true;
    }

    if (op == "addAsset" || op == "removeAsset")
    {
        project::AssetRef asset;
        std::vector<project::PadProgram> wholePrograms;
        std::vector<ProgramPatch> patches;
        std::vector<project::AudioRegion> removedRegions;

        auto* object = record.getDynamicObject();
        if (object != nullptr && (object->hasProperty ("whole") || object->hasProperty ("patches")
                                  || object->hasProperty ("removedRegions")))
        {
            // Story-7 layer-cascade shape: whole programs and/or from/to
            // patches (a partial cascade with no fully-removed pad carries
            // patches only). The legacy `pads` key and this shape are mutually
            // exclusive — a record carrying BOTH would silently drop one
            // side's restores.
            if (object->hasProperty ("pads"))
            {
                outReason = "the asset record carries both the legacy 'pads' shape and the story-7 'whole'/'patches' shape; such a record is ambiguous";
                return false;
            }
            if (! project::assetFromVar (object->getProperty ("asset"), asset, outReason))
            {
                outReason = "bad asset record: " + outReason;
                return false;
            }
            // The story-7 shape's optional region cascade (story 15): a
            // PRESENT key must be an array; every region must name the
            // record's asset (the cascade that produced the record cleared
            // entries naming it).
            const auto assetRegionsVar = object->getProperty ("removedRegions");
            if (! assetRegionsVar.isVoid() && ! assetRegionsVar.isArray())
            {
                outReason = "the asset record's 'removedRegions' is not an array";
                return false;
            }
            for (const auto& regionVar : (assetRegionsVar.isVoid() ? juce::Array<juce::var>() : *assetRegionsVar.getArray()))
            {
                project::AudioRegion region;
                if (! project::regionFromVar (regionVar, region, outReason, nullptr, -1))
                {
                    outReason = "bad asset record region: " + outReason;
                    return false;
                }
                if (region.hashHex != asset.hashHex)
                {
                    outReason = juce::String ("the asset record's region '") + region.name
                                    + "' names hash '" + region.hashHex + "' but the record's asset is '"
                                    + asset.hashHex + "'";
                    return false;
                }
                for (const auto& existing : removedRegions)
                    if (existing.id == region.id)
                    {
                        outReason = juce::String ("the asset record carries a duplicate region id ")
                                        + juce::String ((juce::int64) region.id);
                        return false;
                    }
                removedRegions.push_back (std::move (region));
            }
            // The two story-7 payload keys are each optional (a cascade may
            // carry only whole entries, only patches, or both — the dispatch
            // above guaranteed at least one); a PRESENT key must be an array.
            const auto wholeVar = object->getProperty ("whole");
            if (! wholeVar.isVoid() && ! wholeVar.isArray())
            {
                outReason = "the asset record's 'whole' is not an array";
                return false;
            }
            for (const auto& programVar : (wholeVar.isVoid() ? juce::Array<juce::var>() : *wholeVar.getArray()))
            {
                project::PadProgram program;
                if (! project::programFromVar (programVar, program, outReason, kHistoryRecordLenientVersion,
                                               nullptr, -1))
                {
                    outReason = "bad whole program record: " + outReason;
                    return false;
                }
                // The restored programs reference the record's OWN asset (the
                // cascade that produced the record cleared entries naming it).
                // Story 12: the check covers the melodic zones too.
                for (const auto& layer : program.layers)
                    if (layer.hashHex != asset.hashHex)
                    {
                        outReason = juce::String ("the asset record's whole program (bank ")
                                        + juce::String (program.bank) + " pad " + juce::String (program.pad)
                                        + ") names hash '" + layer.hashHex + "' but the record's asset is '"
                                        + asset.hashHex + "'";
                        return false;
                    }
                for (const auto& zone : program.zones)
                    if (zone.hashHex != asset.hashHex)
                    {
                        outReason = juce::String ("the asset record's whole program (bank ")
                                        + juce::String (program.bank) + " pad " + juce::String (program.pad)
                                        + ") names zone hash '" + zone.hashHex + "' but the record's asset is '"
                                        + asset.hashHex + "'";
                        return false;
                    }
                wholePrograms.push_back (std::move (program));
            }
            const auto patchesVar = object->getProperty ("patches");
            if (! patchesVar.isVoid() && ! patchesVar.isArray())
            {
                outReason = "the asset record's 'patches' is not an array";
                return false;
            }
            for (const auto& patchVar : (patchesVar.isVoid() ? juce::Array<juce::var>() : *patchesVar.getArray()))
            {
                auto* patchObject = patchVar.getDynamicObject();
                ProgramPatch patch;
                if (patchObject == nullptr || ! project::detail::varToInt (patchObject->getProperty ("bank"), patch.bank)
                    || ! project::detail::varToInt (patchObject->getProperty ("pad"), patch.pad)
                    || ! project::programFromVar (patchObject->getProperty ("from"), patch.from, outReason, kHistoryRecordLenientVersion, nullptr, -1)
                    || ! project::programFromVar (patchObject->getProperty ("to"), patch.to, outReason, kHistoryRecordLenientVersion, nullptr, -1))
                {
                    outReason = "bad patch record (" + outReason + ")";
                    return false;
                }
                // Two patches for one (bank, pad) is malformed (the same
                // loader rule the whole entries mirror): the second restore
                // would overwrite the first's.
                for (const auto& existing : patches)
                    if (existing.bank == patch.bank && existing.pad == patch.pad)
                    {
                        outReason = juce::String ("the asset record carries a duplicate patch for bank ")
                                        + juce::String (patch.bank) + " pad " + juce::String (patch.pad);
                        return false;
                    }
                if (patch.bank < 0 || patch.bank >= gc::core::kPadBanks || patch.pad < 0 || patch.pad >= gc::core::kPadsPerBank)
                {
                    outReason = juce::String ("the asset record's patch carries a bank/pad outside 0..")
                                    + juce::String (gc::core::kPadBanks - 1) + "/0.."
                                    + juce::String (gc::core::kPadsPerBank - 1);
                    return false;
                }
                // The PATCHED side lost the removed hash by construction;
                // carrying it would poison the doc — refused, naming it. The
                // FROM side is the pre-cascade state and may legitimately carry
                // OTHER hashes (the surviving layers reference their own
                // assets, which the real doc already carried — the record
                // cannot and must not re-verify them against the cascade's
                // single asset). Story 12: the check covers the zones too.
                const auto& to = patch.to;
                for (const auto& layer : to.layers)
                    if (layer.hashHex == asset.hashHex)
                    {
                        outReason = juce::String ("the asset record's patched program (bank ")
                                        + juce::String (patch.bank) + " pad " + juce::String (patch.pad)
                                        + ") still references the removed hash '" + asset.hashHex + "'";
                        return false;
                    }
                for (const auto& zone : to.zones)
                    if (zone.hashHex == asset.hashHex)
                    {
                        outReason = juce::String ("the asset record's patched program (bank ")
                                        + juce::String (patch.bank) + " pad " + juce::String (patch.pad)
                                        + ") still references the removed hash '" + asset.hashHex + "' (a zone)";
                        return false;
                    }
                patches.push_back (std::move (patch));
            }
        }
        else if (object != nullptr && object->hasProperty ("asset"))
        {
            // Story-6 legacy cascade shape: the record carries the asset and
            // the single-hash pad entries the (re)move restores or clears.
            // Each entry translates to a one-layer program with the documented
            // migration defaults — exactly the shape the v2→v3 doc migration
            // produces, so a restored story-6 removal lands on a v3 doc
            // consistently.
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
                auto* padObject = padVar.getDynamicObject();
                int bank = 0, pad = 0;
                if (padObject == nullptr || ! project::detail::varToInt (padObject->getProperty ("bank"), bank)
                    || ! project::detail::varToInt (padObject->getProperty ("pad"), pad))
                {
                    outReason = "bad legacy pad record: missing integer bank/pad";
                    return false;
                }
                if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
                {
                    outReason = juce::String ("the asset record carries a bank/pad outside 0..")
                                    + juce::String (gc::core::kPadBanks - 1) + "/0.."
                                    + juce::String (gc::core::kPadsPerBank - 1);
                    return false;
                }
                // The loader's duplicate-(bank, pad) refusal, mirrored (triage
                // #28): a record with two entries for one pad would poison the
                // doc — the next save writes the duplicate and the next load
                // refuses, leaving the project unloadable.
                for (const auto& existing : wholePrograms)
                    if (existing.bank == bank && existing.pad == pad)
                    {
                        outReason = juce::String ("the asset record carries a duplicate pad assignment for bank ")
                                        + juce::String (bank) + " pad " + juce::String (pad);
                        return false;
                    }
                // The restored entries reference the record's OWN asset (the
                // cascade that produced the record cleared entries naming it).
                // An entry naming another hash would rebuild a pair whose
                // inverse removes one asset while a pad still references
                // another — the assignment⇔asset invariant would break on the
                // first undo. Refused, naming both.
                const auto hash = padObject->getProperty ("hash").toString().toLowerCase();
                if (hash != asset.hashHex)
                {
                    outReason = juce::String ("the asset record's pad entry (bank ") + juce::String (bank)
                                    + " pad " + juce::String (pad) + ") names hash '" + hash
                                    + "' but the record's asset is '" + asset.hashHex + "'";
                    return false;
                }
                wholePrograms.push_back (project::migrateLegacyPadProgram (bank, pad, hash));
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
        outPair.forward = std::make_unique<AddAssetCommand> (asset, wholePrograms, patches, removedRegions);
        outPair.inverse = std::make_unique<RemoveAssetCommand> (asset);
        if (op == "removeAsset")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    if (op == "setPadProgram")
    {
        auto* object = record.getDynamicObject();
        int bank = 0, pad = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || ! project::detail::varToInt (object->getProperty ("pad"), pad))
        {
            outReason = "setPadProgram record lacks its integer bank/pad";
            return false;
        }
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank)
        {
            outReason = juce::String ("setPadProgram record carries a bank/pad outside 0..")
                            + juce::String (gc::core::kPadBanks - 1) + "/0.."
                            + juce::String (gc::core::kPadsPerBank - 1);
            return false;
        }
        SetPadProgramCommand::Slot before, after;
        if (object->hasProperty ("before"))
        {
            before.present = true;
            // The factory's leniency extends to routing (story 13): the
            // record's route re-validates at the command's own apply against
            // the live doc, so membership is unchecked here (-1).
            if (! project::programFromVar (object->getProperty ("before"), before.program, outReason, kHistoryRecordLenientVersion,
                                           nullptr, -1))
            {
                outReason = "bad before program record: " + outReason;
                return false;
            }
        }
        if (object->hasProperty ("after"))
        {
            after.present = true;
            if (! project::programFromVar (object->getProperty ("after"), after.program, outReason, kHistoryRecordLenientVersion,
                                           nullptr, -1))
            {
                outReason = "bad after program record: " + outReason;
                return false;
            }
        }
        // The records must carry the command's OWN bank/pad — a slot naming a
        // different pad would apply a foreign program to this pad (unreachable
        // except through corrupt or hand-edited history; refused loudly).
        for (const auto* slot : { &before, &after })
            if (slot->present
                && (slot->program.bank != bank || slot->program.pad != pad))
            {
                outReason = juce::String ("the setPadProgram record's program names bank ")
                                + juce::String (slot->program.bank) + " pad " + juce::String (slot->program.pad)
                                + " but the command targets bank " + juce::String (bank) + " pad " + juce::String (pad);
                return false;
            }
        // An identity record (before == after) that claims to have added
        // assets would rebuild an inverse that removes assets the pad still
        // references — refused here, loudly, instead of at undo time.
        std::vector<juce::String> addedAssets;
        const juce::var addedVar = object->getProperty ("addedAssets");
        // A PRESENT addedAssets key must be an array — a silently-skipped
        // non-array would drop the remove-if-added facts and the rebuilt
        // inverse would never remove the assets the forward added.
        if (! addedVar.isVoid() && addedVar.getArray() == nullptr)
        {
            outReason = "the setPadProgram record's addedAssets is not an array";
            return false;
        }
        if (auto* addedArray = addedVar.getArray())
            for (const auto& hashVar : *addedArray)
            {
                const auto hash = hashVar.toString().toLowerCase();
                if (! project::detail::isContentHash64 (hash))
                {
                    outReason = "the setPadProgram record's addedAssets entry is not a 64-digit lowercase hex content hash";
                    return false;
                }
                addedAssets.push_back (hash);
            }
        if (before == after && ! addedAssets.empty())
        {
            outReason = juce::String ("the setPadProgram record is an identity (before == after) yet claims it added assets; such a record would remove assets the pad still references");
            return false;
        }
        outPair.forward = std::make_unique<SetPadProgramCommand> (bank, pad, before, after);
        outPair.inverse = SetPadProgramCommand::inverseOf (bank, pad, after, before, addedAssets);
        return true;
    }

    if (op == "setStep")
    {
        auto* object = record.getDynamicObject();
        int bank = 0, pad = 0, stepIndex = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || ! project::detail::varToInt (object->getProperty ("pad"), pad)
            || ! project::detail::varToInt (object->getProperty ("step"), stepIndex))
        {
            outReason = "setStep record lacks its integer bank/pad/step";
            return false;
        }
        // Story 12: the record identity's note (the lenient read: a legacy
        // record without the key reads the drum sentinel).
        int note = gc::core::kNoteUnset;
        if (object != nullptr && ! project::detail::varToInt (object->getProperty ("note"), note))
        {
            // A PRESENT non-integer note is malformed; an ABSENT key is the
            // legacy drum record (the varToInt default above stands).
            if (! object->getProperty ("note").isVoid())
            {
                outReason = "setStep record carries a non-integer note";
                return false;
            }
        }
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank
            || stepIndex < 0 || stepIndex >= gc::core::kMaxPatternLength)
        {
            outReason = juce::String ("setStep record carries a bank/pad/step outside 0..")
                            + juce::String (gc::core::kPadBanks - 1) + "/0.."
                            + juce::String (gc::core::kPadsPerBank - 1) + "/0.."
                            + juce::String (gc::core::kMaxPatternLength - 1);
            return false;
        }
        SetStepCommand::Slot before, after;
        if (object->hasProperty ("before"))
        {
            before.present = true;
            if (! project::patternStepFromVar (object->getProperty ("before"), before.step, outReason, kHistoryRecordLenientVersion))
            {
                outReason = "bad before step record: " + outReason;
                return false;
            }
        }
        if (object->hasProperty ("after"))
        {
            after.present = true;
            if (! project::patternStepFromVar (object->getProperty ("after"), after.step, outReason, kHistoryRecordLenientVersion))
            {
                outReason = "bad after step record: " + outReason;
                return false;
            }
        }
        // The records must carry the command's OWN note-qualified slot — a
        // record naming a different (bank, pad, step, note) would apply a
        // foreign step (the setPadProgram discipline; unreachable except
        // through corrupt or hand-edited history).
        for (const auto* slot : { &before, &after })
            if (slot->present
                && (slot->step.bank != bank || slot->step.pad != pad || slot->step.step != stepIndex
                    || slot->step.note != note))
            {
                outReason = juce::String ("the setStep record names bank ")
                                + juce::String (slot->step.bank) + " pad " + juce::String (slot->step.pad)
                                + " step " + juce::String (slot->step.step) + " note " + juce::String (slot->step.note)
                                + " but the command targets bank " + juce::String (bank)
                                + " pad " + juce::String (pad) + " step " + juce::String (stepIndex)
                                + " note " + juce::String (note);
                return false;
            }
        // A rebuilt record must pass the ONE validator's per-step rule — a
        // rebuilt command can never produce a doc this build's loader refuses.
        juce::String stepReason;
        if (before.present && ! project::isValidPatternStep (before.step, stepReason))
        {
            outReason = juce::String ("setStep record's before step is outside its persisted range: ") + stepReason;
            return false;
        }
        if (after.present && ! project::isValidPatternStep (after.step, stepReason))
        {
            outReason = juce::String ("setStep record's after step is outside its persisted range: ") + stepReason;
            return false;
        }
        if (before == after)
        {
            outReason = "the setStep record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetStepCommand> (bank, pad, stepIndex, note, before, after);
        outPair.inverse = std::make_unique<SetStepCommand> (bank, pad, stepIndex, note, after, before);
        return true;
    }

    if (op == "setStepNote")
    {
        auto* object = record.getDynamicObject();
        int bank = 0, pad = 0, stepIndex = 0, note = gc::core::kNoteUnset, newNote = gc::core::kNoteUnset;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || ! project::detail::varToInt (object->getProperty ("pad"), pad)
            || ! project::detail::varToInt (object->getProperty ("step"), stepIndex)
            || ! project::detail::varToInt (object->getProperty ("note"), note)
            || ! project::detail::varToInt (object->getProperty ("newNote"), newNote))
        {
            outReason = "setStepNote record lacks its integer bank/pad/step/note/newNote";
            return false;
        }
        if (bank < 0 || bank >= gc::core::kPadBanks || pad < 0 || pad >= gc::core::kPadsPerBank
            || stepIndex < 0 || stepIndex >= gc::core::kMaxPatternLength)
        {
            outReason = juce::String ("setStepNote record carries a bank/pad/step outside 0..")
                            + juce::String (gc::core::kPadBanks - 1) + "/0.."
                            + juce::String (gc::core::kPadsPerBank - 1) + "/0.."
                            + juce::String (gc::core::kMaxPatternLength - 1);
            return false;
        }
        if (note < gc::core::kMinNote || note > gc::core::kMaxNote
            || newNote < gc::core::kMinNote || newNote > gc::core::kMaxNote)
        {
            outReason = juce::String ("setStepNote record carries a note outside ")
                            + juce::String (gc::core::kMinNote) + ".." + juce::String (gc::core::kMaxNote)
                            + " (a drum record has no note to move)";
            return false;
        }
        if (note == newNote)
        {
            outReason = "the setStepNote record is an identity (note == newNote); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetStepNoteCommand> (bank, pad, stepIndex, note, newNote);
        outPair.inverse = std::make_unique<SetStepNoteCommand> (bank, pad, stepIndex, newNote, note);
        return true;
    }

    if (op == "setPatternLength" || op == "setSwing")
    {
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = juce::String (op) + " record lacks integer before/after";
            return false;
        }
        // Both sides through the LOADER'S ONE persisted ranges (the
        // :14-24 discipline — a rebuilt command must never produce a doc this
        // build's own loader refuses). The refusal names the range.
        const bool inRange = op == "setPatternLength"
                                 ? (before >= gc::core::kMinPatternLength && before <= gc::core::kMaxPatternLength
                                    && after >= gc::core::kMinPatternLength && after <= gc::core::kMaxPatternLength)
                                 : (before >= gc::core::kMinSwingPercent && before <= gc::core::kMaxSwingPercent
                                    && after >= gc::core::kMinSwingPercent && after <= gc::core::kMaxSwingPercent);
        if (! inRange)
        {
            outReason = op == "setPatternLength"
                            ? juce::String ("setPatternLength record carries a length outside ")
                                  + juce::String (gc::core::kMinPatternLength) + ".." + juce::String (gc::core::kMaxPatternLength)
                            : juce::String ("setSwing record carries a swing outside ")
                                  + juce::String (gc::core::kMinSwingPercent) + ".." + juce::String (gc::core::kMaxSwingPercent);
            return false;
        }
        if (before == after)
        {
            outReason = juce::String (op) + " record is an identity (before == after); such a record is not a command";
            return false;
        }
        if (op == "setPatternLength")
        {
            outPair.forward = std::make_unique<SetPatternLengthCommand> (before, after);
            outPair.inverse = std::make_unique<SetPatternLengthCommand> (after, before);
        }
        else
        {
            outPair.forward = std::make_unique<SetSwingCommand> (before, after);
            outPair.inverse = std::make_unique<SetSwingCommand> (after, before);
        }
        return true;
    }

    if (op == "setCountInBars" || op == "setQuantiseStrength")
    {
        // Story 10: the settings clones' factory branch — the same shape as
        // the length/swing pair, over the ONE story-10 persisted ranges.
        auto* object = record.getDynamicObject();
        int before = 0, after = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("before"), before)
            || ! project::detail::varToInt (object->getProperty ("after"), after))
        {
            outReason = juce::String (op) + " record lacks integer before/after";
            return false;
        }
        const bool inRange = op == "setCountInBars"
                                 ? (before >= gc::core::kMinCountInBars && before <= gc::core::kMaxCountInBars
                                    && after >= gc::core::kMinCountInBars && after <= gc::core::kMaxCountInBars)
                                 : (before >= gc::core::kMinQuantiseStrength && before <= gc::core::kMaxQuantiseStrength
                                    && after >= gc::core::kMinQuantiseStrength && after <= gc::core::kMaxQuantiseStrength);
        if (! inRange)
        {
            outReason = op == "setCountInBars"
                            ? juce::String ("setCountInBars record carries a count-in outside ")
                                  + juce::String (gc::core::kMinCountInBars) + ".." + juce::String (gc::core::kMaxCountInBars)
                            : juce::String ("setQuantiseStrength record carries a strength outside ")
                                  + juce::String (gc::core::kMinQuantiseStrength) + ".." + juce::String (gc::core::kMaxQuantiseStrength);
            return false;
        }
        if (before == after)
        {
            outReason = juce::String (op) + " record is an identity (before == after); such a record is not a command";
            return false;
        }
        if (op == "setCountInBars")
        {
            outPair.forward = std::make_unique<SetCountInBarsCommand> (before, after);
            outPair.inverse = std::make_unique<SetCountInBarsCommand> (after, before);
        }
        else
        {
            outPair.forward = std::make_unique<SetQuantiseStrengthCommand> (before, after);
            outPair.inverse = std::make_unique<SetQuantiseStrengthCommand> (after, before);
        }
        return true;
    }

    if (op == "commitTake")
    {
        // Story 10: the take commit's persisted record — the entry list
        // rebuilds both directions; every rebuilt side passes the ONE
        // validator's per-step rule and the slot identities must match.
        auto* object = record.getDynamicObject();
        const auto entriesVar = object != nullptr ? object->getProperty ("entries") : juce::var();
        if (! entriesVar.isArray())
        {
            outReason = "the commitTake record's 'entries' is not an array";
            return false;
        }
        std::vector<CommitTakeCommand::Entry> forwardEntries;
        for (const auto& entryVar : *entriesVar.getArray())
        {
            auto* entryObject = entryVar.getDynamicObject();
            CommitTakeCommand::Entry entry;
            if (entryObject == nullptr || ! project::detail::varToInt (entryObject->getProperty ("bank"), entry.bank)
                || ! project::detail::varToInt (entryObject->getProperty ("pad"), entry.pad)
                || ! project::detail::varToInt (entryObject->getProperty ("step"), entry.stepIndex))
            {
                outReason = "a commitTake entry lacks its integer bank/pad/step";
                return false;
            }
            // Story 12: the entry's note (the lenient read: a legacy record
            // without the key reads the drum sentinel; a PRESENT key must be
            // an integer inside the sentinel/key range).
            const auto noteVar = entryObject->getProperty ("note");
            if (noteVar.isVoid())
                entry.note = gc::core::kNoteUnset;
            else if (! project::detail::varToInt (noteVar, entry.note)
                     || (entry.note != gc::core::kNoteUnset
                         && (entry.note < gc::core::kMinNote || entry.note > gc::core::kMaxNote)))
            {
                outReason = "the commitTake entry carries a note that is neither the drum sentinel ("
                                + juce::String (gc::core::kNoteUnset) + ") nor a key inside "
                                + juce::String (gc::core::kMinNote) + ".." + juce::String (gc::core::kMaxNote);
                return false;
            }
            if (entry.bank < 0 || entry.bank >= gc::core::kPadBanks || entry.pad < 0 || entry.pad >= gc::core::kPadsPerBank
                || entry.stepIndex < 0 || entry.stepIndex >= gc::core::kMaxPatternLength)
            {
                outReason = juce::String ("the commitTake entry carries a bank/pad/step outside 0..")
                                + juce::String (gc::core::kPadBanks - 1) + "/0.."
                                + juce::String (gc::core::kPadsPerBank - 1) + "/0.."
                                + juce::String (gc::core::kMaxPatternLength - 1);
                return false;
            }
            if (entryObject->hasProperty ("before"))
            {
                entry.before.present = true;
                if (! project::patternStepFromVar (entryObject->getProperty ("before"), entry.before.step, outReason, kHistoryRecordLenientVersion))
                {
                    outReason = "bad take before record: " + outReason;
                    return false;
                }
            }
            if (entryObject->hasProperty ("after"))
            {
                entry.after.present = true;
                if (! project::patternStepFromVar (entryObject->getProperty ("after"), entry.after.step, outReason, kHistoryRecordLenientVersion))
                {
                    outReason = "bad take after record: " + outReason;
                    return false;
                }
            }
            for (const auto* side : { &entry.before, &entry.after })
                if (side->present && (side->step.bank != entry.bank || side->step.pad != entry.pad
                                      || side->step.step != entry.stepIndex || side->step.note != entry.note))
                {
                    outReason = juce::String ("the commitTake entry names bank ")
                                    + juce::String (side->step.bank) + " pad " + juce::String (side->step.pad)
                                    + " step " + juce::String (side->step.step) + " note " + juce::String (side->step.note)
                                    + " but targets bank "
                                    + juce::String (entry.bank) + " pad " + juce::String (entry.pad)
                                    + " step " + juce::String (entry.stepIndex) + " note " + juce::String (entry.note);
                    return false;
                }
            juce::String stepReason;
            if (entry.before.present && ! project::isValidPatternStep (entry.before.step, stepReason))
            {
                outReason = juce::String ("the commitTake entry's before step is outside its persisted range: ") + stepReason;
                return false;
            }
            if (entry.after.present && ! project::isValidPatternStep (entry.after.step, stepReason))
            {
                outReason = juce::String ("the commitTake entry's after step is outside its persisted range: ") + stepReason;
                return false;
            }
            if (! entry.after.present || entry.before == entry.after)
            {
                outReason = "the commitTake entry is empty or an identity (before == after); such a record is not a command";
                return false;
            }
            for (const auto& existing : forwardEntries)
                if (existing.bank == entry.bank && existing.pad == entry.pad && existing.stepIndex == entry.stepIndex
                    && existing.note == entry.note)
                {
                    outReason = juce::String ("the commitTake record carries a duplicate entry for bank ")
                                    + juce::String (entry.bank) + " pad " + juce::String (entry.pad)
                                    + " step " + juce::String (entry.stepIndex) + " note " + juce::String (entry.note);
                    return false;
                }
            forwardEntries.push_back (std::move (entry));
        }
        if (forwardEntries.empty())
        {
            outReason = "the commitTake record carries no entries";
            return false;
        }
        std::vector<CommitTakeCommand::Entry> inverseEntries;
        inverseEntries.reserve (forwardEntries.size());
        for (const auto& entry : forwardEntries)
        {
            CommitTakeCommand::Entry inverseEntry;
            inverseEntry.bank = entry.bank;
            inverseEntry.pad = entry.pad;
            inverseEntry.stepIndex = entry.stepIndex;
            inverseEntry.note = entry.note;
            inverseEntry.before = entry.after;
            inverseEntry.after = entry.before;
            inverseEntries.push_back (std::move (inverseEntry));
        }
        outPair.forward = std::make_unique<CommitTakeCommand> (std::move (forwardEntries));
        outPair.inverse = std::make_unique<CommitTakeCommand> (std::move (inverseEntries));
        return true;
    }

    if (op == "quantise")
    {
        // Story 10: the quantise's persisted record — the exact captured
        // offset lists (one entry per pattern step record) rebuild both
        // directions; every offset passes the ONE validator's range.
        auto* object = record.getDynamicObject();
        int strength = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("strength"), strength))
        {
            outReason = "the quantise record lacks its integer strength";
            return false;
        }
        if (strength < gc::core::kMinQuantiseStrength || strength > gc::core::kMaxQuantiseStrength)
        {
            outReason = juce::String ("the quantise record carries a strength outside ")
                            + juce::String (gc::core::kMinQuantiseStrength) + ".."
                            + juce::String (gc::core::kMaxQuantiseStrength);
            return false;
        }
        const auto readList = [&] (const char* key, std::vector<std::int64_t>& out, juce::String& reason) -> bool
        {
            const auto listVar = object->getProperty (key);
            if (! listVar.isArray())
            {
                reason = juce::String ("the quantise record's '") + key + "' is not an array";
                return false;
            }
            for (const auto& offsetVar : *listVar.getArray())
            {
                std::int64_t offset = 0;
                if (! project::detail::varToInt (offsetVar, offset))
                {
                    reason = juce::String ("the quantise record's '") + key + "' carries a non-integer offset";
                    return false;
                }
                if (offset < -gc::core::kMaxStepOffsetAbsSamples || offset > gc::core::kMaxStepOffsetAbsSamples)
                {
                    reason = juce::String ("the quantise record's '") + key + "' carries offset "
                                    + juce::String ((juce::int64) offset) + " outside -"
                                    + juce::String ((juce::int64) gc::core::kMaxStepOffsetAbsSamples) + ".."
                                    + juce::String ((juce::int64) gc::core::kMaxStepOffsetAbsSamples);
                    return false;
                }
                out.push_back (offset);
            }
            return true;
        };
        std::vector<std::int64_t> before, after;
        if (! readList ("before", before, outReason) || ! readList ("after", after, outReason))
            return false;
        if (before.size() != after.size() || before.empty())
        {
            outReason = "the quantise record's before/after lists differ in size or are empty";
            return false;
        }
        bool identical = true;
        for (std::size_t i = 0; i < before.size(); ++i)
            if (before[i] != after[i])
            {
                identical = false;
                break;
            }
        if (identical)
        {
            outReason = "the quantise record is an identity (every before offset equals its after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<QuantiseCommand> (before, after, strength);
        outPair.inverse = std::make_unique<QuantiseCommand> (after, before, strength);
        return true;
    }

    if (op == "importPadKit")
    {
        // Story 16a (D6): the composite pack-import record — the assets, the
        // remove-if-added fact, the sparse program slots and the banks'
        // display names rebuild BOTH directions. The slots rebuild through
        // the LENIENT read (a rebuilt record's routing re-validates at the
        // command's own apply against the live doc); the names through the
        // ONE bank-name rule; the assets through the ONE content-hash
        // validator.
        auto* object = record.getDynamicObject();
        if (object == nullptr)
        {
            outReason = "the importPadKit record is not a JSON object";
            return false;
        }
        std::vector<project::AssetRef> assets;
        const auto assetsVar = object->getProperty ("assets");
        if (! assetsVar.isArray())
        {
            outReason = "the importPadKit record's 'assets' is not an array";
            return false;
        }
        for (const auto& hashVar : *assetsVar.getArray())
        {
            const auto hash = hashVar.toString().toLowerCase();
            if (! project::detail::isContentHash64 (hash))
            {
                outReason = "the importPadKit record's assets entry is not a 64-digit lowercase hex content hash";
                return false;
            }
            for (const auto& existing : assets)
                if (existing.hashHex == hash)
                {
                    outReason = juce::String ("the importPadKit record carries a duplicate asset '") + hash + "'";
                    return false;
                }
            assets.push_back (project::AssetRef { hash });
        }
        std::vector<juce::String> addedAssets;
        const auto addedVar = object->getProperty ("addedAssets");
        if (! addedVar.isVoid())
        {
            if (! addedVar.isArray())
            {
                outReason = "the importPadKit record's 'addedAssets' is not an array";
                return false;
            }
            for (const auto& hashVar : *addedVar.getArray())
            {
                const auto hash = hashVar.toString().toLowerCase();
                if (! project::detail::isContentHash64 (hash))
                {
                    outReason = "the importPadKit record's addedAssets entry is not a 64-digit lowercase hex content hash";
                    return false;
                }
                addedAssets.push_back (hash);
            }
        }
        std::vector<ImportPadKitCommand::Slot> slots;
        const auto slotsVar = object->getProperty ("slots");
        if (! slotsVar.isArray())
        {
            outReason = "the importPadKit record's 'slots' is not an array";
            return false;
        }
        for (const auto& slotVar : *slotsVar.getArray())
        {
            auto* slotObject = slotVar.getDynamicObject();
            ImportPadKitCommand::Slot slot;
            if (slotObject == nullptr || ! project::detail::varToInt (slotObject->getProperty ("bank"), slot.bank)
                || ! project::detail::varToInt (slotObject->getProperty ("pad"), slot.pad))
            {
                outReason = "the importPadKit record's slot lacks its integer bank/pad";
                return false;
            }
            if (slot.bank < 0 || slot.bank >= gc::core::kPadBanks
                || slot.pad < 0 || slot.pad >= gc::core::kPadsPerBank)
            {
                outReason = juce::String ("the importPadKit record's slot carries a bank/pad outside 0..")
                                + juce::String (gc::core::kPadBanks - 1) + "/0.."
                                + juce::String (gc::core::kPadsPerBank - 1);
                return false;
            }
            if (slotObject->hasProperty ("before"))
            {
                slot.beforePresent = true;
                if (! project::programFromVar (slotObject->getProperty ("before"), slot.before, outReason,
                                               kHistoryRecordLenientVersion, nullptr, -1))
                {
                    outReason = "bad importPadKit before program record: " + outReason;
                    return false;
                }
            }
            if (slotObject->hasProperty ("after"))
            {
                slot.afterPresent = true;
                if (! project::programFromVar (slotObject->getProperty ("after"), slot.after, outReason,
                                               kHistoryRecordLenientVersion, nullptr, -1))
                {
                    outReason = "bad importPadKit after program record: " + outReason;
                    return false;
                }
            }
            for (const auto& existing : slots)
                if (existing.bank == slot.bank && existing.pad == slot.pad)
                {
                    outReason = juce::String ("the importPadKit record carries a duplicate slot for bank ")
                                    + juce::String (slot.bank) + " pad " + juce::String (slot.pad);
                    return false;
                }
            slots.push_back (std::move (slot));
        }
        std::array<juce::String, gc::core::kPadBanks> namesBefore, namesAfter;
        if (! project::bankNamesFromVar (object->getProperty ("bankNamesBefore"), namesBefore,
                                         /* strict v11 */ 11, outReason)
            || ! project::bankNamesFromVar (object->getProperty ("bankNamesAfter"), namesAfter,
                                            /* strict v11 */ 11, outReason))
        {
            outReason = "bad importPadKit bank-name record: " + outReason;
            return false;
        }
        if (slots.empty())
        {
            outReason = "the importPadKit record carries no slots";
            return false;
        }
        // The inverse carries the SWAPPED slots (its members read the doc's
        // current post-import state as their before — the same convention the
        // runtime inverse uses).
        std::vector<ImportPadKitCommand::Slot> inverseSlots;
        inverseSlots.reserve (slots.size());
        for (const auto& slot : slots)
        {
            ImportPadKitCommand::Slot swapped;
            swapped.bank = slot.bank;
            swapped.pad = slot.pad;
            swapped.beforePresent = slot.afterPresent;
            swapped.before = slot.after;
            swapped.afterPresent = slot.beforePresent;
            swapped.after = slot.before;
            inverseSlots.push_back (std::move (swapped));
        }
        outPair.forward = ImportPadKitCommand::makeRebuiltForward (assets, slots, namesBefore, namesAfter);
        outPair.inverse = ImportPadKitCommand::makeRebuiltInverse (assets, inverseSlots, namesAfter, namesBefore, addedAssets);
        return true;
    }

    if (op == "setPadAssignment")
    {
        // The legacy (story-6) runtime op, persisted by v2-era builds. Both
        // directions translate to the program model: a bare single-hash
        // assignment rebuilds as a one-layer documented-default program — the
        // exact shape the v2→v3 doc migration produced for the same record —
        // so the restored pair stays consistent with the loaded doc.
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
        const auto beforeHash = object->getProperty ("before").toString().toLowerCase();
        const auto afterHash = object->getProperty ("after").toString().toLowerCase();
        if (! (beforeHash.isEmpty() || project::detail::isContentHash64 (beforeHash))
            || ! (afterHash.isEmpty() || project::detail::isContentHash64 (afterHash)))
        {
            outReason = "setPadAssignment record carries a hash that is not a 64-digit lowercase hex content hash";
            return false;
        }
        // The remove-if-added fact (the assignment⇔asset invariant): the
        // reconstructed inverse removes the asset on undo exactly when the
        // runtime forward added it.
        int addedAsset = 0;
        project::detail::varToInt (object->getProperty ("addedAsset"), addedAsset);   // absent (legacy) → 0
        // An identity record (before == after) that claims to have added the
        // asset would rebuild an inverse that removes an asset the pad still
        // references — refused here, loudly, instead of at undo time.
        if (beforeHash == afterHash && addedAsset != 0)
        {
            outReason = juce::String ("setPadAssignment record is an identity (before == after '") + afterHash
                            + "') yet claims it added the asset; such a record would remove an asset the pad still references";
            return false;
        }
        SetPadProgramCommand::Slot before, after;
        if (beforeHash.isNotEmpty())
        {
            before.present = true;
            before.program = project::migrateLegacyPadProgram (bank, pad, beforeHash);
        }
        if (afterHash.isNotEmpty())
        {
            after.present = true;
            after.program = project::migrateLegacyPadProgram (bank, pad, afterHash);
        }
        std::vector<juce::String> addedAssets;
        if (addedAsset != 0 && afterHash.isNotEmpty())
            addedAssets.push_back (afterHash);
        outPair.forward = std::make_unique<SetPadProgramCommand> (bank, pad, before, after);
        outPair.inverse = SetPadProgramCommand::inverseOf (bank, pad, after, before, addedAssets);
        return true;
    }

    if (op == "addClip" || op == "removeClip")
    {
        // Story 14: the clip record (the lenient read — the membership
        // re-validates at the command's own apply) and, for a cascade removal
        // or its restore, the spans (each naming the record's clip).
        auto* object = record.getDynamicObject();
        project::Clip clip;
        if (object == nullptr || ! project::clipFromVar (object->getProperty ("clip"), clip, outReason, nullptr, -1,
                                                         kHistoryRecordLenientVersion))
        {
            outReason = "bad clip record: " + outReason;
            return false;
        }
        std::vector<project::ArrangementSpan> spans;
        const auto spansVar = object->getProperty ("spans");
        if (! spansVar.isVoid())
        {
            if (! spansVar.isArray())
            {
                outReason = "the clip record's 'spans' is not an array";
                return false;
            }
            for (const auto& spanVar : *spansVar.getArray())
            {
                project::ArrangementSpan span;
                if (! project::arrangementSpanFromVar (spanVar, span, outReason))
                {
                    outReason = "bad clip record span: " + outReason;
                    return false;
                }
                if (span.clipId != clip.id)
                {
                    outReason = juce::String ("the clip record's span names clip id ")
                                    + juce::String ((juce::int64) span.clipId) + " but the record's clip is "
                                    + juce::String ((juce::int64) clip.id);
                    return false;
                }
                for (const auto& existing : spans)
                    if (existing == span)
                    {
                        outReason = juce::String ("the clip record carries a duplicate span (bars ")
                                        + juce::String (span.startBar) + ".." + juce::String (span.endBar) + ")";
                        return false;
                    }
                spans.push_back (std::move (span));
            }
        }
        outPair.forward = std::make_unique<AddClipCommand> (clip, spans);
        outPair.inverse = std::make_unique<RemoveClipCommand> (clip, spans);
        if (op == "removeClip")
            std::swap (outPair.forward, outPair.inverse);
        return true;
    }

    if (op == "setClip")
    {
        auto* object = record.getDynamicObject();
        project::Clip before, after;
        if (object == nullptr || ! project::clipFromVar (object->getProperty ("before"), before, outReason, nullptr, -1,
                                                         kHistoryRecordLenientVersion)
            || ! project::clipFromVar (object->getProperty ("after"), after, outReason, nullptr, -1,
                                       kHistoryRecordLenientVersion))
        {
            outReason = "bad setClip record: " + outReason;
            return false;
        }
        if (before.id != after.id || before.trackId != after.trackId)
        {
            outReason = "the setClip record's before/after sides name different identities";
            return false;
        }
        if (before == after)
        {
            outReason = "the setClip record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetClipCommand> (before, after);
        outPair.inverse = std::make_unique<SetClipCommand> (after, before);
        return true;
    }

    if (op == "loadClip")
    {
        // Story 14 (D7/D10): the load-to-live record — the clip and the exact
        // pre-load step vector rebuild both directions (the rebuilt forward
        // verifies the recorded pre-state; the inverse restores it).
        auto* object = record.getDynamicObject();
        project::Clip clip;
        if (object == nullptr || ! project::clipFromVar (object->getProperty ("clip"), clip, outReason, nullptr, -1,
                                                         kHistoryRecordLenientVersion))
        {
            outReason = "bad loadClip record: " + outReason;
            return false;
        }
        int restoreFlag = 0;
        if (object != nullptr && ! project::detail::varToInt (object->getProperty ("restore"), restoreFlag)
            && ! object->getProperty ("restore").isVoid())
        {
            outReason = "the loadClip record carries a non-integer restore flag";
            return false;
        }
        std::vector<project::PatternStep> preSteps;
        const auto preVar = object != nullptr ? object->getProperty ("before") : juce::var();
        if (! preVar.isArray())
        {
            outReason = "the loadClip record's 'before' is not an array";
            return false;
        }
        // The "before" side is the FULL pre-load step vector (the fresh
        // forward records every pattern record, captured pads and others —
        // the undo restores the exact prior vector). Every entry is
        // pattern-step-validated; the captured-pad membership is NOT required
        // here (the non-captured steps are the load's untouched neighbours).
        for (const auto& stepVar : *preVar.getArray())
        {
            project::PatternStep step;
            if (! project::patternStepFromVar (stepVar, step, outReason, kHistoryRecordLenientVersion))
            {
                outReason = "bad loadClip before step: " + outReason;
                return false;
            }
            preSteps.push_back (std::move (step));
        }
        outPair.forward = std::make_unique<LoadClipCommand> (clip, preSteps, /*restore*/ false);
        outPair.inverse = std::make_unique<LoadClipCommand> (clip, preSteps, /*restore*/ true);
        return true;
    }

    if (op == "commitArrangement")
    {
        // Story 14 (D4): the take commit's record — the exact span list
        // rebuilds both directions (append / remove).
        auto* object = record.getDynamicObject();
        int removeFlag = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("remove"), removeFlag))
        {
            outReason = "the commitArrangement record lacks its integer remove flag";
            return false;
        }
        std::vector<project::ArrangementSpan> spans;
        const auto spansVar = object->getProperty ("spans");
        if (! spansVar.isArray())
        {
            outReason = "the commitArrangement record's 'spans' is not an array";
            return false;
        }
        for (const auto& spanVar : *spansVar.getArray())
        {
            project::ArrangementSpan span;
            if (! project::arrangementSpanFromVar (spanVar, span, outReason))
            {
                outReason = "bad commitArrangement span: " + outReason;
                return false;
            }
            for (const auto& existing : spans)
                if (existing == span)
                {
                    outReason = juce::String ("the commitArrangement record carries a duplicate span (bars ")
                                    + juce::String (span.startBar) + ".." + juce::String (span.endBar) + ")";
                    return false;
                }
            spans.push_back (std::move (span));
        }
        if (spans.empty())
        {
            outReason = "the commitArrangement record carries no spans";
            return false;
        }
        outPair.forward = std::make_unique<CommitArrangementCommand> (spans, removeFlag != 0);
        outPair.inverse = std::make_unique<CommitArrangementCommand> (spans, removeFlag == 0);
        return true;
    }

    if (op == "setSpan")
    {
        // Story 14 (D6): the place/move/resize/remove record — the optional
        // before/after span sides (absent = place/remove).
        auto* object = record.getDynamicObject();
        SetSpanCommand::SpanSlot before, after;
        if (object == nullptr)
        {
            outReason = "the setSpan record is not a JSON object";
            return false;
        }
        if (object->hasProperty ("before"))
        {
            before.present = true;
            if (! project::arrangementSpanFromVar (object->getProperty ("before"), before.span, outReason))
            {
                outReason = "bad setSpan before record: " + outReason;
                return false;
            }
        }
        if (object->hasProperty ("after"))
        {
            after.present = true;
            if (! project::arrangementSpanFromVar (object->getProperty ("after"), after.span, outReason))
            {
                outReason = "bad setSpan after record: " + outReason;
                return false;
            }
        }
        if (before == after)
        {
            outReason = "the setSpan record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetSpanCommand> (before, after);
        outPair.inverse = std::make_unique<SetSpanCommand> (after, before);
        return true;
    }

    if (op == "addRegion" || op == "removeRegion")
    {
        // Story 15: the region record (the lenient read — the membership
        // re-validates at the command's own apply) plus the remove-if-added
        // asset hash (the assignment⇔asset invariant's remove-if-added fact).
        auto* object = record.getDynamicObject();
        project::AudioRegion region;
        if (object == nullptr || ! project::regionFromVar (object->getProperty ("region"), region, outReason, nullptr, -1))
        {
            outReason = "bad region record: " + outReason;
            return false;
        }
        const auto addedVar = object->getProperty (op == "addRegion" ? "addedAsset" : "removeAsset");
        const juce::String addedHash = addedVar.isVoid() ? juce::String() : addedVar.toString().toLowerCase();
        if (addedHash.isNotEmpty() && ! project::detail::isContentHash64 (addedHash))
        {
            outReason = juce::String (op) + " record carries an added-asset hash that is not a 64-digit lowercase hex content hash";
            return false;
        }
        if (op == "addRegion")
        {
            outPair.forward = std::make_unique<AddRegionCommand> (region, addedHash);
            outPair.inverse = std::make_unique<RemoveRegionCommand> (region, addedHash);
        }
        else
        {
            outPair.forward = std::make_unique<RemoveRegionCommand> (region, addedHash);
            outPair.inverse = std::make_unique<AddRegionCommand> (region, addedHash);
        }
        return true;
    }

    if (op == "setRegion")
    {
        // Story 15 (D7): the place/move/trim/fade/loop/rename record — the
        // before/after whole regions (the setClip pattern; the identities
        // must match and an identity record is not a command).
        auto* object = record.getDynamicObject();
        project::AudioRegion before, after;
        if (object == nullptr || ! project::regionFromVar (object->getProperty ("before"), before, outReason, nullptr, -1)
            || ! project::regionFromVar (object->getProperty ("after"), after, outReason, nullptr, -1))
        {
            outReason = "bad setRegion record: " + outReason;
            return false;
        }
        if (before.id != after.id || before.trackId != after.trackId)
        {
            outReason = "the setRegion record's before/after sides name different identities";
            return false;
        }
        if (before == after)
        {
            outReason = "the setRegion record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<SetRegionCommand> (before, after);
        outPair.inverse = std::make_unique<SetRegionCommand> (after, before);
        return true;
    }

    if (op == "applyStepPreset")
    {
        auto* object = record.getDynamicObject();
        int bank = 0;
        if (object == nullptr || ! project::detail::varToInt (object->getProperty ("bank"), bank)
            || bank < 0 || bank >= gc::core::kPadBanks)
        {
            outReason = "the applyStepPreset record lacks a valid bank";
            return false;
        }
        ApplyStepPresetCommand::State before, after;
        if (! ApplyStepPresetCommand::stateFromVar (object->getProperty ("before"), before, outReason)
            || ! ApplyStepPresetCommand::stateFromVar (object->getProperty ("after"), after, outReason))
        {
            outReason = "bad applyStepPreset record: " + outReason;
            return false;
        }
        for (const auto* state : { &before, &after })
            for (const auto& step : state->bankSteps)
                if (step.bank != bank)
                {
                    outReason = juce::String ("the applyStepPreset record targets bank ") + juce::String (bank)
                                    + " but carries a step on bank " + juce::String (step.bank);
                    return false;
                }
        if (before == after)
        {
            outReason = "the applyStepPreset record is an identity (before == after); such a record is not a command";
            return false;
        }
        outPair.forward = std::make_unique<ApplyStepPresetCommand> (bank, before, after);
        outPair.inverse = std::make_unique<ApplyStepPresetCommand> (bank, after, before);
        return true;
    }

    outReason = juce::String ("unknown undo op '") + op + "' in the persisted history";
    return false;
}
} // namespace gc::core::undo

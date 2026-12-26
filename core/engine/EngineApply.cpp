#include "engine/Engine.h"

#include <chrono>

#include "engine/EngineInternal.h"
#include "undo/DocCommands.h"

namespace gc::core::engine
{

void Engine::applyTransportPlayCommand (EngineCommand& command)
{
        // Story 10 (AD-4): with record ARMED and the transport stopped, a
        // play press is the count-in's trigger â€” the engine consumes the
        // op and schedules the pre-roll (the RT starts the transport at
        // the scheduled boundary, playhead at the locate point). With 0
        // count-in bars the capture opens AT the play boundary (the op
        // applies normally and the phase is capturing immediately).
        // Disarmed (or already playing) play behaves exactly as before.
        if (desired_.recordArmed && capturePending_ && ! captureWithPlay_
            && ! rtPlayingNow() && lastStreamPosition_ < captureStartStream_)
        {
            // The count owns the transport start: a second play press
            // while the pre-roll (or the next-bar wait) is pending is
            // CONSUMED â€” never a second anchor against the live schedule.
            services_.log (io::LogSeverity::info,
                           "record: play pressed while the count-in is pending (the count's completion owns the transport start)");
            return;
        }
        if (desired_.recordArmed && ! desired_.playbackOnly && ! rtPlayingNow() && capturePending_ == false)
        {
            const auto& doc = controller_.doc();   // engine thread only (AD-3)
            if (juce::jlimit (gc::core::kMinCountInBars, gc::core::kMaxCountInBars, doc.countInBars) > 0)
            {
                RtTelemetryFrame rt;
                juce::ignoreUnused (rtTelemetry_.read (rt));
                scheduleCountIn (rt);
                return;
            }
            // 0 bars: capture opens when the transport starts â€” the play
            // op applies normally (the RT's record window starts at the
            // stopped position the play preserves; the honest anchor is
            // the locate target while a locate's application is pending).
            capturePending_ = true;
            captureWithPlay_ = true;
            {
                RtTelemetryFrame withPlayRt;
                juce::ignoreUnused (rtTelemetry_.read (withPlayRt));
                captureStartTransport_ = rtEffectivePlayhead (withPlayRt);
            }
            syncCaptureHold();
            setCapturePhase (CapturePhase::capturing);
            desired_.opPlaySeq = command.sequence;
            seqDirty_ = true;
            dirty_ = true;
            return;
        }
        desired_.opPlaySeq = command.sequence;
        reanchorStreamers();   // story 15: the reads re-anchor at the play boundary (D5, sample-exact)
        // Story 19 (CAP-11): prefill the streamers SYNCHRONOUSLY at play, so
        // the ring is filled for the start position before the RT advances
        // (the play is published to the RT later this loop; until then the
        // RT renders the stopped state). Without this the first buffers can
        // race the producer and count startup underruns. refreshRegionRows
        // keeps the rows current (a no-op when unchanged); serviceStreamers
        // then fills to the playhead + lookahead.
        refreshRegionRows();
        serviceStreamers();
        seqDirty_ = true;   // story 9: the sequencer feed re-scopes on transport ops
        return;
}

void Engine::applyTransportStopCommand (EngineCommand& command)
{
        // Story 10: stop ends the capture session â€” while capturing the
        // take COMMITS (one undoable command); during the count-in it
        // CANCELS (nothing accumulates). Both clear the schedule.
        if (capturePending_)
        {
            if (captureWithPlay_ || lastStreamPosition_ >= captureStartStream_)
                commitTake();   // the boundary passed (or capture opened with play): the take is over
            else
                cancelCaptureSchedule();   // stop during the count: cancelled, nothing accumulates
        }
        // Story 14 (D4): the armed session capture commits on the stop
        // too â€” the open launches close at the current bar; an empty take
        // commits nothing.
        if (sessionCaptureArmed_)
            commitArrangementTake();
        locateAnchorPending_ = false;   // the stop re-freezes at the CURRENT position
        desired_.opStopSeq = command.sequence;
        reanchorStreamers();   // story 15: the stream reads re-anchor (D5)
        seqDirty_ = true;   // story 9: the feed re-scopes (the playhead froze; the RT consumes nothing)
        return;
}

void Engine::applyTransportLocateCommand (EngineCommand& command)
{
        if (command.positionSamples < 0 || command.positionSamples > kMaxLocateSamples)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               "engine: refused locate to " + juce::String ((std::int64_t) command.positionSamples)
                                   + " samples: the target is outside 0.." + juce::String ((std::int64_t) kMaxLocateSamples));
            return;
        }
        // Story 10: a locate during the count-in invalidates the pre-roll
        // anchor â€” the count cancels (nothing accumulates). An open take
        // (capturing) survives a locate: the recorded hits keep their
        // capture times.
        if (capturePending_ && ! captureWithPlay_ && lastStreamPosition_ < captureStartStream_)
            cancelCaptureSchedule();
        RtTelemetryFrame anchorRt;
        juce::ignoreUnused (anchorRt);
        locateAnchorPending_ = true;   // the schedule anchors use the target until the RT echoes the applied locate
        locateEdgeArmed_ = true;   // story 14: the clip layer's locate edge (the pendings/walk re-anchor)
        desired_.opLocateSeq = command.sequence;
        desired_.locateTargetSamples = command.positionSamples;
        reanchorStreamers();   // story 15: the reads re-anchor at the located position (D5, sample-exact)
        // Story 33 (D33-b): the synchronous prefill anchors at the locate TARGET,
        // not the old RT cursor (the RT applies the locate at the next boundary).
        refreshRegionRows();
        serviceStreamersAt (command.positionSamples);
        seqDirty_ = true;   // story 9: the feed re-scopes from the locate TARGET
        return;
}

void Engine::applyMetronomeSetCommand (EngineCommand& command)
{
        desired_.metronomeEnabled = command.enable;   // explicit target state, never a toggle
        return;
}

void Engine::applyPadMuteSetCommand (EngineCommand& command)
{
        // Story 6 (AD-22/AD-24): the explicit target end-state. Out-of-range
        // pad ids are refused visibly at the port too, but the engine side
        // re-checks against the same constants (defence in depth, AD-5).
        if (command.padId < 0 || command.padId >= kPadCount)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: refused pad mute for pad id ")
                                   + juce::String (command.padId) + ": outside 0.."
                                   + juce::String (kPadCount - 1));
            return;
        }
        if (command.enable)
            desired_.padMuteMask.set (command.padId);
        else
            desired_.padMuteMask.clear (command.padId);
        return;
}

void Engine::applySetMuteGroupCommand (EngineCommand& command)
{
        // Story 7 (AD-22/AD-24): mute-group ACTIVITY is ENGINE state â€” an
        // explicit target end-state, never persisted, never undoable. The
        // RT drops member-layer hits and cuts their active voices against
        // the published mask; disabling never resurrects a cut voice.
        if (command.group < 1 || command.group > kMuteGroups)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: refused mute group ")
                                   + juce::String (command.group) + ": outside 1.."
                                   + juce::String (kMuteGroups));
            return;
        }
        if (command.enable)
            desired_.muteGroupMask.set (command.group);
        else
            desired_.muteGroupMask.clear (command.group);
        return;
}

void Engine::applyRecordArmSetCommand (EngineCommand& command)
{
        // Story 10 (AD-22/AD-24): record arm is ENGINE state, the
        // padMuteSet pattern. Disarming while a capture session is
        // pending commits or cancels it exactly like a stop; arming while
        // the transport plays schedules the mid-play next-bar launch.
        // Story 18 (AD-21): arming is refused while the output is
        // playback-only â€” the reason is visible; the disarm always works.
        if (command.enable && desired_.playbackOnly)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               "engine: record arm refused: the output is playback-only (Bluetooth) - "
                               "recording is disabled while that route is active");
            return;
        }
        desired_.recordArmed = command.enable;
        if (! command.enable)
        {
            if (capturePending_)
            {
                if (captureWithPlay_ || lastStreamPosition_ >= captureStartStream_)
                    commitTake();
                else
                    cancelCaptureSchedule();   // disarm during the count: cancelled, nothing accumulates
            }
        }
        else if (rtPlayingNow() && ! capturePending_)
        {
            RtTelemetryFrame rt;
            juce::ignoreUnused (rtTelemetry_.read (rt));
            scheduleNextBarLaunch (rt);
        }
        dirty_ = true;
        return;
}

void Engine::applyNoteRepeatSetCommand (EngineCommand& command)
{
        // Story 10 (AD-22/AD-24): note repeat is ENGINE state with an
        // explicit target end-state; the repeat window re-resolves.
        desired_.noteRepeatEnabled = command.enable;
        repeatDirty_ = true;
        dirty_ = true;
        return;
}

void Engine::applyPadHeldSetCommand (EngineCommand& command)
{
        // Story 10 (AD-22/AD-24): the held-pad mask is ENGINE state (the
        // padMuteSet pattern) â€” the ports validated the pad id and the
        // velocity; the engine side re-checks (defence in depth, AD-5).
        // Story 12: the held note rides the mask (the repeat's pitch).
        if (command.padId < 0 || command.padId >= kPadCount
            || (command.enable && (command.velocity < 1 || command.velocity > kMaxVelocity))
            || (command.enable && command.note != kNoteUnset && (command.note < kMinNote || command.note > kMaxNote)))
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: refused pad held for pad id ")
                                   + juce::String (command.padId) + " velocity "
                                   + juce::String (command.velocity) + " note "
                                   + juce::String (command.note));
            return;
        }
        if (command.enable)
        {
            desired_.padHeldMask.set (command.padId);
            desired_.padHeldVelocity[command.padId] = command.velocity;
            desired_.padHeldNote[command.padId] = command.note;
        }
        else
            desired_.padHeldMask.clear (command.padId);
        repeatDirty_ = true;
        dirty_ = true;
        return;
}

void Engine::applyMicCaptureGateSetCommand (EngineCommand& command)
{
        // Story 11 (AD-21/AD-22/AD-24): the mic-capture gate â€” commanded
        // ENGINE state, the padMuteSet pattern. Idempotent: a re-apply of
        // the current target bumps no generation (the gate generation
        // counts CHANGES, so a shell never re-finalises on a stale frame).
        // NOT a seqDirty_ op: the gate touches no musical time â€” the
        // sequencer's grid never re-scopes for it.
        // Story 18: the command writes the REQUESTED target; the
        // published value (and the generation) is composed in
        // refreshMicGate with the playback-only mode.
        desired_.micCaptureRequested = command.enable;
        refreshMicGate();
        dirty_ = true;
        return;
}

void Engine::applyPlaybackOnlySetCommand (EngineCommand& command)
{
    {
        // Story 18 (AD-12/AD-21/AD-22/AD-24): the playback-only output
        // mode (Bluetooth) â€” commanded ENGINE state, the padMuteSet
        // pattern; idempotent, generation on CHANGE only. Activation
        // finalises an open capture (committed truncated; a count-in is
        // rolled back â€” nothing accumulated) and disarms the record and
        // arrangement captures, so no half-open session survives the
        // mode. Restore changes nothing but the flags: the transport is
        // untouched and playback continues.
        if (desired_.playbackOnly == command.enable)
        {
            dirty_ = true;
            return;
        }
        desired_.playbackOnly = command.enable;
        ++desired_.playbackOnlyGeneration;
        if (command.enable)
        {
            if (capturePending_)
            {
                if (captureWithPlay_ || lastStreamPosition_ >= captureStartStream_)
                    commitTake();   // committed truncated, stated
                else
                    cancelCaptureSchedule();   // the count-in rolled back
            }
            if (sessionCaptureArmed_)
            {
                commitArrangementTake();
                sessionCaptureArmed_ = false;
            }
            desired_.recordArmed = false;
        }
        refreshMicGate();
        services_.log (io::LogSeverity::info,
                       juce::String ("output mode: ")
                           + (command.enable ? "playback-only (Bluetooth) - performance and recording disabled"
                                             : "full (Bluetooth cleared) - performance and recording restored")
                           + " (engine state, generation " + juce::String (desired_.playbackOnlyGeneration) + ")");
        dirty_ = true;
        return;
    }
}

void Engine::applyStopHashVoicesCommand (EngineCommand& command)
{
        // Story 11 (AD-18/AD-22): the audition-stop request lands in the
        // desired state; the RT applies the cut at its next buffer by its
        // own sequence watermark (applied at most once). Only the LATEST
        // request is carried â€” an earlier in-flight stop collapses into
        // it (each request's cut is idempotent against an already-cut
        // voice, and the one-shots end by themselves).
        copyHashHex (desired_.stopHashHex, command.hashHex);
        desired_.stopHashSeq = command.sequence;
        dirty_ = true;
        return;
}

void Engine::applyClipStateSetCommand (EngineCommand& command)
{
    {
        // Story 14 (AD-22/AD-24): the track's target active clip â€” the
        // padMuteSet pattern. The launch/stop applies at the NEXT BAR
        // boundary (D2/D11, engine-scheduled from sample position); a
        // target equal to the current active clip is an identity (a tap
        // on the queued slot cancels the pending change); an unknown clip
        // id refuses naming it; a clip owned by ANOTHER track refuses
        // naming both ids. A launch of an already-active clip is an
        // identity (D2).
        const auto& doc = controller_.doc();   // engine thread only (AD-3)
        // The membership check runs FIRST: a bogus track id must not
        // create a phantom state row (the rows exist for live doc tracks
        // only).
        const project::Clip* targetClip = nullptr;
        {
            bool trackKnown = false;
            for (const auto& track : doc.tracks)
                if (track.id == command.trackId)
                {
                    trackKnown = true;
                    break;
                }
            if (! trackKnown)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: refused clip state for track id ")
                                       + juce::String ((std::int64_t) command.trackId)
                                       + ": it is not a doc track");
                return;
            }
        }
        if (command.clipId != 0)
        {
            for (const auto& clip : doc.clips)
                if (clip.id == command.clipId)
                {
                    targetClip = &clip;
                    break;
                }
            if (targetClip == nullptr)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: refused clip launch: clip id ")
                                       + juce::String ((std::int64_t) command.clipId) + " is not a doc clip");
                return;
            }
            // The ownership: a clip plays on its OWN track â€” launching it
            // from another track's row refuses naming both ids.
            if (targetClip->trackId != command.trackId)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: refused clip launch: clip id ")
                                       + juce::String ((std::int64_t) command.clipId) + " belongs to track "
                                       + juce::String ((std::int64_t) targetClip->trackId) + ", not track "
                                       + juce::String ((std::int64_t) command.trackId));
                return;
            }
        }
        const int slot = findOrAddClipState (command.trackId);
        if (slot < 0)
            return;
        auto& state = clipStates_[slot];
        if (command.clipId == state.activeClipId)
        {
            // The identity: the target already plays â€” a queued change
            // (if any) cancels; nothing to schedule.
            state.pending = false;
            dirty_ = true;
            return;
        }
        // The boundary: the next bar after the effective playhead (the
        // capture schedule's locate-anchor rule) â€” the NEXT BAR boundary,
        // never mid-bar (D11). While the transport is stopped the change
        // stays queued and applies at the first bar boundary after play
        // starts (D2; the locate's re-anchor recomputes it then). A
        // failed telemetry read skips queuing this pass â€” a bar-1 anchor
        // under a playing engine would apply mid-bar; the next tap
        // retries.
        RtTelemetryFrame rt;
        if (! rtTelemetry_.read (rt))
        {
            services_.log (io::LogSeverity::info,
                           juce::String ("session: the clip change for track ")
                               + juce::String ((std::int64_t) command.trackId)
                               + " waits: the RT telemetry read was unstable this pass (the next tap retries)");
            return;
        }
        const std::int64_t bar = currentBarIndex (rt) + 1;
        queueClipPending (slot, command.clipId, bar, kClipSourceLive);
        return;
    }
}

void Engine::applyCaptureArmSetCommand (EngineCommand& command)
{
    {
        // Story 14 (D4/AD-22/AD-24): the armed capture is ENGINE state â€”
        // the record-arm pattern. Disarming commits the take as ONE
        // undoable command (an empty take commits nothing); arming while
        // the transport plays starts recording immediately.
        // Story 18 (AD-21): arming is refused while the output is
        // playback-only; the disarm always works.
        if (command.enable && desired_.playbackOnly)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               "engine: arrangement capture arm refused: the output is playback-only "
                               "(Bluetooth) - recording is disabled while that route is active");
            return;
        }
        sessionCaptureArmed_ = command.enable;
        if (! command.enable)
            commitArrangementTake();
        dirty_ = true;
        return;
    }
}

void Engine::applyArrangementPlaySetCommand (EngineCommand& command)
{
        // Story 14 (D5/AD-22/AD-24): the arrangement playback is ENGINE
        // state. The walk's bookmark invalidates so the next play pass
        // re-applies the span set at the current bar first; turning it
        // OFF leaves the playing clips as they are (the user stops them).
        arrangementPlay_ = command.enable;
        arrWalkValid_ = false;
        dirty_ = true;
        return;
}

void Engine::applyUndoDocCommand (EngineCommand& command)
{
    juce::ignoreUnused (command);   // the command carries no payload
        // Story 10 (AD-10): the undo op applies ON the engine thread (the
        // single doc mutator while running); an empty side refuses
        // visibly (the reason rides the telemetry's detail slot â€” the
        // shells materialise it). The revision notice rebuilds everything
        // and re-syncs the shells' mirror feed.
        if (auto result = controller_.undo().undo(); ! result.ok)
            noteEngineRefusal (RefusalCode::commandRefused,
                               "engine: undo refused: " + result.reason,
                               ("engine: undo refused: " + result.reason).toRawUTF8());
        return;   // the revision notice does the rest
}

void Engine::applyRedoDocCommand (EngineCommand& command)
{
    juce::ignoreUnused (command);   // the command carries no payload
        if (auto result = controller_.undo().redo(); ! result.ok)
            noteEngineRefusal (RefusalCode::commandRefused,
                               "engine: redo refused: " + result.reason,
                               ("engine: redo refused: " + result.reason).toRawUTF8());
        return;   // the revision notice does the rest
}

void Engine::applyPadProgramPreviewSetCommand (EngineCommand& command)
{
    {
        // Story 7 (AD-10): ONE live drag per pad, in the bounded slot
        // table. The port validated the field's range already; the engine
        // side re-checks through the same shared rule (defence in depth,
        // AD-5) and refuses the 9th concurrent drag visibly â€” never a
        // silent drop.
        // Story 12: the melodic card's row slots â€” the shared ids (14..20)
        // carry layerIndex -1 (the program level), the zone ids (21..27) a
        // zone index, the drum ids a layer index; the preview overlay
        // re-checks the pad's actual kind and row count (defence in
        // depth, AD-5).
        if (command.padId < 0 || command.padId >= kPadCount
            || ! project::isLayerFieldInRange (command.paramId, command.value))
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: refused program preview for pad ")
                                   + juce::String (command.padId) + " layer "
                                   + juce::String (command.layerIndex) + " parameter "
                                   + juce::String (command.paramId) + " value "
                                   + juce::String (command.value));
            return;
        }
        const bool sharedPreview = command.paramId >= 14 && command.paramId <= 20;
        const bool zonePreview = command.paramId >= 21 && command.paramId <= 27;
        if (command.layerIndex < 0 ? ! sharedPreview
            : zonePreview ? command.layerIndex >= kMaxInstrumentZones
                          : command.layerIndex >= kMaxLayersPerPad)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: refused program preview for pad ")
                                   + juce::String (command.padId) + " layer "
                                   + juce::String (command.layerIndex) + " parameter "
                                   + juce::String (command.paramId) + " value "
                                   + juce::String (command.value));
            return;
        }
        bool stored = false;
        for (auto& preview : layerPreviews_)
            if (preview.active && preview.padId == command.padId)
            {
                // One live drag per pad: the drag's newest value replaces
                // its slot.
                preview.active = false;
                break;
            }
        for (auto& preview : layerPreviews_)
            if (! preview.active)
            {
                preview.active = true;
                preview.padId = command.padId;
                preview.layerIndex = command.layerIndex;
                preview.paramId = command.paramId;
                preview.value = command.value;
                stored = true;
                break;
            }
        if (! stored)
        {
            // AD-5: a full table refuses visibly â€” never a silent drop.
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: program preview refused for pad ")
                                   + juce::String (command.padId) + ": all "
                                   + juce::String (kMaxLayerPreviews) + " preview slots are in use");
        }
        dirty_ = true;
        return;
    }
}

void Engine::applyPadProgramPreviewClearCommand (EngineCommand& command)
{
        for (auto& preview : layerPreviews_)
            if (preview.active && preview.padId == command.padId)
                preview.active = false;
        // The clear must mark the publish dirty: a no-commit restore
        // otherwise leaves the last preview live in the snapshot until an
        // unrelated publish (review loop 1, finding 15).
        dirty_ = true;
        return;
}

void Engine::applyMixerPreviewSetCommand (EngineCommand& command)
{
    {
        bool stored = false;
        for (auto& preview : previews_)
            if (preview.active && preview.trackId == command.trackId)
            {
                preview.active = false;   // one preview slot per track
                break;
            }
        for (auto& preview : previews_)
            if (! preview.active)
            {
                preview.active = true;
                preview.trackId = command.trackId;
                preview.level = command.level;
                preview.pan = command.pan;
                stored = true;
                break;
            }
        if (! stored)
        {
            // AD-5: a full table refuses visibly â€” never a silent drop.
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: mixer preview refused for track ")
                                   + juce::String ((std::int64_t) command.trackId) + ": all "
                                   + juce::String (kMaxPreviews) + " preview slots are in use");
        }
        dirty_ = true;
        return;
    }
}

void Engine::applyMixerPreviewClearCommand (EngineCommand& command)
{
        for (auto& preview : previews_)
            if (preview.active && preview.trackId == command.trackId)
                preview.active = false;
        return;
}

void Engine::applyTrackMuteSetCommand (EngineCommand& command)
{
    {
        // Story 13 (D4/AD-22/AD-24): track mute is ENGINE state â€” the
        // padMuteSet pattern with an explicit target end-state, keyed by
        // the track id (the doc's once-only allocator never recycles ids).
        if (command.trackId <= 0)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: refused track mute for id ")
                                   + juce::String ((std::int64_t) command.trackId));
            return;
        }
        bool found = false;
        for (int i = 0; i < desired_.trackFlags.count; ++i)
            if (desired_.trackFlags.ids[i] == command.trackId)
            {
                desired_.trackFlags.muted[i] = command.enable;
                found = true;
                break;
            }
        if (! found && desired_.trackFlags.count < kMaxTracks)
        {
            const int slot = desired_.trackFlags.count++;
            desired_.trackFlags.ids[slot] = command.trackId;
            desired_.trackFlags.muted[slot] = command.enable;
            desired_.trackFlags.soloed[slot] = false;
            found = true;
        }
        if (! found)
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: track mute refused: all ")
                                   + juce::String (kMaxTracks) + " flag slots are in use");
        // The RT reads the STRIP's muted flag: the flag table alone only
        // lights the telemetry. Apply it to the desired strips before the
        // snapshot exchange (the missing call was the mute-did-nothing bug).
        applyTrackFlagsToDesired();
        dirty_ = true;
        return;
    }
}

void Engine::applyTrackSoloSetCommand (EngineCommand& command)
{
    {
        // Story 13 (D4): track solo is ENGINE state â€” the mute pattern.
        // The mask itself derives on the RT side from the snapshot's
        // per-strip soloed flags.
        if (command.trackId <= 0)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: refused track solo for id ")
                                   + juce::String ((std::int64_t) command.trackId));
            return;
        }
        {
            bool found = false;
            for (int i = 0; i < desired_.trackFlags.count; ++i)
                if (desired_.trackFlags.ids[i] == command.trackId)
                {
                    desired_.trackFlags.soloed[i] = command.enable;
                    found = true;
                    break;
                }
            if (! found)
            {
                if (desired_.trackFlags.count < kMaxTracks)
                {
                    const int slot = desired_.trackFlags.count++;
                    desired_.trackFlags.ids[slot] = command.trackId;
                    desired_.trackFlags.muted[slot] = false;
                    desired_.trackFlags.soloed[slot] = command.enable;
                }
                else
                    noteEngineRefusal (RefusalCode::commandRefused,
                                       juce::String ("engine: track solo refused: all ")
                                           + juce::String (kMaxTracks) + " flag slots are in use");
            }
            applyTrackFlagsToDesired();   // the RT reads the strip's soloed flag (the mute fix's twin)
            dirty_ = true;
        }
        return;
    }
}

void Engine::applyMixerSendPreviewSetCommand (EngineCommand& command)
{
    {
        // Story 13 (AD-10): the send drag's non-undoable preview â€” ONE
        // live drag per track (the bounded slot table; a full table
        // refuses visibly, AD-5).
        bool stored = false;
        for (auto& preview : sendPreviews_)
            if (preview.active && preview.trackId == command.trackId)
            {
                preview.active = false;
                break;
            }
        for (auto& preview : sendPreviews_)
            if (! preview.active)
            {
                preview.active = true;
                preview.trackId = command.trackId;
                preview.bus = command.group;
                preview.amount = command.value;
                stored = true;
                break;
            }
        if (! stored)
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: send preview refused for track ")
                                   + juce::String ((std::int64_t) command.trackId) + ": all "
                                   + juce::String (kMaxPreviews) + " preview slots are in use");
        dirty_ = true;
        return;
    }
}

void Engine::applyMixerSendPreviewClearCommand (EngineCommand& command)
{
        for (auto& preview : sendPreviews_)
            if (preview.active && preview.trackId == command.trackId)
                preview.active = false;
        dirty_ = true;
        return;
}

void Engine::applyInsertPreviewSetCommand (EngineCommand& command)
{
    {
        // Story 13 (AD-10): the insert editor's non-undoable preview â€” ONE
        // live drag per target (track or master). The port validated the
        // target/slot/param ranges; the engine side re-checks them the same
        // way (defence in depth, AD-5): the slot inside the target's
        // budget (kMaxMasterInserts for the master, D6; kMaxInsertsPerTrack
        // for a track), the paramId the type switch (-1) or a row index,
        // and a type-switch value inside the built-in set.
        const bool masterTarget = command.trackId == gc::core::kNoTrackId;
        const int slotBudget = masterTarget ? kMaxMasterInserts : kMaxInsertsPerTrack;
        const bool rangeOk = command.layerIndex >= 0 && command.layerIndex < slotBudget
                                 && (command.paramId == -1
                                     || (command.paramId >= 0 && command.paramId < kInsertParamCount))
                                 && (command.paramId != -1
                                     || (command.value >= gc::core::kEffectNone
                                         && command.value <= gc::core::kEffectTypeCount));
        if (! rangeOk)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: refused insert preview for target ")
                                   + juce::String ((std::int64_t) command.trackId) + " slot "
                                   + juce::String (command.layerIndex) + " parameter "
                                   + juce::String (command.paramId) + " value "
                                   + juce::String (command.value));
            return;
        }
        bool stored = false;
        for (auto& preview : insertPreviews_)
            if (preview.active && preview.target == command.trackId)
            {
                preview.active = false;
                break;
            }
        for (auto& preview : insertPreviews_)
            if (! preview.active)
            {
                preview.active = true;
                preview.target = command.trackId;
                preview.slot = command.layerIndex;
                preview.paramId = command.paramId;
                preview.value = command.value;
                stored = true;
                break;
            }
        if (! stored)
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: insert preview refused for target ")
                                   + juce::String ((std::int64_t) command.trackId) + ": all "
                                   + juce::String (kMaxPreviews) + " preview slots are in use");
        dirty_ = true;
        return;
    }
}

void Engine::applyInsertPreviewClearCommand (EngineCommand& command)
{
        for (auto& preview : insertPreviews_)
            if (preview.active && preview.target == command.trackId)
                preview.active = false;
        dirty_ = true;
        return;
}

void Engine::applyProjectResetCommand (EngineCommand& command)
{
        applyProjectReset (command.sequence);
        return;
}

void Engine::applyProjectOpenCommand (EngineCommand& command)
{
        applyProjectOpen (command.sequence, command.projectPath);
        return;
}

void Engine::applyDocCommandCommand (EngineCommand& command)
{
        if (command.doc == nullptr)
        {
            noteEngineRefusal (RefusalCode::commandRefused, "engine: a doc command arrived carrying no command object");
            return;
        }
        // Story 33 (D33-d): time the whole apply (the push AND the revision
        // rebuild that follows in runEngineLoopOnce); the log line is emitted
        // once the rebuild has finished (finishSlowApplyLog) so a slow
        // rebuild is measured too, and a refused command is never logged as a
        // slow apply.
        const juce::String opLabel = command.doc->label() + " (" + command.doc->op() + ")";
        const auto applyStart = std::chrono::steady_clock::now();
        // The QuiescenceGate discipline inside push is unchanged; the engine
        // thread is the single doc mutator while it runs.
        if (auto result = controller_.undo().push (std::move (command.doc)); ! result.ok)
        {
            noteEngineRefusal (RefusalCode::commandRefused, "engine: doc command refused: " + result.reason);
            return;
        }
        slowApplyStart_ = applyStart;
        slowApplyLabel_ = opLabel;
        slowApplyPending_ = true;
        return;   // the revision notice rebuilds the strips and the tempo
}

void Engine::finishSlowApplyLog()
{
    if (! slowApplyPending_)
        return;
    slowApplyPending_ = false;
    const auto elapsed = std::chrono::steady_clock::now() - slowApplyStart_;
    if (elapsed < std::chrono::milliseconds (gc::core::kSlowApplyLogMs))
        return;
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds> (elapsed).count();
    services_.log (io::LogSeverity::info,
                   "engine: slow doc command apply " + slowApplyLabel_ + " took "
                       + juce::String ((std::int64_t) elapsedMs) + " ms (threshold "
                       + juce::String (gc::core::kSlowApplyLogMs) + " ms)");
}
} // namespace gc::core::engine

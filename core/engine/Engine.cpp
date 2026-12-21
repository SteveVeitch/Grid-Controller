#include "engine/Engine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>

#include "io/ThreadRoles.h"

namespace gc::core::engine
{
namespace
{
// AD-22: locate targets are bounded on both ends so the anchored playhead
// arithmetic (anchor deltas and the beat-grid numerators) can never overflow
// int64. INT64_MAX / 4 samples ≈ 190,000 session-hours at 48 kHz.
constexpr std::int64_t kMaxLocateSamples = std::numeric_limits<std::int64_t>::max() / 4;
} // namespace
Engine::Engine (project::ProjectController& controller, io::IFileAccessPort& storeFs,
                io::IPlatformServicesPort& services)
    : controller_ (controller), storeFs_ (storeFs), services_ (services),
      storeDirectory_ (project::ProjectController::libraryStoreDirectoryFor (services))
{
}

Engine::~Engine()
{
    stop();
}

io::PortStatus Engine::start()
{
    // Compare-and-swap: exactly one caller wins the false→true transition and
    // spawns the thread; a concurrent loser is refused visibly (AD-2 lifecycle).
    bool expected = false;
    if (! running_.compare_exchange_strong (expected, true, std::memory_order_acq_rel, std::memory_order_acquire))
        return io::PortStatus::failure ("engine: refused: it is already running");
    // The thread instantiates the engineThread role of the fixed AD-3 inventory.
    thread_ = std::thread ([this]
    {
        engineLoop();
    });
    return io::PortStatus::success();
}

void Engine::stop()
{
    running_.store (false, std::memory_order_release);
    if (thread_.joinable())
        thread_.join();
}

//==============================================================================
// UI-thread command ingress.
//==============================================================================

io::PortStatus Engine::pushCommand (EngineCommand&& command)
{
    command.sequence = sequenceCounter_.fetch_add (1, std::memory_order_relaxed) + 1;
    if (! commands_.push (std::move (command)))
        return io::PortStatus::failure (juce::String ("engine command channel full (")
                                            + juce::String ((int) kCommandQueueCapacity)
                                            + " commands) - back off and retry (AD-3/AD-22)");
    return io::PortStatus::success();
}

io::PortStatus Engine::transportPlay()
{
    EngineCommand command;
    command.kind = CommandKind::transportPlay;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::transportStop()
{
    EngineCommand command;
    command.kind = CommandKind::transportStop;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::transportLocate (std::int64_t positionSamples)
{
    EngineCommand command;
    command.kind = CommandKind::transportLocate;
    command.positionSamples = positionSamples;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::resetProject()
{
    // Story 22: the project reset's command — one target-state transition
    // applied on the engine thread (the single doc mutator, AD-3).
    EngineCommand command;
    command.kind = CommandKind::projectReset;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setMetronome (bool enabled)
{
    EngineCommand command;
    command.kind = CommandKind::metronomeSet;
    command.enable = enabled;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setMixerPreview (std::int64_t trackId, int level, int pan)
{
    // The doc's persisted ranges, validated at the port like triggerSample: a
    // level past 1000 would scale gain past unity and a pan past ±100 would make
    // the equal-power sqrt of a negative (NaN into the render). ONLY the exact
    // sentinels (-1 level / -101 pan) mean "unchanged" — a drag may move ONE
    // field (the Mixer pane's separate level and pan cells); anything else
    // outside the persisted ranges refuses visibly, never silently "unchanged".
    // Story 13 (D6): the master level drag previews through the same channel
    // with target kNoTrackId.
    if (level != -1 && (level < 0 || level > 1000))
        return io::PortStatus::failure ("mixer preview refused: level " + juce::String (level)
                                            + " is outside the persisted 0..1000 range");
    if (pan != -101 && (pan < -100 || pan > 100))
        return io::PortStatus::failure ("mixer preview refused: pan " + juce::String (pan)
                                            + " is outside the persisted -100..100 range");

    EngineCommand command;
    command.kind = CommandKind::mixerPreviewSet;
    command.trackId = trackId;
    command.level = level;
    command.pan = pan;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::clearMixerPreview (std::int64_t trackId)
{
    EngineCommand command;
    command.kind = CommandKind::mixerPreviewClear;
    command.trackId = trackId;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setTrackMute (std::int64_t trackId, bool enable)
{
    // D4: track mute is ENGINE state (never persisted, never undoable) — the
    // padMuteSet pattern. The target must name a doc track (the port reads the
    // doc's track ids — the SAME list the routing validator owns).
    bool known = false;
    for (const auto& track : controller_.doc().tracks)
        if (track.id == trackId)
        {
            known = true;
            break;
        }
    if (! known)
        return io::PortStatus::failure (juce::String ("track mute refused: no track with id ")
                                            + juce::String ((juce::int64) trackId));
    EngineCommand command;
    command.kind = CommandKind::trackMuteSet;
    command.trackId = trackId;
    command.enable = enable;   // explicit target end-state, never a toggle (AD-22)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setTrackSolo (std::int64_t trackId, bool enable)
{
    // D4: track solo is ENGINE state (the mute pattern); the solo mask derives
    // on the RT side (any soloed track silences the others, its own returns
    // keep ringing).
    bool known = false;
    for (const auto& track : controller_.doc().tracks)
        if (track.id == trackId)
        {
            known = true;
            break;
        }
    if (! known)
        return io::PortStatus::failure (juce::String ("track solo refused: no track with id ")
                                            + juce::String ((juce::int64) trackId));
    EngineCommand command;
    command.kind = CommandKind::trackSoloSet;
    command.trackId = trackId;
    command.enable = enable;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setSendPreview (std::int64_t trackId, int bus, int amount)
{
    // Story 13 (AD-10): the send drag's non-undoable preview — the doc's
    // persisted ranges, validated at the port (a full ring refuses visibly).
    if (bus < 1 || bus > kMaxSendBuses)
        return io::PortStatus::failure (juce::String ("send preview refused: bus ") + juce::String (bus)
                                            + " is outside 1.." + juce::String (kMaxSendBuses));
    if (amount < 0 || amount > 127)
        return io::PortStatus::failure (juce::String ("send preview refused: amount ") + juce::String (amount)
                                            + " is outside the persisted 0..127 range");
    EngineCommand command;
    command.kind = CommandKind::mixerSendPreviewSet;
    command.trackId = trackId;
    command.group = bus;
    command.value = amount;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::clearSendPreview (std::int64_t trackId)
{
    EngineCommand command;
    command.kind = CommandKind::mixerSendPreviewClear;
    command.trackId = trackId;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setPadMute (int padId, bool enable)
{
    // The same constant the loader and the UI read (AD-8): a pad outside the
    // 128-pad id space is refused visibly, nothing changes.
    if (padId < 0 || padId >= kPadCount)
        return io::PortStatus::failure (juce::String ("pad mute refused: pad id ")
                                            + juce::String (padId) + " is outside 0.."
                                            + juce::String (kPadCount - 1));
    EngineCommand command;
    command.kind = CommandKind::padMuteSet;
    command.padId = padId;
    command.enable = enable;   // explicit target end-state, never a toggle (AD-22)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setMuteGroup (int group, bool enable)
{
    // The same constant the loader and the editor read (AD-8): group ids are
    // 1..kMuteGroups — 0 is "no group" and is never a command target.
    if (group < 1 || group > kMuteGroups)
        return io::PortStatus::failure (juce::String ("mute group refused: group ")
                                            + juce::String (group) + " is outside 1.."
                                            + juce::String (kMuteGroups));
    EngineCommand command;
    command.kind = CommandKind::setMuteGroup;
    command.group = group;
    command.enable = enable;   // explicit target end-state, never a toggle (AD-22)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setRecordArm (bool armed)
{
    EngineCommand command;
    command.kind = CommandKind::recordArmSet;
    command.enable = armed;   // explicit target end-state, never a toggle (AD-22)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setNoteRepeat (bool enabled)
{
    EngineCommand command;
    command.kind = CommandKind::noteRepeatSet;
    command.enable = enabled;   // explicit target end-state, never a toggle (AD-22)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setPadHeld (int padId, bool held, int velocity, int note)
{
    // The same constants the loader and the UI read (AD-8): the pad id in the
    // 128-pad space, the velocity inside the 1..127 convention, the note the
    // drum sentinel or a key inside 0..127.
    if (padId < 0 || padId >= kPadCount)
        return io::PortStatus::failure (juce::String ("pad held refused: pad id ")
                                            + juce::String (padId) + " is outside 0.."
                                            + juce::String (kPadCount - 1));
    if (held && (velocity < 1 || velocity > kMaxVelocity))
        return io::PortStatus::failure (juce::String ("pad held refused: velocity ")
                                            + juce::String (velocity)
                                            + " is outside the 1.." + juce::String (kMaxVelocity) + " convention");
    if (held && note != kNoteUnset && (note < kMinNote || note > kMaxNote))
        return io::PortStatus::failure (juce::String ("pad held refused: note ")
                                            + juce::String (note) + " is outside " + juce::String (kMinNote)
                                            + ".." + juce::String (kMaxNote));
    EngineCommand command;
    command.kind = CommandKind::padHeldSet;
    command.padId = padId;
    command.enable = held;
    command.velocity = velocity;
    command.note = note;   // story 12: the held note (the repeat's pitch identity)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setMicCaptureAllowed (bool allowed)
{
    EngineCommand command;
    command.kind = CommandKind::micCaptureGateSet;
    command.enable = allowed;   // explicit target end-state, never a toggle (AD-22)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setPlaybackOnly (bool enabled)
{
    // Story 18 (AD-12/AD-21/AD-22): the playback-only output mode — explicit
    // target end-state (the padMuteSet pattern), engine-owned; the shells
    // report the route but never enforce the gate.
    EngineCommand command;
    command.kind = CommandKind::playbackOnlySet;
    command.enable = enabled;
    return pushCommand (std::move (command));
}

void Engine::refreshMicGate()
{
    // Story 18 (AD-21): the ONE composition point. The published gate is the
    // story-11 command target ANDed with the playback-only mode; the
    // generation counts changes of the PUBLISHED value only, so a Bluetooth
    // disconnect never re-opens a gate the story-11 command closed (and the
    // story-11 generation contract survives unchanged).
    const bool published = desired_.micCaptureRequested && ! desired_.playbackOnly;
    if (published == desired_.micCaptureAllowed)
        return;
    desired_.micCaptureAllowed = published;
    ++desired_.micCaptureGateGeneration;
    services_.log (io::LogSeverity::info,
                   juce::String ("mic capture gate ")
                       + (published ? "opened (capture allowed)" : "closed (capture disabled)")
                       + " (engine state, explicit target end-state, generation "
                       + juce::String (desired_.micCaptureGateGeneration)
                       + (desired_.playbackOnly ? "; playback-only output mode is active)" : ")"));
}

io::PortStatus Engine::setClipState (std::int64_t trackId, std::int64_t clipId)
{
    // Story 14 (AD-22/AD-24): the target-state command — the engine validates
    // the track/clip ids against the doc (an unknown clip id refuses naming
    // it) and queues the change for the next bar boundary.
    if (trackId <= 0)
        return io::PortStatus::failure (juce::String ("clip state refused: track id ")
                                            + juce::String ((juce::int64) trackId) + " is not a doc track id");
    if (clipId < 0)
        return io::PortStatus::failure (juce::String ("clip state refused: clip id ")
                                            + juce::String ((juce::int64) clipId) + " is not a doc clip id");
    EngineCommand command;
    command.kind = CommandKind::clipStateSet;
    command.trackId = trackId;
    command.clipId = clipId;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setCaptureArm (bool armed)
{
    EngineCommand command;
    command.kind = CommandKind::captureArmSet;
    command.enable = armed;   // explicit target end-state, never a toggle (AD-22)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setArrangementPlay (bool enabled)
{
    EngineCommand command;
    command.kind = CommandKind::arrangementPlaySet;
    command.enable = enabled;   // explicit target end-state, never a toggle (AD-22)
    return pushCommand (std::move (command));
}

io::PortStatus Engine::stopHashVoices (const juce::String& hashHex)
{
    // The same validation the ingress port runs (the hash is the identity;
    // canonicalised lowercase — AD-9).
    const juce::String canonical = hashHex.toLowerCase();
    if (canonical.length() != 64)
        return io::PortStatus::failure ("stop-voices refused: '" + canonical
                                            + "' is not a 64-digit hex content hash (AD-9)");
    for (const auto character : canonical)
        if (! ((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            return io::PortStatus::failure ("stop-voices refused: '" + canonical + "' is not lowercase hex");

    EngineCommand command;
    command.kind = CommandKind::stopHashVoices;
    copyHashHex (command.hashHex, canonical.toRawUTF8());
    return pushCommand (std::move (command));
}

io::PortStatus Engine::undoLastDocCommand()
{
    EngineCommand command;
    command.kind = CommandKind::undoDoc;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::redoLastDocCommand()
{
    EngineCommand command;
    command.kind = CommandKind::redoDoc;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setPadProgramPreview (int padId, int layerIndex, int paramId, int value)
{
    // The doc's persisted ranges through the ONE per-field rule (AD-8/AD-10):
    // a value outside the field's range refuses visibly. The band pair's
    // low<=high invariant is deliberately NOT checked here — it is enforced at
    // the COMMIT (isValidPadProgram); an inverted intermediate previews
    // nothing (the editor skips it), so nothing here can flow unchecked into
    // the derivation.
    if (padId < 0 || padId >= kPadCount)
        return io::PortStatus::failure (juce::String ("program preview refused: pad id ")
                                            + juce::String (padId) + " is outside 0.."
                                            + juce::String (kPadCount - 1));
    // Story 12: the melodic card's row slots — the zone fields (21..27) carry
    // a zone index inside kMaxInstrumentZones; the SHARED card's ids (14..20)
    // carry layerIndex -1 (the program level owns them — no zone row); the
    // drum ids (0..13) a layer index inside kMaxLayersPerPad.
    if (layerIndex < 0)
    {
        if (paramId < 14 || paramId > 20)
            return io::PortStatus::failure (juce::String ("program preview refused: layer index ")
                                                + juce::String (layerIndex) + " carries no row for parameter "
                                                + juce::String (paramId));
    }
    else if (paramId >= 21 && paramId <= 27)
    {
        if (layerIndex >= kMaxInstrumentZones)
            return io::PortStatus::failure (juce::String ("program preview refused: zone index ")
                                                + juce::String (layerIndex) + " is outside 0.."
                                                + juce::String (kMaxInstrumentZones - 1));
    }
    else if (layerIndex >= kMaxLayersPerPad)
        return io::PortStatus::failure (juce::String ("program preview refused: layer index ")
                                            + juce::String (layerIndex) + " is outside 0.."
                                            + juce::String (kMaxLayersPerPad - 1));
    if (! project::isLayerFieldInRange (paramId, value))
        return io::PortStatus::failure (juce::String ("program preview refused: parameter ")
                                            + juce::String (paramId) + " value " + juce::String (value)
                                            + " is outside its persisted range");

    EngineCommand command;
    command.kind = CommandKind::padProgramPreviewSet;
    command.padId = padId;
    command.layerIndex = layerIndex;
    command.paramId = paramId;
    command.value = value;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::clearPadProgramPreview (int padId)
{
    if (padId < 0 || padId >= kPadCount)
        return io::PortStatus::failure (juce::String ("program preview clear refused: pad id ")
                                            + juce::String (padId) + " is outside 0.."
                                            + juce::String (kPadCount - 1));
    EngineCommand command;
    command.kind = CommandKind::padProgramPreviewClear;
    command.padId = padId;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::setInsertPreview (std::int64_t target, int slot, int paramId, int value)
{
    // Story 13 (AD-10): the insert editor's non-undoable preview — the target
    // is a doc track id or kNoTrackId (master, D6); the slot is inside the
    // target's budget; paramId -1 = the type switch (value = the built-in type
    // 0..6), 0..3 the parameter index (the ONE validator's row range).
    const bool masterTarget = target == gc::core::kNoTrackId;
    if (! masterTarget)
    {
        bool known = false;
        for (const auto& track : controller_.doc().tracks)
            if (track.id == target)
            {
                known = true;
                break;
            }
        if (! known)
            return io::PortStatus::failure (juce::String ("insert preview refused: no track with id ")
                                                + juce::String ((juce::int64) target));
    }
    const int slotBudget = masterTarget ? kMaxMasterInserts : kMaxInsertsPerTrack;
    if (slot < 0 || slot >= slotBudget)
        return io::PortStatus::failure (juce::String ("insert preview refused: slot ") + juce::String (slot)
                                            + " is outside 0.." + juce::String (slotBudget - 1));
    if (paramId == -1)
    {
        if (value < gc::core::kEffectNone
            || (value != gc::core::kEffectNone
                && (value < 1 || value > gc::core::kEffectTypeCount)))
            return io::PortStatus::failure (juce::String ("insert preview refused: type ") + juce::String (value)
                                                + " is outside the built-in set {0 none, 1..6}");
    }
    else
    {
        if (paramId < 0 || paramId >= gc::core::kInsertParamCount)
            return io::PortStatus::failure (juce::String ("insert preview refused: parameter id ")
                                                + juce::String (paramId) + " is outside 0.."
                                                + juce::String (gc::core::kInsertParamCount - 1));
    }
    EngineCommand command;
    command.kind = CommandKind::insertPreviewSet;
    command.trackId = target;
    command.layerIndex = slot;
    command.paramId = paramId;
    command.value = value;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::clearInsertPreview (std::int64_t target)
{
    EngineCommand command;
    command.kind = CommandKind::insertPreviewClear;
    command.trackId = target;
    return pushCommand (std::move (command));
}

io::PortStatus Engine::executeDocCommand (std::unique_ptr<undo::UndoCommand> command)
{
    if (command == nullptr)
        return io::PortStatus::failure ("engine: refused a null doc command");
    EngineCommand engineCommand;
    engineCommand.kind = CommandKind::docCommand;
    engineCommand.doc = std::move (command);
    return pushCommand (std::move (engineCommand));
}

io::PortStatus Engine::triggerSample (const juce::String& hashHex, std::int64_t trackId, int velocity,
                                      int padId, std::int64_t captureStreamPosition, IngressSource source)
{
    const juce::String canonical = hashHex.toLowerCase();
    if (canonical.length() != 64)
        return io::PortStatus::failure ("note ingress refused: '" + canonical
                                            + "' is not a 64-digit hex content hash (AD-9: assets are hashes, never paths)");
    for (const auto character : canonical)
        if (! ((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            return io::PortStatus::failure ("note ingress refused: '" + canonical + "' is not lowercase hex");
    if (velocity < 1 || velocity > kMaxVelocity)
        return io::PortStatus::failure ("note ingress refused: velocity " + juce::String (velocity)
                                            + " is outside the 1.." + juce::String (kMaxVelocity) + " convention");
    // Story 6: the pad identity is -1 (a hash-level hit, e.g. the smoke legs) or
    // a pad id in the 0..kPadCount-1 space — the same constants the loader and
    // the UI read (AD-8). Anything else is refused visibly, on both bounds.
    if (padId < -1 || padId >= kPadCount)
        return io::PortStatus::failure (juce::String ("note ingress refused: pad id ")
                                            + juce::String (padId) + " is outside -1.."
                                            + juce::String (kPadCount - 1));

    NoteEvent event;
    copyHashHex (event.hashHex, canonical.toRawUTF8());
    event.trackId = trackId;
    event.velocity = velocity;
    event.padId = padId;
    event.captureStreamPosition = captureStreamPosition;
    event.audition = source == IngressSource::audition;   // story 18: playback preview, never refused

    if (! ingress_.push (event))
        return io::PortStatus::failure (juce::String ("note ingress ring full (")
                                            + juce::String ((int) kNoteIngressCapacity)
                                            + " hits) - back off and retry (AD-23)");
    return io::PortStatus::success();
}

io::PortStatus Engine::triggerPadNote (int padId, int note, int velocity,
                                       std::int64_t captureStreamPosition, IngressSource source)
{
    // Story 12 (AD-23): the note-qualified ingress — the same SPSC channel.
    // The pad id is the INSTRUMENT pad (0..kPadCount-1; a hash-level hit has
    // no note, so -1 is refused here), the note a key inside 0..127, the
    // velocity the capture tier's 1..127.
    if (padId < 0 || padId >= kPadCount)
        return io::PortStatus::failure (juce::String ("note ingress refused: instrument pad id ")
                                            + juce::String (padId) + " is outside 0.."
                                            + juce::String (kPadCount - 1));
    if (note < kMinNote || note > kMaxNote)
        return io::PortStatus::failure (juce::String ("note ingress refused: note ")
                                            + juce::String (note) + " is outside " + juce::String (kMinNote)
                                            + ".." + juce::String (kMaxNote));
    if (velocity < 1 || velocity > kMaxVelocity)
        return io::PortStatus::failure ("note ingress refused: velocity " + juce::String (velocity)
                                            + " is outside the 1.." + juce::String (kMaxVelocity) + " convention");

    NoteEvent event;
    event.trackId = kNoTrackId;   // story 13: a NOTE-qualified hit routes through the PROGRAM's strip (the program's output field is the route's one home)
    event.velocity = velocity;
    event.padId = padId;
    event.captureStreamPosition = captureStreamPosition;
    event.note = (std::int16_t) note;
    event.release = false;
    event.audition = source == IngressSource::audition;   // story 18: playback preview, never refused

    if (! ingress_.push (event))
        return io::PortStatus::failure (juce::String ("note ingress ring full (")
                                            + juce::String ((int) kNoteIngressCapacity)
                                            + " hits) - back off and retry (AD-23)");
    return io::PortStatus::success();
}

io::PortStatus Engine::releasePadNote (int padId, int note, std::int64_t captureStreamPosition)
{
    // Story 12: the note-off — the release half of a NOTE-mode hold through
    // the same ingress channel (one performance-input port, AD-23). Story 21:
    // the drum sentinel is legal here (a record-only release that cuts no
    // voice) and the touch-up's stamp rides the event so the take can measure
    // the hold.
    if (padId < 0 || padId >= kPadCount)
        return io::PortStatus::failure (juce::String ("note release refused: instrument pad id ")
                                            + juce::String (padId) + " is outside 0.."
                                            + juce::String (kPadCount - 1));
    if (note != kNoteUnset && (note < kMinNote || note > kMaxNote))
        return io::PortStatus::failure (juce::String ("note release refused: note ")
                                            + juce::String (note) + " is outside " + juce::String (kMinNote)
                                            + ".." + juce::String (kMaxNote));
    if (captureStreamPosition < -1)
        return io::PortStatus::failure (juce::String ("note release refused: capture position ")
                                            + juce::String ((juce::int64) captureStreamPosition)
                                            + " is below -1 (unstamped)");
    NoteEvent event;
    event.padId = padId;
    event.note = (std::int16_t) note;
    event.release = true;
    event.captureStreamPosition = captureStreamPosition;

    if (! ingress_.push (event))
        return io::PortStatus::failure (juce::String ("note ingress ring full (")
                                            + juce::String ((int) kNoteIngressCapacity)
                                            + " events) - back off and retry (AD-23)");
    return io::PortStatus::success();
}

bool Engine::readEngineTelemetry (EngineTelemetryFrame& out) const
{
    return engineTelemetry_.read (out);
}

bool Engine::readRtTelemetry (RtTelemetryFrame& out) const
{
    return rtTelemetry_.read (out);
}

//==============================================================================
// Engine thread.
//==============================================================================

void Engine::engineLoop()
{
    while (running_.load (std::memory_order_acquire))
    {
        runEngineLoopOnce();
        // The engine thread is non-RT; a 1 ms poll keeps command latency bounded
        // without burning a core (a wait/notify refinement is a later story's).
        std::this_thread::sleep_for (std::chrono::milliseconds { 1 });
    }
}

bool Engine::runEngineLoopOnce()
{
    bool acted = false;

    drainCommands();                                   // AD-22: at most once, by sequence
    if (noticeDocRevision())                           // revision-based change detection
        acted = true;
    if (drainHydrateRequests())                        // RT-asked hydration
        acted = true;
    // Story 10: the capture machinery — the phase readout follows the RT's
    // stream clock (the schedule's boundary crossing is the RT's execution);
    // the recorded-hit ring drains into the take table.
    updateCapturePhase();
    drainRecordedHits();
    // Story 14: the clip layer's boundary scheduler — pendings, follows and
    // the arrangement walk apply at their bar boundaries from sample position
    // (each switch re-scopes the composite from the boundary on).
    updateClipBoundaries();
    // Story 15 (AD-6/AD-20): the streamers' service walk — the engine thread
    // fills the preallocated rings from the canonical caches through the file
    // port (the 1 ms cadence; the RT only copies, D4).
    serviceStreamers();
    // Story 9 (AD-15): the sequencer feed re-scopes from the pass start on
    // every doc/transport revision and whenever the playhead enters the
    // window's second pass — a pure function, so the re-scope is deterministic
    // and already-delivered history is never re-delivered. Story 10: the
    // note-repeat window shares the coverage and the same triggers (plus the
    // held-mask / note-repeat commands' repeatDirty_).
    if (seqDirty_ || repeatDirty_ || sequencerWindowStale())
        rebuildSequencerWindow();
    if (dirty_)
    {
        publishSnapshot();                             // immutable snapshot swap at a boundary
        acted = true;
    }
    publishEngineTelemetry();                          // watermark/generation/pool bytes

    RtTelemetryFrame rt;
    if (rtTelemetry_.read (rt))                        // best-effort RT generation
        pool_.reclaimEligible (rt.snapshotGeneration); // AD-19: reclaim at refcount zero, RT past removal

    return acted;
}

void Engine::drainCommands()
{
    EngineCommand command;
    while (commands_.pop (command))
    {
        if (command.sequence <= appliedSequence_)
            continue;   // stale duplicate: every command applies at most once (AD-22)
        applyCommand (command);
        appliedSequence_ = command.sequence;
        dirty_ = true;
    }
}

namespace
{
// The pending change's source codes: a live command, an engine-internal
// follow fire, or the arrangement walk (playback-sourced events are never
// re-captured, D3).
constexpr int kClipSourceArrangement = 0;
constexpr int kClipSourceFollow      = 1;
constexpr int kClipSourceLive        = 2;

// The doc's clip by id (nullptr = none).
[[nodiscard]] const gc::core::project::Clip* findClipById (const gc::core::project::ProjectDoc& doc,
                                                           std::int64_t clipId)
{
    for (const auto& clip : doc.clips)
        if (clip.id == clipId)
            return &clip;
    return nullptr;
}

// A fixed-slot name copy (the MixerFeed row's pattern; ASCII-safe UTF-8 bytes,
// never a heap string on the feed side).
void copyFixedName (char* out, std::size_t capacity, const juce::String& name)
{
    const char* utf8 = name.toRawUTF8();
    std::size_t length = 0;
    while (length + 1 < capacity && utf8[length] != '\0')
    {
        out[length] = utf8[length];
        ++length;
    }
    out[length] = '\0';
}
} // namespace
void Engine::applyCommand (EngineCommand& command)
{
    switch (command.kind)
    {
        case CommandKind::transportPlay:
            // Story 10 (AD-4): with record ARMED and the transport stopped, a
            // play press is the count-in's trigger — the engine consumes the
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
                // CONSUMED — never a second anchor against the live schedule.
                services_.log (io::LogSeverity::info,
                               "record: play pressed while the count-in is pending (the count's completion owns the transport start)");
                break;
            }
            if (desired_.recordArmed && ! desired_.playbackOnly && ! rtPlayingNow() && capturePending_ == false)
            {
                const auto& doc = controller_.doc();   // engine thread only (AD-3)
                if (juce::jlimit (gc::core::kMinCountInBars, gc::core::kMaxCountInBars, doc.countInBars) > 0)
                {
                    RtTelemetryFrame rt;
                    juce::ignoreUnused (rtTelemetry_.read (rt));
                    scheduleCountIn (rt);
                    break;
                }
                // 0 bars: capture opens when the transport starts — the play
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
                break;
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
            break;

        case CommandKind::transportStop:
            // Story 10: stop ends the capture session — while capturing the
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
            // too — the open launches close at the current bar; an empty take
            // commits nothing.
            if (sessionCaptureArmed_)
                commitArrangementTake();
            locateAnchorPending_ = false;   // the stop re-freezes at the CURRENT position
            desired_.opStopSeq = command.sequence;
            reanchorStreamers();   // story 15: the stream reads re-anchor (D5)
            seqDirty_ = true;   // story 9: the feed re-scopes (the playhead froze; the RT consumes nothing)
            break;

        case CommandKind::transportLocate:
            if (command.positionSamples < 0 || command.positionSamples > kMaxLocateSamples)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   "engine: refused locate to " + juce::String ((juce::int64) command.positionSamples)
                                       + " samples: the target is outside 0.." + juce::String ((juce::int64) kMaxLocateSamples));
                break;
            }
            // Story 10: a locate during the count-in invalidates the pre-roll
            // anchor — the count cancels (nothing accumulates). An open take
            // (capturing) survives a locate: the recorded hits keep their
            // capture times.
            if (capturePending_ && ! captureWithPlay_ && lastStreamPosition_ < captureStartStream_)
                cancelCaptureSchedule();
            locateAnchorPending_ = true;   // the schedule anchors use the target until the telemetry confirms
            locateEdgeArmed_ = true;   // story 14: the clip layer's locate edge (the pendings/walk re-anchor)
            desired_.opLocateSeq = command.sequence;
            desired_.locateTargetSamples = command.positionSamples;
            reanchorStreamers();   // story 15: the reads re-anchor at the located position (D5, sample-exact)
            // Story 19: synchronous prefill at the locate target (see play).
            refreshRegionRows();
            serviceStreamers();
            seqDirty_ = true;   // story 9: the feed re-scopes from the locate TARGET
            break;

        case CommandKind::metronomeSet:
            desired_.metronomeEnabled = command.enable;   // explicit target state, never a toggle
            break;

        case CommandKind::padMuteSet:
            // Story 6 (AD-22/AD-24): the explicit target end-state. Out-of-range
            // pad ids are refused visibly at the port too, but the engine side
            // re-checks against the same constants (defence in depth, AD-5).
            if (command.padId < 0 || command.padId >= kPadCount)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: refused pad mute for pad id ")
                                       + juce::String (command.padId) + ": outside 0.."
                                       + juce::String (kPadCount - 1));
                break;
            }
            if (command.enable)
                desired_.padMuteMask.set (command.padId);
            else
                desired_.padMuteMask.clear (command.padId);
            break;

        case CommandKind::setMuteGroup:
            // Story 7 (AD-22/AD-24): mute-group ACTIVITY is ENGINE state — an
            // explicit target end-state, never persisted, never undoable. The
            // RT drops member-layer hits and cuts their active voices against
            // the published mask; disabling never resurrects a cut voice.
            if (command.group < 1 || command.group > kMuteGroups)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: refused mute group ")
                                       + juce::String (command.group) + ": outside 1.."
                                       + juce::String (kMuteGroups));
                break;
            }
            if (command.enable)
                desired_.muteGroupMask.set (command.group);
            else
                desired_.muteGroupMask.clear (command.group);
            break;

        case CommandKind::recordArmSet:
            // Story 10 (AD-22/AD-24): record arm is ENGINE state, the
            // padMuteSet pattern. Disarming while a capture session is
            // pending commits or cancels it exactly like a stop; arming while
            // the transport plays schedules the mid-play next-bar launch.
            // Story 18 (AD-21): arming is refused while the output is
            // playback-only — the reason is visible; the disarm always works.
            if (command.enable && desired_.playbackOnly)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   "engine: record arm refused: the output is playback-only (Bluetooth) - "
                                   "recording is disabled while that route is active");
                break;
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
            break;

        case CommandKind::noteRepeatSet:
            // Story 10 (AD-22/AD-24): note repeat is ENGINE state with an
            // explicit target end-state; the repeat window re-resolves.
            desired_.noteRepeatEnabled = command.enable;
            repeatDirty_ = true;
            dirty_ = true;
            break;

        case CommandKind::padHeldSet:
            // Story 10 (AD-22/AD-24): the held-pad mask is ENGINE state (the
            // padMuteSet pattern) — the ports validated the pad id and the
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
                break;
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
            break;

        case CommandKind::micCaptureGateSet:
            // Story 11 (AD-21/AD-22/AD-24): the mic-capture gate — commanded
            // ENGINE state, the padMuteSet pattern. Idempotent: a re-apply of
            // the current target bumps no generation (the gate generation
            // counts CHANGES, so a shell never re-finalises on a stale frame).
            // NOT a seqDirty_ op: the gate touches no musical time — the
            // sequencer's grid never re-scopes for it.
            // Story 18: the command writes the REQUESTED target; the
            // published value (and the generation) is composed in
            // refreshMicGate with the playback-only mode.
            desired_.micCaptureRequested = command.enable;
            refreshMicGate();
            dirty_ = true;
            break;

        case CommandKind::playbackOnlySet:
        {
            // Story 18 (AD-12/AD-21/AD-22/AD-24): the playback-only output
            // mode (Bluetooth) — commanded ENGINE state, the padMuteSet
            // pattern; idempotent, generation on CHANGE only. Activation
            // finalises an open capture (committed truncated; a count-in is
            // rolled back — nothing accumulated) and disarms the record and
            // arrangement captures, so no half-open session survives the
            // mode. Restore changes nothing but the flags: the transport is
            // untouched and playback continues.
            if (desired_.playbackOnly == command.enable)
            {
                dirty_ = true;
                break;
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
            break;
        }

        case CommandKind::stopHashVoices:
            // Story 11 (AD-18/AD-22): the audition-stop request lands in the
            // desired state; the RT applies the cut at its next buffer by its
            // own sequence watermark (applied at most once). Only the LATEST
            // request is carried — an earlier in-flight stop collapses into
            // it (each request's cut is idempotent against an already-cut
            // voice, and the one-shots end by themselves).
            copyHashHex (desired_.stopHashHex, command.hashHex);
            desired_.stopHashSeq = command.sequence;
            dirty_ = true;
            break;

        case CommandKind::clipStateSet:
        {
            // Story 14 (AD-22/AD-24): the track's target active clip — the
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
                                           + juce::String ((juce::int64) command.trackId)
                                           + ": it is not a doc track");
                    break;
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
                                           + juce::String ((juce::int64) command.clipId) + " is not a doc clip");
                    break;
                }
                // The ownership: a clip plays on its OWN track — launching it
                // from another track's row refuses naming both ids.
                if (targetClip->trackId != command.trackId)
                {
                    noteEngineRefusal (RefusalCode::commandRefused,
                                       juce::String ("engine: refused clip launch: clip id ")
                                           + juce::String ((juce::int64) command.clipId) + " belongs to track "
                                           + juce::String ((juce::int64) targetClip->trackId) + ", not track "
                                           + juce::String ((juce::int64) command.trackId));
                    break;
                }
            }
            const int slot = findOrAddClipState (command.trackId);
            if (slot < 0)
                break;
            auto& state = clipStates_[slot];
            if (command.clipId == state.activeClipId)
            {
                // The identity: the target already plays — a queued change
                // (if any) cancels; nothing to schedule.
                state.pending = false;
                dirty_ = true;
                break;
            }
            // The boundary: the next bar after the effective playhead (the
            // capture schedule's locate-anchor rule) — the NEXT BAR boundary,
            // never mid-bar (D11). While the transport is stopped the change
            // stays queued and applies at the first bar boundary after play
            // starts (D2; the locate's re-anchor recomputes it then). A
            // failed telemetry read skips queuing this pass — a bar-1 anchor
            // under a playing engine would apply mid-bar; the next tap
            // retries.
            RtTelemetryFrame rt;
            if (! rtTelemetry_.read (rt))
            {
                services_.log (io::LogSeverity::info,
                               juce::String ("session: the clip change for track ")
                                   + juce::String ((juce::int64) command.trackId)
                                   + " waits: the RT telemetry read was unstable this pass (the next tap retries)");
                break;
            }
            const std::int64_t bar = currentBarIndex (rt) + 1;
            queueClipPending (slot, command.clipId, bar, kClipSourceLive);
            break;
        }

        case CommandKind::captureArmSet:
        {
            // Story 14 (D4/AD-22/AD-24): the armed capture is ENGINE state —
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
                break;
            }
            sessionCaptureArmed_ = command.enable;
            if (! command.enable)
                commitArrangementTake();
            dirty_ = true;
            break;
        }

        case CommandKind::arrangementPlaySet:
            // Story 14 (D5/AD-22/AD-24): the arrangement playback is ENGINE
            // state. The walk's bookmark invalidates so the next play pass
            // re-applies the span set at the current bar first; turning it
            // OFF leaves the playing clips as they are (the user stops them).
            arrangementPlay_ = command.enable;
            arrWalkValid_ = false;
            dirty_ = true;
            break;

        case CommandKind::undoDoc:
            // Story 10 (AD-10): the undo op applies ON the engine thread (the
            // single doc mutator while running); an empty side refuses
            // visibly (the reason rides the telemetry's detail slot — the
            // shells materialise it). The revision notice rebuilds everything
            // and re-syncs the shells' mirror feed.
            if (auto result = controller_.undo().undo(); ! result.ok)
                noteEngineRefusal (RefusalCode::commandRefused,
                                   "engine: undo refused: " + result.reason,
                                   ("engine: undo refused: " + result.reason).toRawUTF8());
            break;   // the revision notice does the rest

        case CommandKind::redoDoc:
            if (auto result = controller_.undo().redo(); ! result.ok)
                noteEngineRefusal (RefusalCode::commandRefused,
                                   "engine: redo refused: " + result.reason,
                                   ("engine: redo refused: " + result.reason).toRawUTF8());
            break;   // the revision notice does the rest

        case CommandKind::padProgramPreviewSet:
        {
            // Story 7 (AD-10): ONE live drag per pad, in the bounded slot
            // table. The port validated the field's range already; the engine
            // side re-checks through the same shared rule (defence in depth,
            // AD-5) and refuses the 9th concurrent drag visibly — never a
            // silent drop.
            // Story 12: the melodic card's row slots — the shared ids (14..20)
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
                break;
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
                break;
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
                // AD-5: a full table refuses visibly — never a silent drop.
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: program preview refused for pad ")
                                       + juce::String (command.padId) + ": all "
                                       + juce::String (kMaxLayerPreviews) + " preview slots are in use");
            }
            dirty_ = true;
            break;
        }

        case CommandKind::padProgramPreviewClear:
            for (auto& preview : layerPreviews_)
                if (preview.active && preview.padId == command.padId)
                    preview.active = false;
            // The clear must mark the publish dirty: a no-commit restore
            // otherwise leaves the last preview live in the snapshot until an
            // unrelated publish (review loop 1, finding 15).
            dirty_ = true;
            break;

        case CommandKind::mixerPreviewSet:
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
                // AD-5: a full table refuses visibly — never a silent drop.
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: mixer preview refused for track ")
                                       + juce::String ((juce::int64) command.trackId) + ": all "
                                       + juce::String (kMaxPreviews) + " preview slots are in use");
            }
            dirty_ = true;
            break;
        }

        case CommandKind::mixerPreviewClear:
            for (auto& preview : previews_)
                if (preview.active && preview.trackId == command.trackId)
                    preview.active = false;
            break;

        case CommandKind::trackMuteSet:
        {
            // Story 13 (D4/AD-22/AD-24): track mute is ENGINE state — the
            // padMuteSet pattern with an explicit target end-state, keyed by
            // the track id (the doc's once-only allocator never recycles ids).
            if (command.trackId <= 0)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: refused track mute for id ")
                                       + juce::String ((juce::int64) command.trackId));
                break;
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
            break;
        }

        case CommandKind::trackSoloSet:
        {
            // Story 13 (D4): track solo is ENGINE state — the mute pattern.
            // The mask itself derives on the RT side from the snapshot's
            // per-strip soloed flags.
            if (command.trackId <= 0)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("engine: refused track solo for id ")
                                       + juce::String ((juce::int64) command.trackId));
                break;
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
            break;
        }

        case CommandKind::mixerSendPreviewSet:
        {
            // Story 13 (AD-10): the send drag's non-undoable preview — ONE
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
                                       + juce::String ((juce::int64) command.trackId) + ": all "
                                       + juce::String (kMaxPreviews) + " preview slots are in use");
            dirty_ = true;
            break;
        }

        case CommandKind::mixerSendPreviewClear:
            for (auto& preview : sendPreviews_)
                if (preview.active && preview.trackId == command.trackId)
                    preview.active = false;
            dirty_ = true;
            break;

        case CommandKind::insertPreviewSet:
        {
            // Story 13 (AD-10): the insert editor's non-undoable preview — ONE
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
                                       + juce::String ((juce::int64) command.trackId) + " slot "
                                       + juce::String (command.layerIndex) + " parameter "
                                       + juce::String (command.paramId) + " value "
                                       + juce::String (command.value));
                break;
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
                                       + juce::String ((juce::int64) command.trackId) + ": all "
                                       + juce::String (kMaxPreviews) + " preview slots are in use");
            dirty_ = true;
            break;
        }

        case CommandKind::insertPreviewClear:
            for (auto& preview : insertPreviews_)
                if (preview.active && preview.target == command.trackId)
                    preview.active = false;
            dirty_ = true;
            break;

        case CommandKind::projectReset:
            applyProjectReset (command.sequence);
            break;

        case CommandKind::docCommand:
            if (command.doc == nullptr)
            {
                noteEngineRefusal (RefusalCode::commandRefused, "engine: a doc command arrived carrying no command object");
                break;
            }
            // The QuiescenceGate discipline inside push is unchanged; the engine
            // thread is the single doc mutator while it runs.
            if (auto result = controller_.undo().push (std::move (command.doc)); ! result.ok)
                noteEngineRefusal (RefusalCode::commandRefused, "engine: doc command refused: " + result.reason);
            break;   // the revision notice rebuilds the strips and the tempo
    }
}

void Engine::applyProjectReset (std::uint64_t sequence)
{
    // Story 22 (owner request 2026-12-15): start from scratch. Epic-1 retro
    // A2 (F1): the fallible controller reset runs FIRST; every engine-state
    // clear below happens only after it has succeeded, so a refusal (not open /
    // read-only / stage or autosave failure) leaves everything untouched.
    //
    // 1. The controller replaces the doc, clears the undo history, removes the
    //    superseded autosave and saves the fresh project immediately (two-phase
    //    on disk, epic-1 retro A5). A refusal leaves the doc and all engine
    //    state untouched.
    if (auto result = controller_.resetToNewProject(); ! result.ok)
    {
        // Epic-1 retro A3 (F2): the reason travels in the refusal DETAIL too,
        // so the shells' verdict watcher can put it on the result card.
        noteEngineRefusal (RefusalCode::commandRefused,
                           "engine: project reset refused: " + result.reason, result.reason.toRawUTF8());
        return;
    }

    // 2. Release the AD-17 holds and discard any in-flight takes (a captured
    //    take is NOT committed into the project being replaced; a mic capture
    //    on the shell side is the shell's to finalise into the kept library).
    //    Only after the controller has replaced the doc: the holds release
    //    against the fresh history.
    if (capturePending_)
        cancelCaptureSchedule();
    clearTake();
    openSpanLaunchCount_ = 0;
    takenSpanCount_ = 0;
    droppedSpanEvents_ = 0;
    sessionCaptureArmed_ = false;
    syncSessionTakeHold();

    // 3. Engine-only performance state (never persisted, AD-24).
    desired_.padMuteMask.clearAll();
    desired_.muteGroupMask.clearAll();
    desired_.padHeldMask.clearAll();
    for (int padId = 0; padId < kPadCount; ++padId)
    {
        desired_.padHeldVelocity[padId] = 0;
        desired_.padHeldNote[padId] = kNoteUnset;
    }
    desired_.recordArmed = false;
    desired_.noteRepeatEnabled = false;
    desired_.trackFlags = TrackEngineFlags {};

    // 4. The clip layer (engine state): no active/pending clips, no
    //    arrangement playback, no walker bookmark.
    for (int i = 0; i < clipStateCount_; ++i)
        clipStates_[i] = ClipTrackState {};
    clipStateCount_ = 0;
    arrangementPlay_ = false;
    arrWalkValid_ = false;
    arrAppliedBar_ = -1;
    locateEdgeArmed_ = false;
    locateAnchorPending_ = false;

    // 5. Live previews (non-undoable gesture overlays) clear with the doc.
    for (auto& preview : previews_)
        preview.active = false;
    for (auto& preview : layerPreviews_)
        preview.active = false;
    for (auto& preview : sendPreviews_)
        preview.active = false;
    for (auto& preview : insertPreviews_)
        preview.active = false;

    // 6. The transport stops and returns to bar 0 (the RT applies stop then
    //    locate in sequence order at its next buffer; stopped-locate is exact).
    desired_.opStopSeq = sequence;
    desired_.opLocateSeq = sequence;
    desired_.locateTargetSamples = 0;

    // 7. Sequencer re-scope, the RT voice cut, the generation the shells re-seed
    //    from, and the revision-notice invalidation: the reset lands the undo
    //    revision at 0, which may equal lastRevision_ (a fresh project) — the
    //    notice must still run to rebuild every doc-derived structure.
    seqDirty_ = true;
    repeatDirty_ = true;
    desired_.voiceCutSeq = sequence;
    ++desired_.resetGeneration;
    lastRevision_ = controller_.undo().revision() - 1;

    services_.log (io::LogSeverity::info,
                   juce::String ("project reset: a fresh empty project is open (engine state cleared, generation ")
                       + juce::String (desired_.resetGeneration) + ")");
    dirty_ = true;
}

float Engine::panGainL (int pan) noexcept
{
    // Constant-power pan, linear-power taper: IEEE sqrt is exactly rounded, so
    // the gains are bit-identical on every target (AD-7). pan -100..100.
    return std::sqrt ((100.0f - (float) pan) / 200.0f);
}

float Engine::panGainR (int pan) noexcept
{
    return std::sqrt ((100.0f + (float) pan) / 200.0f);
}

void Engine::rebuildStripsFromDoc()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    desired_.tempoMilliBpm = doc.tempoMilliBpm;
    desired_.streamRateHz = doc.sampleRate;
    desired_.stripCount = 0;

    // D4: the mute/solo ENGINE flags are keyed by the doc's once-only track
    // ids — a REMOVED track's entry prunes here (the doc rebuild is the one
    // sweep that knows the live id set), so the bounded kMaxTracks slots never
    // fill with dead ids and refuse every later mute/solo.
    for (int i = desired_.trackFlags.count - 1; i >= 0; --i)
    {
        bool known = false;
        for (const auto& track : doc.tracks)
            if (track.id == desired_.trackFlags.ids[i])
            {
                known = true;
                break;
            }
        if (! known)
        {
            const int last = --desired_.trackFlags.count;
            desired_.trackFlags.ids[i] = desired_.trackFlags.ids[last];
            desired_.trackFlags.muted[i] = desired_.trackFlags.muted[last];
            desired_.trackFlags.soloed[i] = desired_.trackFlags.soloed[last];
        }
    }

    for (const auto& track : doc.tracks)
    {
        if (desired_.stripCount >= kMaxTracks)
        {
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: track '") + track.name + "' has no strip: the doc carries "
                                   + juce::String ((int) doc.tracks.size()) + " tracks, above the "
                                   + juce::String (kMaxTracks) + "-strip budget (AD-5)");
            break;
        }

        auto& strip = desired_.strips[desired_.stripCount++];
        strip.trackId = track.id;
        const float levelGain = (float) track.level / 1000.0f;   // level 1000 = unity
        strip.gainL = levelGain * panGainL (track.pan);
        strip.gainR = levelGain * panGainR (track.pan);
        for (int b = 0; b < kMaxSendBuses; ++b)
            strip.sendGain[b] = 0.0f;
        for (const auto& send : track.sends)
            if (send.bus >= 1 && send.bus <= kMaxSendBuses)
                strip.sendGain[send.bus - 1] = (float) send.amount / 127.0f;

        static const project::InsertSlot emptySlot {};
        for (int i = 0; i < kMaxInsertsPerTrack; ++i)
        {
            const project::InsertSlot& row = (std::size_t) i < track.inserts.size()
                                                 ? track.inserts[(std::size_t) i]
                                                 : emptySlot;
            deriveInsertRow (row, desired_.streamRateHz, strip.inserts[i], strip.inserts[i]);
        }
    }

    // Story 13 (D6/AD-24): the master block — level gain + the two insert rows
    // (no master pan anywhere).
    desired_.master.gain = (float) doc.master.level / 1000.0f;
    for (int i = 0; i < kMaxMasterInserts; ++i)
        deriveInsertRow (doc.master.inserts[i], desired_.streamRateHz,
                         desired_.master.inserts[i], desired_.master.inserts[i]);

    // D4: the mute/solo ENGINE flags reflect onto the strips (the command path
    // and the doc rebuild share this one application point).
    applyTrackFlagsToDesired();
}

// The flag application point: the desired strips' muted/soloed read the
// keyed-by-id engine state (D4) — one place, shared by the command and the
// doc-rebuild paths.
void Engine::applyTrackFlagsToDesired()
{
    for (int s = 0; s < desired_.stripCount; ++s)
    {
        desired_.strips[s].muted = false;
        desired_.strips[s].soloed = false;
        for (int i = 0; i < desired_.trackFlags.count; ++i)
            if (desired_.trackFlags.ids[i] == desired_.strips[s].trackId)
            {
                desired_.strips[s].muted = desired_.trackFlags.muted[i];
                desired_.strips[s].soloed = desired_.trackFlags.soloed[i];
                break;
            }
    }
}

void Engine::deriveInsertRow (const project::InsertSlot& docInsert, int rateHz,
                              const SnapshotInsert& previous, SnapshotInsert& out)
{
    // Note: `previous` and `out` alias the same desired row by design (the
    // stamp's comparison reads the row's PRIOR type — captured before the
    // write below).
    const int previousType = previous.type;
    out.type = docInsert.type;
    for (int i = 0; i < kInsertParamCount; ++i)
        out.params[i] = docInsert.params[i];
    // The stamp: a TYPE change (against the previous desired row) bumps once —
    // the RT resets the newly-selected instance at the boundary (AD-5). A
    // parameter-only edit keeps the stamp: the coefficients re-derive, the
    // DSP tail is never reset.
    out.stateStamp = previousType != out.type ? previous.stateStamp + 1 : previous.stateStamp;
    dsp::deriveEffectParams (out.type, out.params, rateHz, out.derived);
}

//==============================================================================
// Story 7: the program snapshots (AD-3/AD-24). The doc's sparse PadProgram
// entries reduce to per-layer precomputed playback data — everything
// velocity-independent is derived ONCE here, on the engine thread, with
// deterministic core math or fixed literal tables (AD-7); the RT path performs
// only multiplies/adds. A layer whose pool entry is not yet hydrated carries
// entry == nullptr; its hash stays the hydration identity, and a hit needing
// it pends through the existing channel.
//
// Mute-group ACTIVITY is ENGINE state (AD-24) — the doc carries the layer's
// membership, never the activity, so the mask is untouched here.
//==============================================================================
void Engine::rebuildProgramsFromDoc()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)

    for (int padId = 0; padId < kPadCount; ++padId)
        desired_.programs[padId] = PadProgramSnapshot {};

    for (const auto& program : doc.pads)
    {
        if (program.bank < 0 || program.bank >= kPadBanks || program.pad < 0 || program.pad >= kPadsPerBank)
            continue;   // the loader and the commands refuse these; belt and braces
        const int padId = program.bank * kPadsPerBank + program.pad;
        auto& row = desired_.programs[padId];
        row.kind = program.kind;   // story 12: the kind discriminator rides the snapshot
        // Story 13 (D5): the routing — derived ONCE here against the desired
        // strips (an unknown/over-budget id falls back to master: index -1).
        row.outputStripIndex = -1;
        for (int s = 0; s < desired_.stripCount; ++s)
            if (desired_.strips[s].trackId == program.outputTrackId)
            {
                row.outputStripIndex = s;
                break;
            }

        // The drum path: today's layer rows, byte-identical (the golden).
        const int layerCount = (int) std::min<std::size_t> (program.layers.size(), (std::size_t) kMaxLayersPerPad);
        if (layerCount == 0 && program.zones.empty())
            continue;   // no empty program ever persists (the loader's rule)
        row.layerCount = layerCount;
        for (int i = 0; i < layerCount; ++i)
        {
            computeLayerDerived (program.layers[(std::size_t) i], desired_.streamRateHz, row.layers[i]);
            // The pool pointer: the entry the hydration walk hydrated (nullptr
            // until then — hits needing it pend through the existing channel).
            row.layers[i].entry = pool_.entryFor (row.layers[i].hashKey);
        }

        // Story 12: the melodic zone rows — the shared filter/env precomputed
        // per row, the loop points converted to project-rate frames here (the
        // ONE conversion, AD-6). A zone whose pool entry is missing pends its
        // hit through the existing channel exactly like a drum layer.
        const int zoneCount = (int) std::min<std::size_t> (program.zones.size(), (std::size_t) kMaxInstrumentZones);
        row.zoneCount = zoneCount;
        for (int i = 0; i < zoneCount; ++i)
        {
            const auto& zone = program.zones[(std::size_t) i];
            const SamplePool::Entry* entry = pool_.entryFor (fnv1a64 (zone.hashHex.toLowerCase().toRawUTF8()));
            computeZoneDerived (zone, program, desired_.streamRateHz, entry, row.zones[i]);
            row.zones[i].entry = entry;
        }
    }
}

void Engine::computeLayerDerived (const project::PadLayer& layer, int rateHz, SnapshotLayer& out)
{
    // The persisted hash, canonicalised lowercase (the loader and the command
    // both enforce it; the derivation defends too). The CALLER resolves the
    // pool entry from this key (rebuildProgramsFromDoc after the hydration
    // walk; the preview overlay reuses the desired row's pointer — a preview
    // never changes the hash, so the key is unchanged).
    const juce::String canonical = layer.hashHex.toLowerCase();
    copyHashHex (out.hashHex, canonical.toRawUTF8());
    out.hashKey = fnv1a64 (out.hashHex);

    out.bandLow = layer.bandLow;
    out.bandHigh = layer.bandHigh;
    out.chokeGroup = layer.chokeGroup;
    out.muteGroup = layer.muteGroup;

    // Level/pan gains — the strip formulas' per-layer form (documented once:
    // equal-power pan, IEEE sqrt exactly rounded, bit-identical on every
    // target, AD-7). Velocity multiplies at trigger.
    const float levelGain = (float) layer.level / 1000.0f;   // level 1000 = unity
    out.gainL = levelGain * panGainL (layer.pan);
    out.gainR = levelGain * panGainR (layer.pan);

    // The tuning ratio: the literal table IS the authority (no transcendental,
    // AD-7); the index is the loader/command-validated -24..+24.
    out.ratio = kTuneRatios[layer.tune + 24];

    // The filter coefficients: the fixed 64-step cutoff table through the
    // fixed polynomial sine — the cutoff clamped to a quarter of the stream
    // rate and f1 (2·fixedSin(ω/2)) clamped to 1.4 for unconditional stability
    // at every rate/resonance. Resonance is the bounded mid-band boost.
    out.filterType = layer.filterType;
    out.filterF1 = 0.0f;
    out.filterG = 0.0f;
    if (layer.filterType != 0)
    {
        float cutoffHz = kFilterCutoffHz[layer.filterCutoffStep];
        const float quarterRate = (float) rateHz * 0.25f;
        if (cutoffHz > quarterRate)
            cutoffHz = quarterRate;
        const float omega = juce::MathConstants<float>::twoPi * cutoffHz / (float) rateHz;
        float f1 = 2.0f * fixedSin (omega * 0.5f);
        if (f1 > kFilterF1Clamp)
            f1 = kFilterF1Clamp;
        out.filterF1 = f1;
        out.filterG = (float) layer.filterResonance / 100.0f * kFilterResonanceMaxGain;
    }

    // The envelope increments, per OUTPUT frame (a tuned layer's envelope
    // stays real-time). A zero authored duration contributes a zero increment
    // (the stage is skipped by construction in the voice's ladder).
    const float framesPerMs = (float) rateHz / 1000.0f;
    out.envAttackInc = layer.envAttackMs > 0 ? 1.0f / ((float) layer.envAttackMs * framesPerMs) : 0.0f;
    const float sustainLevel = (float) layer.envSustain / 100.0f;
    out.envSustainLevel = sustainLevel;
    out.envDecayInc = (layer.envDecayMs > 0 && sustainLevel < 1.0f)
                          ? (1.0f - sustainLevel) / ((float) layer.envDecayMs * framesPerMs)
                          : 0.0f;
    out.releaseFrames = (int) ((float) layer.envReleaseMs * framesPerMs + 0.5f);
}

//==============================================================================
// Story 12: the melodic zone row's one derivation (the computeLayerDerived
// twin). Everything comes from the PROGRAM-level shared filter/env (CAP-7's
// THE one — the same values precompute into every zone row, so the voice
// reads its own row) and the zone's own range/band/loop. The loop points
// persist in the ENTRY'S STORED-RATE domain (the peaks/source-card's
// displayed domain — the editor stays honest across save/reload); THIS is the
// ONE conversion to project-rate frames, a round-nearest integer scale:
//
//   loopFrames = round(loopSamples · projectRateHz / entryStoredRateHz)
//              = (loopSamples · rateHz + storedRate/2) / storedRate   (integer, non-negative)
//
// bit-identical on every target (pure integer arithmetic, AD-7). The entry's
// actual length clamps the converted loop end (documented); loopEnd 0 stays
// no-loop. A not-yet-hydrated entry leaves the loop frames 0 — the rows
// re-derive when the hydration walk publishes the entry (the drain's rebuild).
// No level/pan/gain derivation exists: a melodic zone's gain is the velocity
// mapping only (the zone row's gains stay 0; the voice's startZone ignores
// them).
//==============================================================================
void Engine::computeZoneDerived (const project::InstrumentZone& zone, const project::PadProgram& program,
                                 int rateHz, const SamplePool::Entry* entry, SnapshotLayer& out)
{
    const juce::String canonical = zone.hashHex.toLowerCase();
    copyHashHex (out.hashHex, canonical.toRawUTF8());
    out.hashKey = fnv1a64 (out.hashHex);

    out.bandLow = zone.bandLow;
    out.bandHigh = zone.bandHigh;
    out.chokeGroup = 0;   // melodic zones have no groups (drum-only — the Never list)
    out.muteGroup = 0;
    out.keyLow = zone.keyLow;
    out.keyHigh = zone.keyHigh;

    // The zone's tune ratio: the literal table IS the authority (the key
    // distance multiplies at trigger — the voice's two-lookup pitch).
    out.ratio = kTuneRatios[zone.tune + 24];

    // The SHARED filter coefficients (the program-level card): the same
    // fixed 64-step cutoff table through the fixed polynomial sine as the
    // layer path.
    out.filterType = program.sharedFilterType;
    out.filterF1 = 0.0f;
    out.filterG = 0.0f;
    if (program.sharedFilterType != 0)
    {
        float cutoffHz = kFilterCutoffHz[program.sharedFilterCutoffStep];
        const float quarterRate = (float) rateHz * 0.25f;
        if (cutoffHz > quarterRate)
            cutoffHz = quarterRate;
        const float omega = juce::MathConstants<float>::twoPi * cutoffHz / (float) rateHz;
        float f1 = 2.0f * fixedSin (omega * 0.5f);
        if (f1 > kFilterF1Clamp)
            f1 = kFilterF1Clamp;
        out.filterF1 = f1;
        out.filterG = (float) program.sharedFilterResonance / 100.0f * kFilterResonanceMaxGain;
    }

    // The SHARED amp envelope (the program-level card), the layer formula's
    // exact twin.
    const float framesPerMs = (float) rateHz / 1000.0f;
    out.envAttackInc = program.sharedEnvAttackMs > 0 ? 1.0f / ((float) program.sharedEnvAttackMs * framesPerMs) : 0.0f;
    const float sustainLevel = (float) program.sharedEnvSustain / 100.0f;
    out.envSustainLevel = sustainLevel;
    out.envDecayInc = (program.sharedEnvDecayMs > 0 && sustainLevel < 1.0f)
                          ? (1.0f - sustainLevel) / ((float) program.sharedEnvDecayMs * framesPerMs)
                          : 0.0f;
    out.releaseFrames = (int) ((float) program.sharedEnvReleaseMs * framesPerMs + 0.5f);

    // The loop conversion: defaulted 0, then the one documented scale when the
    // entry is present (its stored rate is the conversion's denominator).
    out.loopStartFrames = 0;
    out.loopEndFrames = 0;
    if (entry != nullptr && zone.loopEnd > gc::core::kLoopNone && entry->storedRateHz > 0)
    {
        const std::int64_t storedRate = (std::int64_t) entry->storedRateHz;
        const auto scaleRound = [rateHz, storedRate] (std::int64_t samples)
        {
            return (samples * (std::int64_t) rateHz + storedRate / 2) / storedRate;   // round-nearest, non-negative domain
        };
        out.loopStartFrames = scaleRound (zone.loopStart);
        out.loopEndFrames = scaleRound (zone.loopEnd);
        if (out.loopEndFrames > entry->lengthSamples)   // the documented clamp: the loop end never passes the entry
            out.loopEndFrames = entry->lengthSamples;
        if (out.loopStartFrames > out.loopEndFrames)
            out.loopStartFrames = out.loopEndFrames;
        // The zero-span rule: loopEnd <= loopStart is NO LOOP — a zero-width
        // (or rounding-collapsed) loop would reset the read to the same frame
        // every render and buzz (the documented clamp's own class; the
        // validator's loopStart <= loopEnd allows the degenerate shape, so
        // the DERIVATION is where it degrades to the honest one-shot).
        if (out.loopEndFrames <= out.loopStartFrames)
        {
            out.loopStartFrames = 0;
            out.loopEndFrames = 0;
        }
    }
}

float Engine::fixedSin (float x) noexcept
{
    // The ONE polynomial sine lives in dsp/Effects (the filter family's shared
    // authority — AD-7); this static is its engine-side alias.
    return dsp::fixedSin (x);
}

void Engine::applyInsertPreviewField (project::InsertSlot& row, int paramId, int value)
{
    if (paramId == -1)
        row.type = value;   // the type switch (the validator's set; the port checked it)
    else if (paramId >= 0 && paramId < kInsertParamCount)
        row.params[(std::size_t) paramId] = value;
}

bool Engine::noticeDocRevision()
{
    const auto revision = controller_.undo().revision();
    if (revision == lastRevision_)
        return false;
    lastRevision_ = revision;

    // Story 6: pad ASSIGNMENTS need no engine-side doc read here — the ingress
    // event carries the assigned hash itself (AD-23), and pad mute is engine
    // state, not doc state (AD-24). What the doc DOES supply is the asset list:
    // the assignment⇔asset invariant (loopback-1 design) guarantees every pad
    // hash IS a doc asset, so this keep-set/hydration walk covers the pads with
    // no extra coupling — the pool entry a pad references is never reclaimed
    // while its assignment stands.
    //
    // Story 7: the invariant extends to LAYERS, so the same walk covers every
    // layer hash too — and rebuildProgramsFromDoc runs AFTER it (the KEEP
    // order), so a layer row whose entry hydrated this revision carries its
    // pointer immediately.

    rebuildStripsFromDoc();
    // Story 14 (AD-4): the clip layer re-reads the doc on the revision — the
    // clip states prune removed tracks, a pending/active clip whose doc clip
    // was removed resolves visibly (the pending drops; the active clip
    // reverts to the base rows), and pending boundaries recompute (the
    // capture-schedule discipline).
    rebuildClipStatesFromDoc();

    // Committed mixer values landed: gesture previews are cleared (AD-10 — no
    // state the user ever heard exists outside the command record).
    for (auto& preview : previews_)
        preview.active = false;
    // The committed program landed: the editor's live drags clear too (the
    // preview's one live-drag-per-pad slot is moot once the doc revision
    // carries the value).
    for (auto& preview : layerPreviews_)
        preview.active = false;
    // Story 13: the mixer pane's committed sends/inserts land — the send and
    // insert drags clear too (AD-10: no state the user ever heard exists
    // outside the command record).
    for (auto& preview : sendPreviews_)
        preview.active = false;
    for (auto& preview : insertPreviews_)
        preview.active = false;

    // Story 10 (AD-24): the pattern feed refreshes with the revision — the
    // shells re-sync their mirrors from it (the undo surface's settle path).
    refreshPatternFeed();
    refreshMixerFeed();   // story 13: the mixer feed rides the same revision notice
    refreshSessionFeed();   // story 14: the Session pane's feed (the clips' doc mirror + the engine states)
    refreshArrangeFeed();   // story 14: the Arrange pane's feed (the spans' doc mirror)
    // Story 15 (AD-4/AD-6): the region rows re-derive per revision (the ONE
    // bar-grid helper; the cache paths re-resolve; the streamers re-anchor on
    // the new version) and the per-track audio feed refreshes.
    refreshRegionRows();
    refreshTrackAudioFeed();

    // AD-6: hydration at first use, off-RT, once. Doc assets are pre-hydrated on
    // the revision; failures are refused visibly (the hash is named).
    std::uint64_t keepKeys[kMaxSamplePoolEntries] {};
    int keepCount = 0;
    const auto& doc = controller_.doc();
    if ((int) doc.assets.size() > kMaxSamplePoolEntries)
    {
        // AD-5: a full table refuses visibly with the numbers — assets beyond it
        // would be silently absent from the RT's pool map.
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("engine: the doc carries ") + juce::String ((int) doc.assets.size())
                               + " assets, above the " + juce::String (kMaxSamplePoolEntries)
                               + "-entry pool map capacity; assets beyond it are not hydrated",
                           "");
    }
    for (const auto& asset : doc.assets)
    {
        if (keepCount >= kMaxSamplePoolEntries)
            break;
        const juce::String canonical = asset.hashHex.toLowerCase();
        keepKeys[keepCount++] = fnv1a64 (canonical.toRawUTF8());
        hydrateHash (canonical.toRawUTF8());
    }

    // Map membership follows the doc: entries no longer referenced leave the map
    // at the next publish's generation and become reclaimable once the RT has
    // rendered past it and the refcount is zero (AD-19).
    pool_.retainOnly (keepKeys, keepCount, generation_ + 1);

    // Story 7: the program snapshots rebuild AFTER the hydration walk (the
    // KEEP order), so a layer row whose entry hydrated this revision carries
    // its pool pointer immediately; rows whose entry is still missing pend on
    // the RT side through the existing hydrate channel.
    rebuildProgramsFromDoc();

    // Story 9 (AD-15): the sequencer feed re-scopes from the pass start on
    // every doc revision — the resolved events reflect the edit from the
    // current playhead on (already-delivered history is not retroactively
    // changed).
    seqDirty_ = true;

    dirty_ = true;
    return true;
}

//==============================================================================
// Story 9 (AD-15): the sequencer feed. The engine thread is the ONE authority
// that re-scopes: a pure resolution from the pass start, published into the
// snapshot for the RT to consume. The playhead comes from RT telemetry only
// (AD-4); a pending locate re-scopes from its TARGET (the RT applies the op at
// the next boundary, and the re-scoped window is already in that snapshot).
//==============================================================================
bool Engine::sequencerWindowStale()
{
    RtTelemetryFrame rt;
    if (rtTelemetry_.read (rt))
    {
        lastSeqPlayhead_ = rt.playheadSamples;
        if (! rt.playing)
            return false;   // a stopped playhead never advances past the window
    }
    // The re-scope trigger: the playhead entered the window's second pass.
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    const int length = juce::jlimit (gc::core::kMinPatternLength, gc::core::kMaxPatternLength, doc.pattern.length);
    const std::int64_t passIndex = seq::passIndexAt (desired_.streamRateHz, desired_.tempoMilliBpm, length, lastSeqPlayhead_);
    return passIndex * (std::int64_t) length > seqResolvedFirstSixteenth_;
}

void Engine::rebuildSequencerWindow()
{
    seqDirty_ = false;
    repeatDirty_ = false;   // story 10: the repeat window shares the re-scope

    std::int64_t position = lastSeqPlayhead_;
    if (desired_.opLocateSeq != seqResolvedLocateSeq_)
    {
        position = std::max<std::int64_t> (0, desired_.locateTargetSamples);
        lastSeqPlayhead_ = position;
    }
    seqResolvedLocateSeq_ = desired_.opLocateSeq;

    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    const int length = juce::jlimit (gc::core::kMinPatternLength, gc::core::kMaxPatternLength, doc.pattern.length);

    // Story 14 (D1/AD-15): the composite — when any track carries an active
    // clip the ONE scheduler resolves the COMPOSITE (the active clips' steps
    // for their captured pads, the global rows otherwise, through the SAME
    // seeded draws); with no active clips anywhere the global pattern
    // resolves verbatim (the golden unchanged).
    const bool compositeActive = buildCompositePattern();
    const project::Pattern* resolvePattern = compositeActive ? &compositePattern_ : &doc.pattern;

    seq::ResolveInput input;
    input.pattern = resolvePattern;
    input.rateHz = desired_.streamRateHz;
    input.tempoMilliBpm = desired_.tempoMilliBpm;
    input.projectSeed = doc.pattern.seed;
    const std::int64_t passIndex = seq::passIndexAt (input.rateHz, input.tempoMilliBpm, length, position);
    input.firstSixteenth = passIndex * (std::int64_t) length;
    input.horizonSixteenth = input.firstSixteenth + 2 * (std::int64_t) length;   // the current pass + the next

    // The grid-safety envelope: the integer grid math (Transport's) is
    // overflow-safe only while position · tempoMilliBpm stays far below 2^63 —
    // the same session envelope Transport.cpp documents, made explicit. Beyond
    // it the resolution refuses with the numbers, never silently. The window's
    // coverage bookmark keeps the ATTEMPTED pass's first sixteenth, so the
    // retry happens once per pass (self-healing when the playhead or the doc
    // moves), never on every engine-loop pass.
    const std::int64_t safeMax = seq::maxSafeGridPosition (desired_.tempoMilliBpm);
    if (position < 0 || position > safeMax)
    {
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("sequencer: refused to resolve at transport position ")
                               + juce::String ((juce::int64) position) + ": the grid-safe bound at tempo "
                               + juce::String (desired_.tempoMilliBpm) + " is " + juce::String ((juce::int64) safeMax));
        desired_.seqWindow = seq::ResolvedWindow {};
        desired_.repeatWindow = seq::ResolvedWindow {};   // story 10: the repeat window shares the envelope
        seqResolvedFirstSixteenth_ = input.firstSixteenth;
        dirty_ = true;
        return;
    }

    seq::ResolvedWindow window;
    seq::resolveWindow (input, window);
    if (window.refused)
    {
        // The scheduler's own refusal (the grid-safety envelope or a malformed
        // resolve input) — attempted is 0, so reporting it through the
        // overflow code would misname the cause ("0 events against capacity").
        noteEngineRefusal (RefusalCode::commandRefused,
                           "sequencer: the resolution was refused (the grid-safety envelope or a malformed resolve input)");
        desired_.seqWindow = seq::ResolvedWindow {};
    }
    else if (window.overflow)
    {
        // AD-5 posture: an overflowing window is refused with the numbers —
        // never a partial pattern, never a silent truncation.
        noteEngineRefusal (RefusalCode::seqWindowOverflow,
                           juce::String ("sequencer: the resolved window refused ")
                               + juce::String (window.attempted) + " events against the "
                               + juce::String (kSeqResolvedWindowCapacity) + "-event capacity");
        desired_.seqWindow = seq::ResolvedWindow {};
    }
    else
    {
        desired_.seqWindow = window;
    }
    seqResolvedFirstSixteenth_ = input.firstSixteenth;

    // Story 10 (AD-4/AD-15): the note-repeat resolved events ride the SAME
    // coverage — each held pad re-fires at each grid 16th's SWUNG line (the
    // line an authored step at that slot plays at, so an armed repeat records
    // offset exactly 0). The window is empty when note repeat is off (the
    // dormant default leaves the golden render untouched).
    desired_.repeatWindow = seq::ResolvedWindow {};
    if (desired_.noteRepeatEnabled)
    {
        const int swing = juce::jlimit (gc::core::kMinSwingPercent, gc::core::kMaxSwingPercent, doc.pattern.swing);
        seq::ResolvedWindow& repeat = desired_.repeatWindow;
        for (std::int64_t m = input.firstSixteenth; m < input.horizonSixteenth; ++m)
        {
            const std::int64_t fireTime = seq::swungSixteenthTime (input.rateHz, input.tempoMilliBpm, m, swing);
            for (int padId = 0; padId < kPadCount; ++padId)
            {
                if (! desired_.padHeldMask.test (padId))
                    continue;
                ++repeat.attempted;
                if (repeat.count >= gc::core::kMaxNoteRepeatWindowEvents)
                {
                    repeat.overflow = true;   // AD-5: refused whole, with the numbers
                    continue;
                }
                seq::ResolvedEvent& event = repeat.events[repeat.count++];
                event.transportTime = fireTime;
                event.padId = (std::int16_t) padId;
                event.velocity = (std::int8_t) std::clamp (desired_.padHeldVelocity[padId],
                                                           1, gc::core::kMaxVelocity);
                event.gateFrames = 0;   // a repeat hit rings naturally (no step gate)
                // Story 12: the repeat re-fires the held NOTE's pitch through
                // the same enforcement point (the drum sentinel keeps the
                // drum semantics).
                event.note = (std::int16_t) desired_.padHeldNote[padId];
            }
            if (repeat.overflow)
                break;
        }
        // Delivery order: (transportTime, padId) — the m-major, pad-id-ascending
        // generation is already nearly sorted; the same insertion sort as the
        // sequencer window's.
        for (int i = 1; i < repeat.count; ++i)
            for (int j = i; j > 0; --j)
            {
                const seq::ResolvedEvent& a = repeat.events[j - 1];
                const seq::ResolvedEvent& b = repeat.events[j];
                if (a.transportTime < b.transportTime
                    || (a.transportTime == b.transportTime && a.padId <= b.padId))
                    break;
                std::swap (repeat.events[j - 1], repeat.events[j]);
            }
        if (repeat.overflow)
        {
            noteEngineRefusal (RefusalCode::repeatWindowOverflow,
                               juce::String ("note-repeat: the resolved window refused ")
                                   + juce::String (repeat.attempted) + " events against the "
                                   + juce::String (gc::core::kMaxNoteRepeatWindowEvents) + "-event capacity");
            desired_.repeatWindow = seq::ResolvedWindow {};
        }
    }
    dirty_ = true;
}

//==============================================================================
// Story 10: the capture session's engine-thread machinery (AD-4/AD-17/AD-24).
// The engine SCHEDULES the count-in pre-roll and the mid-play next-bar launch
// from the stream sample position (the RT telemetry's clock — the UI never
// acts on a telemetry deadline); the RT EXECUTES the scheduled boundary
// (sample-exact transport start, scheduled clicks) and publishes what it
// actually runs; the take buffer is engine state and its commit is ONE
// undoable command pushed on the engine thread.
//==============================================================================
void Engine::updateCapturePhase()
{
    RtTelemetryFrame rt;
    if (rtTelemetry_.read (rt))
    {
        lastStreamPosition_ = rt.streamPosition;
        // The locate anchor's confirmation: the transport playing OFF the
        // locate target proves the telemetry has caught up (the locate
        // applied and the playhead moved).
        if (locateAnchorPending_ && rt.playing
            && rt.playheadSamples != std::max<std::int64_t> (0, desired_.locateTargetSamples))
            locateAnchorPending_ = false;
    }

    const CapturePhase phase = ! capturePending_ ? CapturePhase::idle
                                                   : (captureWithPlay_ || lastStreamPosition_ >= captureStartStream_)
                                                       ? CapturePhase::capturing
                                                       : CapturePhase::countIn;
    if (phase != capturePhase_)
    {
        capturePhase_ = phase;
        dirty_ = true;
    }
}

std::int64_t Engine::rtEffectivePlayhead (const RtTelemetryFrame& rt) const
{
    if (locateAnchorPending_)
        return std::max<std::int64_t> (0, desired_.locateTargetSamples);
    return rt.playheadSamples;
}

void Engine::setCapturePhase (CapturePhase phase)
{
    if (capturePhase_ == phase)
        return;
    capturePhase_ = phase;
    dirty_ = true;
}

bool Engine::rtPlayingNow()
{
    RtTelemetryFrame rt;
    return rtTelemetry_.read (rt) && rt.playing;
}

void Engine::scheduleCountIn (const RtTelemetryFrame& rt)
{
    // The pre-roll: the count anchors at the next BEAT boundary at or after
    // the locate point (measured on the transport's own beat grid, so the
    // count's beats line up with the transport's grid), the clicks sound one
    // per count-in beat with the metronome's accent cycle (the count forces
    // the click on), and the completion boundary starts the transport AT the
    // locate point with capture open. The transport stays stopped until then.
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    const int rateHz = desired_.streamRateHz;
    const int tempo = desired_.tempoMilliBpm;
    const int bars = juce::jlimit (gc::core::kMinCountInBars, gc::core::kMaxCountInBars, doc.countInBars);
    // The effective playhead: a locate the engine has COMMANDED but whose
    // application has not reached the telemetry resolves to its TARGET (the
    // telemetry playhead lags at most one buffer behind the RT's application
    // of the op — the same rule the sequencer re-scope reads, tracked to the
    // last publish so a locate drained in an earlier pass still resolves
    // while the RT has not rendered past it).
    std::int64_t playhead = rtEffectivePlayhead (rt);
    const std::int64_t safeMax = seq::maxSafeGridPosition (tempo);
    if (bars <= 0 || rateHz <= 0 || tempo <= 0
        || playhead < 0 || playhead > safeMax)
    {
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("record: the count-in schedule was refused (bars ")
                               + juce::String (bars) + ", rate " + juce::String (rateHz)
                               + ", tempo " + juce::String (tempo)
                               + ", or the locate point is outside the grid-safe envelope)");
        return;
    }

    const std::int64_t locate = playhead;
    const std::int64_t firstSixteenth = seq::sixteenthIndexAt (rateHz, tempo, locate);
    const std::int64_t firstBeatIndex = (firstSixteenth + 3) / 4;          // the next beat at-or-after the locate point
    const std::int64_t beat0 = seq::sixteenthTime (rateHz, tempo, 4 * firstBeatIndex);
    const std::int64_t beat0Offset = beat0 - locate;                        // ≥ 0: the wait to the count's first beat
    countInClickCount_ = bars * kMetronomeBeatsPerBar;
    for (int j = 0; j < countInClickCount_; ++j)
    {
        const std::int64_t beatTime = seq::sixteenthTime (rateHz, tempo, 4 * (firstBeatIndex + j));
        countInClicks_[j].streamTime = rt.streamPosition + beat0Offset + (beatTime - beat0);
        countInClicks_[j].gain = (j % kMetronomeBeatsPerBar) == 0 ? kMetronomeClickAccentGain
                                                                  : kMetronomeClickBeatGain;
    }
    const std::int64_t endBeatTime = seq::sixteenthTime (rateHz, tempo, 4 * (firstBeatIndex + countInClickCount_));
    if (endBeatTime > safeMax)
    {
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("record: the count-in schedule was refused: the count's completion at transport ")
                               + juce::String ((juce::int64) endBeatTime) + " is outside the grid-safe envelope");
        countInClickCount_ = 0;
        return;
    }
    captureStartStream_ = rt.streamPosition + beat0Offset + (endBeatTime - beat0);
    captureStartTransport_ = locate;   // the transport starts AT the locate point
    capturePending_ = true;
    captureWithPlay_ = false;
    syncCaptureHold();
    setCapturePhase (CapturePhase::countIn);
    dirty_ = true;
    services_.log (io::LogSeverity::info,
                   juce::String ("record: count-in scheduled — ") + juce::String (bars)
                       + " bar(s), " + juce::String (countInClickCount_)
                       + " clicks, capture opens at the locate point " + juce::String ((juce::int64) locate));
}

void Engine::scheduleNextBarLaunch (const RtTelemetryFrame& rt)
{
    // The launch quantise: armed while the transport plays — the capture
    // opens at the next 4/4 bar boundary (engine-scheduled in transport time,
    // mapped 1:1 onto the stream clock while playing). Hits before the
    // boundary sound but do not record (the RT's recorded-hit window starts
    // at the boundary's transport time).
    const int rateHz = desired_.streamRateHz;
    const int tempo = desired_.tempoMilliBpm;
    // The effective playhead (the capture schedule's locate-anchor rule).
    const std::int64_t playhead = rtEffectivePlayhead (rt);
    const std::int64_t safeMax = seq::maxSafeGridPosition (tempo);
    if (rateHz <= 0 || tempo <= 0 || playhead < 0 || playhead > safeMax)
    {
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("record: the next-bar launch was refused (rate ")
                               + juce::String (rateHz) + ", tempo " + juce::String (tempo)
                               + ", or the playhead is outside the grid-safe envelope)");
        return;
    }
    const std::int64_t sixteenth = seq::sixteenthIndexAt (rateHz, tempo, playhead);
    const std::int64_t barEndIndex = ((sixteenth / 16) + 1) * 16;
    const std::int64_t boundaryTransport = seq::sixteenthTime (rateHz, tempo, barEndIndex);
    if (boundaryTransport > safeMax)
    {
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("record: the next-bar launch was refused: the boundary at transport ")
                               + juce::String ((juce::int64) boundaryTransport) + " is outside the grid-safe envelope");
        return;
    }
    captureStartStream_ = rt.streamPosition + (boundaryTransport - playhead);
    captureStartTransport_ = boundaryTransport;
    capturePending_ = true;
    captureWithPlay_ = false;
    countInClickCount_ = 0;   // no clicks for the mid-play wait (the empty schedule distinguishes it)
    syncCaptureHold();
    setCapturePhase (CapturePhase::countIn);   // the pending-boundary wait
    dirty_ = true;
    services_.log (io::LogSeverity::info,
                   juce::String ("record: armed mid-play — capture opens at the next bar boundary (transport ")
                       + juce::String ((juce::int64) boundaryTransport) + ")");
}

void Engine::cancelCaptureSchedule()
{
    capturePending_ = false;
    captureWithPlay_ = false;
    captureStartStream_ = 0;
    captureStartTransport_ = 0;
    countInClickCount_ = 0;
    syncCaptureHold();
    setCapturePhase (CapturePhase::idle);
    dirty_ = true;
}

void Engine::clearTake()
{
    for (int i = 0; i < takeCount_; ++i)
        take_[i] = TakeSlot {};
    takeCount_ = 0;
    takeDistinctCount_ = 0;
}

void Engine::drainRecordedHits()
{
    RecordedHit hit;
    while (recordedHits_.pop (hit))
    {
        // A post-take straggler (the RT raced the stop's snapshot) is
        // discarded: the hit already sounded, the take is closed.
        if (capturePhase_ != CapturePhase::capturing || hit.padId < 0 || hit.padId >= kPadCount)
            continue;
        const int rateHz = desired_.streamRateHz;
        const int tempo = desired_.tempoMilliBpm;
        if (rateHz <= 0 || tempo <= 0)
            continue;

        // Story 21: a RELEASE record closes its press by sequence — the held
        // time is measured here (at drain time, the same rule as the residual)
        // and pinned onto the take slot. A release whose press is gone (a
        // post-stop straggler, or a last-wins re-hit that already replaced the
        // slot) is ignored; it is not a refusal.
        if (hit.release)
        {
            for (int i = 0; i < takeCount_; ++i)
            {
                auto& slot = take_[i];
                if (! slot.used || ! slot.open || slot.pressSequence != hit.pressSequence)
                    continue;
                const std::int64_t held = hit.captureTransport - slot.captureTransport;
                slot.heldSamples = std::max<std::int64_t> (1, held);
                slot.lengthPercent = seq::lengthPercentForHold (slot.heldSamples, rateHz, tempo);
                slot.open = false;
                break;
            }
            continue;
        }

        const auto& doc = controller_.doc();   // engine thread only (AD-3)
        const int length = juce::jlimit (gc::core::kMinPatternLength, gc::core::kMaxPatternLength, doc.pattern.length);
        const int swing = juce::jlimit (gc::core::kMinSwingPercent, gc::core::kMaxSwingPercent, doc.pattern.swing);
        if (hit.captureTransport < 0 || hit.captureTransport > seq::maxSafeGridPosition (tempo))
        {
            // The envelope refusal (the ring-full path's visible posture):
            // the hit's capture time is outside the grid math's safe domain.
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("record: a captured hit at transport ")
                                   + juce::String ((juce::int64) hit.captureTransport)
                                   + " is outside the grid-safe envelope at tempo " + juce::String (tempo));
            continue;
        }

        // The slot assignment + the residual, computed AT DRAIN TIME — the
        // tempo/swing/length the hit was played against (a mid-take tempo
        // change never recomputes an earlier hit's residual; the frozen
        // note's semantics). Round-to-nearest 16th, HALF ROUNDS UP
        // (documented once): m = (2·t·tempo + N) / (2·N), N = rateHz·15000 —
        // exact at the boundary (t = t(m) rounds down to m) and halfway
        // between two grid lines rounds to the later one.
        const std::int64_t numerator = (std::int64_t) rateHz * 15000;
        const std::int64_t m = (2 * hit.captureTransport * tempo + numerator) / (2 * numerator);
        const int bank = hit.padId / kPadsPerBank;
        const int pad = hit.padId % kPadsPerBank;
        const int slotIndex = (int) (m % (std::int64_t) length);
        const std::int64_t residual = hit.captureTransport
                                          - seq::swungSixteenthTime (rateHz, tempo, m, swing);

        bool stored = false;
        for (int i = 0; i < takeCount_; ++i)
            if (take_[i].used && take_[i].bank == bank && take_[i].pad == pad
                && take_[i].gridSixteenth == m && take_[i].note == hit.note)
            {
                // Last-wins per (bank, pad, absolute grid 16th, NOTE) — the
                // story-12 chord rule: a re-hit of the same note replaces
                // velocity and capture time; a DIFFERENT note on the same
                // slot is a NEW record (a separate key). Story 21: the re-hit
                // re-opens the pair under its own sequence, so the earlier
                // press's release can no longer attach (last press wins).
                take_[i].velocity = std::clamp (hit.velocity, 1, gc::core::kMaxVelocity);
                take_[i].captureTransport = hit.captureTransport;
                take_[i].slotIndex = slotIndex;
                take_[i].residual = residual;
                take_[i].pressSequence = hit.pressSequence;
                take_[i].open = hit.pressSequence != 0;
                take_[i].heldSamples = 0;
                take_[i].lengthPercent = gc::core::kStepLengthNatural;
                stored = true;
                break;
            }
        if (stored)
            continue;

        // A NEW distinct key: the honest count always grows (the commit's
        // all-or-nothing budget refusal names it even when the bounded table
        // cannot hold another entry).
        ++takeDistinctCount_;
        if (takeCount_ < (int) kMaxPatternSteps)
        {
            auto& slot = take_[takeCount_++];
            slot.used = true;
            slot.bank = bank;
            slot.pad = pad;
            slot.gridSixteenth = m;
            slot.slotIndex = slotIndex;
            slot.velocity = std::clamp (hit.velocity, 1, gc::core::kMaxVelocity);
            slot.captureTransport = hit.captureTransport;
            slot.residual = residual;
            slot.note = hit.note;
            slot.pressSequence = hit.pressSequence;
            slot.open = hit.pressSequence != 0;
            slot.heldSamples = 0;
            slot.lengthPercent = gc::core::kStepLengthNatural;
        }
    }
}

void Engine::syncCaptureHold()
{
    const bool shouldBeHeld = capturePending_;
    if (shouldBeHeld == captureHoldActive_)
        return;
    auto& gate = controller_.undo().gate();
    if (shouldBeHeld)
    {
        gate.beginHold (undo::QuiescenceGate::HoldReason::capturePending);
        captureHoldActive_ = true;
    }
    else
    {
        gate.endHold();
        captureHoldActive_ = false;
    }
}

void Engine::commitTake()
{
    // Flush the RT's last pushes first (the stop raced their publication).
    drainRecordedHits();

    if (takeCount_ == 0 && takeDistinctCount_ == 0)
    {
        // An empty take (no hit while capturing): nothing to commit, no undo
        // entry, no refusal — the capture session simply ends.
        cancelCaptureSchedule();
        return;
    }

    // The commit folds the take table into ONE undoable command: per
    // NOTE-QUALIFIED slot, the verified before (the doc's current record, or
    // absent) and the recorded after (velocity = the tier value at hit time;
    // offset = the residual the DRAIN computed — the slot's swung line at the
    // tempo/swing/length the hit was played against; a re-hit keeps the
    // authored probability/ratchet/gate and re-arms `on`). A DIFFERENT note
    // on the same slot is a NEW record (the story-12 chord rule). Identity
    // entries (a hit that lands identically) are filtered: they are no-ops by
    // definition, never commands.
    const auto& doc = controller_.doc();   // engine thread only (AD-3)

    // Last-wins per COMMIT slot (two absolute grid 16ths can collapse into one
    // slot when the length shrank mid-take): the later drain wins, per note.
    std::vector<undo::CommitTakeCommand::Entry> entries;
    entries.reserve ((std::size_t) takeCount_);
    for (int i = 0; i < takeCount_; ++i)
    {
        const auto& slotHit = take_[i];
        bool merged = false;
        for (auto& entry : entries)
            if (entry.bank == slotHit.bank && entry.pad == slotHit.pad && entry.stepIndex == slotHit.slotIndex
                && entry.note == slotHit.note)
            {
                // The later hit replaces velocity + offset + the recorded
                // length (story 21), keeps the authored fields already copied
                // into the entry.
                entry.after.step.velocity = slotHit.velocity;
                entry.after.step.offset = slotHit.residual;
                entry.after.step.length = slotHit.lengthPercent;
                merged = true;
                break;
            }
        if (merged)
            continue;

        undo::CommitTakeCommand::Entry entry;
        entry.bank = slotHit.bank;
        entry.pad = slotHit.pad;
        entry.stepIndex = slotHit.slotIndex;
        entry.note = slotHit.note;
        // The before: the doc's current NOTE-QUALIFIED record for the slot
        // (absent = empty — a chord sibling's record is never the before).
        const project::PatternStep* current = nullptr;
        for (const auto& step : doc.pattern.steps)
            if (step.bank == slotHit.bank && step.pad == slotHit.pad && step.step == slotHit.slotIndex
                && step.note == slotHit.note)
            {
                current = &step;
                break;
            }
        if (current != nullptr)
        {
            entry.before.present = true;
            entry.before.step = *current;
        }
        entry.after.present = true;
        entry.after.step.bank = slotHit.bank;
        entry.after.step.pad = slotHit.pad;
        entry.after.step.step = slotHit.slotIndex;
        entry.after.step.on = 1;   // a recorded hit re-arms a toggled-off record
        entry.after.step.velocity = slotHit.velocity;
        entry.after.step.probability = current != nullptr ? current->probability : gc::core::kDefaultStepProbability;
        entry.after.step.ratchet = current != nullptr ? current->ratchet : gc::core::kDefaultRatchet;
        entry.after.step.length = slotHit.lengthPercent;   // story 21: the recorded hold (natural when unreleased)
        entry.after.step.note = slotHit.note;   // the record identity's note (the sentinel for drums)
        // The offset: the drain-time residual (the capture time's residual to
        // the slot's SWUNG line at the tempo the hit was played against) —
        // inside the ONE validator's bound by the slowest-legal-tempo
        // derivation.
        entry.after.step.offset = slotHit.residual;
        if (entry.before == entry.after)
            continue;   // an identical re-hit: a no-op, not a command
        entries.push_back (std::move (entry));
    }

    if (entries.empty())
    {
        // Every entry was identical: nothing to commit — the session ends and
        // the table resets with it (no stale slots leak into the next take).
        clearTake();
        cancelCaptureSchedule();
        return;
    }
    if (takeDistinctCount_ > (int) kMaxPatternSteps)
    {
        // AD-5, all-or-nothing with the numbers: the take carried more
        // distinct slots than the persisted budget can ever hold.
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("refused take commit: the take carries ")
                               + juce::String (takeDistinctCount_) + " distinct slots, above the "
                               + juce::String ((int) kMaxPatternSteps) + "-record budget (all-or-nothing)");
        clearTake();
        cancelCaptureSchedule();
        return;
    }

    auto command = std::make_unique<undo::CommitTakeCommand> (std::move (entries));
    if (auto result = controller_.undo().push (std::move (command)); ! result.ok)
    {
        // The all-or-nothing refusal (the budget, a drifted pre-state, an
        // out-of-range record) surfaces with its numbers in telemetry AND the
        // log — the take is discarded either way: the capture session is over.
        const juce::String reason = "engine: the take commit was refused: " + result.reason;
        noteEngineRefusal (RefusalCode::commandRefused, reason, reason.toRawUTF8());
    }
    else
    {
        services_.log (io::LogSeverity::info,
                       juce::String ("record: take committed as ONE undoable command (")
                           + juce::String (takeCount_) + " hit(s) captured)");
    }
    clearTake();
    cancelCaptureSchedule();   // the session ends; the AD-17 hold releases after the commit landed
}

void Engine::refreshPatternFeed()
{
    // The pattern feed's one copy on the engine thread (AD-24): the doc is
    // the ONE home; this exchanged copy is what the shells re-sync their UI
    // mirrors from on a doc-revision change (the undo surface's settle path).
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    auto& feed = desired_.patternFeed;
    feed.length = doc.pattern.length;
    feed.swing = doc.pattern.swing;
    feed.countInBars = doc.countInBars;
    feed.quantiseStrength = doc.quantiseStrength;
    feed.captureVelocity = doc.captureVelocity;
    feed.docRevision = controller_.undo().revision();
    feed.stepCount = (int) std::min<std::size_t> (doc.pattern.steps.size(), (std::size_t) kMaxPatternSteps);
    for (int i = 0; i < feed.stepCount; ++i)
        feed.steps[i] = doc.pattern.steps[(std::size_t) i];
    // The exchanged copy carries no stale records: everything past stepCount
    // zeroes (the feed's own invariant, enforced at the source).
    for (int i = feed.stepCount; i < (int) gc::core::kMaxPatternSteps; ++i)
        feed.steps[i] = project::PatternStep {};

    // Story 12: the per-pad PROGRAM digest — kind + layer/zone count + the
    // first payload hash's key, padId-indexed, PLUS the whole-program key
    // (FNV-1a over every persisted field — the kind, the counts, the shared
    // filter/env and every layer/zone's hash + fields, byte-folded in doc
    // order) so a FIELD-level change re-seeds the shells' mirrors too (an
    // undone parameter edit lands here). Cleared pads leave zero rows; a
    // drum program carries layerCount and a melodic one zoneCount (never
    // both).
    for (int padId = 0; padId < kPadCount; ++padId)
        feed.programDigest[padId] = ProgramDigestRow {};
    for (const auto& program : doc.pads)
    {
        if (program.bank < 0 || program.bank >= kPadBanks || program.pad < 0 || program.pad >= kPadsPerBank)
            continue;
        ProgramDigestRow row;
        row.kind = program.kind;
        row.layerCount = (int) program.layers.size();
        row.zoneCount = (int) program.zones.size();
        if (! program.layers.empty())
            row.firstHashKey = fnv1a64 (program.layers.front().hashHex.toLowerCase().toRawUTF8());
        else if (! program.zones.empty())
            row.firstHashKey = fnv1a64 (program.zones.front().hashHex.toLowerCase().toRawUTF8());

        // The whole-program key: FNV-1a byte-folded, doc order — the
        // discriminators first, then the shared fields, then every layer/
        // zone record (its hash text, then its fields). Engine-thread cost
        // per revision is trivial (≤ 128 pads × ≤ 4 + 8 records).
        std::uint64_t key = 0xcbf29ce484222325ull;
        auto foldByte = [&key] (std::uint64_t byte)
        {
            key ^= byte & 0xFFull;
            key *= 0x100000001b3ull;
        };
        auto foldWord = [&] (std::uint64_t word)
        {
            for (int b = 0; b < 8; ++b)
                foldByte (word >> (8 * b));
        };
        auto foldInt = [&] (int value) { foldWord ((std::uint64_t) (std::int64_t) value); };
        auto foldText = [&] (const juce::String& text)
        {
            for (const auto character : text)
                foldByte ((std::uint64_t) (std::uint8_t) character);
        };
        foldInt (program.kind);
        foldInt (row.layerCount);
        foldInt (row.zoneCount);
        foldInt ((int) program.outputTrackId);   // story 13: the routing folds into the digest (an undone routing change re-seeds the mirrors)
        foldInt (program.sharedFilterType);
        foldInt (program.sharedFilterCutoffStep);
        foldInt (program.sharedFilterResonance);
        foldInt (program.sharedEnvAttackMs);
        foldInt (program.sharedEnvDecayMs);
        foldInt (program.sharedEnvSustain);
        foldInt (program.sharedEnvReleaseMs);
        for (const auto& layer : program.layers)
        {
            foldText (layer.hashHex);
            foldInt (layer.level);
            foldInt (layer.pan);
            foldInt (layer.tune);
            foldInt (layer.filterType);
            foldInt (layer.filterCutoffStep);
            foldInt (layer.filterResonance);
            foldInt (layer.envAttackMs);
            foldInt (layer.envDecayMs);
            foldInt (layer.envSustain);
            foldInt (layer.envReleaseMs);
            foldInt (layer.bandLow);
            foldInt (layer.bandHigh);
            foldInt (layer.chokeGroup);
            foldInt (layer.muteGroup);
        }
        for (const auto& zone : program.zones)
        {
            foldText (zone.hashHex);
            foldInt (zone.keyLow);
            foldInt (zone.keyHigh);
            foldInt (zone.bandLow);
            foldInt (zone.bandHigh);
            foldInt (zone.tune);
            foldWord ((std::uint64_t) zone.loopStart);
            foldWord ((std::uint64_t) zone.loopEnd);
        }
        row.programKey = key;
        row.outputTrackId = program.outputTrackId;   // story 13: the routing rides the digest
        feed.programDigest[program.bank * kPadsPerBank + program.pad] = row;
    }
}

// Story 13: the mixer feed's one copy on the engine thread (AD-24) — the
// strips' level/pan/sends/inserts, the master block (D6) and the doc revision
// (the shells' mirror re-seed trigger). Called beside refreshPatternFeed on
// every doc revision.
void Engine::refreshMixerFeed()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    auto& feed = desired_.mixerFeed;
    feed.docRevision = controller_.undo().revision();
    feed.trackCount = 0;
    for (const auto& track : doc.tracks)
    {
        if (feed.trackCount >= kMaxTracks)
            break;
        auto& row = feed.tracks[(std::size_t) feed.trackCount++];
        row.trackId = track.id;
        // The fixed name slot (ASCII-safe copy from the UTF-8 bytes; the strip
        // label is the doc's automatic "Track N" name, D8).
        const juce::String name = track.name;
        const char* utf8 = name.toRawUTF8();
        int nameLength = 0;
        while (nameLength < (int) sizeof (row.name) - 1 && utf8[nameLength] != '\0')
        {
            row.name[nameLength] = utf8[nameLength];
            ++nameLength;
        }
        row.name[nameLength] = '\0';
        row.level = track.level;
        row.pan = track.pan;
        for (int b = 0; b < kMaxSendBuses; ++b)
            row.sends[b] = 0;
        for (const auto& send : track.sends)
            if (send.bus >= 1 && send.bus <= kMaxSendBuses)
                row.sends[send.bus - 1] = send.amount;
        for (int i = 0; i < kMaxInsertsPerTrack; ++i)
        {
            static const project::InsertSlot emptyInsert {};
            const project::InsertSlot& docInsert = (std::size_t) i < track.inserts.size()
                                                       ? track.inserts[(std::size_t) i]
                                                       : emptyInsert;
            row.inserts[i].type = docInsert.type;
            for (int p = 0; p < kInsertParamCount; ++p)
                row.inserts[i].params[p] = docInsert.params[p];
        }
    }
    feed.masterLevel = doc.master.level;
    for (int i = 0; i < kMaxMasterInserts; ++i)
    {
        feed.masterInserts[i].type = doc.master.inserts[i].type;
        for (int p = 0; p < kInsertParamCount; ++p)
            feed.masterInserts[i].params[p] = doc.master.inserts[i].params[p];
    }
}

//==============================================================================
// Story 14 (AD-4/AD-22/AD-24): the clip layer's engine-thread machinery. The
// engine SCHEDULES every launch/stop/follow/arrangement boundary from sample
// position (the story-10 scheduleNextBarLaunch math — the UI never runs a
// competing clock or acts on a telemetry deadline) and applies each switch on
// the engine thread at the first loop pass past its boundary — the
// story-9/10 edit-latency class, documented: sample-grid-aligned events, one
// composite re-scope per switch, one buffer. The armed capture records
// applied LIVE/FOLLOW events with their bar index (the stopped transport
// records nothing; playback-sourced events are never re-captured, D3) and
// commits the arrangement as ONE undoable command on disarm/stop.
//==============================================================================


std::int64_t Engine::currentBarIndex (const RtTelemetryFrame& rt) const
{
    return barIndexAt (rtEffectivePlayhead (rt));
}

std::int64_t Engine::barIndexAt (std::int64_t transportSamples) const
{
    // Bar b starts at floor(4b · rateHz · 60000 / tempoMilliBpm) transport
    // samples — the 16th grid's bar line (sixteenthTime(16 b)), the
    // transport's integer bar grid (AD-4).
    const int rateHz = desired_.streamRateHz;
    const int tempo = desired_.tempoMilliBpm;
    if (rateHz <= 0 || tempo <= 0 || transportSamples < 0
        || transportSamples > seq::maxSafeGridPosition (tempo))
        return 0;
    return seq::sixteenthIndexAt (rateHz, tempo, transportSamples) / 16;
}

int Engine::findClipStateIndex (std::int64_t trackId) const
{
    for (int i = 0; i < clipStateCount_; ++i)
        if (clipStates_[i].trackId == trackId)
            return i;
    return -1;
}

int Engine::findOrAddClipState (std::int64_t trackId)
{
    const int existing = findClipStateIndex (trackId);
    if (existing >= 0)
        return existing;
    if (clipStateCount_ >= kMaxTracks)
    {
        // AD-5: a full table refuses visibly — never a silent drop.
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("engine: clip state refused for track ")
                               + juce::String ((juce::int64) trackId) + ": all "
                               + juce::String (kMaxTracks) + " state slots are in use");
        return -1;
    }
    const int index = clipStateCount_++;
    clipStates_[index] = ClipTrackState {};
    clipStates_[index].trackId = trackId;
    return index;
}

void Engine::queueClipPending (int slotIndex, std::int64_t clipId, std::int64_t bar, int source)
{
    auto& state = clipStates_[slotIndex];
    // The conflict rule as implemented (the source-priority form of AD-22):
    // a live command always replaces the pending (the user's latest intent);
    // an engine-internal walk/follow never clobbers a live pending (the
    // walker re-derives its diffs from the applied state each bar, so a
    // skipped diff re-applies at the next bar).
    if (state.pending && state.pendingSource == kClipSourceLive && source != kClipSourceLive)
        return;
    state.pending = true;
    state.pendingClipId = clipId;
    state.pendingBar = bar;
    state.pendingSource = source;
    dirty_ = true;
}

void Engine::applyClipPending (int slotIndex, std::int64_t currentBar)
{
    auto& state = clipStates_[slotIndex];
    if (! state.pending)
        return;
    const std::int64_t clipId = state.pendingClipId;
    const int source = state.pendingSource;
    // The swapped-out clip: whatever was active before this apply — a stop
    // command (clipId 0) ends it, and a swap (a launch onto a playing track)
    // ends it too; both are applied stops (D4 records both halves).
    const std::int64_t stoppedClipId = state.activeClipId;
    state.pending = false;
    state.pendingClipId = 0;
    state.pendingBar = 0;
    state.pendingSource = 0;
    state.activeClipId = clipId;
    state.launchBar = currentBar;
    state.liveLaunch = source != kClipSourceArrangement;
    // The follow target resolves AT LAUNCH (D3: the next non-empty slot in
    // the track's row, cyclic; a row whose only clip is itself follows to
    // none) — the pinned resolution the fire re-checks (a deleted target
    // refuses naming it and the playing clip continues).
    resolveFollowTarget (slotIndex);
    // The armed capture records applied LIVE/FOLLOW events (D4); the
    // playback-sourced events are never re-captured (D3). A swap applies
    // BOTH halves — the swapped-out clip's stop (its span closes at this
    // boundary) and the swapped-in clip's launch — so both record here; the
    // open-launch table stays one row per simultaneously-active clip.
    if (source != kClipSourceArrangement && sessionCaptureArmed_)
    {
        if (stoppedClipId != 0)
            recordSpanEvent (/*launch*/ false, stoppedClipId, currentBar);
        if (clipId != 0)
            recordSpanEvent (/*launch*/ true, clipId, currentBar);
    }
    seqDirty_ = true;   // the composite re-scopes from the boundary on (D1)
    dirty_ = true;
    services_.log (io::LogSeverity::info,
                   juce::String ("session: track ") + juce::String ((juce::int64) state.trackId)
                       + (clipId == 0 ? juce::String (" stopped at bar ") : juce::String (" launched clip ")
                                          + juce::String ((juce::int64) clipId) + juce::String (" at bar "))
                       + juce::String ((juce::int64) currentBar));
}

void Engine::resolveFollowTarget (int slotIndex)
{
    auto& state = clipStates_[slotIndex];
    state.followTargetId = 0;
    if (state.activeClipId == 0)
        return;
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    const project::Clip* clip = findClipById (doc, state.activeClipId);
    if (clip == nullptr || clip->follow != gc::core::kClipFollowNextInTrack)
        return;
    // The track's clips in id order (the row); the next one AFTER this clip,
    // cyclic — a row whose only clip is itself follows to none.
    std::int64_t ordered[kMaxClipsPerTrack] {};
    int count = 0;
    for (const auto& candidate : doc.clips)
        if (candidate.trackId == clip->trackId && count < kMaxClipsPerTrack)
            ordered[count++] = candidate.id;
    if (count <= 1)
        return;   // the only clip in the row follows to none
    int index = -1;
    for (int i = 0; i < count; ++i)
        if (ordered[i] == clip->id)
        {
            index = i;
            break;
        }
    if (index < 0)
        return;
    state.followTargetId = ordered[(index + 1) % count];
}

void Engine::scheduleFollowFor (int slotIndex, std::int64_t currentBar)
{
    auto& state = clipStates_[slotIndex];
    if (state.activeClipId == 0 || ! state.liveLaunch)
        return;   // follows fire only for LIVE launches (D3)
    if (state.followTargetId == 0 || state.pending)
        return;   // none resolved at launch, or a pending change owns the slot
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    const project::Clip* clip = findClipById (doc, state.activeClipId);
    if (clip == nullptr)
        return;   // the doc rebuild clears such states; defence in depth
    const std::int64_t fireBar = state.launchBar + (std::int64_t) clip->lengthBars;
    if (currentBar < fireBar)
        return;   // lengthBars have not elapsed from the launch yet
    // The fire: the target's launch through the same engine-internal path
    // (a minted sequence, recorded by an armed capture). A follow whose
    // target was deleted resolves to a refusal naming it; the playing clip
    // continues (D3).
    if (findClipById (doc, state.followTargetId) == nullptr)
    {
        noteEngineRefusal (RefusalCode::commandRefused,
                           juce::String ("session: the follow's target (clip id ")
                               + juce::String ((juce::int64) state.followTargetId)
                               + ") was removed; the playing clip (id "
                               + juce::String ((juce::int64) state.activeClipId) + ") continues");
        state.followTargetId = 0;   // the refusal resolves the follow (no re-fire loop)
        return;
    }
    queueClipPending (slotIndex, state.followTargetId, fireBar, kClipSourceFollow);
}

void Engine::walkArrangementSpans (std::int64_t curBar)
{
    if (! arrWalkValid_)
    {
        // On play/resume (or the toggle on) the set at the current bar
        // applies first (D5), then the walk continues.
        arrWalkValid_ = true;
        arrAppliedBar_ = curBar;
        applySpanSetAt (curBar);
        return;
    }
    while (arrAppliedBar_ < curBar)
    {
        ++arrAppliedBar_;
        applySpanSetAt (arrAppliedBar_);
    }
}

void Engine::applySpanSetAt (std::int64_t bar)
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    for (int i = 0; i < clipStateCount_; ++i)
    {
        auto& state = clipStates_[i];
        // The span set's active clip at `bar` for this track: the latest-
        // starting span covering it wins (the most recent launch; two spans
        // of the same clip are the same clip). A span naming a removed clip
        // is skipped, naming it (playback skips it, D5's refusal row).
        std::int64_t targetClipId = 0;
        std::int64_t bestStart = -1;
        for (const auto& span : doc.arrangement)
        {
            if (span.startBar > bar || span.endBar <= bar)
                continue;
            const project::Clip* clip = findClipById (doc, span.clipId);
            if (clip == nullptr)
            {
                // The orphan skip: refused ONCE per doc revision (the same
                // span would re-emit the refusal at every covered bar for
                // every track row — the churn drowns the log).
                if (! orphanSpanSkipLogged_)
                {
                    orphanSpanSkipLogged_ = true;
                    noteEngineRefusal (RefusalCode::commandRefused,
                                       juce::String ("session: the arrangement span names clip id ")
                                           + juce::String ((juce::int64) span.clipId)
                                           + ", which is not a doc clip; playback skips it");
                }
                continue;
            }
            if (clip->trackId != state.trackId)
                continue;
            if (span.startBar >= bestStart)
            {
                bestStart = span.startBar;
                targetClipId = span.clipId;
            }
        }
        if (targetClipId == state.activeClipId)
            continue;   // a re-launch of an active clip is an identity (D5)
        queueClipPending (i, targetClipId, bar, kClipSourceArrangement);
    }
}

void Engine::updateClipBoundaries()
{
    RtTelemetryFrame rt;
    if (! rtTelemetry_.read (rt))
        return;
    const bool playing = rt.playing;
    const std::int64_t curBar = currentBarIndex (rt);

    // The locate edge (AD-4's pending-boundary recompute): when a locate's
    // application reaches the telemetry (the anchor confirms), every queued
    // change re-anchors to the first bar boundary after the LOCATE POINT and
    // every active clip's follow schedule re-anchors to it (the musical
    // timeline jumped; the old bar indexes are stale). A boundary the restart
    // already passed mid-pull applies at the next engine pass (the
    // story-9/10 edit-latency class).
    // The locate edge: latched at the locate's drain (whatever the transport
    // was doing), consumed here — once. The re-anchor math is TARGET-based
    // (the locate target's bar + 1), so firing at the drain pass — before
    // the RT applies the locate — is correct.
    const bool locateLanded = locateEdgeArmed_;
    locateEdgeArmed_ = false;
    std::int64_t locateTargetBar = 0;

    // The per-track state rows exist for every doc track (the walk and the
    // follow scheduler iterate them; a track the user has not commanded yet
    // gets its row here — bounded by kMaxTracks, AD-5).
    {
        const auto& docTracks = controller_.doc().tracks;   // engine thread only (AD-3)
        for (const auto& track : docTracks)
            findOrAddClipState (track.id);
    }
    if (locateLanded)
    {
        // The timeline jumped (AD-4's pending-boundary recompute): every
        // queued change re-anchors to the first bar boundary after the
        // LOCATE POINT and every active clip's follow schedule re-anchors to
        // it. The walk's bookmark re-bases to the located bar and the
        // located bar's span set applies NOW (D5's "the set at the current
        // bar applies first" — the current bar IS the locate point); the
        // same-pass walk step is suppressed (its curBar is the STALE
        // playhead's bar — the RT applies the locate at the next buffer).
        locateTargetBar = barIndexAt (std::max<std::int64_t> (0, desired_.locateTargetSamples));
        for (int i = 0; i < clipStateCount_; ++i)
        {
            if (clipStates_[i].pending)
                clipStates_[i].pendingBar = locateTargetBar + 1;
            if (clipStates_[i].activeClipId != 0)
                clipStates_[i].launchBar = locateTargetBar;
        }
        arrWalkValid_ = true;
        arrAppliedBar_ = locateTargetBar;
        applySpanSetAt (locateTargetBar);
    }

    if (! playing)
    {
        // While the transport is stopped a queued change stays queued (D2) and
        // applies at the first bar boundary after play starts: a pending whose
        // boundary the stopped playhead passed (a mid-stop locate) re-anchors
        // one bar past the current bar. While PLAYING the pending applies at
        // its boundary (the apply phase below) — never re-anchored.
        for (int i = 0; i < clipStateCount_; ++i)
            if (clipStates_[i].pending && clipStates_[i].pendingBar <= curBar)
                clipStates_[i].pendingBar = curBar + 1;
        arrWalkValid_ = false;   // the resume re-applies the set at the current bar first (D5)
        syncSessionTakeHold();
        return;
    }

    // Phase A: the pendings whose boundary has arrived.
    for (int i = 0; i < clipStateCount_; ++i)
        if (clipStates_[i].pending && curBar >= clipStates_[i].pendingBar)
            applyClipPending (i, clipStates_[i].pendingBar);

    // Phase B: the follow scheduler (suppressed during arrangement playback —
    // the recorded spans are the truth, D3).
    if (! arrangementPlay_)
        for (int i = 0; i < clipStateCount_; ++i)
            scheduleFollowFor (i, curBar);

    // Phase C: the arrangement span walker (D5). Suppressed on the locate
    // edge's pass — the edge already applied the located bar's set (the
    // pass's curBar is the STALE playhead's bar; the step loop would walk
    // the wrong bars).
    if (arrangementPlay_ && ! locateLanded)
        walkArrangementSpans (curBar);

    // Phase A again: a same-pass queue lands at the current bar.
    for (int i = 0; i < clipStateCount_; ++i)
        if (clipStates_[i].pending && curBar >= clipStates_[i].pendingBar)
            applyClipPending (i, clipStates_[i].pendingBar);

    syncSessionTakeHold();
}

void Engine::recordSpanEvent (bool launch, std::int64_t clipId, std::int64_t bar)
{
    // D4: the armed capture records every APPLIED live/follow launch and
    // stop with its bar index; the take table is bounded — full = further
    // events dropped with a counted refusal naming the numbers (the
    // story-10 recorded-hit-ring pattern).
    if (launch)
    {
        // S4: a launch at/after the timeline's end can never produce a legal
        // span — count it and skip (the stop path below clamps at commit).
        if (bar >= gc::core::kMaxArrangementBars)
        {
            noteSpanTakeDrop ("passed the timeline's end at bar " + juce::String ((juce::int64) bar));
            return;
        }
        if (openSpanLaunchCount_ >= kMaxClipsTotal)
        {
            noteSpanTakeDrop ("is full (" + juce::String (kMaxClipsTotal) + " open launches)");
            return;
        }
        openSpanLaunches_[openSpanLaunchCount_++] = OpenSpanLaunch { clipId, bar };
        syncSessionTakeHold();
        return;
    }
    // The stop: close the clip's open launch into [launchBar, stopBar). A
    // launch always occupies at least its launch bar (a same-bar stop closes
    // at launchBar + 1 — the span stays valid, endBar > startBar).
    for (int i = 0; i < openSpanLaunchCount_; ++i)
    {
        if (openSpanLaunches_[i].clipId != clipId)
            continue;
        const std::int64_t startBar = openSpanLaunches_[i].launchBar;
        const std::int64_t endBar = std::max (bar, startBar + 1);
        openSpanLaunches_[i] = openSpanLaunches_[openSpanLaunchCount_ - 1];
        --openSpanLaunchCount_;
        if (takenSpanCount_ < kMaxArrangementSpans)
        {
            takenSpans_[takenSpanCount_] = project::ArrangementSpan { clipId, (int) startBar, (int) endBar };
            ++takenSpanCount_;
        }
        else
            noteSpanTakeDrop ("is full (" + juce::String (kMaxArrangementSpans) + " spans)");
        syncSessionTakeHold();
        return;
    }
    // A stop with no open launch: nothing to close (the clip launched before
    // the arm — its span is not part of this take).
}

void Engine::noteSpanTakeDrop (const juce::String& why)
{
    ++droppedSpanEvents_;
    if (spanTakeDropLogged_)
        return;
    spanTakeDropLogged_ = true;
    noteEngineRefusal (RefusalCode::commandRefused,
                       juce::String ("session: the capture take ") + why + " ("
                           + juce::String (droppedSpanEvents_) + " dropped so far)");
}

std::vector<project::ArrangementSpan>
Engine::sanitizeArrangementTake (const std::vector<project::ArrangementSpan>& spans, ArrangeTakeTrim& trim)
{
    // S4: keep what fits the arrangement timeline. A span starting past the
    // end cannot be placed; an overrunning end clamps to the last bar. A
    // malformed span (endBar <= startBar) is left for the command validator
    // to refuse — the sanitizer only bounds the timeline.
    std::vector<project::ArrangementSpan> out;
    out.reserve (spans.size());
    for (const auto& span : spans)
    {
        if (span.startBar >= (int) gc::core::kMaxArrangementBars)
        {
            ++trim.droppedSpans;
            continue;
        }
        auto kept = span;
        if (kept.endBar > (int) gc::core::kMaxArrangementBars)
        {
            kept.endBar = (int) gc::core::kMaxArrangementBars;
            ++trim.clampedSpans;
        }
        out.push_back (kept);
    }
    return out;
}

void Engine::commitArrangementTake()
{
    // The open launches close at the current bar (the disarm/stop boundary;
    // an open launch closes at the current bar, D4).
    RtTelemetryFrame rt;
    std::int64_t bar = 0;
    if (rtTelemetry_.read (rt))
        bar = currentBarIndex (rt);
    while (openSpanLaunchCount_ > 0)
    {
        const OpenSpanLaunch open = openSpanLaunches_[--openSpanLaunchCount_];
        const std::int64_t endBar = std::max (bar, open.launchBar + 1);
        if (takenSpanCount_ < kMaxArrangementSpans)
        {
            takenSpans_[takenSpanCount_] = project::ArrangementSpan { open.clipId, (int) open.launchBar, (int) endBar };
            ++takenSpanCount_;
        }
        else
            ++droppedSpanEvents_;
    }

    // S4: the take is sanitized against the arrangement timeline BEFORE the
    // state-equivalent filter (a clamped span may already be in the doc).
    std::vector<project::ArrangementSpan> taken;
    taken.reserve ((std::size_t) takenSpanCount_);
    for (int i = 0; i < takenSpanCount_; ++i)
        taken.push_back (takenSpans_[i]);
    ArrangeTakeTrim trim;
    const auto sanitized = sanitizeArrangementTake (taken, trim);
    if (trim.droppedSpans > 0 || trim.clampedSpans > 0)
        services_.log (io::LogSeverity::info,
                       juce::String ("session: the take ran past the timeline's end (bar ")
                           + juce::String ((juce::int64) gc::core::kMaxArrangementBars) + "): "
                           + juce::String (trim.droppedSpans) + " span(s) dropped, "
                           + juce::String (trim.clampedSpans) + " clamped");

    // The state-equivalent spans: a span the doc ALREADY carries identically
    // (an undone take's re-capture) drops from the take — pushing it would
    // refuse the WHOLE commit all-or-nothing and discard every captured
    // span. Duplicates BETWEEN take spans stay the command's refusal.
    std::vector<project::ArrangementSpan> spans;
    int alreadyCaptured = 0;
    {
        const auto& doc = controller_.doc();   // engine thread only (AD-3)
        for (const auto& candidate : sanitized)
        {
            bool exists = false;
            for (const auto& existing : doc.arrangement)
                if (existing == candidate)
                {
                    exists = true;
                    break;
                }
            if (exists)
            {
                ++alreadyCaptured;
                continue;
            }
            spans.push_back (candidate);
        }
    }
    if (alreadyCaptured > 0)
        services_.log (io::LogSeverity::info,
                       juce::String ("session: ") + juce::String (alreadyCaptured)
                           + " span(s) already in the arrangement (state-equivalent) — dropped from the take");
    if (spans.empty())
    {
        // An empty take: nothing to commit, no undo entry — the capture
        // session simply ends (the commitTake pattern). A take that was lost
        // to the timeline trim states that in telemetry (S4) — otherwise the
        // silence would read as a successful capture.
        if (trim.droppedSpans > 0 || droppedSpanEvents_ > 0)
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("engine: the arrangement take: nothing committed (")
                                   + juce::String (juce::jmax (trim.droppedSpans, droppedSpanEvents_))
                                   + " event(s) dropped - past the timeline's end or over the take table's limit)");
        droppedSpanEvents_ = 0;
        spanTakeDropLogged_ = false;
        syncSessionTakeHold();
        return;
    }

    const int capturedCount = (int) spans.size();
    auto command = std::make_unique<undo::CommitArrangementCommand> (std::move (spans));
    if (auto result = controller_.undo().push (std::move (command)); ! result.ok)
    {
        // The all-or-nothing refusal (the span budget, a drifted pre-state)
        // surfaces with its numbers in telemetry AND the log — the take is
        // discarded either way: the capture session is over.
        const juce::String reason = "engine: the arrangement commit was refused: " + result.reason;
        noteEngineRefusal (RefusalCode::commandRefused, reason, reason.toRawUTF8());
    }
    else
    {
        services_.log (io::LogSeverity::info,
                       juce::String ("session: the take committed as ONE undoable command (")
                           + juce::String (capturedCount) + " span(s) captured"
                           + (droppedSpanEvents_ > 0
                                  ? juce::String (", ") + juce::String (droppedSpanEvents_) + " dropped"
                                  : juce::String(""))
                           + ")");
    }
    takenSpanCount_ = 0;
    openSpanLaunchCount_ = 0;
    droppedSpanEvents_ = 0;
    spanTakeDropLogged_ = false;
    syncSessionTakeHold();
}

void Engine::syncSessionTakeHold()
{
    // The AD-17 gate: the armed capture holds while it is RECORDING or while
    // a take with content awaits its commit (the capture-take pattern —
    // autosave never lands mid-take).
    const bool shouldBeHeld = takenSpanCount_ > 0 || openSpanLaunchCount_ > 0
                                  || (sessionCaptureArmed_ && rtPlayingNow());
    if (shouldBeHeld == sessionHoldActive_)
        return;
    auto& gate = controller_.undo().gate();
    if (shouldBeHeld)
    {
        gate.beginHold (undo::QuiescenceGate::HoldReason::capturePending);
        sessionHoldActive_ = true;
    }
    else
    {
        gate.endHold();
        sessionHoldActive_ = false;
    }
}

void Engine::rebuildClipStatesFromDoc()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    // The removed tracks' states prune (the doc rebuild is the one sweep that
    // knows the live id set — the trackFlags pruning pattern).
    for (int i = clipStateCount_ - 1; i >= 0; --i)
    {
        bool known = false;
        for (const auto& track : doc.tracks)
            if (track.id == clipStates_[i].trackId)
            {
                known = true;
                break;
            }
        if (! known)
        {
            const int last = --clipStateCount_;
            clipStates_[i] = clipStates_[last];
            clipStates_[last] = ClipTrackState {};
        }
    }
    for (int i = 0; i < clipStateCount_; ++i)
    {
        auto& state = clipStates_[i];
        if (state.pending)
        {
            bool known = state.pendingClipId == 0;
            for (const auto& clip : doc.clips)
                if (clip.id == state.pendingClipId)
                {
                    known = true;
                    break;
                }
            if (! known)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("session: the queued clip change for track ")
                                       + juce::String ((juce::int64) state.trackId) + " was dropped: clip id "
                                       + juce::String ((juce::int64) state.pendingClipId)
                                       + " is no longer a doc clip");
                state.pending = false;
                state.pendingClipId = 0;
                state.pendingBar = 0;
                state.pendingSource = 0;
            }
        }
        if (state.activeClipId != 0)
        {
            bool known = false;
            for (const auto& clip : doc.clips)
                if (clip.id == state.activeClipId)
                {
                    known = true;
                    break;
                }
            if (! known)
            {
                noteEngineRefusal (RefusalCode::commandRefused,
                                   juce::String ("session: the playing clip (id ")
                                       + juce::String ((juce::int64) state.activeClipId) + ") on track "
                                       + juce::String ((juce::int64) state.trackId)
                                       + " was removed; the track reverts to its base rows");
                state.activeClipId = 0;
                state.launchBar = 0;
                state.liveLaunch = false;
                state.followTargetId = 0;
                seqDirty_ = true;   // the composite re-scopes (the base rows return, D9)
            }
        }
    }
    // The take table stays honest about what it recorded: an open launch or a
    // taken span naming a removed clip drops (a committed span naming a
    // removed clip would be refused at the commit anyway).
    for (int i = openSpanLaunchCount_ - 1; i >= 0; --i)
    {
        if (findClipById (doc, openSpanLaunches_[i].clipId) != nullptr)
            continue;
        openSpanLaunches_[i] = openSpanLaunches_[openSpanLaunchCount_ - 1];
        --openSpanLaunchCount_;
    }
    for (int i = 0; i < takenSpanCount_;)
    {
        if (findClipById (doc, takenSpans_[i].clipId) != nullptr)
        {
            ++i;
            continue;
        }
        takenSpans_[i] = takenSpans_[takenSpanCount_ - 1];
        --takenSpanCount_;
    }
    // The orphan-span skip's latch resets with the doc: a revision may have
    // removed the orphan (the next one re-emits the refusal once).
    orphanSpanSkipLogged_ = false;
    dirty_ = true;
}

bool Engine::buildCompositePattern()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    bool anyActive = false;
    for (int i = 0; i < clipStateCount_; ++i)
        if (clipStates_[i].activeClipId != 0)
        {
            anyActive = true;
            break;
        }
    if (! anyActive)
        return false;   // the global pattern resolves verbatim (the golden unchanged)

    compositePattern_ = doc.pattern;   // the ONE pattern's length/swing/seed grid (D1)
    for (int i = 0; i < clipStateCount_; ++i)
    {
        const auto& state = clipStates_[i];
        if (state.activeClipId == 0)
            continue;
        const project::Clip* clip = findClipById (doc, state.activeClipId);
        if (clip == nullptr)
            continue;   // the doc rebuild clears such states; defence in depth
        // The active clip's steps replace its captured pads' rows (later
        // tracks overwrite shared pads — a pad routes to one track, but
        // routing changes between captures can share pads).
        for (std::size_t s = 0; s < compositePattern_.steps.size();)
        {
            const int padId = compositePattern_.steps[(std::size_t) s].bank * kPadsPerBank
                                  + compositePattern_.steps[(std::size_t) s].pad;
            bool captured = false;
            for (const int pad : clip->pads)
                if (pad == padId)
                {
                    captured = true;
                    break;
                }
            if (captured)
                compositePattern_.steps.erase (compositePattern_.steps.begin() + s);
            else
                ++s;
        }
        for (const auto& step : clip->steps)
            compositePattern_.steps.push_back (step);
    }
    return true;
}

void Engine::refreshSessionFeed()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    auto& feed = desired_.sessionFeed;
    feed.docRevision = controller_.undo().revision();
    feed.captureArmed = sessionCaptureArmed_;
    feed.captureActive = sessionCaptureArmed_ && rtPlayingNow();
    feed.droppedSpanEvents = droppedSpanEvents_;
    feed.trackCount = 0;
    for (const auto& track : doc.tracks)
    {
        if (feed.trackCount >= kMaxTracks)
            break;
        auto& row = feed.tracks[(std::size_t) feed.trackCount++];
        row.trackId = track.id;
        copyFixedName (row.name, sizeof (row.name), track.name);
        const int slot = findClipStateIndex (track.id);
        row.activeClipId = slot >= 0 ? clipStates_[(std::size_t) slot].activeClipId : 0;
        const bool pendingStop = slot >= 0 && clipStates_[(std::size_t) slot].pending
                                     && clipStates_[(std::size_t) slot].pendingClipId == 0;
        const std::int64_t pendingLaunchClipId = slot >= 0 && clipStates_[(std::size_t) slot].pending
                                                                     && clipStates_[(std::size_t) slot].pendingClipId != 0
                                                     ? clipStates_[(std::size_t) slot].pendingClipId
                                                     : 0;
        // The track's clips in id order → the mock's 6 slots (empty slot =
        // clip id 0; every slot past the clip count zeroes).
        int slotIndex = 0;
        for (const auto& clip : doc.clips)
        {
            if (clip.trackId != track.id || slotIndex >= kMaxClipsPerTrack)
                continue;
            auto& cell = row.slots[(std::size_t) slotIndex++];
            cell.clipId = clip.id;
            copyFixedName (cell.name, sizeof (cell.name), clip.name);
            cell.lengthBars = clip.lengthBars;
            cell.follow = clip.follow;
            // The display's follow target (the next non-empty slot in the
            // row, cyclic — recomputed per refresh; the SCHEDULE pins its own
            // resolution at launch).
            cell.followTargetId = 0;
            if (clip.follow == gc::core::kClipFollowNextInTrack)
            {
                std::int64_t ordered[kMaxClipsPerTrack] {};
                int count = 0;
                for (const auto& candidate : doc.clips)
                    if (candidate.trackId == clip.trackId && count < kMaxClipsPerTrack)
                        ordered[count++] = candidate.id;
                if (count > 1)
                {
                    int index = -1;
                    for (int c = 0; c < count; ++c)
                        if (ordered[c] == clip.id)
                        {
                            index = c;
                            break;
                        }
                    if (index >= 0)
                        cell.followTargetId = ordered[(index + 1) % count];
                }
            }
            // The outlines derive from the commanded overlay (AD-24/D2): the
            // pending change's affected slot reads queued (the wait shows
            // honestly); the active clip reads playing (a swap keeps the old
            // clip reading playing until the boundary).
            if (pendingLaunchClipId == clip.id || (pendingStop && row.activeClipId == clip.id))
                cell.state = 1;
            else if (pendingLaunchClipId != 0 && row.activeClipId == clip.id)
                cell.state = 2;
            else if (pendingLaunchClipId == 0 && ! pendingStop && row.activeClipId == clip.id)
                cell.state = 2;
            else
                cell.state = 0;
        }
        for (int s = slotIndex; s < kMaxClipsPerTrack; ++s)
            row.slots[(std::size_t) s] = SessionSlotRow {};
    }
    // The tail rows zero with the track count: a removed track's stale row
    // (its name especially) must not mark the shells' "Clip N" auto-name
    // indices taken.
    for (int t = feed.trackCount; t < kMaxTracks; ++t)
        feed.tracks[(std::size_t) t] = SessionTrackRow {};
}

void Engine::refreshArrangeFeed()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    auto& feed = desired_.arrangeFeed;
    feed.docRevision = controller_.undo().revision();
    feed.arrangementPlay = arrangementPlay_;
    feed.spanCount = 0;
    for (const auto& span : doc.arrangement)
    {
        if (feed.spanCount >= kMaxArrangementSpans)
            break;
        auto& row = feed.spans[(std::size_t) feed.spanCount++];
        row.clipId = span.clipId;
        row.startBar = span.startBar;
        row.endBar = span.endBar;
    }
    // Story 15 (AD-24): the audio regions ride the same doc mirror (the
    // overview's region lanes; the shells' peak cache overlays the peaks —
    // no decode on any UI thread, D7).
    feed.regionCount = 0;
    for (const auto& region : doc.regions)
    {
        if (feed.regionCount >= kMaxRegionsTotal)
            break;
        auto& row = feed.regions[(std::size_t) feed.regionCount++];
        row.regionId = region.id;
        row.trackId = region.trackId;
        copyFixedName (row.name, sizeof (row.name), region.name);
        row.startBar = region.startBar;
        row.lengthBars = region.lengthBars;
        row.loop = region.loop;
    }
    // The playhead bar (telemetry-derived; the UI never runs a competing
    // clock — AD-4).
    RtTelemetryFrame rt;
    if (rtTelemetry_.read (rt))
        feed.playheadBar = currentBarIndex (rt);
}

//==============================================================================
// Story 15 (AD-4/AD-6/AD-20/AD-24): the region streaming layer.
//==============================================================================

// The engine thread's per-revision derivation of each track's region rows —
// the ONE bar-grid helper (Transport::barStartSamples) re-derives every
// region's bounds (a tempo change re-derives on the next tick, D5), the
// version is the doc revision (an edit publishes new bounds; the streamers
// re-anchor on it — AD-20), and the cache paths resolve through the ONE
// importer's streamCachePathFor.
void Engine::refreshRegionRows()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    const int rateHz = desired_.streamRateHz;
    const int tempo = desired_.tempoMilliBpm;
    // Story 19 (CAP-11): the row version is a CONTENT hash of the region's
    // streaming bounds, NOT the global doc revision. With the doc revision, any
    // unrelated document change (a mix gesture, an undo/redo of a level) bumped
    // every region row's version, and the streamer treats a version change as a
    // bounds edit — re-anchoring its fill to the RT cursor and discarding the
    // ~1 s ahead-fill, which starved the RT and counted real underruns at each
    // command (the acceptance run). A content hash changes only when the
    // region's placement/trim/fades/loop actually change (including a tempo
    // re-derivation of the bar-grid bounds), so the AD-20 seam still fires on a
    // real edit and the fill is preserved across unrelated revisions.
    const std::int64_t barFrames = Transport::barLengthSamples (rateHz, tempo);

    for (int strip = 0; strip < kMaxTracks; ++strip)
        regionRowCount_[strip] = 0;
    if (barFrames <= 0)
        return;

    for (int t = 0; t < (int) doc.tracks.size() && t < kMaxTracks; ++t)
    {
        const auto& track = doc.tracks[(std::size_t) t];
        int count = 0;
        for (const auto& region : doc.regions)
        {
            if (region.trackId != track.id || count >= kMaxRegionsPerTrack)
                continue;
            auto& row = regionRows_[t][(std::size_t) count];
            row.regionId = region.id;
            row.trackId = track.id;
            row.startSample = Transport::barStartSamples (region.startBar, rateHz, tempo);
            row.endSample = row.startSample + (std::int64_t) region.lengthBars * barFrames;
            row.sourceOffsetFrames = region.sourceOffsetFrames;
            row.sourceLengthFrames = region.sourceLengthFrames;
            row.fadeInFrames = region.fadeInFrames;
            row.fadeOutFrames = region.fadeOutFrames;
            row.loop = region.loop;
            regionCachePaths_[t][(std::size_t) count] =
                project::Importer::streamCachePathFor (storeDirectory_, region.hashHex, rateHz);
            ++count;
        }
        // ONE version per TRACK — a FNV-1a over this track's region bounds.
        // Every row AND the silence blocks share it (TrackStreamer's
        // trackVersion = rows[0].version), so crossing in and out of a region is
        // seam-free (D5). Using the global doc revision here made any unrelated
        // change (a mix gesture, an undo/redo) bump the version and force the
        // streamer to re-anchor — discarding the ahead-fill and starving the RT
        // (the story-19 acceptance drops). A per-track bounds hash changes only
        // when this track's placement/trim/fades/loop actually change (including
        // a tempo re-derivation of the bar-grid bounds), so a real edit still
        // seams (AD-20) and unrelated revisions leave the fill intact.
        std::uint32_t h = 2166136261u;
        const auto mixHash = [&h] (std::uint64_t v)
        {
            for (int i = 0; i < 8; ++i)
            {
                h = (h ^ (std::uint32_t) (v & 0xffu)) * 16777619u;
                v >>= 8;
            }
        };
        for (int r = 0; r < count; ++r)
        {
            const auto& rr = regionRows_[t][(std::size_t) r];
            mixHash ((std::uint64_t) rr.regionId);
            mixHash ((std::uint64_t) rr.startSample);
            mixHash ((std::uint64_t) rr.endSample);
            mixHash ((std::uint64_t) rr.sourceOffsetFrames);
            mixHash ((std::uint64_t) rr.sourceLengthFrames);
            mixHash ((std::uint64_t) rr.fadeInFrames);
            mixHash ((std::uint64_t) rr.fadeOutFrames);
            mixHash ((std::uint64_t) (std::int64_t) rr.loop);
        }
        const std::uint32_t trackHash = count > 0 ? (h != 0u ? h : 1u) : 0u;
        for (int r = 0; r < count; ++r)
            regionRows_[t][(std::size_t) r].version = trackHash;
        regionRowCount_[t] = count;
    }
}

// The engine-thread service walk (the 1 ms poll): each live track's streamer
// fills its preallocated ring ahead of the RT cursor from the canonical
// caches through the file port. The honest playhead anchors the fill while
// the transport is stopped (a locate's target while its application is
// pending — the capture-schedule discipline).
void Engine::serviceStreamers()
{
    RtTelemetryFrame rt;
    const bool haveRt = rtTelemetry_.read (rt);
    const std::int64_t playhead = haveRt ? rtEffectivePlayhead (rt) : 0;
    for (int strip = 0; strip < kMaxTracks; ++strip)
    {
        if (strip >= desired_.stripCount)
        {
            streamers_[strip].retire (storeFs_);
            lastMissingRegion_[strip] = 0;   // the latch clears with the retire (a re-add re-names)
            continue;
        }
        streamers_[strip].service (storeFs_,
                                   regionCachePaths_[strip], regionRows_[strip], regionRowCount_[strip],
                                   playhead,
                                   desired_.streamRateHz, desired_.tempoMilliBpm);
        // D12: a missing cache is a NAMED refusal (once per region) — the track
        // stays silent with the stream state carrying it; never a silent gap.
        const auto row = streamers_[strip].stateRow (0);
        if (row.state == StreamState::missing && row.activeRegionId != 0
            && row.activeRegionId != lastMissingRegion_[strip])
        {
            lastMissingRegion_[strip] = row.activeRegionId;
            noteEngineRefusal (RefusalCode::commandRefused,
                               juce::String ("stream: the stream cache for region id ")
                                   + juce::String ((juce::int64) row.activeRegionId)
                                   + " is missing — the track stays silent until the cache is prepared",
                               juce::String (row.activeRegionId).toRawUTF8());
        }
        else if (row.state == StreamState::ready)
            lastMissingRegion_[strip] = 0;
    }
    // The feed mirrors the streamers' honest state every loop (the publish
    // copies it; the pull-driver's reads see the current state).
    refreshTrackAudioFeed();
}

// A transport op (play/stop/locate) re-anchors every streamer's reads (the
// story-14 locate discipline — the reads re-issue from the validated cursor).
void Engine::reanchorStreamers()
{
    for (auto& streamer : streamers_)
        streamer.reanchor();
}

// The per-track audio feed's one copy (the streamers' honest state + the
// playhead bar — AD-24).
void Engine::refreshTrackAudioFeed()
{
    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    RtTelemetryFrame rt;
    std::int64_t playheadBar = 0;
    if (rtTelemetry_.read (rt))
        playheadBar = currentBarIndex (rt);
    auto& feed = desired_.trackAudioFeed;
    feed.trackCount = 0;
    for (int strip = 0; strip < kMaxTracks; ++strip)
    {
        if (strip >= (int) doc.tracks.size())
            break;
        feed.tracks[(std::size_t) feed.trackCount] =
            streamers_[strip].stateRow (playheadBar);
        feed.tracks[(std::size_t) feed.trackCount].trackId = doc.tracks[(std::size_t) strip].id;
        ++feed.trackCount;
    }
}

bool Engine::drainHydrateRequests()
{
    HydrateRequest request;
    bool acted = false;
    bool hydratedSomething = false;
    while (hydrateRequests_.pop (request))
    {
        acted = true;
        if (hydrateHash (request.hashHex))   // success maps the entry; dirty publishes it to the RT
            hydratedSomething = true;
    }
    if (hydratedSomething)
        // A request-driven hydration must reach the RT through the PROGRAM
        // rows too: the rows' entry pointers are rebuilt from the pool here, so
        // the pended hit's re-resolve at the next boundary finds the entry (the
        // story-7 promise: "the voice starts at the boundary after that
        // publish" — the plain path's poolMap delivered it, the program rows
        // needed this rebuild).
        rebuildProgramsFromDoc();
    if (acted)
        dirty_ = true;
    return acted;
}

bool Engine::hydrateHash (const char* hashHex)
{
    if (pool_.hydrate (storeFs_, storeDirectory_, juce::String (hashHex), desired_.streamRateHz).ok)
        return true;
    // hydrate() already built the full visible reason; the telemetry slot names
    // the hash (the UI materialises the string from it — never on RT).
    noteEngineRefusal (RefusalCode::hydrationFailed,
                       "sample pool hydration of '" + juce::String (hashHex) + "' failed (see the pool's refusal reason)",
                       hashHex);
    return false;
}

void Engine::noteEngineRefusal (RefusalCode code, const juce::String& reason, const char* detail)
{
    ++refusalStamp_;
    lastRefusal_ = Refusal {};
    lastRefusal_.code = code;
    lastRefusal_.stamp = refusalStamp_;
    lastRefusal_.setDetail (detail != nullptr ? detail : "");
    dirty_ = true;
    services_.log (io::LogSeverity::warning, reason);
}

void Engine::publishSnapshot()
{
    auto& snapshot = exchange_.staging();
    // Story 14: the Session/Arrange feeds refresh at every publish — the
    // engine-state parts (the outlines, the capture/arrangement-play flags)
    // move with commands and boundaries, not only with doc revisions.
    refreshSessionFeed();
    refreshArrangeFeed();
    snapshot.generation = ++generation_;
    snapshot.tempoMilliBpm = desired_.tempoMilliBpm;
    snapshot.streamRateHz = desired_.streamRateHz;
    snapshot.metronomeEnabled = desired_.metronomeEnabled;
    snapshot.opPlaySeq = desired_.opPlaySeq;
    snapshot.opStopSeq = desired_.opStopSeq;
    snapshot.opLocateSeq = desired_.opLocateSeq;
    snapshot.locateTargetSamples = desired_.locateTargetSamples;
    snapshot.stripCount = desired_.stripCount;
    for (int i = 0; i < desired_.stripCount; ++i)
        snapshot.strips[i] = desired_.strips[i];
    snapshot.trackFlags = desired_.trackFlags;   // story 13: the D4 masks' exchanged copy
    snapshot.master = desired_.master;           // story 13: the D6 master block
    snapshot.padMuteMask = desired_.padMuteMask;   // story 6: the RT enforces against this mask
    snapshot.muteGroupMask = desired_.muteGroupMask;   // story 7: the RT enforces against this mask
    for (int padId = 0; padId < kPadCount; ++padId)
        snapshot.programs[padId] = desired_.programs[padId];
    snapshot.seqWindow = desired_.seqWindow;   // story 9: the resolved events the RT consumes (AD-15)
    // Story 10: the capture schedule (the RT executes the boundary), the
    // note-repeat resolved events and the mirrors' pattern feed.
    snapshot.capturePhase = capturePhase_;
    snapshot.capturePending = capturePending_;
    snapshot.captureWithPlay = captureWithPlay_;
    snapshot.captureStartStream = captureStartStream_;
    snapshot.captureStartTransport = captureStartTransport_;
    snapshot.countInClickCount = countInClickCount_;
    for (int i = 0; i < countInClickCount_; ++i)
        snapshot.countInClicks[i] = countInClicks_[i];
    snapshot.repeatWindow = desired_.repeatWindow;
    snapshot.patternFeed = desired_.patternFeed;
    // Story 14 (AD-24): the Session/Arrange panes' feeds ride the same
    // one-home exchange (the publish is an index swap — the RT reads none of
    // it).
    snapshot.sessionFeed = desired_.sessionFeed;
    snapshot.arrangeFeed = desired_.arrangeFeed;
    // Story 15 (AD-24): the per-track audio feed rides the same one-home
    // exchange (the publish is an index swap — the RT reads none of it).
    snapshot.trackAudioFeed = desired_.trackAudioFeed;
    // Story 11 (AD-21/AD-22/AD-24): the gate the RT evaluates per buffer (and
    // the shells observe through telemetry), plus the pending audition-stop
    // request's watermark + hash.
    snapshot.micCaptureAllowed = desired_.micCaptureAllowed;
    snapshot.micCaptureGateGeneration = desired_.micCaptureGateGeneration;
    // Story 18 (AD-12/AD-21): the playback-only mode the RT evaluates per
    // buffer (performance ingress drop + note-repeat suppression).
    snapshot.playbackOnly = desired_.playbackOnly;
    snapshot.playbackOnlyGeneration = desired_.playbackOnlyGeneration;
    snapshot.stopHashSeq = desired_.stopHashSeq;
    copyHashHex (snapshot.stopHashHex, desired_.stopHashHex);
    snapshot.voiceCutSeq = desired_.voiceCutSeq;   // story 22: the project-reset voice cut

    // Live gesture previews sit on top of the doc's values until the committed
    // command lands (the revision clears them — AD-10).
    for (const auto& preview : previews_)
    {
        if (! preview.active)
            continue;
        for (int i = 0; i < snapshot.stripCount; ++i)
        {
            if (snapshot.strips[i].trackId != preview.trackId)
                continue;
            // ONE field per drag cell: the sentinels (-1 level / -101 pan)
            // leave the other field's doc value live (the doc row is the base).
            const auto& doc = controller_.doc();
            for (const auto& track : doc.tracks)
            {
                if (track.id != preview.trackId)
                    continue;
                const int level = preview.level >= 0 ? preview.level : track.level;
                const int pan = preview.pan >= -100 ? preview.pan : track.pan;
                const float levelGain = (float) level / 1000.0f;
                snapshot.strips[i].gainL = levelGain * panGainL (pan);
                snapshot.strips[i].gainR = levelGain * panGainR (pan);
                break;
            }
        }
    }

    // Story 13 (AD-10): the master level drag's preview (target kNoTrackId,
    // D6) sits on top of the doc's master gain until the command lands.
    for (const auto& preview : previews_)
        if (preview.active && preview.trackId == gc::core::kNoTrackId && preview.level >= 0)
            snapshot.master.gain = (float) preview.level / 1000.0f;

    // Story 13 (AD-10): the send drags preview the live send amounts (the doc
    // values are the base; the committed command clears the preview).
    for (const auto& preview : sendPreviews_)
    {
        if (! preview.active)
            continue;
        for (int i = 0; i < snapshot.stripCount; ++i)
        {
            if (snapshot.strips[i].trackId != preview.trackId)
                continue;
            for (int b = 0; b < kMaxSendBuses; ++b)
                snapshot.strips[i].sendGain[b] = b == preview.bus - 1
                                                    ? (float) preview.amount / 127.0f
                                                    : snapshot.strips[i].sendGain[b];
        }
    }

    // Story 13 (AD-10): the insert drags preview the live row — the doc row
    // (or the preview's type/parameter change) re-derives in the STAGING row
    // (the coefficients re-computed here on the engine thread; the preview's
    // type switch bumps the stamp so the RT resets the instance at the
    // boundary — never on a parameter drag). The master's slots preview with
    // the same slots (target kNoTrackId, D6).
    for (const auto& preview : insertPreviews_)
    {
        if (! preview.active)
            continue;
        const bool masterPreview = preview.target == gc::core::kNoTrackId;
        const auto& doc = controller_.doc();
        for (int i = 0; i < snapshot.stripCount && ! masterPreview; ++i)
        {
            if (snapshot.strips[i].trackId != preview.target)
                continue;
            // The doc row as the base (the preview carries ONE field's value).
            // A directly-constructed Track carries an EMPTY inserts vector —
            // its slots read as the empty default (the same rule
            // refreshMixerFeed applies; the loader fills the four rows).
            static const project::InsertSlot emptyInsert {};
            for (const auto& track : doc.tracks)
            {
                if (track.id != preview.target)
                    continue;
                SnapshotInsert previewRow = desired_.strips[i].inserts[preview.slot];
                const project::InsertSlot& docInsert = (std::size_t) preview.slot < track.inserts.size()
                                                           ? track.inserts[(std::size_t) preview.slot]
                                                           : emptyInsert;
                project::InsertSlot docRow = docInsert;
                applyInsertPreviewField (docRow, preview.paramId, preview.value);
                const SnapshotInsert stampBase = previewRow;
                deriveInsertRow (docRow, snapshot.streamRateHz, stampBase, previewRow);
                snapshot.strips[i].inserts[preview.slot] = previewRow;
            }
        }
        if (masterPreview)
        {
            SnapshotInsert previewRow = desired_.master.inserts[preview.slot];
            project::InsertSlot docRow = doc.master.inserts[preview.slot];
            applyInsertPreviewField (docRow, preview.paramId, preview.value);
            const SnapshotInsert stampBase = previewRow;
            deriveInsertRow (docRow, snapshot.streamRateHz, stampBase, previewRow);
            snapshot.master.inserts[preview.slot] = previewRow;
        }
    }

    // Story 7 (AD-10): the editor's live drags re-derive their layer's
    // playback data ON the engine thread at publish — the preview carries the
    // persisted integer value, the doc's layer record is the base, and the ONE
    // derivation fills the staging row. The preview's slot is moot if the pad
    // carries no doc program (the drag's target vanished).
    // Story 12: the melodic card's drags join the SAME slot table and the
    // SAME preview path — the shared filter/env fields (param ids 14..20)
    // and the zone fields (21..27) re-derive the touched ZONE row (the layer
    // row's twin; a preview never changes the zone's hash).
    for (const auto& preview : layerPreviews_)
    {
        if (! preview.active)
            continue;
        const auto& doc = controller_.doc();
        const project::PadProgram* docProgram = nullptr;
        for (const auto& program : doc.pads)
            if (program.bank == preview.padId / kPadsPerBank && program.pad == preview.padId % kPadsPerBank)
            {
                docProgram = &program;
                break;
            }
        if (docProgram == nullptr)
            continue;

        const bool melodicPreview = preview.paramId >= 14 && preview.paramId <= 27;
        if (melodicPreview)
        {
            if (docProgram->kind != gc::core::kPadProgramKindMelodic)
                continue;   // the drag's target vanished (or the kind changed): nothing to preview

            const bool sharedPreview = preview.paramId >= 14 && preview.paramId <= 20;
            if (sharedPreview)
            {
                // The SHARED card's fields live at the program level: the
                // preview re-derives EVERY zone row (the shared card edits
                // once for all zones — the derivation's per-row shape is the
                // voice's read path; never a zone-indexed write with the
                // layer slot's -1).
                project::PadProgram previewProgram = *docProgram;
                switch (preview.paramId)
                {
                    case 14: previewProgram.sharedFilterType = preview.value; break;
                    case 15: previewProgram.sharedFilterCutoffStep = preview.value; break;
                    case 16: previewProgram.sharedFilterResonance = preview.value; break;
                    case 17: previewProgram.sharedEnvAttackMs = preview.value; break;
                    case 18: previewProgram.sharedEnvDecayMs = preview.value; break;
                    case 19: previewProgram.sharedEnvSustain = preview.value; break;
                    case 20: previewProgram.sharedEnvReleaseMs = preview.value; break;
                    default: continue;   // an unknown parameter previews nothing
                }
                const int zoneRows = (int) std::min<std::size_t> (docProgram->zones.size(), (std::size_t) kMaxInstrumentZones);
                for (int z = 0; z < zoneRows; ++z)
                {
                    // The zone rows' pool pointers are the desired rows' (a
                    // preview never changes a zone's hash).
                    const SamplePool::Entry* zoneEntry = desired_.programs[preview.padId].zones[(std::size_t) z].entry;
                    computeZoneDerived (docProgram->zones[(std::size_t) z], previewProgram, snapshot.streamRateHz, zoneEntry,
                                        snapshot.programs[preview.padId].zones[(std::size_t) z]);
                    snapshot.programs[preview.padId].zones[(std::size_t) z].entry = zoneEntry;
                }
                continue;
            }

            // The ZONE fields (21..27): the touched zone row only (the layer
            // slot is the zone index — the existing bounds checks).
            if (preview.layerIndex >= (int) docProgram->zones.size()
                || preview.layerIndex >= kMaxInstrumentZones)
                continue;
            project::InstrumentZone previewZone = docProgram->zones[(std::size_t) preview.layerIndex];
            project::PadProgram previewProgram = *docProgram;
            switch (preview.paramId)
            {
                case 21: previewZone.keyLow = preview.value; break;
                case 22: previewZone.keyHigh = preview.value; break;
                case 23: previewZone.bandLow = preview.value; break;
                case 24: previewZone.bandHigh = preview.value; break;
                case 25: previewZone.tune = preview.value; break;
                case 26: previewZone.loopStart = preview.value; break;
                case 27: previewZone.loopEnd = preview.value; break;
                default: continue;   // an unknown parameter previews nothing
            }
            // The zone row's pool pointer is the desired row's (a preview
            // never changes the zone's hash, so the entry is unchanged).
            const SamplePool::Entry* zoneEntry = desired_.programs[preview.padId].zones[(std::size_t) preview.layerIndex].entry;
            computeZoneDerived (previewZone, previewProgram, snapshot.streamRateHz, zoneEntry,
                                snapshot.programs[preview.padId].zones[(std::size_t) preview.layerIndex]);
            snapshot.programs[preview.padId].zones[(std::size_t) preview.layerIndex].entry = zoneEntry;
            continue;
        }

        if (preview.layerIndex >= (int) docProgram->layers.size()
            || preview.layerIndex >= kMaxLayersPerPad)
            continue;
        project::PadLayer previewLayer = docProgram->layers[(std::size_t) preview.layerIndex];
        switch (preview.paramId)
        {
            case 0:  previewLayer.level = preview.value; break;
            case 1:  previewLayer.pan = preview.value; break;
            case 2:  previewLayer.tune = preview.value; break;
            case 3:  previewLayer.filterType = preview.value; break;
            case 4:  previewLayer.filterCutoffStep = preview.value; break;
            case 5:  previewLayer.filterResonance = preview.value; break;
            case 6:  previewLayer.envAttackMs = preview.value; break;
            case 7:  previewLayer.envDecayMs = preview.value; break;
            case 8:  previewLayer.envSustain = preview.value; break;
            case 9:  previewLayer.envReleaseMs = preview.value; break;
            case 10: previewLayer.chokeGroup = preview.value; break;
            case 11: previewLayer.muteGroup = preview.value; break;
            case 12: previewLayer.bandLow = preview.value; break;
            case 13: previewLayer.bandHigh = preview.value; break;
            default: continue;   // an unknown parameter previews nothing
        }
        computeLayerDerived (previewLayer, snapshot.streamRateHz, snapshot.programs[preview.padId].layers[preview.layerIndex]);
        // A preview never changes the layer's hash, so the pool pointer is the
        // desired row's — restored after the derivation (the derivation only
        // fills the derived data).
        snapshot.programs[preview.padId].layers[preview.layerIndex].entry
            = desired_.programs[preview.padId].layers[preview.layerIndex].entry;
    }

    snapshot.appliedSequence = appliedSequence_;
    snapshot.refusalStamp = refusalStamp_;
    snapshot.refusal = lastRefusal_;
    snapshot.poolMapCount = pool_.fillMap (snapshot.poolMap, kMaxSamplePoolEntries);

    juce::ignoreUnused (exchange_.publish());
    dirty_ = false;
}

void Engine::publishEngineTelemetry()
{
    EngineTelemetryFrame frame;
    frame.lastAppliedSequence = appliedSequence_;
    frame.snapshotGeneration = generation_;
    frame.poolBytesUsed = pool_.bytesUsed();
    frame.poolEntriesHydrated = pool_.hydratedCount();
    frame.refusal = lastRefusal_;
    frame.padMuteMask = desired_.padMuteMask;   // story 6: the mute flag's UI home (AD-24)
    frame.muteGroupMask = desired_.muteGroupMask;   // story 7: the activity chips' UI home (AD-24)
    frame.tempoMilliBpm = desired_.tempoMilliBpm;   // reflected doc tempo (the transport's feed)
    frame.metronomeEnabled = desired_.metronomeEnabled;   // the metronome's target state (AD-22)
    // Story 10 (AD-22/AD-24): record arm, note repeat and the held-pad mask
    // (the padMuteSet pattern's reflected states) plus the pattern feed — the
    // shells' mirror re-sync source on a doc-revision change.
    frame.recordArmed = desired_.recordArmed;
    frame.noteRepeatEnabled = desired_.noteRepeatEnabled;
    frame.padHeldMask = desired_.padHeldMask;
    frame.docRevision = desired_.patternFeed.docRevision;
    frame.patternFeed = desired_.patternFeed;
    // Story 14 (AD-24): the Session/Arrange panes' feeds (the doc mirrors +
    // the engine's clip/capture/arrangement-play states).
    frame.sessionFeed = desired_.sessionFeed;
    frame.arrangeFeed = desired_.arrangeFeed;
    // Story 15 (AD-24/D12): the per-track audio feed (the stream states, the
    // active regions, the underrun counts).
    frame.trackAudioFeed = desired_.trackAudioFeed;
    // Story 13 (AD-24/D4/D6): the mixer's engine state + feed — the mute/solo
    // masks and the bounded MixerFeed (the strips/master/inserts; the Mix
    // pane, the strip routing rows and the program card's Out selector read
    // it). The feed is the one copy on the engine thread (the doc is the ONE
    // home; refreshMixerFeed fills it beside the pattern feed).
    frame.trackFlags = desired_.trackFlags;
    frame.mixerFeed = desired_.mixerFeed;
    // Story 11 (AD-21/AD-22/AD-24): the gate's reflected state + generation —
    // the shells' observation channel (a closing gate observed while a capture
    // runs finalises it; a generation already seen never re-finalises).
    frame.micCaptureAllowed = desired_.micCaptureAllowed;
    frame.micCaptureGateGeneration = desired_.micCaptureGateGeneration;
    // Story 18 (AD-12/AD-21/AD-24): the playback-only mode's reflected state
    // and generation — the transport strip's persistent warning feed.
    frame.playbackOnly = desired_.playbackOnly;
    frame.playbackOnlyGeneration = desired_.playbackOnlyGeneration;
    frame.resetGeneration = desired_.resetGeneration;   // story 22: the shells' post-reset re-seed trigger
    engineTelemetry_.publish (frame);
}

//==============================================================================
// RT side.
//==============================================================================

int Engine::findStripIndex (const EngineSnapshot& snapshot, std::int64_t trackId) noexcept
{
    for (int i = 0; i < snapshot.stripCount; ++i)
        if (snapshot.strips[i].trackId == trackId)
            return i;
    return -1;   // no strip (unknown or over-budget track): the voice routes straight to master
}

const SamplePool::Entry* Engine::findPoolEntry (const EngineSnapshot& snapshot, std::uint64_t hashKey) noexcept
{
    for (int i = 0; i < snapshot.poolMapCount; ++i)
        if (snapshot.poolMap[i].hashKey == hashKey)
            return snapshot.poolMap[i].entry;
    return nullptr;
}

void Engine::triggerPlainHit (const char* hashHex, std::int64_t trackId, int velocity, int padId,
                              std::int64_t captureStreamPosition, const EngineSnapshot& snapshot, std::int64_t boundary)
{
    const auto hashKey = fnv1a64 (hashHex);
    const auto* entry = findPoolEntry (snapshot, hashKey);
    if (entry == nullptr)
        return;   // callers ensure this is only reached with a hydrated entry

    // Story 6 (AD-22/AD-24): a muted pad's hit is dropped BY DESIGN — the mute
    // flag is the visible reason; no refusal stamp. New triggers on a muted pad
    // never start a voice.
    if (padId >= 0 && snapshot.padMuteMask.test (padId))
        return;

    if (! voices_.trigger (entry, velocity, findStripIndex (snapshot, trackId), padId))
    {
        // AD-5: over budget is refused with a visible reason — never a silent
        // drop or a steal; all active voices are unaffected.
        rtRefusal_.code = RefusalCode::voiceBudgetExhausted;
        rtRefusal_.stamp = ++rtRefusalStamp_;
        rtRefusal_.numberA = voices_.activeCount();
        rtRefusal_.numberB = padId >= 0 ? voices_.padVoiceCount (padId) : 0;
        rtRefusal_.setDetail ("");
        return;
    }

    // Story 6 (AD-4): the measured number. The consuming boundary is THIS
    // buffer's start; a capture stamped ahead of it is clamped to it (start
    // immediately — the documented clamp, no refusal), so the published delta
    // is never negative. A STALE stamp is not clamped: the hit still triggers
    // and its staleness — unbounded; the ring bounds waiting, not stamp age —
    // is exactly what the published delta shows (triage #10).
    //
    // Publication is for PAD hits only (triage #9): a hash-level hit (padId < 0)
    // carries no meaningful capture stamp, so it must never stomp the last pad
    // hit's measured delta — the value persists until the next pad-triggered
    // hit republishes it.
    if (padId >= 0)
    {
        const std::int64_t clampedCapture = std::min (captureStreamPosition, boundary);
        lastTriggerPadId_ = padId;
        lastTriggerDeltaSamples_ = boundary - clampedCapture;
        ++lastTriggerSequence_;   // the legs' observe-once key: one bump per publication
    }
}

//==============================================================================
// Story 7 (AD-18/AD-5): the ONE layered enforcement point. Order of record:
// pad mute → velocity-band selection → mute-group silence → the whole-hit
// hydration pend (bounded retry, re-resolved against the current snapshot) →
// the 64/32 whole-hit budget refusal (never a partial layer set, never a
// steal) → the choke cuts (before any new voice starts; a budget-refused hit
// cuts nothing) → one voice per sounding layer in doc order. Live and
// sequenced hits share this point (AD-18); an authored choke cut lands within
// one audio buffer.
//==============================================================================
// Story 12: the ordering is EXTENDED, never reordered — the selection stage
// (second) becomes kind-dependent. A melodic program (note >= 0) selects the
// ZONE: key containment + velocity band in doc order (overlapping ranges are
// legal — the first containing zone sounds), with the deterministic clamp for
// a note beyond every zone (the nearest boundary key, ties by lowest zone
// index); a drum program selects the velocity BAND exactly as before (the
// note is ignored — a drum hit's note is the sentinel). Melodic zones have no
// choke/mute groups (drum-only): the group stages pass through. One note = ONE
// voice (the melodic soundingCount is 1), inside the same 64/32 whole-hit
// budget.
//==============================================================================
void Engine::triggerPadProgram (const char* hashHex, int velocity, int padId,
                                std::int64_t captureStreamPosition, const EngineSnapshot& snapshot, std::int64_t boundary,
                                int startOffsetFrames, int gateFrames, int note)
{
    juce::ignoreUnused (hashHex);   // the ingress-carried hash stays the hydration identity for the pend path

    // Story 6's drop-by-design rule, shared with the plain path: a muted pad's
    // hit is dropped, no refusal stamp — the mute flag is the visible reason.
    if (snapshot.padMuteMask.test (padId))
        return;

    const auto& program = snapshot.programs[padId];

    // Story 12 — the melodic path: zone selection by key containment +
    // velocity band, containment order deciding (documented). A note outside
    // every zone clamps to the nearest zone's boundary key (minimum boundary
    // distance, ties by lowest zone index — the documented clamp; it still
    // sounds). The stages after the selection (hydration pend, budget, one
    // voice) run through the same mechanisms the drum path uses.
    if (program.kind == gc::core::kPadProgramKindMelodic && note >= 0)
    {
        if (program.zoneCount == 0)
            return;   // no program in this snapshot yet (snapshot lag): silent, like an unassigned pad
        int zoneIndex = -1;
        int clampedNote = note;
        int bestDistance = 0;
        for (int i = 0; i < program.zoneCount; ++i)
        {
            const auto& zone = program.zones[i];
            if (velocity < zone.bandLow || velocity > zone.bandHigh)
                continue;   // the band gap: this zone never sounds at this velocity
            if (note >= zone.keyLow && note <= zone.keyHigh)
            {
                zoneIndex = i;   // containment order: the FIRST containing zone sounds
                clampedNote = note;
                break;
            }
            // The clamp candidate: the nearest boundary key at this velocity.
            const int lowDistance = note < zone.keyLow ? zone.keyLow - note : note - zone.keyLow;
            const int highDistance = note < zone.keyHigh ? zone.keyHigh - note : note - zone.keyHigh;
            const int distance = lowDistance <= highDistance ? lowDistance : highDistance;
            const int boundaryKey = lowDistance <= highDistance ? zone.keyLow : zone.keyHigh;
            if (zoneIndex < 0 || distance < bestDistance)
            {
                zoneIndex = i;   // ties by lowest zone index: strictly-closer wins only
                clampedNote = boundaryKey;
                bestDistance = distance;
            }
        }
        if (zoneIndex < 0)
            return;   // silent by design: the band gap is the visible reason in the editor

        const auto& zone = program.zones[zoneIndex];
        if (zone.entry == nullptr)
        {
            // The hydration pend, whole-hit (the drum path's mechanism): the
            // SELECTED zone's hash is the identity; the re-resolve re-selects
            // the zone from the CURRENT snapshot (the program may have
            // changed mid-wait; a program that vanished drops the hit).
            if (pendingHitCount_ >= kMaxPendingHits)
            {
                rtRefusal_.code = RefusalCode::ingressQueueFull;
                rtRefusal_.stamp = ++rtRefusalStamp_;
                rtRefusal_.numberA = ++droppedHydrateRequests_;
                return;
            }
            HydrateRequest request;
            copyHashHex (request.hashHex, zone.hashHex);
            if (! hydrateRequests_.push (request))
            {
                ++droppedHydrateRequests_;
                rtRefusal_.code = RefusalCode::ingressQueueFull;
                rtRefusal_.stamp = ++rtRefusalStamp_;
                rtRefusal_.numberA = droppedHydrateRequests_;
            }
            pendingHits_[pendingHitCount_] = PendingHit {};
            copyHashHex (pendingHits_[pendingHitCount_].hashHex, zone.hashHex);
            pendingHits_[pendingHitCount_].velocity = velocity;
            pendingHits_[pendingHitCount_].padId = padId;
            pendingHits_[pendingHitCount_].captureStreamPosition = captureStreamPosition;
            pendingHits_[pendingHitCount_].fromProgram = true;
            pendingHits_[pendingHitCount_].gateFrames = gateFrames;
            pendingHits_[pendingHitCount_].note = (std::int16_t) note;   // the ORIGINAL note re-selects
            pendingHits_[pendingHitCount_].refusalStampAtPend = snapshot.refusalStamp;
            ++pendingHitCount_;
            return;
        }

        // The whole-hit budget: one note = one voice on that pad (the same
        // 64/32 ceilings, the refusal with the numbers).
        const int freeGlobal = voices_.freeCount();
        const int freePad = kMaxVoicesPerProgram - voices_.padVoiceCount (padId);
        if (freeGlobal < 1 || freePad < 1)
        {
            rtRefusal_.code = RefusalCode::voiceBudgetExhausted;
            rtRefusal_.stamp = ++rtRefusalStamp_;
            rtRefusal_.numberA = voices_.activeCount();
            rtRefusal_.numberB = voices_.padVoiceCount (padId);
            rtRefusal_.setDetail ("");
            return;
        }

        if (! voices_.startZone (zone.entry, velocity, program.outputStripIndex, padId,
                                 clampedNote, note, zone, startOffsetFrames, gateFrames))
        {
            // Unreachable through the whole-hit budget above (belt and braces,
            // AD-5): refused with the numbers, never a steal.
            rtRefusal_.code = RefusalCode::voiceBudgetExhausted;
            rtRefusal_.stamp = ++rtRefusalStamp_;
            rtRefusal_.numberA = voices_.activeCount();
            rtRefusal_.numberB = voices_.padVoiceCount (padId);
            rtRefusal_.setDetail ("");
            return;
        }

        // The measured delta publishes for the pad hit exactly like the plain path.
        const std::int64_t clampedCapture = std::min (captureStreamPosition, boundary);
        lastTriggerPadId_ = padId;
        lastTriggerDeltaSamples_ = boundary - clampedCapture;
        ++lastTriggerSequence_;
        return;
    }

    // The drum path: velocity-band selection (below) is today's code, byte-identical.

    // Velocity-band selection: inclusive integer ranges; overlapping bands
    // layer. Layers whose band excludes the velocity stay silent.
    int candidateCount = 0;
    for (int i = 0; i < program.layerCount; ++i)
        if (velocity >= program.layers[i].bandLow && velocity <= program.layers[i].bandHigh)
            ++candidateCount;
    if (candidateCount == 0)
        return;   // silent by design: the band gap is the visible reason in the editor

    // Mute-group silence: a hit's layer whose mute group is active is silent;
    // a hit whose every candidate is silent is consumed silently (the mask is
    // the visible reason — no refusal stamp, like the pad-mute drop).
    int soundingCount = 0;
    for (int i = 0; i < program.layerCount; ++i)
    {
        const auto& layer = program.layers[i];
        if (velocity < layer.bandLow || velocity > layer.bandHigh)
            continue;
        if (layer.muteGroup > 0 && snapshot.muteGroupMask.test (layer.muteGroup))
            continue;   // silenced by the active mute group
        ++soundingCount;
    }
    if (soundingCount == 0)
        return;

    // Hydration: a sounding candidate layer whose pool entry is not yet
    // hydrated pends the WHOLE hit and requests hydration through the existing
    // channel — the voice starts at the first boundary after the publish.
    for (int i = 0; i < program.layerCount; ++i)
    {
        const auto& layer = program.layers[i];
        if (velocity < layer.bandLow || velocity > layer.bandHigh)
            continue;
        if (layer.muteGroup > 0 && snapshot.muteGroupMask.test (layer.muteGroup))
            continue;
        if (layer.entry == nullptr)
        {
            // The pend is bounded (the fixed retry list) and re-resolves
            // against the CURRENT snapshot (the program may have changed
            // mid-wait; a program that vanished drops the hit).
            if (pendingHitCount_ >= kMaxPendingHits)
            {
                // The retry list is bounded too: refuse visibly rather than
                // dropping silently.
                rtRefusal_.code = RefusalCode::ingressQueueFull;
                rtRefusal_.stamp = ++rtRefusalStamp_;
                rtRefusal_.numberA = ++droppedHydrateRequests_;
                return;
            }
            HydrateRequest request;
            copyHashHex (request.hashHex, layer.hashHex);
            if (! hydrateRequests_.push (request))
            {
                ++droppedHydrateRequests_;
                rtRefusal_.code = RefusalCode::ingressQueueFull;
                rtRefusal_.stamp = ++rtRefusalStamp_;
                rtRefusal_.numberA = droppedHydrateRequests_;
            }
            pendingHits_[pendingHitCount_] = PendingHit {};
            copyHashHex (pendingHits_[pendingHitCount_].hashHex, hashHex != nullptr ? hashHex : layer.hashHex);
            pendingHits_[pendingHitCount_].velocity = velocity;
            pendingHits_[pendingHitCount_].padId = padId;
            pendingHits_[pendingHitCount_].captureStreamPosition = captureStreamPosition;
            pendingHits_[pendingHitCount_].fromProgram = true;
            // Story 9: the step gate survives the hydration wait (the offset
            // does not — a pended hit starts at the boundary after hydration).
            pendingHits_[pendingHitCount_].gateFrames = gateFrames;
            pendingHits_[pendingHitCount_].refusalStampAtPend = snapshot.refusalStamp;
            ++pendingHitCount_;
            return;
        }
    }

    // The 64/32 whole-hit budget: BOTH ceilings are checked before any voice
    // of the hit starts — the refusal is whole-hit with the numbers in
    // telemetry (numberA = the global active, numberB = the pad's active);
    // never a partial layer set, never a steal, and (the ordering of record)
    // the budget refusal cuts no choke-group voice.
    const int freeGlobal = voices_.freeCount();
    const int freePad = kMaxVoicesPerProgram - voices_.padVoiceCount (padId);
    if (soundingCount > freeGlobal || soundingCount > freePad)
    {
        rtRefusal_.code = RefusalCode::voiceBudgetExhausted;
        rtRefusal_.stamp = ++rtRefusalStamp_;
        rtRefusal_.numberA = voices_.activeCount();
        rtRefusal_.numberB = voices_.padVoiceCount (padId);
        rtRefusal_.setDetail ("");
        return;
    }

    // The choke cuts: every active voice sharing a sounding layer's group is
    // cut BEFORE any new voice starts (the cut's ramp is the shared fast path;
    // the new layers start after the cut decision, within the same boundary).
    for (int i = 0; i < program.layerCount; ++i)
    {
        const auto& layer = program.layers[i];
        if (velocity < layer.bandLow || velocity > layer.bandHigh)
            continue;
        if (layer.muteGroup > 0 && snapshot.muteGroupMask.test (layer.muteGroup))
            continue;
        if (layer.chokeGroup > 0)
            voices_.cutChokeGroup (layer.chokeGroup);
    }

    // One voice per sounding layer, in doc order (each voice inherits its
    // layer's choke/mute membership). Story 9: each voice carries the hit's
    // sample-exact start offset (0 for live hits) and the step gate.
    for (int i = 0; i < program.layerCount; ++i)
    {
        const auto& layer = program.layers[i];
        if (velocity < layer.bandLow || velocity > layer.bandHigh)
            continue;
        if (layer.muteGroup > 0 && snapshot.muteGroupMask.test (layer.muteGroup))
            continue;
        if (! voices_.startLayer (layer.entry, velocity, program.outputStripIndex,
                                  padId, i, layer.chokeGroup, layer.muteGroup, layer,
                                  startOffsetFrames, gateFrames))
        {
            // Unreachable through the whole-hit budget above (belt and braces,
            // AD-5): refused with the numbers, never a partial layer set.
            rtRefusal_.code = RefusalCode::voiceBudgetExhausted;
            rtRefusal_.stamp = ++rtRefusalStamp_;
            rtRefusal_.numberA = voices_.activeCount();
            rtRefusal_.numberB = voices_.padVoiceCount (padId);
            rtRefusal_.setDetail ("");
            return;
        }
    }

    // The measured delta publishes for the pad hit exactly like the plain path.
    const std::int64_t clampedCapture = std::min (captureStreamPosition, boundary);
    lastTriggerPadId_ = padId;
    lastTriggerDeltaSamples_ = boundary - clampedCapture;
    ++lastTriggerSequence_;
}

void Engine::pendHit (const NoteEvent& event, bool fromProgram, std::uint64_t refusalStamp)
{
    if (pendingHitCount_ >= kMaxPendingHits)
    {
        // The retry list is bounded too: refuse visibly rather than dropping
        // silently.
        rtRefusal_.code = RefusalCode::ingressQueueFull;
        rtRefusal_.stamp = ++rtRefusalStamp_;
        rtRefusal_.numberA = ++droppedHydrateRequests_;
        return;
    }

    auto& pending = pendingHits_[pendingHitCount_++];
    copyHashHex (pending.hashHex, event.hashHex);
    pending.trackId = event.trackId;
    pending.velocity = event.velocity;
    pending.padId = event.padId;
    pending.captureStreamPosition = event.captureStreamPosition;
    pending.fromProgram = fromProgram;
    pending.note = event.note;   // story 12: the note rides the pend (the melodic re-select)
    pending.refusalStampAtPend = refusalStamp;
}

void Engine::resolvePendingHits (const EngineSnapshot& snapshot, std::int64_t boundary)
{
    // A hydration failure names its hash: the pending hit for it is dropped (the
    // matrix's failure row — a visible reason, no voice). A plain hit drops
    // when its OWN hash failed; a PROGRAM hit drops when the failed hash is one
    // of its SOUNDING candidates' (band-matching AND not silenced by the
    // current mask — the exact set the pend condition used), re-derived
    // against the current snapshot (the program may have changed mid-wait).
    //
    // The failure must be NEWER than the pend: the snapshot's refusal frame
    // persists until the next refusal replaces it, so a stale failure frame
    // (from before this pend was created — e.g. a first pass's failed attempt
    // whose blob has since arrived) must never drop a later pend of the same
    // hash. The stamp is the freshness authority (the relay discipline's own
    // observe-once rule).
    if (snapshot.refusal.code == RefusalCode::hydrationFailed)
        for (int i = pendingHitCount_ - 1; i >= 0; --i)
        {
            const auto& pending = pendingHits_[i];
            if (snapshot.refusal.stamp <= pending.refusalStampAtPend)
                continue;   // an older failure than this pend: never news about it
            if (pending.fromProgram)
            {
                if (pending.padId < 0 || pending.padId >= kPadCount)
                    continue;
                const auto& program = snapshot.programs[pending.padId];
                bool failedCandidate = false;
                // Story 12: a MELODIC pend's candidates are the ZONES (the
                // velocity-band rows; the key containment re-selects on
                // re-resolve, so any band-matching zone's failure can be the
                // blocking one). The drum scan below is unchanged.
                if (program.kind == gc::core::kPadProgramKindMelodic && pending.note >= 0)
                {
                    for (int z = 0; z < program.zoneCount; ++z)
                    {
                        const auto& zone = program.zones[z];
                        if (pending.velocity < zone.bandLow || pending.velocity > zone.bandHigh)
                            continue;   // not band-matching: its hydration cannot block this hit
                        if (std::strncmp (zone.hashHex, snapshot.refusal.detail, sizeof (pending.hashHex)) == 0)
                        {
                            failedCandidate = true;
                            break;
                        }
                    }
                }
                else
                {
                    for (int l = 0; l < program.layerCount; ++l)
                    {
                        const auto& layer = program.layers[l];
                        if (pending.velocity < layer.bandLow || pending.velocity > layer.bandHigh)
                            continue;   // not band-matching: its hydration cannot block this hit
                        if (layer.muteGroup > 0 && snapshot.muteGroupMask.test (layer.muteGroup))
                            continue;   // silenced by the active mask: it was never a sounding candidate
                        if (std::strncmp (layer.hashHex, snapshot.refusal.detail, sizeof (pending.hashHex)) == 0)
                        {
                            failedCandidate = true;
                            break;
                        }
                    }
                }
                if (failedCandidate)
                    pendingHits_[i] = pendingHits_[--pendingHitCount_];
            }
            else if (std::strncmp (pending.hashHex, snapshot.refusal.detail, sizeof (pending.hashHex)) == 0)
            {
                pendingHits_[i] = pendingHits_[--pendingHitCount_];
            }
        }

    for (int i = pendingHitCount_ - 1; i >= 0; --i)
    {
        const auto& pending = pendingHits_[i];

        // A pad hit re-resolves against the CURRENT snapshot's program first:
        // a plain pending hit whose pad's program ARRIVED resolves as a program
        // hit (never a plain one), and a program hit whose program VANISHED
        // while waiting drops (the doc no longer sounds it). Story 12: a
        // melodic pend re-selects the zone from the CURRENT snapshot (the
        // note rides the re-resolve; a kind change melodic→drum drops the
        // hit — the note-qualified enforcement path refuses it).
        if (pending.padId >= 0)
        {
            const auto& program = snapshot.programs[pending.padId];
            const bool programArrived = program.layerCount > 0
                                            || (program.kind == gc::core::kPadProgramKindMelodic && program.zoneCount > 0);
            if (programArrived)
            {
                const PendingHit hit = pendingHits_[i];
                pendingHits_[i] = pendingHits_[--pendingHitCount_];
                triggerPadProgram (hit.hashHex, hit.velocity, hit.padId,
                                   hit.captureStreamPosition, snapshot, boundary,
                                   /* startOffsetFrames */ 0, hit.gateFrames, hit.note);
                continue;
            }
            if (pending.fromProgram)
            {
                // The program vanished while waiting: the hit is dropped (the
                // pad no longer sounds it).
                pendingHits_[i] = pendingHits_[--pendingHitCount_];
                continue;
            }
        }

        // The plain path: the hit's own hash must be hydrated before it can
        // start (the story-5 retry; still unresolved hashes re-push the
        // bounded hydrate request so the hit either triggers when hydrated or
        // keeps surfacing its failure visibly — never sticks silently).
        const auto hashKey = fnv1a64 (pending.hashHex);
        if (findPoolEntry (snapshot, hashKey) == nullptr)
        {
            HydrateRequest request;
            copyHashHex (request.hashHex, pending.hashHex);
            if (! hydrateRequests_.push (request))
            {
                ++droppedHydrateRequests_;
                rtRefusal_.code = RefusalCode::ingressQueueFull;
                rtRefusal_.stamp = ++rtRefusalStamp_;
                rtRefusal_.numberA = droppedHydrateRequests_;
            }
            continue;
        }

        const PendingHit hit = pendingHits_[i];
        pendingHits_[i] = pendingHits_[--pendingHitCount_];
        triggerPlainHit (hit.hashHex, hit.trackId, hit.velocity, hit.padId, hit.captureStreamPosition, snapshot, boundary);
    }
}

void Engine::drainIngress (const EngineSnapshot& snapshot, std::int64_t boundary)
{
    NoteEvent event;
    while (ingress_.pop (event))
    {
        // Story 12: the note-off — the release half of a NOTE-mode hold. The
        // matching melodic voices enter the authored release at this boundary
        // (the RT owns the voice lifetime, AD-18). Story 21: a STAMPED release
        // also closes a recorded press (the take measures the hold); an
        // unstamped one (the default -1) is the voice note-off only. A release
        // sits AHEAD of the playback-only drop: it must always end a note.
        if (event.release)
        {
            if (event.captureStreamPosition >= 0 && event.padId >= 0
                && snapshot.capturePending && transport_.isPlaying())
            {
                const std::int64_t clampedRelease = std::min (event.captureStreamPosition, boundary);
                recordRelease (event.padId, event.note, transport_.transportPositionAt (clampedRelease));
            }
            if (event.note >= 0 && event.padId >= 0)
                voices_.releaseNotesOf (event.padId, event.note);
            continue;
        }

        // Story 18 (AD-12/AD-21): live performance input is refused at the
        // buffer boundary while the output is playback-only (Bluetooth).
        // Audition (a preview of stored audio) still sounds, and hash-level
        // hits (padId -1) have no performance identity. The drop is VISIBLE:
        // the refusal carries the cumulative count (never a silent drop).
        if (snapshot.playbackOnly && event.padId >= 0 && ! event.audition)
        {
            rtRefusal_.code = RefusalCode::performanceRefused;
            rtRefusal_.stamp = ++rtRefusalStamp_;
            rtRefusal_.numberA = ++droppedPerformanceHits_;
            rtRefusal_.numberB = event.padId;
            rtRefusal_.setDetail ("");
            continue;   // never records, never triggers
        }

        // Story 10 (AD-4/AD-23): the recorded hit's timing comes from the
        // event's latency-model stamp (the ONE input-latency model — never a
        // second one), mapped through the transport's own derivation; a stamp
        // ahead of the consuming boundary clamps to it (the same clamp the
        // measured-delta publication uses). The hit records when the capture
        // is open AND the mapped transport time is inside the capture window
        // (hits before the boundary sound but do not record). The hit is
        // audible as played regardless (it triggers below through the ONE
        // enforcement point; the take's pattern effect starts at the commit).
        // Story 12: the note rides the record (a NOTE-mode hit's records are
        // note-keyed; drum hits carry the sentinel).
        if (event.padId >= 0)
        {
            const std::int64_t clampedCapture = std::min (event.captureStreamPosition, boundary);
            const std::int64_t captureTransport = transport_.transportPositionAt (clampedCapture);
            if (snapshot.capturePending && transport_.isPlaying()
                && captureTransport >= snapshot.captureStartTransport)
                recordPress (event.padId, event.velocity, captureTransport, event.note);
        }

        // Story 12: a NOTE-qualified hit (note >= 0) fires through the
        // enforcement point's melodic path against the INSTRUMENT pad — the
        // touched pad is only the key surface (the masks/recording identity
        // is the instrument pad, per AD-18/AD-23). A note-qualified hit on a
        // program that is not melodic in THIS snapshot is dropped silently:
        // the UI gates NOTE mode on the kind (the disabled segment names why,
        // never a silent no-op) and the snapshot's kind lands within one
        // publish of the doc's, so this is defence in depth, not a reachable
        // degradation.
        if (event.padId >= 0 && event.note >= 0)
        {
            const auto& program = snapshot.programs[event.padId];
            if (program.kind == gc::core::kPadProgramKindMelodic && program.zoneCount > 0)
                triggerPadProgram (nullptr, event.velocity, event.padId,
                                   event.captureStreamPosition, snapshot, boundary,
                                   /* startOffsetFrames */ 0, /* gateFrames */ 0, event.note);
            continue;
        }

        // Story 7: a pad hit resolves LAYERS from the program snapshot at
        // trigger time; the ingress-carried hash remains the hydration
        // identity for hash-level hits and the pending-hit path. A pad hit
        // whose snapshot program is absent (snapshot lag before the first
        // revision publish) plays the carried hash as a PLAIN voice — the
        // story-6 fallback, bit-identical to the pre-story-7 render.
        if (event.padId >= 0 && snapshot.programs[event.padId].layerCount > 0)
        {
            triggerPadProgram (event.hashHex, event.velocity, event.padId,
                               event.captureStreamPosition, snapshot, boundary);
            continue;
        }

        const auto* entry = findPoolEntry (snapshot, fnv1a64 (event.hashHex));
        if (entry == nullptr)
        {
            // The hit names a hash the RT cannot see yet: the engine thread
            // hydrates from the blob store and publishes in the next snapshot;
            // the voice starts at the boundary after that publish (the matrix's
            // not-hydrated row). The hit waits in the bounded retry list.
            HydrateRequest request;
            copyHashHex (request.hashHex, event.hashHex);
            if (! hydrateRequests_.push (request))
            {
                ++droppedHydrateRequests_;
                rtRefusal_.code = RefusalCode::ingressQueueFull;
                rtRefusal_.stamp = ++rtRefusalStamp_;
                rtRefusal_.numberA = droppedHydrateRequests_;
            }
            pendHit (event, /* fromProgram */ false, snapshot.refusalStamp);
            continue;
        }

        triggerPlainHit (event.hashHex, event.trackId, event.velocity, event.padId,
                         event.captureStreamPosition, snapshot, boundary);
    }
}

//==============================================================================
// Story 9 (AD-15/AD-18): the RT consumes the ONE scheduler's resolved events —
// never re-evaluating step semantics. An event whose transport time falls
// inside this sub-block's transport window fires through the ONE enforcement
// point at its sample-exact offset with its step gate. Events whose time
// already passed are already-delivered history: skipped, never re-delivered
// (the window always covers the future from the current playhead; a backward
// locate re-anchors the transport and re-resolves, so re-firing only ever
// follows the playhead crossing the material again).
//
// Story 10: the note-repeat window rides the SAME loop (the shared helper
// below) — a repeat firing records when the capture is open and the firing's
// transport time is inside the capture window (exactly on its swung grid
// line, so the recorded offset is 0 by construction).
//==============================================================================
void Engine::consumeResolvedEvents (const seq::ResolvedWindow& window, const EngineSnapshot& snapshot,
                                    std::int64_t blockStreamStart, int frames, bool fromRepeatWindow)
{
    const std::int64_t blockTransportStart = transport_.transportPositionAt (blockStreamStart);
    for (int i = 0; i < window.count; ++i)
    {
        const auto& event = window.events[i];
        if (event.transportTime < blockTransportStart)
            continue;   // already-delivered history: never re-delivered
        if (event.transportTime >= blockTransportStart + (std::int64_t) frames)
            break;      // sorted by transport time: nothing later falls in this sub-block
        const int offset = (int) (event.transportTime - blockTransportStart);
        // The hit's capture stamp is its exact stream time — a sequenced hit
        // publishes a measured delta of 0 (it is sample-exact by construction).
        // Story 10: a repeat firing inside the open capture window records
        // exactly on-grid (its transport time IS the swung line the offset
        // measures against — the recorded residual is 0).
        if (fromRepeatWindow && snapshot.capturePending
            && event.transportTime >= snapshot.captureStartTransport)
            (void) pushRecordedHit (event.padId, event.velocity, event.transportTime, event.note);
        triggerPadProgram (nullptr, event.velocity, event.padId, blockStreamStart + offset,
                           snapshot, blockStreamStart, offset, event.gateFrames, event.note);
    }
}

void Engine::consumeSequencedEvents (const EngineSnapshot& snapshot, std::int64_t blockStreamStart, int frames)
{
    consumeResolvedEvents (snapshot.seqWindow, snapshot, blockStreamStart, frames, /* fromRepeatWindow */ false);
}

bool Engine::pushRecordedHit (int padId, int velocity, std::int64_t captureTransport, int note,
                              bool release, std::uint32_t pressSequence)
{
    RecordedHit hit;
    hit.padId = padId;
    hit.velocity = velocity;
    hit.captureTransport = captureTransport;
    hit.note = (std::int16_t) note;   // story 12: the record identity's note
    hit.release = release;            // story 21: the release half of the pair
    hit.pressSequence = pressSequence;
    if (! recordedHits_.push (hit))
    {
        // AD-5: the bounded ring refuses visibly — never a silent drop.
        rtRefusal_.code = RefusalCode::recordRingFull;
        rtRefusal_.stamp = ++rtRefusalStamp_;
        rtRefusal_.numberA = ++droppedRecordedHits_;
        rtRefusal_.setDetail ("");
        return false;
    }
    return true;
}

void Engine::recordPress (int padId, int velocity, std::int64_t captureTransport, int note)
{
    // Story 21: the press enters the ring first (the hit is never lost), then
    // takes an open-table row so its release can be paired. A full table is a
    // counted, visible refusal; the press still records and commits natural.
    const std::uint32_t sequence = ++recordedPressSequence_;
    if (! pushRecordedHit (padId, velocity, captureTransport, note, /* release */ false, sequence))
        return;
    if (rtOpenPressCount_ >= kMaxOpenRecordedPresses)
    {
        rtRefusal_.code = RefusalCode::recordPairTableFull;
        rtRefusal_.stamp = ++rtRefusalStamp_;
        rtRefusal_.numberA = ++droppedRecordedPairs_;
        rtRefusal_.setDetail ("");
        return;
    }
    RecordedOpenPress& row = rtOpenPresses_[rtOpenPressCount_++];
    row.padId = padId;
    row.note = (std::int16_t) note;
    row.sequence = sequence;
}

void Engine::recordRelease (int padId, int note, std::int64_t captureTransport)
{
    // Story 21: pair with the OLDEST open press of the same (pad, note) — two
    // presses of one pad can be open at once (a flam), so a release must close
    // the earlier one. Swap-remove keeps the table dense with no allocation.
    int found = -1;
    for (int i = 0; i < rtOpenPressCount_; ++i)
        if (rtOpenPresses_[i].padId == padId && rtOpenPresses_[i].note == (std::int16_t) note)
        {
            found = i;
            break;
        }
    if (found < 0)
        return;   // not a recorded press (a press during the count-in, or after Stop)
    const std::uint32_t sequence = rtOpenPresses_[found].sequence;
    rtOpenPresses_[found] = rtOpenPresses_[--rtOpenPressCount_];
    (void) pushRecordedHit (padId, 0, captureTransport, note, /* release */ true, sequence);
}

void Engine::processAudio (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition)
{
    renderBlock (buffer, samplePosition, nullptr, 0);
}

void Engine::processAudioForExport (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition,
                                    juce::AudioBuffer<float>* stemBuffers, int stemCount)
{
    renderBlock (buffer, samplePosition, stemBuffers, stemCount);
}

void Engine::renderBlock (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition,
                          juce::AudioBuffer<float>* stemBuffers, int stemCount)
{
    const int totalFrames = buffer.getNumSamples();
    if (totalFrames <= 0)
        return;

    // AD-3: the index exchange is the only cross-thread traffic on RT; the
    // returned snapshot is reader-owned for this whole callback.
    const EngineSnapshot& snapshot = exchange_.acquire();

    // Transport one-shot ops at the buffer boundary (AD-22): applied in COMMAND
    // SEQUENCE order (a stop→locate→play burst drained together must end
    // playing), each at most once by comparing against the sequence last applied.
    struct PendingTransportOp
    {
        std::uint64_t sequence = 0;
        int kind = 0;   // 0: play, 1: stop, 2: locate
    };

    PendingTransportOp pendingOps[3];
    int pendingOpCount = 0;
    if (snapshot.opPlaySeq != appliedPlaySeq_)
        pendingOps[pendingOpCount++] = { snapshot.opPlaySeq, 0 };
    if (snapshot.opStopSeq != appliedStopSeq_)
        pendingOps[pendingOpCount++] = { snapshot.opStopSeq, 1 };
    if (snapshot.opLocateSeq != appliedLocateSeq_)
        pendingOps[pendingOpCount++] = { snapshot.opLocateSeq, 2 };

    for (int i = 1; i < pendingOpCount; ++i)   // 3 elements: insertion sort by sequence
        for (int j = i; j > 0 && pendingOps[j].sequence < pendingOps[j - 1].sequence; --j)
            std::swap (pendingOps[j], pendingOps[j - 1]);

    for (int i = 0; i < pendingOpCount; ++i)
    {
        switch (pendingOps[i].kind)
        {
            case 0:
                transport_.applyPlay (samplePosition);
                appliedPlaySeq_ = pendingOps[i].sequence;
                break;
            case 1:
                transport_.applyStop (samplePosition);
                appliedStopSeq_ = pendingOps[i].sequence;
                break;
            case 2:
                transport_.applyLocate (snapshot.locateTargetSamples, samplePosition);
                appliedLocateSeq_ = pendingOps[i].sequence;
                break;
        }
    }

    // Story 6 (AD-22/AD-24): the mute cut is an RT-side decision reading the
    // snapshot mask — the pad's active voices cut at the next buffer boundary
    // (AD-18: voice lifetime is decided only on the RT side). Unmute never
    // resurrects a cut voice. Story 7: mute-group ACTIVITY uses the same RT
    // decision and the same shared fast cut ramp — an enabled group's member
    // voices cut at the next boundary; disabling never resurrects them.
    voices_.cutPads (snapshot.padMuteMask);
    voices_.cutMuteGroups (snapshot.muteGroupMask);

    // Story 11 (AD-18/AD-22): the audition-stop request — the RT applies the
    // cut at its next buffer (the pad-mute cut mechanism class, the shared
    // fast ramp), at most once per request by its sequence watermark, and
    // only for that hash's voices. A stop with nothing playing is a silent
    // no-op; an unknown hash resolves to no pool entry and cuts nothing.
    if (snapshot.stopHashSeq != appliedStopHashSeq_)
    {
        appliedStopHashSeq_ = snapshot.stopHashSeq;
        voices_.cutHash (findPoolEntry (snapshot, fnv1a64 (snapshot.stopHashHex)));
    }

    // Story 10 (AD-24): the RT's capture-open state — once true it holds until
    // the published phase goes idle or the transport stops (the engine's
    // post-boundary phase publication lags at most one engine loop; the
    // recorded-hit window's transport rule below keeps the recording exact).
    if (snapshot.capturePhase == CapturePhase::idle || ! transport_.isPlaying())
    {
        if (rtCaptureOpen_)
            rtOpenPressCount_ = 0;   // story 21: the closed take's open presses can never pair
        rtCaptureOpen_ = false;
    }
    else if (snapshot.capturePhase == CapturePhase::capturing)
        rtCaptureOpen_ = true;

    // Story 22: the project reset cuts every active voice and drops pending
    // hits / open press pairs once per reset, at the buffer that applies it
    // (before the ingress drain so hits arriving in this buffer are dropped too).
    if (snapshot.voiceCutSeq != appliedVoiceCutSeq_)
    {
        appliedVoiceCutSeq_ = snapshot.voiceCutSeq;
        voices_.cutAll();
        pendingHitCount_ = 0;
        rtOpenPressCount_ = 0;
    }

    // AD-23: the ingress ring drains FIRST (the design note's RT order), with
    // hits that waited for hydration resolved against the fresh snapshot.
    resolvePendingHits (snapshot, samplePosition);
    drainIngress (snapshot, samplePosition);

    // Fixed sub-blocks: bit-identical output whatever the device's buffer grant
    // (AD-7 — Windows 3840 and Fold7 1536 render the same samples).
    // Story 10: the scheduled capture-open boundary (the pre-roll count-in's
    // completion) SPLITS the sub-block that contains it, so the transport
    // starts at the exact scheduled sample with the playhead at the locate
    // point — the count-in clicks render to the split, the transport (and the
    // sequenced consumption) take over at it.
    const bool captureStartScheduled = snapshot.capturePending && ! snapshot.captureWithPlay
                                           && ! transport_.isPlaying();
    bool startedCaptureThisBuffer = false;
    int done = 0;
    while (done < totalFrames)
    {
        const int frames = std::min (kEngineSubBlockFrames, totalFrames - done);
        int chunk = frames;
        if (captureStartScheduled && ! startedCaptureThisBuffer)
        {
            const std::int64_t delta = snapshot.captureStartStream - (samplePosition + done);
            if (delta <= 0)
            {
                // The boundary passed before this sub-block (a stalled RT, or
                // the stream clock started past it): the transport starts now,
                // anchored at the scheduled sample (the playhead is at the
                // locate point there).
                transport_.applyPlayAt (snapshot.captureStartStream);
                startedCaptureThisBuffer = true;
            }
            else if (delta < frames)
            {
                chunk = (int) delta;   // render up to the boundary; the next iteration applies the start
            }
        }
        mixer_.clear (chunk);
        transport_.renderMetronome (mixer_, samplePosition + done, chunk,
                                    snapshot.tempoMilliBpm, snapshot.streamRateHz, snapshot.metronomeEnabled);
        // Story 10 (AD-4): the count-in's scheduled clicks (stream time) —
        // the count forces the click on during the count; the metronome
        // toggle rules the click during capture through the path above.
        transport_.renderScheduledClicks (mixer_, samplePosition + done, chunk,
                                          snapshot.countInClicks, snapshot.countInClickCount);
        // Story 9 (AD-15/AD-4): the sequencer's resolved events are consumed
        // INSIDE the sub-block loop — the transport's sample-position authority
        // maps each event to its sample-exact start; a stopped playhead never
        // crosses an event (the metronome's stopped rule, the same reason).
        // Story 10: the note-repeat window consumes beside it (a repeat
        // firing inside the open capture window records exactly on-grid).
        if (transport_.isPlaying())
        {
            consumeResolvedEvents (snapshot.seqWindow, snapshot, samplePosition + done, chunk,
                                   /* fromRepeatWindow */ false);
            // Story 18 (AD-21): the note-repeat firings are performance
            // input — suppressed while the output is playback-only (the
            // sequencer keeps playing; the held-pad state is untouched and
            // resumes on restore).
            if (! snapshot.playbackOnly)
                consumeResolvedEvents (snapshot.repeatWindow, snapshot, samplePosition + done, chunk,
                                       /* fromRepeatWindow */ true);
        }
        // Story 15 (AD-6/D4/D5): the audio regions are timeline audio — they
        // play whenever the transport plays (NOT gated by the arrangement-play
        // toggle) and render post-voice, pre-fader into their track's strip
        // accumulator, so level/pan/sends/inserts and the mute/solo apply
        // unchanged. The RT only copies from the streamers' preallocated
        // rings (no allocation, no file I/O, no decode — AD-3/AD-6); a
        // mid-sub-block start begins at its offset (sample-exact, D5).
        if (transport_.isPlaying())
        {
            const std::int64_t transportStart = transport_.transportPositionAt (samplePosition + done);
            for (int strip = 0; strip < snapshot.stripCount; ++strip)
                streamers_[strip].mixInto (strip, mixer_, transportStart, chunk);
        }
        voices_.render (mixer_, snapshot, chunk);
        // Story 16 (CAP-13/AD-16): the stem tap is enabled only for this call's
        // sub-blocks and copied out straight after the mixer accumulates the
        // strip contributions (exactly what each strip hands the master).
        const bool tapStems = stemBuffers != nullptr && stemCount > 0;
        mixer_.setStemCapture (tapStems);
        mixer_.process (buffer, snapshot, done, chunk);
        if (tapStems)
        {
            const int stemLimit = std::min (stemCount, snapshot.stripCount);
            for (int s = 0; s < stemLimit; ++s)
                mixer_.readStemBlock (s, stemBuffers[s].getWritePointer (0, done),
                                      stemBuffers[s].getWritePointer (1, done), chunk);
        }
        done += chunk;
    }

    // AD-4: the playhead leaves only through telemetry — the UI never runs a
    // competing clock.
    RtTelemetryFrame frame;
    frame.playheadSamples = transport_.transportPositionAt (samplePosition + totalFrames);
    frame.streamPosition = samplePosition + totalFrames;
    frame.playing = transport_.isPlaying();
    frame.activeVoices = voices_.activeCount();
    frame.maxVoicesSeen = voices_.maxVoicesSeen();
    frame.snapshotGeneration = snapshot.generation;
    if (snapshot.refusalStamp != relayedEngineRefusalStamp_)
    {
        // Relay on CHANGE of the engine's refusal stamp: RT's own refusal counter
        // is independent, so comparing against rtRefusal_.stamp could suppress a
        // newer engine refusal behind an older RT one.
        relayedEngineRefusalStamp_ = snapshot.refusalStamp;
        rtRefusal_ = snapshot.refusal;
    }
    frame.refusal = rtRefusal_;
    // Story 6: pad PLAYING is RT telemetry (AD-24) — the mask of pads with an
    // active voice at the end of this buffer — plus the last pad hit's measured
    // delta (AD-4: touch-to-RT latency is measured, never assumed).
    voices_.buildActivePadMask (frame.padActiveMask);
    frame.lastTriggerPadId = lastTriggerPadId_;
    frame.lastTriggerDeltaSamples = lastTriggerDeltaSamples_;
    frame.lastTriggerSequence = lastTriggerSequence_;
    // Story 10 (AD-24): the capture phase as the RT EXECUTES it (the engine's
    // schedule → this boundary crossing → the readout; the engine's published
    // phase confirms within one loop) and the count-in beat in progress (1-based
    // over the scheduled clicks; 0 = none). The UI renders both, never acts.
    frame.capturePhase = rtCaptureOpen_ ? CapturePhase::capturing
                                             : snapshot.capturePhase == CapturePhase::countIn
                                                 ? CapturePhase::countIn
                                                 : CapturePhase::idle;
    frame.countInBeat = 0;
    for (int i = 0; i < snapshot.countInClickCount; ++i)
        if (samplePosition + totalFrames > snapshot.countInClicks[i].streamTime)
            frame.countInBeat = i + 1;
    rtTelemetry_.publish (frame);
}
} // namespace gc::core::engine

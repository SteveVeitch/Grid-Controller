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
    // the equal-power sqrt of a negative (NaN into the render).
    if (level < 0 || level > 1000)
        return io::PortStatus::failure ("mixer preview refused: level " + juce::String (level)
                                            + " is outside the persisted 0..1000 range");
    if (pan < -100 || pan > 100)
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
    if (layerIndex < 0 || layerIndex >= kMaxLayersPerPad)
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
                                      int padId, std::int64_t captureStreamPosition)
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

    if (! ingress_.push (event))
        return io::PortStatus::failure (juce::String ("note ingress ring full (")
                                            + juce::String ((int) kNoteIngressCapacity)
                                            + " hits) - back off and retry (AD-23)");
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
    // Story 9 (AD-15): the sequencer feed re-scopes from the pass start on
    // every doc/transport revision and whenever the playhead enters the
    // window's second pass — a pure function, so the re-scope is deterministic
    // and already-delivered history is never re-delivered.
    if (seqDirty_ || sequencerWindowStale())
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

void Engine::applyCommand (EngineCommand& command)
{
    switch (command.kind)
    {
        case CommandKind::transportPlay:
            desired_.opPlaySeq = command.sequence;
            seqDirty_ = true;   // story 9: the sequencer feed re-scopes on transport ops
            break;

        case CommandKind::transportStop:
            desired_.opStopSeq = command.sequence;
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
            desired_.opLocateSeq = command.sequence;
            desired_.locateTargetSamples = command.positionSamples;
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

        case CommandKind::padProgramPreviewSet:
        {
            // Story 7 (AD-10): ONE live drag per pad, in the bounded slot
            // table. The port validated the field's range already; the engine
            // side re-checks through the same shared rule (defence in depth,
            // AD-5) and refuses the 9th concurrent drag visibly — never a
            // silent drop.
            if (command.padId < 0 || command.padId >= kPadCount
                || command.layerIndex < 0 || command.layerIndex >= kMaxLayersPerPad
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
    }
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
        const int layerCount = (int) std::min<std::size_t> (program.layers.size(), (std::size_t) kMaxLayersPerPad);
        if (layerCount == 0)
            continue;   // no empty program ever persists (the loader's rule)
        row.layerCount = layerCount;
        for (int i = 0; i < layerCount; ++i)
        {
            computeLayerDerived (program.layers[(std::size_t) i], desired_.streamRateHz, row.layers[i]);
            // The pool pointer: the entry the hydration walk hydrated (nullptr
            // until then — hits needing it pend through the existing channel).
            row.layers[i].entry = pool_.entryFor (row.layers[i].hashKey);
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

float Engine::fixedSin (float x) noexcept
{
    // The fixed polynomial sine (pure +−×÷ — no libm near the audio path, AD-7).
    // Domain: [0, π/4] — every call passes ω/2 where ω ≤ π/2 at the quarter-rate
    // cutoff; the Taylor series through x^9 is the one fixed evaluation,
    // identical on every target.
    const float x2 = x * x;
    return x * (1.0f
                + x2 * (-0.16666666666666666f          // -1/6
                        + x2 * (0.008333333333333333f  // +1/120
                                + x2 * (-0.0001984126984126984f   // -1/5040
                                        + x2 * 2.7557319223985893e-6f))));   // +1/362880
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

    // Committed mixer values landed: gesture previews are cleared (AD-10 — no
    // state the user ever heard exists outside the command record).
    for (auto& preview : previews_)
        preview.active = false;
    // The committed program landed: the editor's live drags clear too (the
    // preview's one live-drag-per-pad slot is moot once the doc revision
    // carries the value).
    for (auto& preview : layerPreviews_)
        preview.active = false;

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

    std::int64_t position = lastSeqPlayhead_;
    if (desired_.opLocateSeq != seqResolvedLocateSeq_)
    {
        position = std::max<std::int64_t> (0, desired_.locateTargetSamples);
        lastSeqPlayhead_ = position;
    }
    seqResolvedLocateSeq_ = desired_.opLocateSeq;

    const auto& doc = controller_.doc();   // engine thread only (AD-3)
    const int length = juce::jlimit (gc::core::kMinPatternLength, gc::core::kMaxPatternLength, doc.pattern.length);

    seq::ResolveInput input;
    input.pattern = &doc.pattern;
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
    dirty_ = true;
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
    snapshot.padMuteMask = desired_.padMuteMask;   // story 6: the RT enforces against this mask
    snapshot.muteGroupMask = desired_.muteGroupMask;   // story 7: the RT enforces against this mask
    for (int padId = 0; padId < kPadCount; ++padId)
        snapshot.programs[padId] = desired_.programs[padId];
    snapshot.seqWindow = desired_.seqWindow;   // story 9: the resolved events the RT consumes (AD-15)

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
            const float levelGain = (float) preview.level / 1000.0f;
            snapshot.strips[i].gainL = levelGain * panGainL (preview.pan);
            snapshot.strips[i].gainR = levelGain * panGainR (preview.pan);
        }
    }

    // Story 7 (AD-10): the editor's live drags re-derive their layer's
    // playback data ON the engine thread at publish — the preview carries the
    // persisted integer value, the doc's layer record is the base, and the ONE
    // derivation fills the staging row. The preview's slot is moot if the pad
    // carries no doc program (the drag's target vanished).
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
        if (docProgram == nullptr
            || preview.layerIndex >= (int) docProgram->layers.size()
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
void Engine::triggerPadProgram (const char* hashHex, int velocity, int padId,
                                std::int64_t captureStreamPosition, const EngineSnapshot& snapshot, std::int64_t boundary,
                                int startOffsetFrames, int gateFrames)
{
    juce::ignoreUnused (hashHex);   // the ingress-carried hash stays the hydration identity for the pend path

    // Story 6's drop-by-design rule, shared with the plain path: a muted pad's
    // hit is dropped, no refusal stamp — the mute flag is the visible reason.
    if (snapshot.padMuteMask.test (padId))
        return;

    const auto& program = snapshot.programs[padId];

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
        if (! voices_.startLayer (layer.entry, velocity, findStripIndex (snapshot, kNoTrackId),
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
        // while waiting drops (the doc no longer sounds it).
        if (pending.padId >= 0)
        {
            const auto& program = snapshot.programs[pending.padId];
            if (program.layerCount > 0)
            {
                const PendingHit hit = pendingHits_[i];
                pendingHits_[i] = pendingHits_[--pendingHitCount_];
                triggerPadProgram (hit.hashHex, hit.velocity, hit.padId,
                                   hit.captureStreamPosition, snapshot, boundary,
                                   /* startOffsetFrames */ 0, hit.gateFrames);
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
    {        // Story 7: a pad hit resolves LAYERS from the program snapshot at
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
//==============================================================================
void Engine::consumeSequencedEvents (const EngineSnapshot& snapshot, std::int64_t blockStreamStart, int frames)
{
    const std::int64_t blockTransportStart = transport_.transportPositionAt (blockStreamStart);
    const seq::ResolvedWindow& window = snapshot.seqWindow;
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
        triggerPadProgram (nullptr, event.velocity, event.padId, blockStreamStart + offset,
                           snapshot, blockStreamStart, offset, event.gateFrames);
    }
}

void Engine::processAudio (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition)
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

    // AD-23: the ingress ring drains FIRST (the design note's RT order), with
    // hits that waited for hydration resolved against the fresh snapshot.
    resolvePendingHits (snapshot, samplePosition);
    drainIngress (snapshot, samplePosition);

    // Fixed sub-blocks: bit-identical output whatever the device's buffer grant
    // (AD-7 — Windows 3840 and Fold7 1536 render the same samples).
    int done = 0;
    while (done < totalFrames)
    {
        const int frames = std::min (kEngineSubBlockFrames, totalFrames - done);
        mixer_.clear (frames);
        transport_.renderMetronome (mixer_, samplePosition + done, frames,
                                    snapshot.tempoMilliBpm, snapshot.streamRateHz, snapshot.metronomeEnabled);
        // Story 9 (AD-15/AD-4): the sequencer's resolved events are consumed
        // INSIDE the sub-block loop — the transport's sample-position authority
        // maps each event to its sample-exact start; a stopped playhead never
        // crosses an event (the metronome's stopped rule, the same reason).
        if (transport_.isPlaying())
            consumeSequencedEvents (snapshot, samplePosition + done, frames);
        voices_.render (mixer_, snapshot, frames);
        mixer_.process (buffer, snapshot, done, frames);
        done += frames;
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
    rtTelemetry_.publish (frame);
}
} // namespace gc::core::engine

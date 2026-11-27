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
            break;

        case CommandKind::transportStop:
            desired_.opStopSeq = command.sequence;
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

    rebuildStripsFromDoc();

    // Committed mixer values landed: gesture previews are cleared (AD-10 — no
    // state the user ever heard exists outside the command record).
    for (auto& preview : previews_)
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

    dirty_ = true;
    return true;
}

bool Engine::drainHydrateRequests()
{
    HydrateRequest request;
    bool acted = false;
    while (hydrateRequests_.pop (request))
    {
        acted = true;
        hydrateHash (request.hashHex);   // success maps the entry; dirty publishes it to the RT
    }
    if (acted)
        dirty_ = true;
    return acted;
}

void Engine::hydrateHash (const char* hashHex)
{
    if (pool_.hydrate (storeFs_, storeDirectory_, juce::String (hashHex), desired_.streamRateHz).ok)
        return;
    // hydrate() already built the full visible reason; the telemetry slot names
    // the hash (the UI materialises the string from it — never on RT).
    noteEngineRefusal (RefusalCode::hydrationFailed,
                       "sample pool hydration of '" + juce::String (hashHex) + "' failed (see the pool's refusal reason)",
                       hashHex);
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

void Engine::triggerHit (const char* hashHex, std::int64_t trackId, int velocity, int padId,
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
        rtRefusal_.numberB = 0;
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

void Engine::pendHit (const NoteEvent& event)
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
}

void Engine::resolvePendingHits (const EngineSnapshot& snapshot, std::int64_t boundary)
{
    // A hydration failure names its hash: the pending hit for it is dropped (the
    // matrix's failure row — a visible reason, no voice).
    if (snapshot.refusal.code == RefusalCode::hydrationFailed)
        for (int i = pendingHitCount_ - 1; i >= 0; --i)
            if (std::strncmp (pendingHits_[i].hashHex, snapshot.refusal.detail, sizeof (pendingHits_[i].hashHex)) == 0)
                pendingHits_[i] = pendingHits_[--pendingHitCount_];

    for (int i = pendingHitCount_ - 1; i >= 0; --i)
    {
        const auto hashKey = fnv1a64 (pendingHits_[i].hashHex);
        if (findPoolEntry (snapshot, hashKey) == nullptr)
        {
            // Still unresolved (never hydrated, or unmapped again by a revision):
            // re-push the bounded hydrate request so the hit either triggers when
            // hydrated or keeps surfacing its failure visibly — never sticks
            // silently. A full request ring is refused visibly below.
            HydrateRequest request;
            copyHashHex (request.hashHex, pendingHits_[i].hashHex);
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
        triggerHit (hit.hashHex, hit.trackId, hit.velocity, hit.padId, hit.captureStreamPosition, snapshot, boundary);
    }
}

void Engine::drainIngress (const EngineSnapshot& snapshot, std::int64_t boundary)
{
    NoteEvent event;
    while (ingress_.pop (event))
    {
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
            pendHit (event);
            continue;
        }

        triggerHit (event.hashHex, event.trackId, event.velocity, event.padId,
                    event.captureStreamPosition, snapshot, boundary);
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
    // resurrects a cut voice.
    voices_.cutPads (snapshot.padMuteMask);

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

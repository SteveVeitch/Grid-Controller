#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <thread>

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>

#include "Constants.h"
#include "engine/EngineCommands.h"
#include "engine/EngineSnapshot.h"
#include "engine/MixerGraph.h"
#include "engine/SamplePool.h"
#include "engine/SpscQueue.h"
#include "engine/Telemetry.h"
#include "engine/TrackStreamer.h"
#include "engine/Transport.h"
#include "engine/VoicePool.h"
#include "io/IAudioIoPort.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/ThreadRoles.h"
#include "project/Importer.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"

namespace gc::core::engine
{
// Story 18 (AD-12/AD-21): the ingress source of a pad-carrying hit. A
// PERFORMANCE hit is live performance input and is refused while the output is
// playback-only (Bluetooth); an AUDITION hit is a preview of stored audio
// (band/key-zone auditions) and is playback, so it always sounds. Hash-level
// hits (padId -1) have no performance identity and always sound.
enum class IngressSource : std::uint8_t
{
    performance = 0,
    audition = 1
};

// AD-2/AD-3: THE engine. One engine thread (the ThreadRole::engineThread slot of
// the fixed thread inventory) drains the bounded SPSC command channel (sequence
// numbers, explicit target states — AD-22), notices doc revisions through the
// undo stack's revision counter, hydrates pool entries off-RT (AD-6/AD-19), and
// publishes immutable copy-on-write snapshots exchanged to the RT callback at
// buffer boundaries. The RT side is the fixed-capacity preallocated voice pool
// (AD-5), the mixer graph, and the transport/metronome whose only time authority
// is the audio stream's sample position (AD-4).
//
// Channel inventory (all bounded, lock-free, no allocation after construction):
//   UI thread ──SPSC commands──▶ engine thread ──triple-buffer publish──▶ RT
//   UI thread ──note ingress──▶ RT (consumed at buffer start, AD-23)
//   RT ──hydration requests──▶ engine thread (a hit naming an unknown hash)
//   RT ──seqlock telemetry──▶ UI (playhead, voices, refusals)
//   engine ──seqlock telemetry──▶ UI (watermark, generation, pool bytes)
//
// Doc mutation while the engine runs: project commands enter through
// executeDocCommand and are applied on the engine thread (the single doc
// mutator — AD-3's "command producers serialise onto the engine thread"); the
// QuiescenceGate discipline inside UndoStack::push carries over unchanged. Undo
// or command pushes from the UI thread directly are only safe while the engine
// is stopped.
class Engine final : public io::AudioClientCallback
{
public:
    // The shell's process-lifetime object owns the engine (AD-2) and constructs
    // it with the ports it needs; the engine thread reads the doc through
    // ProjectController::doc() only.
    Engine (project::ProjectController& controller, io::IFileAccessPort& storeFs,
            io::IPlatformServicesPort& services);
    ~Engine() override;

    Engine (const Engine&) = delete;
    Engine& operator= (const Engine&) = delete;

    //==========================================================================
    // UI-thread lifecycle.
    //==========================================================================

    // Spawns the engine thread (ThreadRole::engineThread). Refused visibly when
    // already running.
    [[nodiscard]] io::PortStatus start();
    // Signals the thread and joins it. Safe to call twice; the destructor calls it.
    void stop();

    //==========================================================================
    // UI-thread command ingress (AD-3 SPSC channel, AD-22 sequences + targets).
    // Every push refuses visibly when the bounded channel is full (the caller
    // backs off and retries) — never a silent drop.
    //==========================================================================

    [[nodiscard]] io::PortStatus transportPlay();
    [[nodiscard]] io::PortStatus transportStop();
    // Locate target is integer samples at the project rate; negative targets are
    // refused on the engine thread (visible telemetry reason).
    [[nodiscard]] io::PortStatus transportLocate (std::int64_t positionSamples);
    // Story 22 (owner request 2026-12-15): start from scratch — ONE engine
    // command that clears every engine-only performance/clip state, stops the
    // transport at bar 0, cuts all voices/pending hits, asks the controller
    // for a fresh empty project (history cleared, saved immediately; the sample
    // library is kept) and bumps the reset generation the shells re-seed from.
    // Refused visibly (telemetry) when the controller refuses (read-only / not
    // open). Not undoable.
    [[nodiscard]] io::PortStatus resetProject();
    // Story 34 (D34-g): switch the open project to the logical path through
    // ONE engine command (CommandKind::projectOpen). The controller switches
    // first; on success the engine clears its performance/clip state, stops at
    // bar 0, cuts voices and bumps resetGeneration; a refusal leaves everything
    // untouched.
    [[nodiscard]] io::PortStatus openProject (const juce::String& logicalPath);
    // Explicit target end-state, never a bare toggle (AD-22).
    [[nodiscard]] io::PortStatus setMetronome (bool enabled);
    // Story 13 (D4/AD-22/AD-24): track mute and solo are ENGINE state — the
    // padMuteSet pattern with an explicit target end-state (never persisted,
    // never undoable). Solo derives the mask on the RT side (any soloed track
    // silences the others; the soloed track's own send returns keep ringing).
    // `trackId` names a doc track; an unknown id is refused visibly.
    [[nodiscard]] io::PortStatus setTrackMute (std::int64_t trackId, bool enable);
    [[nodiscard]] io::PortStatus setTrackSolo (std::int64_t trackId, bool enable);
    // Story 13 (AD-10): the send drag's non-undoable preview — the live send
    // amount on one bus (the doc's persisted 0..127 range), cleared by the
    // committing doc revision or an explicit clear.
    [[nodiscard]] io::PortStatus setSendPreview (std::int64_t trackId, int bus, int amount);
    [[nodiscard]] io::PortStatus clearSendPreview (std::int64_t trackId);
    // Story 13 (AD-10): the insert editor's non-undoable preview — the target
    // (a track id, or kNoTrackId for master), the slot, and either the type
    // switch (paramId -1, value = the type) or a parameter drag (paramId
    // 0..3, value the persisted integer). Cleared by the committing doc
    // revision or an explicit clear.
    [[nodiscard]] io::PortStatus setInsertPreview (std::int64_t target, int slot, int paramId, int value);
    [[nodiscard]] io::PortStatus clearInsertPreview (std::int64_t target);
    // Story 13 (AD-10): the non-undoable gesture preview — live level/pan values applied at
    // buffer boundaries on top of the doc's strip values; cleared when a doc
    // revision lands the committed command. Ranges as persisted: 0..1000 / -100..100.
    [[nodiscard]] io::PortStatus setMixerPreview (std::int64_t trackId, int level, int pan);
    [[nodiscard]] io::PortStatus clearMixerPreview (std::int64_t trackId);
    // Story 6 (AD-22/AD-24): pad mute carries an explicit target end-state.
    // Applied on the engine thread like every command, published into the
    // snapshot mask, enforced on the RT path (blocks new triggers AND cuts the
    // pad's active voices at the next buffer), and rendered by the UI from the
    // engine telemetry frame. `padId` = bank * kPadsPerBank + pad.
    [[nodiscard]] io::PortStatus setPadMute (int padId, bool enable);
    // Story 7 (AD-22/AD-24): mute-group ACTIVITY is ENGINE state with an
    // explicit target end-state and a sequence number, exactly like pad mute.
    // Enabling drops member-layer hits and cuts their active voices at the
    // next buffer; disabling never resurrects them (they are simply gone).
    // `group` is 1..kMuteGroups.
    [[nodiscard]] io::PortStatus setMuteGroup (int group, bool enable);
    // Story 10 (AD-22/AD-24): record arm is ENGINE state with an explicit
    // target end-state (the padMuteSet pattern — the UI derives the tap from
    // its commanded overlay, never from stale telemetry). Arming while the
    // transport plays schedules the mid-play next-bar launch (the capture
    // opens at the next bar boundary, engine-scheduled from sample position);
    // arming while stopped arms for the next play press (which schedules the
    // count-in pre-roll or, at 0 bars, opens capture at the play boundary).
    // Disarming while a capture session is pending commits or cancels the
    // take (stop's discipline).
    [[nodiscard]] io::PortStatus setRecordArm (bool armed);
    // Story 10 (AD-22/AD-24): note repeat is ENGINE state with an explicit
    // target end-state. While enabled and the transport plays, each held pad
    // re-fires at its slot's swung 16th line through the ONE enforcement
    // point; a held pad's repeats record exactly on-grid when the capture is
    // open.
    [[nodiscard]] io::PortStatus setNoteRepeat (bool enabled);
    // Story 10: the held-pad mask (the note-repeat scheduler's input) — the
    // shells report the touch-down/release pair; `velocity` is the velocity
    // the held pad re-fires at (the tier value at hold time, 1..127).
    // Story 12: `note` is the held NOTE (the NOTE-mode hold's chromatic key —
    // the repeat re-fires the held note's pitch through the same enforcement
    // point; kNoteUnset for a drum pad's hold, identity semantics).
    [[nodiscard]] io::PortStatus setPadHeld (int padId, bool held, int velocity, int note = kNoteUnset);
    // Story 11 (AD-21/AD-22/AD-24): the mic-capture gate — ONE engine-owned
    // flag with an explicit target end-state (the padMuteSet pattern:
    // commanded state, never telemetry-derived). Evaluated per buffer (the RT
    // acquires the snapshot carrying it), published in telemetry with a gate
    // generation, and applied idempotently (a re-apply of the same target
    // bumps no generation). NOT a seqDirty_ op: the gate touches no musical
    // time. Default allowed; story 18's route detection drives it for real.
    [[nodiscard]] io::PortStatus setMicCaptureAllowed (bool allowed);
    // Story 18 (AD-12/AD-21/AD-22): the playback-only output mode (Bluetooth)
    // — ONE engine-owned flag with an explicit target end-state (the
    // padMuteSet pattern). While set, the RT drops live performance ingress
    // (a visible performanceRefused), suppresses the note-repeat firings and
    // the published mic gate reads closed (the SAME flag story 11 built — no
    // second gate); a capture in progress is finalised at activation
    // (committed truncated) and an armed record/capture is disarmed, with
    // record-arm/capture-arm commands refused while the mode holds. Playback,
    // transport position, audition, mixer and doc commands are untouched.
    [[nodiscard]] io::PortStatus setPlaybackOnly (bool enabled);
    // Story 14 (AD-22/AD-24): the clip layer's ENGINE target states — the
    // padMuteSet pattern with explicit target end-states (never persisted,
    // never undoable). setClipState targets one track's active clip
    // (`clipId`; 0 = the track's base rows — the stop target, D9); the change
    // applies at the next bar boundary (D2/D11, engine-scheduled from sample
    // position), a target equal to the current active clip is an identity
    // (a tap on the queued slot cancels the pending change), and an unknown
    // clip id refuses naming it. setCaptureArm arms the arrangement capture
    // (disarm commits the take as ONE undoable command); setArrangementPlay
    // toggles the arrangement playback (the span walk).
    [[nodiscard]] io::PortStatus setClipState (std::int64_t trackId, std::int64_t clipId);
    [[nodiscard]] io::PortStatus setCaptureArm (bool armed);
    [[nodiscard]] io::PortStatus setArrangementPlay (bool enabled);
    // Story 11 (AD-18/AD-22): the audition-stop request — the sanctioned
    // non-RT termination path. The RT applies the cut at its next buffer
    // boundary (the pad-mute cut mechanism class) and only for that hash's
    // voices; a stop with nothing playing is a silent no-op. The hash is the
    // 64-digit hex content hash (case-insensitive; canonicalised here).
    [[nodiscard]] io::PortStatus stopHashVoices (const juce::String& hashHex);
    // Story 10 (AD-10): the undo/redo ops — applied ON the engine thread (the
    // same single-doc-mutator discipline as executeDocCommand); an empty side
    // refuses visibly (telemetry). The revision notice re-scopes the
    // sequencer feed from the pass start and re-syncs the shells' pattern
    // mirror through the snapshot/telemetry feed.
    [[nodiscard]] io::PortStatus undoLastDocCommand();
    [[nodiscard]] io::PortStatus redoLastDocCommand();
    // Story 7 (AD-10): the editor's non-undoable gesture preview — ONE live
    // drag per pad (the bounded kMaxLayerPreviews slot table), applied into
    // the STAGING snapshot at publish with the playback data re-derived on the
    // engine thread; cleared by the committing doc revision or an explicit
    // clear. The single field's range is validated through the loader's one
    // per-field rule (project::isLayerFieldInRange); the band pair's low<=high
    // invariant is enforced at the COMMIT (isValidPadProgram), while an
    // inverted intermediate previews nothing.
    [[nodiscard]] io::PortStatus setPadProgramPreview (int padId, int layerIndex, int paramId, int value);
    [[nodiscard]] io::PortStatus clearPadProgramPreview (int padId);
    // A project mutation applied through the undo stack ON the engine thread.
    [[nodiscard]] io::PortStatus executeDocCommand (std::unique_ptr<undo::UndoCommand> command);

    // AD-23: the one note-ingress port. All performance input (live pad hits)
    // enters here — lock-free, bounded, identical on both platforms; never
    // through the edit-command queue and never a direct engine call. The hit is
    // consumed at the next buffer boundary; a hit naming a not-yet-hydrated hash
    // waits for hydration (the RT asks the engine thread via the hydrate-request
    // channel) and starts at the boundary after the next publish.
    //
    // Story 6 extends the event with the pad identity (padId = bank *
    // kPadsPerBank + pad, or -1 for a hit without pad identity — the smoke
    // legs' hash-level triggers) and the CAPTURE STREAM POSITION the shell
    // converted with the one input-latency model (io/InputLatency.h, AD-4):
    // the RT clamps a stamp ahead of the consuming boundary (start immediately)
    // and publishes the measured delta (boundary − capture) in telemetry —
    // touch-to-RT latency is measured, never assumed. A STALE stamp (behind the
    // boundary) is not clamped or bounded: the hit still triggers, and its
    // staleness — unbounded by design; the ring bounds waiting, not stamp age —
    // is exactly what the published delta shows (triage #10).
    [[nodiscard]] io::PortStatus triggerSample (const juce::String& hashHex, std::int64_t trackId, int velocity,
                                                int padId, std::int64_t captureStreamPosition,
                                                IngressSource source = IngressSource::performance);

    // Story 12 (AD-23): the NOTE-QUALIFIED ingress — the same SPSC channel
    // beside triggerSample. `padId` is the INSTRUMENT pad (the voice's
    // mute/mask/recording identity; NOTE mode's touched pad is only the key
    // surface — the grid hands the shell the touched pad and the shell maps
    // the chromatic note, the shell owns that mapping's feed). `note` is a
    // MIDI key 0..127; a hit naming a melodic program selects the zone by key
    // containment + velocity band through the ONE enforcement point. The
    // port only range-checks (it cannot see the program kind — the doc's
    // kind lives in the snapshot); the DRAIN's kind gate enforces the
    // semantics: a note-qualified hit against a drum-kind program is dropped
    // there (the UI gates NOTE mode on the kind — this is defence in depth,
    // never the primary rule). A zone whose entry is not hydrated pends
    // whole (the existing channel) and starts at the boundary after the
    // publish.
    [[nodiscard]] io::PortStatus triggerPadNote (int padId, int note, int velocity,
                                                 std::int64_t captureStreamPosition,
                                                 IngressSource source = IngressSource::performance);
    // Story 12: the note-off — the release half of a NOTE-mode hold, through
    // the same ingress channel (one performance-input port, AD-23). Every
    // active melodic voice of (padId, note) enters the authored release at
    // the next buffer; a note that is not sounding is a silent no-op.
    // Story 21: the release also closes a recorded press. `captureStreamPosition`
    // is the touch-up's latency-model stamp (the same conversion the press
    // used); -1 means unstamped — the voice note-off only, nothing recorded.
    // `note` may be kNoteUnset (a drum pad's record-only release stores the
    // sentinel and cuts no voice).
    [[nodiscard]] io::PortStatus releasePadNote (int padId, int note,
                                                std::int64_t captureStreamPosition = -1);

    //==========================================================================
    // Lock-free telemetry reads (AD-3/AD-22). The UI renders time ONLY from here.
    //==========================================================================

    [[nodiscard]] bool readEngineTelemetry (EngineTelemetryFrame& out) const;
    [[nodiscard]] bool readRtTelemetry (RtTelemetryFrame& out) const;

    //==========================================================================
    // RT (AudioClientCallback) — no allocation, no locking, no file I/O, no
    // blocking wait (AD-3).
    //==========================================================================
    void processAudio (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition) override;

    //==========================================================================
    // Story 16 (CAP-13/AD-16): the export render pass — the LIVE processAudio
    // body with an optional per-strip stem tap (the mixer's stem accumulator).
    // Only the offline exporter calls this, on its own Engine instance with no
    // engine thread running; the caller supplies `stemCount` buffers, one per
    // snapshot strip (each ≥ 2 channels, ≥ the buffer's frame count), and
    // reads the strip's post-fader/post-insert contribution for this call.
    // processAudio itself is bit-identical to before (the tap stays off).
    //==========================================================================
    void processAudioForExport (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition,
                                juce::AudioBuffer<float>* stemBuffers, int stemCount);

    //==========================================================================
    // Deterministic test seam: one engine-thread iteration (drain commands,
    // notice revisions, hydrate, publish, reclaim, telemetry) without a thread.
    // Only for pull-driver tests and while no engine thread is running.
    //==========================================================================
    bool runEngineLoopOnce();

    //==========================================================================
    // S4 (hands-check 2026-12-05): the arrangement-take timeline sanitizer is
    // a PURE function and public — the headless tests drive it directly. A
    // take that runs past the arrangement timeline keeps what fits: spans
    // starting past the end drop, spans overrunning it clamp.
    //==========================================================================
    struct ArrangeTakeTrim
    {
        int droppedSpans = 0;
        int clampedSpans = 0;
    };
    [[nodiscard]] static std::vector<project::ArrangementSpan>
        sanitizeArrangementTake (const std::vector<project::ArrangementSpan>& spans, ArrangeTakeTrim& trim);

private:
    static constexpr std::size_t kCommandQueueCapacity = 256;   // power of two
    static constexpr std::size_t kNoteIngressCapacity  = 256;   // power of two
    static constexpr std::size_t kHydrateQueueCapacity = 64;    // power of two
    // Story 10: the recorded-hit ring (RT → engine), power of two — bounded,
    // and a full ring refuses visibly (never a silent drop).
    static constexpr std::size_t kRecordedHitRingCapacity = 256;
    static constexpr int kMaxPreviews = kMaxTracks;
    static constexpr int kMaxPendingHits = 16;                  // hits waiting for hydration
    // Story 7 (AD-10): ONE live drag per pad, in a bounded slot table — a 9th
    // concurrent drag refuses visibly (AD-5: never a silent drop).
    static constexpr int kMaxLayerPreviews = 8;

    // AD-23 ingress event: the full hex hash (hydration failures name it), the
    // routing track and the velocity. Fixed layout — no strings on the RT side.
    // Story 6: the pad identity and the capture stamp (the consuming-boundary
    // clamp happens on the RT side; the ring carries the raw stamp).
    // Story 12: the note identity (kNoteUnset for the drum/plain hits) and
    // the release half of a NOTE-mode hold (a release event carries no
    // velocity — the authored release fades the matching voices).
    struct NoteEvent
    {
        char hashHex[65] {};
        std::int64_t trackId = 0;
        int velocity = kMaxVelocity;
        int padId = -1;
        std::int64_t captureStreamPosition = 0;
        std::int16_t note = (std::int16_t) kNoteUnset;
        bool release = false;
        bool audition = false;   // story 18: playback preview, never refused by playbackOnly
    };

    // RT-only retry slot: a hit whose data the pool has not hydrated yet waits
    // here (fixed capacity) and is re-resolved against each fresh snapshot, so
    // the voice starts at the first boundary after hydration publishes (the
    // matrix's not-hydrated row). A hydration failure for its data drops it.
    // Story 7: a PROGRAM hit pends whole when a SOUNDING candidate layer's
    // entry is missing, and re-resolves against the CURRENT snapshot (the
    // program may have changed mid-wait; a program that vanished drops the
    // hit). A plain pending hit whose pad's program ARRIVED resolves as a
    // program hit, never a plain one.
    struct PendingHit
    {
        char hashHex[65] {};
        std::int64_t trackId = 0;
        int velocity = 0;
        int padId = -1;
        std::int64_t captureStreamPosition = 0;
        bool fromProgram = false;      // pended by triggerPadProgram (whole-hit)
        int gateFrames = 0;            // story 9: the step gate survives the hydration wait
        std::int16_t note = (std::int16_t) kNoteUnset;   // story 12: the melodic pend re-selects the zone
                                                          // from the CURRENT snapshot on re-resolve
        std::uint64_t refusalStampAtPend = 0;   // the refusal watermark when the hit pended — only a failure
                                                // NEWER than the pend drops it (an old failure frame persists
                                                // in the snapshot; it must not kill a later pend of the same hash)
    };

    struct HydrateRequest
    {
        char hashHex[65] {};
    };

    struct MixerPreview
    {
        bool active = false;
        std::int64_t trackId = 0;
        int level = 0;
        int pan = 0;
    };

    // Story 13 (AD-10): the send drag's and the insert editor's non-undoable
    // previews — ONE live drag per track (the mixer pane's slots, kMaxPreviews
    // bounded). Applied into the STAGING snapshot at publish; cleared by the
    // committing doc revision or an explicit clear.
    struct SendPreview
    {
        bool active = false;
        std::int64_t trackId = 0;
        int bus = 1;         // 1..kMaxSendBuses
        int amount = 0;      // 0..127
    };

    struct InsertPreview
    {
        bool active = false;
        std::int64_t target = 0;   // a track id, or kNoTrackId for the master (D6)
        int slot = 0;              // 0..kMaxInsertsPerTrack-1 / kMaxMasterInserts-1
        int paramId = 0;           // -1 = the type switch (value = the type); 0..3 the parameter index
        int value = 0;
    };

    // Story 7 (AD-10): one live editor drag — the pad, the layer, the single
    // parameter and its persisted integer value. Applied into the STAGING
    // snapshot at publish (the playback data re-derived on the engine thread);
    // cleared by the committing doc revision or an explicit clear.
    struct LayerPreview
    {
        bool active = false;
        int padId = -1;
        int layerIndex = 0;
        int paramId = 0;
        int value = 0;
    };

    // Story 10: one recorded hit the RT hands the engine thread — the pad, the
    // velocity (the tier value at hit time) and the capture TRANSPORT time the
    // hit's latency-model stamp maps to (the RT owns the transport anchor;
    // the engine never re-derives the timing, AD-4/AD-23). Story 12: the note
    // identity — a NOTE-mode hit's records are note-keyed (the chord rule).
    // Story 21: a release record carries the pressSequence of the press it
    // closes (the RT open-press table pairs them, so two presses of one pad
    // never swap releases).
    struct RecordedHit
    {
        int padId = -1;
        int velocity = 0;
        std::int64_t captureTransport = 0;
        std::int16_t note = (std::int16_t) kNoteUnset;
        bool release = false;
        std::uint32_t pressSequence = 0;
    };

    // Story 10 (AD-24): the take buffer — ENGINE state (never persisted, never
    // undoable), a bounded slot table keyed by (bank, pad, absolute grid 16th),
    // LAST-WINS per key: a later hit on the same key replaces velocity and
    // capture time. The residual and the slot index are computed AT DRAIN
    // TIME — the tempo/swing/length the hit was played against — and the
    // commit copies them (a mid-take tempo change never recomputes an
    // earlier hit's residual). The commit folds the table into ONE undoable
    // command.
    struct TakeSlot
    {
        bool used = false;
        int bank = 0;
        int pad = 0;
        std::int64_t gridSixteenth = 0;   // the absolute 16th the hit round-captures to
        int slotIndex = 0;                // gridSixteenth % the length at drain time
        int velocity = 0;
        std::int64_t captureTransport = 0;
        std::int64_t residual = 0;        // captureTransport − the slot's swung line at drain time
        int note = kNoteUnset;            // story 12: the last-wins key's note (drums keep the sentinel)
        // Story 21: the recorded press's pairing and its measured hold. An
        // unreleased press (or a press whose release arrived after Stop, after
        // disarm or not at all) commits kStepLengthNatural.
        std::uint32_t pressSequence = 0;
        bool open = false;
        std::int64_t heldSamples = 0;
        int lengthPercent = kStepLengthNatural;
    };

    // Story 14 (AD-22/AD-24): one track's clip state — ENGINE state, one row
    // per doc track (found by track id; the doc rebuild prunes removed
    // tracks and every pass ensures a row per live track). activeClipId 0 =
    // the track plays the global pattern's rows for its routed pads (the
    // base state, D9). A pending change applies at the next bar boundary
    // (D2/D11): pendingClipId 0 = the stop target; the boundary is the
    // pending bar's grid line, engine-scheduled from sample position (the
    // scheduleNextBarLaunch math). The launch bar/flags drive the follow
    // scheduler and the armed capture's recording (follows only for LIVE
    // launches; playback-sourced events are never re-captured).
    struct ClipTrackState
    {
        std::int64_t trackId = 0;
        std::int64_t activeClipId = 0;
        std::int64_t launchBar = 0;      // the active clip's launch bar (the follow schedule's anchor)
        bool liveLaunch = false;         // launched live (follows eligible; captured)
        std::int64_t followTargetId = 0; // the follow target resolved at launch (nextInTrack; 0 = none)
        bool pending = false;
        std::int64_t pendingClipId = 0;  // 0 = the stop target (the base rows)
        std::int64_t pendingBar = 0;     // the boundary's bar index
        int pendingSource = 0;           // the pending change's source (0 arrangement / 1 follow / 2 live)
    };

    // The engine thread's desired state, copied into the staging snapshot on
    // publish (the staging slot is a recycled old snapshot — never read from it).
    struct DesiredState
    {
        int tempoMilliBpm = 120000;
        int streamRateHz = (int) kDefaultSampleRateHz;
        bool metronomeEnabled = false;
        PadMask padMuteMask;                    // story 6: engine state (AD-24)
        MuteGroupMask muteGroupMask;            // story 7: engine state (AD-24)
        // Story 10 (AD-22/AD-24): record arm, note repeat and the held-pad
        // mask — the padMuteSet pattern (target-state commands land here).
        bool recordArmed = false;
        bool noteRepeatEnabled = false;
        PadMask padHeldMask;
        int padHeldVelocity[kPadCount] {};      // the velocity a held pad re-fires at
        int padHeldNote[kPadCount] {};          // story 12: the note a held pad re-fires (kNoteUnset = drum)
        // Story 11 (AD-21/AD-22/AD-24): the mic-capture gate — commanded
        // ENGINE state with a gate generation (bumped only on a target
        // change, so telemetry never fabricates a change); and the pending
        // audition-stop request (the latest one wins; every request applies
        // at most once on the RT side by its own sequence watermark).
        // Story 18: `micCaptureRequested` is the story-11 command's target;
        // the PUBLISHED gate is requested && ! playbackOnly (refreshMicGate —
        // the one place that composes them, so a disconnect never re-opens a
        // gate something else closed).
        bool micCaptureRequested = true;
        bool micCaptureAllowed = true;   // the PUBLISHED value: requested && ! playbackOnly
        std::uint32_t micCaptureGateGeneration = 0;
        // Story 18 (AD-12/AD-21/AD-22): the playback-only output mode — ONE
        // engine-owned flag (the padMuteSet pattern) with its own generation.
        bool playbackOnly = false;
        std::uint32_t playbackOnlyGeneration = 0;
        std::uint64_t stopHashSeq = 0;
        char stopHashHex[65] {};
        // Story 22: the project reset's voice-cut watermark and its generation
        // (the shells' mirror re-seed trigger — a reset lands revision 0).
        std::uint64_t voiceCutSeq = 0;
        std::uint32_t resetGeneration = 0;
        std::uint64_t opPlaySeq = 0;
        std::uint64_t opStopSeq = 0;
        std::uint64_t opLocateSeq = 0;
        std::int64_t locateTargetSamples = 0;
        SnapshotStrip strips[kMaxTracks] {};
        int stripCount = 0;
        // Story 13 (D4/D6/AD-24): the track mute/solo ENGINE state (keyed by
        // track id — the padMuteSet pattern) and the master block.
        TrackEngineFlags trackFlags {};
        SnapshotMaster master {};
        MixerFeed mixerFeed {};
        PadProgramSnapshot programs[kPadCount] {};   // story 7: rebuilt from the doc on revision
        seq::ResolvedWindow seqWindow {};            // story 9: the scheduler's resolved events (AD-15)
        seq::ResolvedWindow repeatWindow {};         // story 10: the note-repeat resolved events
        PatternFeed patternFeed {};                  // story 10: the mirrors' re-sync feed (AD-24)
        // Story 14 (AD-24): the Session/Arrange panes' feeds. The per-track
        // clip table's ONE home is the Engine's own clipStates_ (the live
        // table); the armed capture and the arrangement-play flags' one home
        // is the engine-thread state (the reflected feeds carry them to the
        // shells).
        SessionFeed sessionFeed {};
        ArrangeFeed arrangeFeed {};
        // Story 15 (AD-24/D12): the per-track audio feed's engine-side copy.
        TrackAudioFeed trackAudioFeed {};
    };

    void engineLoop();
    void drainCommands();
    void applyCommand (EngineCommand& command);
    // Story 22: the project reset's one implementation (engine thread only).
    void applyProjectReset (std::uint64_t sequence);
    // Story 34: the project switch's one implementation (engine thread only).
    void applyProjectOpen (std::uint64_t sequence, const juce::String& logicalPath);
    // Story 34: the post-success swap teardown shared by reset and open (the
    // controller has already replaced the project).
    void clearStateForProjectSwap (std::uint64_t sequence);
    // Story 18 (AD-21): composes the published mic gate from the story-11
    // command target and the playback-only mode. Generation counts CHANGES of
    // the published value only.
    void refreshMicGate();
    bool noticeDocRevision();
    [[nodiscard]] bool drainHydrateRequests();
    bool hydrateHash (const char* hashHex);   // false + a visible refusal when the hydration fails
    void applyTrackFlagsToDesired();           // story 13: the D4 flags onto the desired strips
    void publishSnapshot();
    void publishEngineTelemetry();
    // Story 9 (AD-15): the sequencer feed. The scheduler is a pure function of
    // (pattern, tempo, rate, pass start, seed), so a re-scope is deterministic:
    // it runs on every doc/transport revision (seqDirty_), whenever the playhead
    // enters the window's second pass (the loop-continuity lookahead), and on
    // the first loop pass — never while the playhead is stopped.
    void rebuildSequencerWindow();
    [[nodiscard]] bool sequencerWindowStale();
    // Story 10: the capture session's engine-thread machinery — the schedule
    // (count-in pre-roll / next-bar launch, from sample position, AD-4), the
    // phase readout, the take buffer (drain, last-wins, commit as ONE command
    // on the engine thread) and the AD-17 quiescence hold while a take is
    // pending commit.
    void updateCapturePhase();                 // the readout, from the RT's stream clock
    void setCapturePhase (CapturePhase phase); // the command-driven transitions (+ the readout's dirty flag)
    void scheduleCountIn (const RtTelemetryFrame& rt);         // armed + play pressed while stopped
    void scheduleNextBarLaunch (const RtTelemetryFrame& rt);   // armed while the transport plays
    void cancelCaptureSchedule();              // disarm/stop during the count: nothing accumulates
    void commitTake();                         // stop/disarm while capturing: ONE undoable command
    void drainRecordedHits();                  // RT → engine take table (last-wins)
    void clearTake();
    void syncCaptureHold();                    // AD-17: the gate holds while a session is pending commit
    [[nodiscard]] bool rtPlayingNow();
    // Story 10: the capture schedule's honest playhead — while a locate's
    // application may not have reached the telemetry, its TARGET is it.
    [[nodiscard]] std::int64_t rtEffectivePlayhead (const RtTelemetryFrame& rt) const;
    void refreshPatternFeed();                 // the shells' mirror re-sync source (AD-24)
    void refreshMixerFeed();                   // story 13: the mixer feed's one copy (AD-24)
    // Story 14 (AD-4/AD-22): the clip layer's engine-thread machinery — the
    // boundary scheduler (the scheduleNextBarLaunch math), the follow
    // scheduler, the arrangement span walker, the armed capture's take and
    // its commit (the commitTake pattern), the composite builder and the two
    // panes' feeds.
    void updateClipBoundaries();
    [[nodiscard]] std::int64_t currentBarIndex (const RtTelemetryFrame& rt) const;
    [[nodiscard]] std::int64_t barIndexAt (std::int64_t transportSamples) const;
    [[nodiscard]] int findClipStateIndex (std::int64_t trackId) const;
    int findOrAddClipState (std::int64_t trackId);
    void queueClipPending (int slotIndex, std::int64_t clipId, std::int64_t bar, int source);
    void applyClipPending (int slotIndex, std::int64_t currentBar);
    void resolveFollowTarget (int slotIndex);
    void scheduleFollowFor (int slotIndex, std::int64_t currentBar);
    void walkArrangementSpans (std::int64_t curBar);
    void applySpanSetAt (std::int64_t bar);
    void recordSpanEvent (bool launch, std::int64_t clipId, std::int64_t bar);
    void noteSpanTakeDrop (const juce::String& why);
    void commitArrangementTake();
    void syncSessionTakeHold();
    void rebuildClipStatesFromDoc();
    [[nodiscard]] bool buildCompositePattern();   // true when any track carries an active clip
    void refreshSessionFeed();
    void refreshArrangeFeed();
    // Story 15 (AD-4/AD-6/AD-20/AD-24): the region streaming layer — the
    // engine-thread derivation of each track's region rows (the ONE bar-grid
    // helper's start/end samples, versioned per doc revision), the cache paths
    // (the ONE importer's streamCachePathFor), the 1 ms service walk that
    // fills the preallocated rings through the file port, the transport ops'
    // re-anchor, and the per-track audio feed.
    void refreshRegionRows();
    void serviceStreamers();
    void serviceStreamersAt (std::int64_t originSample);
    void serviceStreamerPass (bool fixedOrigin, std::int64_t fixedOriginSample);
    void reanchorStreamers();
    void refreshTrackAudioFeed();
    // Story 16 (AD-16): the ONE buffer-render body shared by processAudio (the
    // live path, no stem tap) and processAudioForExport (the exporter's pass).
    void renderBlock (juce::AudioBuffer<float>& buffer, std::int64_t samplePosition,
                      juce::AudioBuffer<float>* stemBuffers, int stemCount);
    void drainIngress (const EngineSnapshot& snapshot, std::int64_t boundary);
    void resolvePendingHits (const EngineSnapshot& snapshot, std::int64_t boundary);
    void pendHit (const NoteEvent& event, bool fromProgram, std::uint64_t refusalStamp);
    // Story 6 (the plain path): the story-5 hash-level trigger, extended by the
    // pad identity. Bit-identical to the pre-story-7 render (identity playback
    // parameters) — the program-absent fallback and the golden scenario ride it.
    void triggerPlainHit (const char* hashHex, std::int64_t trackId, int velocity, int padId,
                          std::int64_t captureStreamPosition, const EngineSnapshot& snapshot, std::int64_t boundary);
    // Story 7 (AD-18/AD-5): the ONE layered enforcement point — pad mute, then
    // velocity-band selection, then mute-group silence, then the whole-hit
    // hydration pend (bounded retry, re-resolved against the current
    // snapshot), then the 64/32 whole-hit budget refusal (never a partial
    // layer set), then the choke cuts, then one voice per sounding layer in
    // doc order. Live and sequenced hits share this point (AD-18).
    //
    // Story 9: the sequenced hit's sample-exact start offset within the
    // consuming sub-block (the voice outputs silence until it — the live path
    // passes 0 and renders bit-identically) and the step's gate in output
    // frames (0 = natural decay; > 0 the voice self-cuts on the shared fast
    // ramp). The signature gains these two parameters; the ORDERING above is
    // unchanged.
    //
    // Story 12: the signature gains the NOTE (−1 = a drum hit, identity
    // semantics) and the fixed ordering's SECOND step becomes kind-dependent —
    // a melodic program selects the ZONE (key containment + velocity band,
    // the clamp for a note beyond every zone), a drum program the velocity
    // band exactly as before (the note is ignored). The mute check, the
    // hydration pend, the 64/32 budget, the choke cuts (drums only — melodic
    // zones have no groups) and the one-voice-per-sounding-note stages are
    // shared; live and sequenced hits share the point (AD-18).
    void triggerPadProgram (const char* hashHex, int velocity, int padId,
                            std::int64_t captureStreamPosition, const EngineSnapshot& snapshot, std::int64_t boundary,
                            int startOffsetFrames = 0, int gateFrames = 0, int note = kNoteUnset);
    // Story 9 (AD-15/AD-18): the RT consumes the snapshot's resolved events —
    // the events whose TRANSPORT time falls inside this sub-block's transport
    // window, in order, each through the ONE enforcement point with its
    // sample-exact offset and gate. Events before the window are already
    // delivered history: never re-delivered, never re-evaluated.
    void consumeSequencedEvents (const EngineSnapshot& snapshot, std::int64_t blockStreamStart, int frames);
    // Story 10: the shared resolved-event consumption — the sequencer's
    // window and the note-repeat's window ride the same loop; a repeat
    // firing records when the capture is open and the firing's transport
    // time is inside the capture window (exactly on its swung grid line, so
    // the recorded offset is 0 by construction).
    void consumeResolvedEvents (const seq::ResolvedWindow& window, const EngineSnapshot& snapshot,
                                std::int64_t blockStreamStart, int frames, bool fromRepeatWindow);
    // Story 10 (AD-23): a recorded hit enters the engine through the bounded
    // RT → engine ring; a full ring refuses visibly (never a silent drop).
    // Story 12: the note rides the record (the chord rule). Story 21: a release
    // record rides the same ring (its pressSequence pairs it with its press);
    // returns false after publishing the ring-full refusal.
    [[nodiscard]] bool pushRecordedHit (int padId, int velocity, std::int64_t captureTransport,
                                        int note = kNoteUnset, bool release = false,
                                        std::uint32_t pressSequence = 0);
    // Story 21: RT record helpers — a recorded press takes a sequence and an
    // open-table row; its release finds the OLDEST open row with the same
    // (pad, note), removes it and pushes the paired release record.
    void recordPress (int padId, int velocity, std::int64_t captureTransport, int note);
    void recordRelease (int padId, int note, std::int64_t captureTransport);

    [[nodiscard]] io::PortStatus pushCommand (EngineCommand&& command);
    void noteEngineRefusal (RefusalCode code, const juce::String& reason, const char* detail = "");

    // Story 26.4 (Epic 1 retro A11): the per-command-kind bodies of
    // applyCommand, one private handler each - defined in EngineApply.cpp.
    // applyCommand (Engine.cpp) keeps the switch dispatch, in the same order.
    void applyTransportPlayCommand (EngineCommand& command);
    void applyTransportStopCommand (EngineCommand& command);
    void applyTransportLocateCommand (EngineCommand& command);
    void applyMetronomeSetCommand (EngineCommand& command);
    void applyPadMuteSetCommand (EngineCommand& command);
    void applySetMuteGroupCommand (EngineCommand& command);
    void applyRecordArmSetCommand (EngineCommand& command);
    void applyNoteRepeatSetCommand (EngineCommand& command);
    void applyPadHeldSetCommand (EngineCommand& command);
    void applyMicCaptureGateSetCommand (EngineCommand& command);
    void applyPlaybackOnlySetCommand (EngineCommand& command);
    void applyStopHashVoicesCommand (EngineCommand& command);
    void applyClipStateSetCommand (EngineCommand& command);
    void applyCaptureArmSetCommand (EngineCommand& command);
    void applyArrangementPlaySetCommand (EngineCommand& command);
    void applyUndoDocCommand (EngineCommand& command);
    void applyRedoDocCommand (EngineCommand& command);
    void applyPadProgramPreviewSetCommand (EngineCommand& command);
    void applyPadProgramPreviewClearCommand (EngineCommand& command);
    void applyMixerPreviewSetCommand (EngineCommand& command);
    void applyMixerPreviewClearCommand (EngineCommand& command);
    void applyTrackMuteSetCommand (EngineCommand& command);
    void applyTrackSoloSetCommand (EngineCommand& command);
    void applyMixerSendPreviewSetCommand (EngineCommand& command);
    void applyMixerSendPreviewClearCommand (EngineCommand& command);
    void applyInsertPreviewSetCommand (EngineCommand& command);
    void applyInsertPreviewClearCommand (EngineCommand& command);
    void applyProjectResetCommand (EngineCommand& command);
    void applyProjectOpenCommand (EngineCommand& command);
    void applyDocCommandCommand (EngineCommand& command);
    // Story 33 D33-d: the slow-apply line, emitted after the revision rebuild.
    void finishSlowApplyLog();
    void rebuildStripsFromDoc();
    void rebuildProgramsFromDoc();
    // The engine thread's one derivation of a layer's precomputed playback data
    // (gains, the literal-table ratio, filter coefficients through the fixed
    // polynomial sine, envelope increments in samples) — deterministic core
    // math, no libm transcendentals (AD-7), re-run by the preview overlay at
    // publish.
    static void computeLayerDerived (const project::PadLayer& layer, int rateHz, SnapshotLayer& out);
    // Story 12: the melodic twin — a zone row's precomputed playback data
    // from the program-level SHARED filter/env (CAP-7's THE one) and the
    // zone's own range/band/loop. The stored→project loop-frame conversion
    // happens HERE, exactly once per program rebuild (one documented
    // round-nearest integer scale from the entry's stored rate — the RT never
    // converts, AD-6); the entry's actual length clamps the loop end. A
    // null entry (not yet hydrated) leaves the loop frames 0 (re-derived when
    // the hydration walk publishes the entry).
    static void computeZoneDerived (const project::InstrumentZone& zone, const project::PadProgram& program,
                                    int rateHz, const SamplePool::Entry* entry, SnapshotLayer& out);
    // Story 13: the ONE insert-row derivation — the doc's typed slot → the
    // snapshot row (type, params, the precomputed coefficients through
    // dsp::deriveEffectParams, and the type-switch stamp: bumped when the row's
    // TYPE changes against the previous desired row, never on a parameter edit).
    static void deriveInsertRow (const project::InsertSlot& docInsert, int rateHz,
                                 const SnapshotInsert& previous, SnapshotInsert& out);
    // Story 13: the insert preview's ONE-field overlay onto the doc row (the
    // type switch or the parameter drag) — shared by the strip and master
    // preview paths.
    static void applyInsertPreviewField (project::InsertSlot& row, int paramId, int value);
    // The fixed polynomial sine delegates to dsp's ONE authority (AD-7: one
    // evaluation, shared by the whole filter family).
    [[nodiscard]] static float fixedSin (float x) noexcept;
    [[nodiscard]] static float panGainL (int pan) noexcept;
    [[nodiscard]] static float panGainR (int pan) noexcept;
    [[nodiscard]] static int findStripIndex (const EngineSnapshot& snapshot, std::int64_t trackId) noexcept;
    [[nodiscard]] static const SamplePool::Entry* findPoolEntry (const EngineSnapshot& snapshot, std::uint64_t hashKey) noexcept;

    project::ProjectController& controller_;
    io::IFileAccessPort& storeFs_;
    io::IPlatformServicesPort& services_;
    juce::String storeDirectory_;

    SpscQueue<EngineCommand, kCommandQueueCapacity> commands_;
    SpscQueue<NoteEvent, kNoteIngressCapacity> ingress_;
    SpscQueue<HydrateRequest, kHydrateQueueCapacity> hydrateRequests_;
    SpscQueue<RecordedHit, kRecordedHitRingCapacity> recordedHits_;   // story 10: RT → engine

    SnapshotExchange exchange_;
    SamplePool pool_;
    VoicePool voices_;
    MixerGraph mixer_;
    Transport transport_;

    SeqlockTelemetry<RtTelemetryFrame> rtTelemetry_;
    SeqlockTelemetry<EngineTelemetryFrame> engineTelemetry_;

    std::thread thread_;
    std::atomic<bool> running_ { false };
    std::atomic<std::uint64_t> sequenceCounter_ { 0 };

    // ---- engine-thread-only state ----
    DesiredState desired_;
    MixerPreview previews_[kMaxPreviews] {};
    SendPreview sendPreviews_[kMaxPreviews] {};           // story 13: one send drag per track
    InsertPreview insertPreviews_[kMaxPreviews] {};       // story 13: one insert drag per track/master
    LayerPreview layerPreviews_[kMaxLayerPreviews] {};   // story 7: one live drag per pad slot
    std::uint64_t appliedSequence_ = 0;
    std::int64_t lastRevision_ = -1;
    std::uint32_t generation_ = 0;
    std::uint64_t refusalStamp_ = 0;
    Refusal lastRefusal_ {};
    bool dirty_ = true;
    // Story 9 (AD-15): the sequencer feed's engine-thread bookkeeping — the
    // resolved coverage, the playhead mirror (the RT telemetry read's last
    // known value), the pending-locate watermark and the re-scope flag.
    bool seqDirty_ = true;
    std::int64_t seqResolvedFirstSixteenth_ = -1;
    std::int64_t lastSeqPlayhead_ = 0;
    std::uint64_t seqResolvedLocateSeq_ = 0;

    // ---- story-10 engine-thread capture state (AD-24: engine state — never
    // persisted, never undoable; the take buffer, the schedule and the phase
    // live here) ----
    CapturePhase capturePhase_ = CapturePhase::idle;   // the published readout
    bool capturePending_ = false;                      // a scheduled/open capture session exists
    bool captureWithPlay_ = false;                     // 0 count-in bars: capture opens when the transport starts
    std::int64_t captureStartStream_ = 0;              // valid when capturePending_ && !captureWithPlay_
    std::int64_t captureStartTransport_ = 0;           // the recorded-hit window's transport start
    std::int64_t lastStreamPosition_ = 0;              // the RT's stream clock (AD-4's schedule input)
    bool captureHoldActive_ = false;                   // the AD-17 gate hold while a session is pending
    Transport::ScheduledClick countInClicks_[kMaxCountInClicks] {};
    int countInClickCount_ = 0;
    TakeSlot take_[kMaxPatternSteps] {};
    int takeCount_ = 0;
    int takeDistinctCount_ = 0;                        // distinct slots seen (the table's honest overflow count)
    bool repeatDirty_ = false;                         // the note-repeat window's re-scope flag

    // Story 10: the locate anchor's pending flag — while a locate command's
    // application may not have reached the RT telemetry yet (the RT applies
    // the op at its next buffer), the locate TARGET is the honest playhead
    // for the capture schedule's anchors. Cleared when the transport plays
    // off the target (the telemetry has caught up) or a stop re-freezes.
    bool locateAnchorPending_ = false;
    // Story 33 D33-d: the pending slow-apply measurement (engine thread only).
    std::chrono::steady_clock::time_point slowApplyStart_ {};
    juce::String slowApplyLabel_;
    bool slowApplyPending_ = false;

    // ---- story-14 engine-thread clip/arrangement state (AD-24: engine state
    // — never persisted, never undoable) ----
    ClipTrackState clipStates_[kMaxTracks] {};   // aligned to the strips' indexes
    int clipStateCount_ = 0;
    // The captureArmSet / arrangementPlaySet target states (the padMuteSet
    // pattern; D4/D5).
    bool sessionCaptureArmed_ = false;
    bool arrangementPlay_ = false;
    // The armed capture's take (D4): the open launches and the closed spans,
    // bounded by the span budget — full = further events dropped with a
    // counted refusal naming the numbers (the story-10 recorded-hit-ring
    // pattern).
    struct OpenSpanLaunch { std::int64_t clipId = 0; std::int64_t launchBar = 0; };
    OpenSpanLaunch openSpanLaunches_[kMaxClipsTotal] {};
    int openSpanLaunchCount_ = 0;
    project::ArrangementSpan takenSpans_[kMaxArrangementSpans] {};
    int takenSpanCount_ = 0;
    std::int32_t droppedSpanEvents_ = 0;
    bool spanTakeDropLogged_ = false;
    // The arrangement walk's orphan-span skip: the refusal latches once per
    // doc revision (the same span would re-emit it at every covered bar for
    // every track row); the doc rebuild resets the latch.
    bool orphanSpanSkipLogged_ = false;
    // The arrangement playback's span-walk bookmark (D5): the last bar the
    // walker applied (a resume/locate re-applies the set at the current bar
    // first — arrWalkValid_ invalidates on the stop and the locate edges).
    std::int64_t arrAppliedBar_ = -1;
    bool arrWalkValid_ = false;
    // The pending change's source codes (kClipSourceArrangement/Follow/Live;
    // the conflict resolution is the source-priority rule in
    // queueClipPending), the locate-edge latch (armed at the locate's drain,
    // consumed at the next boundary pass — the edge fires whatever the
    // transport was doing when the locate was commanded), the session take's
    // own gate hold.
    bool locateEdgeArmed_ = false;
    bool sessionHoldActive_ = false;
    // The composite pattern's scratch (rebuilt per re-scope; engine-thread
    // only — the resolveWindow input when any clip is active; the global
    // pattern verbatim otherwise, the golden unchanged).
    project::Pattern compositePattern_;

    // ---- story-15 engine-thread region/stream state (AD-24: the rings and
    // their read positions are the TrackStreamers' own; the region rows are
    // the doc's per-revision derivation; the feed's engine-side copy is
    // desired_) ----
    // ONE streamer per doc track (aligned to the strips' doc-order indexes —
    // AD-6: preallocated rings at construction, never allocated in the
    // playback path).
    TrackStreamer streamers_[kMaxTracks] { TrackStreamer (0), TrackStreamer (1), TrackStreamer (2), TrackStreamer (3),
                                           TrackStreamer (4), TrackStreamer (5), TrackStreamer (6), TrackStreamer (7) };
    // The per-track region rows (the versioned bounds the streamers walk) and
    // their cache paths (the ONE importer's streamCachePathFor — parallel
    // arrays; engine-thread only).
    TrackStreamer::RegionRow regionRows_[kMaxTracks][kMaxRegionsTotal] {};
    juce::String regionCachePaths_[kMaxTracks][kMaxRegionsTotal] {};
    int regionRowCount_[kMaxTracks] {};
    std::int64_t lastMissingRegion_[kMaxTracks] {};   // the named missing-cache refusal's latch

    // ---- RT-only state ----
    std::uint64_t appliedPlaySeq_ = 0;
    std::uint64_t appliedStopSeq_ = 0;
    std::uint64_t appliedLocateSeq_ = 0;
    std::uint64_t rtRefusalStamp_ = 0;
    std::uint64_t relayedEngineRefusalStamp_ = 0;   // the last engine refusal relayed into telemetry
    Refusal rtRefusal_ {};
    std::int32_t droppedHydrateRequests_ = 0;
    // Story 18 (AD-21): the cumulative count of performance hits dropped by
    // the playback-only mode (refusal numberA — playback audition/sequenced
    // hits are never counted).
    std::int32_t droppedPerformanceHits_ = 0;
    PendingHit pendingHits_[kMaxPendingHits] {};
    int pendingHitCount_ = 0;
    // Story 10 RT state: capture is open (the RT executing the engine's
    // schedule — hits record while the capture window's rules say so) and the
    // dropped-recorded-hit counter (the full ring's visible refusal number).
    bool rtCaptureOpen_ = false;
    std::int32_t droppedRecordedHits_ = 0;
    // Story 21 RT state: the open-press table. A recorded press takes the next
    // sequence number; its release copies that number onto a release record so
    // the engine thread pairs the RIGHT press (two presses of one pad can be
    // open at once — a flam). Pairing only: no voice state, AD-18 untouched.
    struct RecordedOpenPress
    {
        int padId = -1;
        std::int16_t note = (std::int16_t) kNoteUnset;
        std::uint32_t sequence = 0;
    };
    static constexpr int kMaxOpenRecordedPresses = 2 * kPadsPerBank;
    RecordedOpenPress rtOpenPresses_[kMaxOpenRecordedPresses] {};
    int rtOpenPressCount_ = 0;
    std::uint32_t recordedPressSequence_ = 0;   // monotonic, never reset
    std::int32_t droppedRecordedPairs_ = 0;     // story 21: unpaired presses (refusal numberA)
    // Story 11 RT state: the audition-stop request's applied watermark (the
    // RT applies each stop at most once, at its next buffer — AD-18/AD-22).
    std::uint64_t appliedStopHashSeq_ = 0;
    // Story 22 RT state: the project-reset voice cut's applied watermark.
    std::uint64_t appliedVoiceCutSeq_ = 0;
    // Story 6 RT state: the last PAD-TRIGGERED hit's pad + measured delta
    // (published in the frame every buffer — hash-level hits never publish,
    // triage #9, so the value persists until the next pad hit), the per-hit
    // sequence stamped on every publication (the legs' observe-once key), and
    // the playing mask built at the end of each buffer.
    std::int32_t lastTriggerPadId_ = -1;
    std::int64_t lastTriggerDeltaSamples_ = 0;
    std::uint32_t lastTriggerSequence_ = 0;
};
} // namespace gc::core::engine

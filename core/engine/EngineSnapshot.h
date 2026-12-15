#pragma once

#include <atomic>
#include <cstdint>
#include <type_traits>

#include "Constants.h"
#include "dsp/Effects.h"
#include "engine/SamplePool.h"
#include "engine/Telemetry.h"
#include "engine/Transport.h"
#include "seq/Sequencer.h"

namespace gc::core::engine
{

// FNV-1a 64 over the lowercase hex hash — the snapshot pool map's key (see
// SamplePool.h for the collision argument). Defined in SamplePool.cpp.
[[nodiscard]] std::uint64_t fnv1a64 (const char* text) noexcept;

// Story 13 (AD-5): one insert row — the persisted type + the fixed integer
// parameter row, plus the ENGINE-THREAD precomputed coefficients (the RT only
// multiplies; the derivation lives in dsp::deriveEffectParams) and the type
// switch's stamp (the RT resets the newly-selected instance when it changes).
// Trivially copyable: it travels inside the snapshot.
struct SnapshotInsert
{
    int type = gc::core::kEffectNone;
    int params[gc::core::kInsertParamCount] {};
    std::uint32_t stateStamp = 0;    // bumped once per TYPE change (never on a parameter edit)
    dsp::EffectDerived derived {};
};

// One mixer strip: the doc's persisted level/pan/sends reduced to per-buffer
// gains on the engine thread, so the RT side only multiplies.
//
// Mapping formulas (documented once — the engine is the single authority):
//   level gain   = level / 1000                       (level 1000 = unity)
//   equal-power pan, as a constant-power linear-power taper (IEEE sqrt is
//   exactly rounded, so the gains are bit-identical on every target — AD-7;
//   the cosine-taper refinement is a later character story):
//       panL = sqrt((100 - pan) / 200), panR = sqrt((100 + pan) / 200)
//   strip gainL  = levelGain * panL,  strip gainR = levelGain * panR
//   send gain    = amount / 127 per bus; returns sum to master at unity.
//
// Story 13 (D4): the ENGINE mute/solo flags ride the strip (engine state —
// never persisted, never undoable; the padMute target-state pattern). The RT
// silences muted / non-soloed strips' DRY + SEND contributions while the send
// RETURNS keep ringing (the CAP-12 tail clause). Story 13 (CAP-12): the strip's
// four typed insert rows ride here (slot order = chain order, after the fader,
// before the send split).
struct SnapshotStrip
{
    std::int64_t trackId = 0;
    float gainL = 0.0f;
    float gainR = 0.0f;
    float sendGain[kMaxSendBuses] {};   // indexed bus-1; 0.0f when unused
    bool muted = false;                 // D4: engine state (the mask's reflected flag)
    bool soloed = false;                // D4: engine state
    SnapshotInsert inserts[kMaxInsertsPerTrack] {};
};

// Story 13 (D6/AD-24): the master bus — the level gain and its two insert
// rows (they run AFTER the send returns; no master pan anywhere). The track
// mute/solo ENGINE state (D4) lives in Telemetry.h's TrackEngineFlags (the
// feed's one home; the strips carry the reflected flags).
struct SnapshotMaster
{
    float gain = 1.0f;    // level / 1000
    SnapshotInsert inserts[kMaxMasterInserts] {};
};

// One hash→entry row of the RT's pool view. The entry object is a preallocated,
// stable-address pool slot (AD-5); its PCM is immutable once published.
struct SnapshotPoolEntry
{
    std::uint64_t hashKey = 0;
    const SamplePool::Entry* entry = nullptr;
};

//==============================================================================
// Story 7 (AD-3/AD-24): the immutable per-layer playback data the RT path
// reads. Everything velocity-independent (level/pan gains, the literal-table
// tuning ratio, filter coefficients, envelope increments in samples) is
// precomputed on the ENGINE thread; the RT path performs only multiplies/adds
// and fixed-order accumulation (AD-7). Trivially copyable — it travels inside
// the snapshot.
//
// Story 12: the same row shape serves the melodic zones — keyLow/keyHigh name
// the zone's range (the voice's key-ratio lookup and the strip's paint), and
// loopStartFrames/loopEndFrames are the persisted loop points converted to
// PROJECT-rate frames exactly once in the engine's derivation (0 = no loop).
// A drum row's extension fields stay defaulted and untouched (the drum
// derivation is today's code path, byte-identical — the golden).
//==============================================================================
struct SnapshotLayer
{
    char hashHex[65] {};                        // the layer's hydration identity (fixed slot, no strings on RT)
    std::uint64_t hashKey = 0;
    const SamplePool::Entry* entry = nullptr;   // nullptr until the engine hydrates it (the hit pends)

    int bandLow = gc::core::kDefaultBandLow;    // inclusive velocity band 1..127
    int bandHigh = gc::core::kDefaultBandHigh;
    int chokeGroup = 0;                         // 0..8 (0 = none); the voice inherits both
    int muteGroup = 0;                          // from its layer

    // Story 12: the melodic zone's range + loop (drum rows leave these
    // defaulted; keyLow/keyHigh 0..127, the loop frames in project rate).
    int keyLow = 0;
    int keyHigh = 0;
    std::int64_t loopStartFrames = 0;           // project-rate frames; loopEndFrames 0 = no loop
    std::int64_t loopEndFrames = 0;

    // Precomputed playback data (the engine's one derivation, documented in
    // Engine.cpp's computeLayerDerived):
    float gainL = 0.0f;                 // (level/1000) × panL — velocity multiplies at trigger
    float gainR = 0.0f;
    double ratio = 1.0;                 // the literal kTuneRatios entry (the read position advances by it)
    int filterType = 0;                 // 0 off, 1 LP, 2 HP
    float filterF1 = 0.0f;              // the cascade coefficient (2·fixedSin(ω/2), clamped 1.4)
    float filterG = 0.0f;               // the bounded mid-band resonance boost
    float envAttackInc = 0.0f;          // per-output-frame envelope increments (a tuned layer's
    float envDecayInc = 0.0f;           // envelope stays real-time)
    float envSustainLevel = 1.0f;
    int releaseFrames = 0;              // releaseMs at the stream rate; 0 = the voice ends at the data's end
};

struct PadProgramSnapshot
{
    int kind = gc::core::kPadProgramKindDrum;   // story 12: the kind discriminator (0 drum, 1 melodic)
    int layerCount = 0;                 // 0 = the pad carries no program in this snapshot
    int zoneCount = 0;                  // melodic kind: 1..kMaxInstrumentZones (the row budget below)
    int outputStripIndex = -1;          // story 13 (D5): derived once (-1 = master; kNoTrackId or an unknown id)
    SnapshotLayer layers[gc::core::kMaxLayersPerPad] {};
    SnapshotLayer zones[gc::core::kMaxInstrumentZones] {};
};

static_assert (std::is_trivially_copyable_v<PadProgramSnapshot>,
               "the program snapshot rows travel inside the triple buffer (must be trivially copyable)");
static_assert (std::is_trivially_copyable_v<SnapshotStrip> && std::is_trivially_copyable_v<SnapshotMaster>
                   && std::is_trivially_copyable_v<TrackEngineFlags> && std::is_trivially_copyable_v<SnapshotInsert>,
               "the story-13 snapshot rows travel inside the triple buffer (must be trivially copyable)");
static_assert (PadProgramSnapshot().zones[gc::core::kMaxInstrumentZones - 1].loopEndFrames == 0
                   && gc::core::kMaxInstrumentZones >= 3,
               "the zone-row budget is kMaxInstrumentZones (capacity-reserved in the snapshot, never per hit — AD-5)");

// The immutable engine snapshot: everything the RT side reads, published by the
// engine thread and swapped in at buffer boundaries (AD-3). Plain data only —
// the ownership-swap exchange provides the synchronisation.
struct EngineSnapshot
{
    std::uint32_t generation = 0;               // bumps on every publish

    // Project state reached through doc commands (AD-24): tempo and rate are
    // reflected, never mutated, by the engine.
    int tempoMilliBpm = 120000;
    int streamRateHz = (int) kDefaultSampleRateHz;

    // Transport one-shot ops (AD-22): each carries the command sequence that
    // produced it; the RT applies an op at most once by comparing sequences.
    std::uint64_t opPlaySeq = 0;
    std::uint64_t opStopSeq = 0;
    std::uint64_t opLocateSeq = 0;
    std::int64_t locateTargetSamples = 0;

    bool metronomeEnabled = false;              // explicit target state (AD-22)

    // Story 6 (AD-24): pad mute is ENGINE state — sequenced target-state
    // commands land here; the RT enforces against this mask (blocks new
    // triggers on muted pads, cuts their active voices at the next buffer) and
    // the engine telemetry frame publishes the same state to the UI.
    PadMask padMuteMask;

    // Story 7 (AD-24): mute-group ACTIVITY is ENGINE state (never persisted,
    // never undoable) — the RT drops member-layer hits and cuts their voices
    // against this mask.
    MuteGroupMask muteGroupMask;

    // Story 7 (AD-3/AD-24): the pad programs — layer count, bands, groups and
    // the precomputed per-layer playback data, rebuilt from the doc on every
    // revision (after the hydration walk) with the preview overlay re-derived
    // at publish.
    PadProgramSnapshot programs[kPadCount] {};

    SnapshotStrip strips[kMaxTracks] {};
    int stripCount = 0;                         // doc tracks with a strip (extras are refused visibly)
    // Story 13 (D4): the track mute/solo ENGINE state (keyed by track id,
    // Telemetry.h's TrackEngineFlags) — the RT silences muted / non-soloed
    // strips through the strips' flags.
    TrackEngineFlags trackFlags {};
    // Story 13 (D6/AD-24): the master bus (level gain + the two insert rows).
    SnapshotMaster master {};

    SnapshotPoolEntry poolMap[kMaxSamplePoolEntries] {};
    int poolMapCount = 0;

    // Story 9 (AD-15/AD-3): the sequencer's resolved-event window — the ONE
    // scheduler's output for the current pass and the next (the RT's
    // loop-continuity lookahead), published by the engine thread and consumed
    // by the RT inside the sub-block loop. Events are sorted by transport
    // time (then padId); the RT maps them to stream time through the transport
    // anchor and never re-evaluates step semantics.
    seq::ResolvedWindow seqWindow {};

    // Story 10 (AD-4/AD-15/AD-24): the capture session's schedule — the
    // phase, the scheduled capture-open boundary in STREAM time (the
    // pre-roll count-in's completion or the mid-play next-bar launch) and in
    // TRANSPORT time (the recorded-hit window's start: the locate point for
    // the pre-roll, the next bar line for the launch), the `opens with play`
    // marker for the 0-bar count, and the ENGINE-SCHEDULED count-in clicks
    // (stream time, ascending). The RT executes the boundary (the transport
    // start at the exact scheduled sample), renders the scheduled clicks and
    // publishes what it actually runs as telemetry.
    CapturePhase capturePhase = CapturePhase::idle;
    bool capturePending = false;                 // a scheduled/open capture session exists
    bool captureWithPlay = false;                // 0 count-in bars: capture opens when the transport starts
    std::int64_t captureStartStream = 0;         // valid when capturePending && !captureWithPlay
    std::int64_t captureStartTransport = 0;      // the recorded-hit window's transport start
    ScheduledClick countInClicks[gc::core::kMaxCountInClicks] {};
    int countInClickCount = 0;

    // Story 11 (AD-21/AD-22/AD-24): the mic-capture gate — ONE engine-owned
    // flag (a target-state command, the padMuteSet pattern), evaluated per
    // buffer (this snapshot is what each buffer acquires), published in
    // telemetry with the gate generation. Default allowed; story 18's route
    // detection drives it for real. Beside it, the pending audition-stop
    // request (stopHashVoices): the sequence watermark makes the RT apply it
    // at most once, at its next buffer (AD-18 — the non-RT side requests,
    // the RT decides).
    bool micCaptureAllowed = true;
    std::uint32_t micCaptureGateGeneration = 0;
    // Story 18 (AD-12/AD-21): the playback-only output mode (Bluetooth),
    // evaluated by the RT every buffer. While set the RT drops live
    // performance ingress (audition still sounds) and suppresses the
    // note-repeat window. The flag is engine-owned; shells never enforce it.
    bool playbackOnly = false;
    std::uint32_t playbackOnlyGeneration = 0;
    std::uint64_t stopHashSeq = 0;
    char stopHashHex[65] {};
    // Story 22: the project-reset voice cut — the RT cuts every active voice
    // (and drops pending hits/open press pairs) once per reset, at the next
    // buffer boundary, by this sequence watermark.
    std::uint64_t voiceCutSeq = 0;

    // Story 10 (AD-4/AD-15): the note-repeat resolved events — the held pads'
    // firings for the SAME two-pass coverage the sequencer window resolved,
    // consumed through the ONE enforcement point beside the sequenced events.
    seq::ResolvedWindow repeatWindow {};

    // Story 10 (AD-24): the project pattern's mirror feed (the doc is the ONE
    // home) — the shells re-sync their UI mirrors from it on a doc-revision
    // change. The RT reads none of it today; it rides the same one-home
    // exchange the mute masks ride (the publish is an index swap — no RT cost).
    PatternFeed patternFeed {};

    // Story 14 (AD-24): the Session/Arrange panes' feeds (the doc's clips and
    // the arrangement, plus the engine's clip states/capture/arrangement-play
    // flags) — the same one-home exchange (the publish is an index swap — no
    // RT cost; the RT reads none of it).
    SessionFeed sessionFeed {};
    ArrangeFeed arrangeFeed {};

    // Story 15 (AD-24/D12): the per-track audio feed rides the same one-home
    // exchange (the publish is an index swap — the RT reads none of it; the
    // streamers' rings ARE the RT's own view).
    TrackAudioFeed trackAudioFeed {};

    // The engine's last-applied command watermark at publish time (AD-22) and
    // its newest refusal — the RT relays both into telemetry each buffer.
    std::uint64_t appliedSequence = 0;
    std::uint64_t refusalStamp = 0;
    Refusal refusal;
};

// AD-3: the fixed 3-slot triple buffer. Each party (engine thread, RT) owns one
// private slot; the atomic index names the third slot plus a monotonically
// increasing publish count (high bits). Publishing and acquiring are single
// lock-free atomic operations — no locks, no allocation, and a slot is
// exclusively owned between handovers, so a slow reader can never observe a torn
// snapshot and a fast writer can never overwrite the slot the reader is reading.
// The publish count is what makes an idempotent re-read correct: when nothing
// newer was published, the reader keeps its private (latest) slot instead of
// recycling a stale one, so every acquire yields the latest published snapshot.
class SnapshotExchange
{
    static constexpr std::uint64_t kSlotBits = 2;       // 3 slots fit in 2 bits
    static constexpr std::uint64_t kSlotMask = 3;

    static std::uint64_t encode (std::uint64_t publishCount, int slot) noexcept
    {
        return (publishCount << kSlotBits) | (std::uint64_t) slot;
    }

public:
    SnapshotExchange() = default;
    ~SnapshotExchange() = default;

    // Engine thread: fill this slot, then publish().
    [[nodiscard]] EngineSnapshot& staging() noexcept { return slots_[writerSlot_]; }

    // Engine thread: publish the staging slot; returns the recycled old slot
    // (which becomes the new staging area).
    [[nodiscard]] EngineSnapshot& publish() noexcept
    {
        const auto previous = shared_.exchange (encode (publishCount_ + 1, writerSlot_), std::memory_order_acq_rel);
        ++publishCount_;
        writerSlot_ = (int) (previous & kSlotMask);
        return slots_[writerSlot_];
    }

    // RT: exchange once per buffer; the returned snapshot is the latest published
    // one and is exclusively owned until the next acquire (safe to read for the
    // whole callback).
    [[nodiscard]] const EngineSnapshot& acquire() noexcept
    {
        for (;;)
        {
            auto shared = shared_.load (std::memory_order_acquire);
            const auto sharedCount = shared >> kSlotBits;
            const int sharedSlot = (int) (shared & kSlotMask);
            if (sharedCount == seenCount_)
                return slots_[readerSlot_];   // nothing newer: the private slot IS the latest
            // Take the newer slot and hand the older private one back in the same
            // atomic step. Only the writer races this word; a lost race just
            // retries with the newer value it observes.
            if (shared_.compare_exchange_weak (shared, encode (sharedCount, readerSlot_),
                                               std::memory_order_acq_rel, std::memory_order_acquire))
            {
                seenCount_ = sharedCount;
                readerSlot_ = sharedSlot;
                return slots_[readerSlot_];
            }
        }
    }

private:
    EngineSnapshot slots_[3] {};
    std::atomic<std::uint64_t> shared_ { 0 };   // publish count (high bits) + shared slot index (low bits)
    std::uint64_t publishCount_ = 0;            // writer-private
    std::uint64_t seenCount_ = 0;               // reader-private
    int writerSlot_ = 1;                        // engine-private
    int readerSlot_ = 2;                        // RT-private
};
} // namespace gc::core::engine

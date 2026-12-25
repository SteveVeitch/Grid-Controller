#pragma once

#include <atomic>
#include <bit>
#include <cstdint>
#include <type_traits>

#include "Constants.h"
#include "project/ProjectDoc.h"

namespace gc::core::engine
{
// Story 6 (AD-24/AD-5): the fixed-capacity 128-pad bit mask — two uint64 words,
// one bit per pad, padId = bank * kPadsPerBank + pad (Constants.h static-asserts
// the width). Trivially copyable: it travels inside the snapshot and the
// telemetry frames. Out-of-range ids are ignored by the setters (the callers
// refuse them visibly first — this is the belt-and-braces on the mask itself).
struct PadMask
{
    std::uint64_t words[2] {};

    void set (int padId) noexcept
    {
        if (padId < 0 || padId >= kPadCount)
            return;
        words[padId >> 6] |= (std::uint64_t { 1 } << (padId & 63));
    }

    void clear (int padId) noexcept
    {
        if (padId < 0 || padId >= kPadCount)
            return;
        words[padId >> 6] &= ~(std::uint64_t { 1 } << (padId & 63));
    }

    [[nodiscard]] bool test (int padId) const noexcept
    {
        if (padId < 0 || padId >= kPadCount)
            return false;
        return (words[padId >> 6] & (std::uint64_t { 1 } << (padId & 63))) != 0;
    }

    void clearAll() noexcept
    {
        words[0] = 0;
        words[1] = 0;
    }

    [[nodiscard]] int popcount() const noexcept
    {
        return (int) (std::popcount (words[0]) + std::popcount (words[1]));
    }

    bool operator== (const PadMask&) const = default;
};

// Refusal codes (AD-3/AD-5: every refusal surfaces a visible reason, but never
// as a heap string on the RT side). The RT/engine write the code plus fixed
// numbers and a fixed char slot of raw material (e.g. the hash hex); the UI
// materialises the human-readable string from telemetry — strings are only ever
// built off-RT.
enum class RefusalCode : std::int32_t
{
    none = 0,
    voiceBudgetExhausted,   // numberA: the GLOBAL active voice count (up to kMaxVoices),
                            // numberB: the hit's pad's active voice count (up to
                            // kMaxVoicesPerProgram) — the whole-hit refusal names the
                            // 64/32 budget with these two numbers (story 7)
    hydrationFailed,        // detail: the hash hex the failure names; pool-budget
                            // refusals surface here too, the numbers in the logged reason
    commandRefused,         // detail: the first bytes of the refusing reason
    ingressQueueFull,       // numberA: the count of dropped note-ingress hits
    // Story 9 (AD-5): the sequencer's resolved window refused whole — the
    // horizon produced more resolved events than the fixed capacity (or the
    // grid-safety envelope refused the resolution). numberA: the events the
    // horizon attempted; numberB: the window capacity. Never a partial
    // pattern, never a silent truncation.
    seqWindowOverflow,
    // Story 10 (AD-5/AD-23): the recorded-hit ring (RT → engine) is full —
    // numberA: the count of dropped recorded hits. Never a silent drop.
    recordRingFull,
    // Story 10 (AD-5): the note-repeat resolved window refused whole — the
    // held pads' horizon produced more repeat events than the fixed capacity.
    // numberA: the events the horizon attempted; numberB: the capacity.
    repeatWindowOverflow,
    // Story 18 (AD-12/AD-21): a live performance hit was refused because the
    // output is playback-only (Bluetooth). numberA: the cumulative count of
    // dropped performance hits (audition and sequenced events are never
    // counted — they still sound).
    performanceRefused,
    // Story 21 (AD-5/AD-23): the RT open-press table is full, so a recorded
    // press could not be paired with a release. numberA: the cumulative count of
    // unpaired recorded presses. The press itself still records (as natural
    // length, which is the pre-story-21 sound) — never a silent loss of the hit.
    recordPairTableFull
};

struct Refusal
{
    RefusalCode code = RefusalCode::none;
    std::uint64_t stamp = 0;    // monotonic refusal counter — a new refusal is always visibly newer
    std::int64_t numberA = 0;
    std::int64_t numberB = 0;
    char detail[193] {};        // fixed char slot (e.g. a 64-digit hash hex + NUL, or a refusal reason); never a heap string

    void setDetail (const char* text) noexcept
    {
        static_assert (std::is_trivially_copyable_v<Refusal>, "the seqlock copies Refusal by bytes");
        constexpr int capacity = (int) sizeof (detail) - 1;
        for (int i = 0; i < capacity; ++i)
        {
            detail[i] = text[i] != '\0' ? text[i] : '\0';
            if (text[i] == '\0')
                return;
        }
        detail[capacity] = '\0';
    }
};

// Story 7 (AD-24): mute-group ACTIVITY is ENGINE state — never persisted, never
// undoable; sequenced target-state commands (setMuteGroup) land here, the RT
// enforces against this mask (a member layer's hit is dropped, its active
// voices cut at the next boundary) and the engine telemetry frame publishes the
// same state to the UI. Trivially copyable; bit g-1 set = group g active.
struct MuteGroupMask
{
    std::uint8_t bits = 0;

    void set (int group) noexcept
    {
        if (group >= 1 && group <= kMuteGroups)
            bits |= (std::uint8_t) (1u << (group - 1));
    }

    void clear (int group) noexcept
    {
        if (group >= 1 && group <= kMuteGroups)
            bits &= (std::uint8_t) ~ (1u << (group - 1));
    }

    [[nodiscard]] bool test (int group) const noexcept
    {
        if (group < 1 || group > kMuteGroups)
            return false;
        return (bits & (std::uint8_t) (1u << (group - 1))) != 0;
    }

    void clearAll() noexcept { bits = 0; }

    [[nodiscard]] int popcount() const noexcept
    {
        int count = 0;
        for (int g = 1; g <= kMuteGroups; ++g)
            if (test (g))
                ++count;
        return count;
    }

    bool operator== (const MuteGroupMask&) const = default;
};

// Story 10 (AD-4/AD-24): the capture session's phase — the engine SCHEDULES
// it from sample position (the count-in pre-roll or the mid-play next-bar
// launch), the RT EXECUTES the boundary and publishes what it actually runs,
// and the UI renders it (never acting on it). `countIn` covers both the
// pre-roll count (the click schedule is non-empty) and the mid-play
// pending-boundary wait (the schedule is empty) — the phase is "capture is
// pending a scheduled boundary" either way.
enum class CapturePhase : std::int32_t
{
    idle = 0,
    countIn = 1,
    capturing = 2
};

// Story 10 (AD-24): the project pattern's fixed-capacity mirror feed — the
// doc is the ONE home; this is the engine's exchanged copy the shells re-sync
// their UI mirrors from on a doc-revision change (the story-6 ledger's
// prescribed settle path: the undo button moves the doc outside the shells'
// own commands, and this feed re-syncs the mirrors without a UI-thread doc
// read). It rides BOTH exchanges the mute masks ride: the snapshot (zero RT
// cost — the exchange is an index swap) and the engine telemetry frame (the
// shells' read channel). Trivially copyable (fixed arrays only).
//
// Story 12: the feed gains the per-pad PROGRAM digest (kind + layer/zone
// count + the first payload hash's 64-bit key, padId-indexed) — the shells'
// program mirrors re-seed from it on a digest change, settling the story-10
// deferred item (an undone SetPadProgramCommand updates the grid's badges
// and the editor's feed).
struct ProgramDigestRow
{
    int kind = gc::core::kPadProgramKindDrum;   // 0 drum, 1 melodic (the doc's discriminator)
    int layerCount = 0;                          // 0 = the pad carries no program
    int zoneCount = 0;                           // melodic kind: 1..kMaxInstrumentZones
    std::uint64_t firstHashKey = 0;              // fnv1a64 of the first layer/zone hash (0 = none)
    // Story 13 (D5): the pad's routed OUTPUT — the doc's outputTrackId
    // (kNoTrackId = master). The strip routing rows and the program card's
    // Out selector read it; it folds into programKey (the story-12 digest
    // rule: an undone routing change re-seeds the shells' mirrors).
    std::int64_t outputTrackId = gc::core::kNoTrackId;
    // Story 12 (the mirror re-seed's completeness): a whole-program FNV-1a
    // key over EVERY persisted field — kind, the payload counts, the shared
    // filter/env, and every layer/zone's hash + fields — so a FIELD-level
    // change (an undone parameter edit, a loop-handle move) moves the digest
    // and the shells' mirrors re-seed, never just a kind/count change.
    std::uint64_t programKey = 0;

    bool operator== (const ProgramDigestRow&) const = default;
};

struct PatternFeed
{
    int length = gc::core::kDefaultPatternLength;
    int swing = gc::core::kDefaultSwingPercent;
    int countInBars = gc::core::kDefaultCountInBars;
    int quantiseStrength = gc::core::kDefaultQuantiseStrength;
    int captureVelocity = gc::core::kDefaultCaptureVelocity;   // the tier mirror's re-sync rides the same feed
    std::int64_t docRevision = 0;                              // the undo stack's revision at copy time
    int stepCount = 0;                                         // ≤ kMaxPatternSteps
    project::PatternStep steps[gc::core::kMaxPatternSteps] {};
    ProgramDigestRow programDigest[gc::core::kPadCount] {};    // story 12: the program mirrors' re-seed digest

    bool operator== (const PatternFeed& other) const
    {
        if (length != other.length || swing != other.swing || countInBars != other.countInBars
            || quantiseStrength != other.quantiseStrength || captureVelocity != other.captureVelocity
            || docRevision != other.docRevision || stepCount != other.stepCount)
            return false;
        for (int i = 0; i < stepCount; ++i)
            if (! (steps[i] == other.steps[i]))
                return false;
        for (int i = 0; i < gc::core::kPadCount; ++i)
            if (! (programDigest[i] == other.programDigest[i]))
                return false;
        return true;
    }
};

static_assert (std::is_trivially_copyable_v<PatternFeed>,
               "the pattern feed travels inside the snapshot and the telemetry frames");

//==============================================================================
// Story 13 (AD-24): the mixer's engine-state home for the UI feed — the track
// mute/solo masks (ENGINE state, keyed by track id: the doc's once-only
// allocator never recycles ids) and the bounded mixer feed (the strips'
// level/pan/sends/inserts, the master block, the doc revision). Both are
// trivially copyable: they travel inside the snapshot and the telemetry
// frames. Fixed char slots only — never a heap string.
//==============================================================================
struct TrackEngineFlags
{
    std::int64_t ids[kMaxTracks] {};
    bool muted[kMaxTracks] {};
    bool soloed[kMaxTracks] {};
    int count = 0;

    bool operator== (const TrackEngineFlags&) const = default;
};

// One feed insert row (the persisted type + parameter row — the ONE row shape
// the snapshot's SnapshotInsert mirrors; kept value-only here so the feed
// never depends on the snapshot).
struct FeedInsert
{
    int type = gc::core::kEffectNone;
    int params[gc::core::kInsertParamCount] {};

    bool operator== (const FeedInsert&) const = default;
};

// One strip's feed row: the persisted values the Mixer pane renders (the
// level/pan/sends/inserts), keyed by track id.
struct MixerFeedRow
{
    std::int64_t trackId = 0;
    char name[24] {};                            // fixed slot (the strip's label)
    int level = gc::core::kDefaultLevel;
    int pan = gc::core::kDefaultPan;
    int sends[kMaxSendBuses] {};                 // indexed bus-1; 0 = no send
    FeedInsert inserts[kMaxInsertsPerTrack] {};

    bool operator== (const MixerFeedRow&) const = default;
};

// The bounded mixer feed: the strips, the master block (D6) and the doc
// revision (the shells' mirror re-seed trigger, the story-10 pattern).
struct MixerFeed
{
    int trackCount = 0;
    MixerFeedRow tracks[kMaxTracks] {};
    int masterLevel = gc::core::kDefaultMasterLevel;
    FeedInsert masterInserts[kMaxMasterInserts] {};
    std::int64_t docRevision = 0;

    bool operator== (const MixerFeed& other) const
    {
        if (trackCount != other.trackCount || masterLevel != other.masterLevel
            || docRevision != other.docRevision)
            return false;
        for (int i = 0; i < trackCount; ++i)
            if (! (tracks[i] == other.tracks[i]))
                return false;
        for (int i = 0; i < kMaxMasterInserts; ++i)
            if (! (masterInserts[i] == other.masterInserts[i]))
                return false;
        return true;
    }
};

static_assert (std::is_trivially_copyable_v<TrackEngineFlags> && std::is_trivially_copyable_v<MixerFeed>,
               "the mixer's engine-state feed travels inside the snapshot and the telemetry frames");

//==============================================================================
// Story 14 (AD-24): the Session/Arrange panes' feeds. The clips/spans are
// PROJECT state (the doc is the ONE home; these are the engine's exchanged
// copies, refreshed on every doc revision and publish — the pattern-feed
// precedent); the active/pending clip states, the armed capture and the
// arrangement-play flag are ENGINE state (never persisted, never undoable).
// Fixed slots only — never a heap string.
//==============================================================================
// One session slot: the clip it holds (0 = empty), its persisted fields and
// the resolved follow target (the next non-empty slot's clip id in the
// track's row, cyclic; 0 = none). `state` is the slot's OUTLINE owner: 0
// empty, 1 queued (a pending launch/stop at the next bar), 2 playing.
struct SessionSlotRow
{
    std::int64_t clipId = 0;
    char name[33] {};             // the ≤ 32-char clip name's fixed slot
    int lengthBars = gc::core::kMinClipLengthBars;
    int follow = gc::core::kClipFollowNone;        // the locked kind (D12)
    std::int64_t followTargetId = 0;
    std::int8_t state = 0;

    bool operator== (const SessionSlotRow&) const = default;
};

// One track's session row: the track mirror (ids + names, the shells' tracks
// mirror) and the track's active clip (0 = the base rows play, D9).
struct SessionTrackRow
{
    std::int64_t trackId = 0;
    char name[24] {};
    std::int64_t activeClipId = 0;
    SessionSlotRow slots[gc::core::kMaxClipsPerTrack] {};

    bool operator== (const SessionTrackRow&) const = default;
};

// The Session pane's feed: the track rows, the armed capture + the capturing
// readout (the chip's amber/teal states), and the full take table's counted
// drop number (the honesty rule).
struct SessionFeed
{
    int trackCount = 0;
    SessionTrackRow tracks[kMaxTracks] {};
    bool captureArmed = false;
    bool captureActive = false;
    std::int32_t droppedSpanEvents = 0;
    std::int64_t docRevision = 0;

    bool operator== (const SessionFeed& other) const
    {
        if (trackCount != other.trackCount || captureArmed != other.captureArmed
            || captureActive != other.captureActive || droppedSpanEvents != other.droppedSpanEvents
            || docRevision != other.docRevision)
            return false;
        for (int i = 0; i < trackCount; ++i)
            if (! (tracks[i] == other.tracks[i]))
                return false;
        return true;
    }
};

// One arrangement span row (the doc's persisted shape, value-only).
struct ArrangeSpanRow
{
    std::int64_t clipId = 0;
    int startBar = 0;
    int endBar = 0;

    bool operator== (const ArrangeSpanRow&) const = default;
};

// Story 15 (AD-24): one audio-region row (the doc's persisted shape, the
// fields the Arrange overview and the region card render — value-only; the
// trim/fades/loop ride the card's own edit feed through the commands, not the
// overview's row; the waveform PEAKS are the shells' own bounded cache — the
// D7 one home — never an engine payload).
struct ArrangeRegionRow
{
    std::int64_t regionId = 0;
    std::int64_t trackId = 0;
    char name[33] {};             // the ≤ 32-char region name's fixed slot
    int startBar = 0;
    int lengthBars = gc::core::kMinRegionLengthBars;
    int loop = 0;                 // 0/1 (D8)

    bool operator== (const ArrangeRegionRow& other) const
    {
        if (regionId != other.regionId || trackId != other.trackId
            || startBar != other.startBar || lengthBars != other.lengthBars || loop != other.loop)
            return false;
        for (int i = 0; i < 33; ++i)
            if (name[i] != other.name[i])
                return false;
        return true;
    }
};

// The stream state (D12): idle (nothing to stream at the playhead),
// preparing (the row is ACTIVATED — the engine-thread fill has not reached
// the region's span yet; the shell's mint happens at open/assign, before
// this state), ready (the cache is streaming), missing (the named refusal +
// the "prepare" affordance). The underrun count is the honest, counted
// starvation readout.
enum class StreamState : std::int8_t
{
    idle = 0,
    preparing = 1,
    ready = 2,
    missing = 3
};

// The Arrange pane's feed: the persisted spans (≤ kMaxArrangementSpans), the
// audio regions (≤ kMaxRegionsTotal), the transport bar the playhead is in
// (telemetry-derived; the UI never runs a competing clock) and the
// arrangement-play flag (the ENGINE state, D5).
struct ArrangeFeed
{
    int spanCount = 0;
    ArrangeSpanRow spans[gc::core::kMaxArrangementSpans] {};
    int regionCount = 0;
    ArrangeRegionRow regions[gc::core::kMaxRegionsTotal] {};
    std::int64_t playheadBar = 0;
    bool arrangementPlay = false;
    std::int64_t docRevision = 0;

    bool operator== (const ArrangeFeed& other) const
    {
        if (spanCount != other.spanCount || regionCount != other.regionCount
            || playheadBar != other.playheadBar
            || arrangementPlay != other.arrangementPlay || docRevision != other.docRevision)
            return false;
        for (int i = 0; i < spanCount; ++i)
            if (! (spans[i] == other.spans[i]))
                return false;
        for (int i = 0; i < regionCount; ++i)
            if (! (regions[i] == other.regions[i]))
                return false;
        return true;
    }
};

// Story 15 (AD-24/D12): the per-track audio feed — the stream state, the
// active region, the underrun count and the playhead bar. The RT's own copy
// is the streamer's honest state; the feed is its bounded exchange.
struct TrackAudioRow
{
    std::int64_t trackId = 0;
    StreamState state = StreamState::idle;
    std::int64_t activeRegionId = 0;
    std::int32_t underruns = 0;
    std::int64_t playheadBar = 0;
    // Story 33 (D33-c): the playhead (in samples) of the first and the last
    // underrun counted — 0 when none. The device re-measure classifies each
    // lane's drops by where its first underrun happened.
    std::int64_t firstUnderrunSample = 0;
    std::int64_t lastUnderrunSample = 0;

    bool operator== (const TrackAudioRow&) const = default;
};

struct TrackAudioFeed
{
    int trackCount = 0;
    TrackAudioRow tracks[kMaxTracks] {};

    bool operator== (const TrackAudioFeed& other) const
    {
        if (trackCount != other.trackCount)
            return false;
        for (int i = 0; i < trackCount; ++i)
            if (! (tracks[i] == other.tracks[i]))
                return false;
        return true;
    }
};

// The name slots pin themselves: the slot row's holds the clip name's
// UTF-8 byte bound plus the terminator (isValidClip's byte rule — a
// character-bound name would truncate at the slot → doc/feed divergence),
// and the track row's matches the mixer feed's (the same track names
// render in both).
static_assert (sizeof (SessionSlotRow::name) == gc::core::kMaxClipNameChars + 1,
               "the session slot's name slot holds the clip name's UTF-8 byte bound plus the terminator");
static_assert (sizeof (SessionTrackRow::name) == sizeof (MixerFeedRow::name),
               "the session track row's name slot matches the mixer feed's name slot (the same names render)");

static_assert (std::is_trivially_copyable_v<SessionFeed> && std::is_trivially_copyable_v<ArrangeFeed>,
               "the story-14 feeds travel inside the snapshot and the telemetry frames");
static_assert (std::is_trivially_copyable_v<TrackAudioFeed> && std::is_trivially_copyable_v<ArrangeRegionRow>
                   && std::is_trivially_copyable_v<TrackAudioRow>,
               "the story-15 feed rows travel inside the snapshot and the telemetry frames");
static_assert (sizeof (ArrangeRegionRow::name) == gc::core::kMaxRegionNameChars + 1,
               "the region row's name slot holds the region name's UTF-8 byte bound plus the terminator");

// RT-side frame — written by the audio callback thread only.
struct RtTelemetryFrame
{
    std::int64_t playheadSamples = 0;       // AD-4: the sample-position derivation, the only UI time source
    std::int64_t streamPosition = 0;        // the callback's samplePosition at the last rendered buffer end
    bool playing = false;
    std::int32_t activeVoices = 0;
    std::int32_t maxVoicesSeen = 0;         // the active/max pair (AD-5 budget visibility)
    std::uint32_t snapshotGeneration = 0;   // the generation the RT last rendered against (pool-reclaim input, AD-19)
    // Story 33 QA: the locate sequence the RT has actually applied (the
    // snapshot's opLocateSeq echo). The engine clears its locate-pending
    // anchor on this echo, never on a merely changed stream position (a
    // pre-locate buffer can complete with a new stream position while the
    // transport still sits at the old place).
    std::uint64_t appliedLocateSeq = 0;
    Refusal refusal;                        // RT-side refusals, or the latest engine-side one relayed
    // Story 6 (AD-24): pad PLAYING is RT telemetry — the mask of pads with an
    // active voice at the end of the last rendered buffer. Its one home.
    PadMask padActiveMask;
    // The story-6 measured latency number (AD-4): the last PAD-TRIGGERED hit's
    // (consuming boundary − capture stamp) in samples, clamped so a stamp ahead
    // of the boundary reads 0. The shells' latency legs print this per hit —
    // measured, never assumed. lastTriggerPadId is -1 until the first pad hit;
    // the value PERSISTS until the next pad-triggered hit republishes it
    // (triage #9: hash-level hits — padId < 0 — never publish here, so they
    // cannot stomp the last pad hit's number).
    std::int32_t lastTriggerPadId = -1;
    std::int64_t lastTriggerDeltaSamples = 0;
    // Monotonic per published pad hit, bumped exactly where the delta channel
    // publishes (hash-level hits never bump it). The latency legs observe each
    // sequence exactly once — a stale frame under an RT stall cannot re-count
    // a delta, making the observe-once discipline per-hit exact (triage #8).
    std::uint32_t lastTriggerSequence = 0;
    // Story 10 (AD-24): the capture session's phase as the RT EXECUTES it
    // (the engine's schedule → the RT's boundary crossing → this readout) and
    // the count-in beat in progress (1-based over the scheduled clicks; 0 =
    // none). The UI renders both and never acts on them (AD-4).
    CapturePhase capturePhase = CapturePhase::idle;
    std::int32_t countInBeat = 0;
};

// Engine-side frame — written by the engine thread only.
struct EngineTelemetryFrame
{
    std::uint64_t lastAppliedSequence = 0;  // AD-22: the command watermark
    std::uint32_t snapshotGeneration = 0;   // the generation of the last published snapshot
    std::int64_t poolBytesUsed = 0;
    std::int32_t poolEntriesHydrated = 0;
    Refusal refusal;                        // engine-side refusals (hydration, pool budget, refused commands)
    // Story 6 (AD-24): pad MUTED is engine state — the mask the engine applies
    // (command → snapshot → RT enforcement). The UI renders the mute flag from
    // here; the RT enforces against the snapshot's copy of the same state.
    PadMask padMuteMask;
    // Story 7 (AD-24): mute-group ACTIVITY is engine state — the mask the
    // engine applies (setMuteGroup → snapshot → RT enforcement). The editor's
    // ACTIVITY chips render from here (the commanded overlay confirms).
    MuteGroupMask muteGroupMask;
    // The doc's tempo, reflected (never mutated) — the transport strip's feed.
    int tempoMilliBpm = 120000;
    // The metronome's explicit target state, reflected (AD-22) — the transport
    // strip's feed.
    bool metronomeEnabled = false;
    // Story 10 (AD-22/AD-24): record arm, note repeat and the held-pad mask
    // are ENGINE state with explicit target states (the padMuteSet pattern) —
    // the same one-home exchange as pad mute (command → snapshot → RT
    // enforcement; the UI renders the reflected state and derives the taps
    // from its commanded overlays).
    bool recordArmed = false;
    bool noteRepeatEnabled = false;
    PadMask padHeldMask;
    // Story 13 (AD-24/D4): the mixer's engine state + feed — the mute/solo
    // masks (keyed by track id; the strip flags render from here) and the
    // bounded MixerFeed (the strips/master/inserts; the Mix pane, the strip
    // routing rows and the program card's Out selector all read it).
    TrackEngineFlags trackFlags;
    MixerFeed mixerFeed;
    // Story 10: the doc's revision at this frame (the mirrors' re-sync trigger)
    // and the pattern feed itself — the shells re-sync their UI mirrors from
    // this copy on a doc-revision change (the undo surface's settle path).
    std::int64_t docRevision = 0;
    PatternFeed patternFeed;
    // Story 14 (AD-24): the Session/Arrange panes' feeds (the same one-home
    // exchange the pattern/mixer feeds ride).
    SessionFeed sessionFeed;
    ArrangeFeed arrangeFeed;
    // Story 15 (AD-24/D12): the per-track audio feed — the stream states ride
    // the same one-home exchange.
    TrackAudioFeed trackAudioFeed;
    // Story 11 (AD-21/AD-22/AD-24): the mic-capture gate's reflected state —
    // the flag and its gate generation (the shells' observation channel; the
    // watermark pattern of AD-22 applied to the gate: a shell never acts on
    // stale state, and a generation it has already seen never re-finalises).
    bool micCaptureAllowed = true;
    std::uint32_t micCaptureGateGeneration = 0;
    // Story 18 (AD-12/AD-21/AD-24): the playback-only output mode (Bluetooth)
    // — the engine's reflected target state and its own generation (bumped
    // only on a CHANGE, so a route flap never fabricates transitions). The
    // transport strip shows the persistent timing warning from this flag and
    // dims the capture affordances.
    bool playbackOnly = false;
    std::uint32_t playbackOnlyGeneration = 0;
    // Story 22: the project-reset generation — bumped once per applied reset
    // (a CHANGE counter, the playbackOnlyGeneration pattern). The shells re-seed
    // every mirror when it moves: a reset lands the revision at 0, so the
    // revision-based re-sync can miss it (the shells may already have seen 0).
    std::uint32_t resetGeneration = 0;
    // Story 29 (Epic 2 W1): the undo/redo availability the transport strip's
    // Undo cell paints with - read from the stack on the engine thread beside
    // docRevision (AD-24: never a message-thread read of the stack).
    std::int32_t undoDepth = 0;
    std::int32_t redoDepth = 0;
};

// A single-writer seqlock: one producer publishes a frame with two sequence
// bumps (odd = write in progress, even = stable); readers copy the frame and
// accept it only when the sequence is unchanged and even, with bounded retries
// (a slow reader simply sees "no fresh frame this time" — it never blocks).
// There is one instance per writer (RT frame, engine frame): a seqlock has
// exactly one writer, ever.
template <typename Frame>
class SeqlockTelemetry
{
    static_assert (std::is_trivially_copyable_v<Frame>, "seqlock frames are copied by assignment over raw storage");

public:
    void publish (const Frame& frame) noexcept
    {
        const auto sequence = sequence_.load (std::memory_order_relaxed);
        sequence_.store (sequence + 1, std::memory_order_relaxed);   // odd: write in progress
        std::atomic_thread_fence (std::memory_order_release);
        frame_ = frame;
        std::atomic_thread_fence (std::memory_order_release);
        sequence_.store (sequence + 2, std::memory_order_relaxed);   // even: stable
    }

    // Lock-free read with bounded retries; false when the writer kept overtaking
    // the reader for every attempt (the caller just reads again later).
    [[nodiscard]] bool read (Frame& out) const noexcept
    {
        for (int attempt = 0; attempt < 16; ++attempt)
        {
            const auto before = sequence_.load (std::memory_order_acquire);
            if ((before & 1u) == 0)
            {
                out = frame_;
                std::atomic_thread_fence (std::memory_order_acquire);
                const auto after = sequence_.load (std::memory_order_relaxed);
                if (after == before)
                    return true;
            }
        }
        return false;
    }

private:
    Frame frame_ {};
    std::atomic<std::uint64_t> sequence_ { 0 };
};
} // namespace gc::core::engine

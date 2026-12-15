#pragma once

#include "Constants.h"

namespace gc::core::engine
{
class MixerGraph;
struct EngineSnapshot;
struct SnapshotPoolEntry;
struct PadMask;
struct MuteGroupMask;
struct SnapshotLayer;
} // namespace gc::core::engine

#include "engine/SamplePool.h"

namespace gc::core::engine
{
// AD-5/AD-18: kMaxVoices preallocated stereo one-shot voices. Trigger, cut and
// steal decisions happen ONLY here, on the RT side, against immutable snapshot
// data — the single enforcement point for live hits (AD-23 ingress) and, from
// story 9, sequenced hits alike. A voice is a stereo one-shot with a
// velocity-derived gain; there is no stealing: a trigger past the budget is
// refused with a visible telemetry reason and every active voice is unaffected.
//
// Voice gain (documented once, AD-8): gain = velocity / kMaxVelocity — a linear
// mapping over the convention's integer 1..127 domain; values outside it clamp
// into the domain (the ingress event is caller-owned and the clamp is the
// documented behaviour of the mapping).
//
// Story 6: every voice carries its pad id (AD-24) so (a) the RT mute cut is a
// per-pad decision reading the snapshot mask — mute blocks new triggers AND
// cuts that pad's active voices at the next buffer boundary, an RT-side
// voice-lifetime decision (AD-18); unmute never resurrects cut voices — and
// (b) the per-buffer active-mask walk publishes pad PLAYING as RT telemetry.
// A voice triggered with padId -1 is not a pad hit: no mask bit, no mute cut.
//
// Story 7: one voice per SOUNDING layer. A voice inherits its layer's
// choke/mute group membership, pan gains, tuning ratio, filter and authored
// envelope from the snapshot's precomputed layer row:
//
//   * the authored ADSR multiplies the sample; attack/decay/sustain advance
//     per OUTPUT frame while the sample plays (a tuned layer's envelope stays
//     real-time); when the sample's data is exhausted the authored release
//     fades to zero over `releaseFrames` while the read holds the sample's
//     FINAL frame (a one-shot has no more data to play); releaseMs = 0 ends
//     the voice at the data's end;
//   * choke/mute cuts never route through the release — the shared
//     kVoiceCutRampSamples fast ramp is the cut path for pad mute, choke
//     groups and mute groups alike; the cut's last rendered frame lands at
//     exactly zero and the story-6 state semantics (drop new triggers, cut at
//     the next boundary, unmute never resurrects) are unchanged.
//
// The PLAIN path (hash-level hits and program-absent pad hits) keeps identity
// playback parameters — ratio 1, no filter, no envelope, ending exactly at the
// data's end — so its render is bit-identical to the pre-story-7 voice and the
// golden scenario hash holds (AD-7).
class VoicePool
{
public:
    // RT. Trigger a one-shot from a pool entry into a strip (-1: straight to
    // master) with PLAIN playback parameters. `padId` is the hit's pad (-1: not
    // a pad hit). False when all kMaxVoices voices are active — the caller (the
    // engine's RT path) publishes the voiceBudgetExhausted telemetry refusal.
    // Acquires the entry's RT refcount (AD-19) before the first render.
    bool trigger (const SamplePool::Entry* entry, int velocity, int stripIndex, int padId) noexcept;

    // RT. Start ONE program layer's voice: the precomputed SnapshotLayer
    // supplies the pan gains / tuning ratio / filter / envelope; the caller has
    // already run the whole-hit band, mute-group, hydration and budget
    // decisions (the whole-hit refusal happens before any voice starts — never
    // a partial layer set). False only if the pool is somehow full (the
    // caller's whole-hit budget check makes this unreachable; belt and braces).
    //
    // Story 9: `startOffsetSamples` is the hit's sample-exact start offset
    // WITHIN the consuming sub-block — the voice outputs silence for exactly
    // that many frames, so a sequenced hit's attack lands on its resolved
    // transport time (live/identity hits pass 0 and render bit-identically to
    // the pre-story-9 path, AD-7). `gateFrames` is the step gate: 0 = natural
    // decay; > 0 the voice self-cuts (the shared fast ramp, beside the
    // choke/mute cut paths) after that many OUTPUT frames.
    bool startLayer (const SamplePool::Entry* entry, int velocity, int stripIndex, int padId,
                     int layerIndex, int chokeGroup, int muteGroup,
                     const SnapshotLayer& layer,
                     int startOffsetSamples = 0, int gateFrames = 0) noexcept;

    // Story 12 (CAP-7): start ONE melodic zone's voice — the note-keyed
    // trigger through the same enforcement point's final stage. The zone's
    // precomputed SnapshotLayer supplies the shared filter/envelope (the
    // program-level card's values, derived per zone row); the pitch ratio is
    // TWO pinned-table lookups and one IEEE multiply: the key-distance entry
    // kKeyRatios[(note − zone.keyLow) + kKeyRatioHalfRange] × the zone's
    // kTuneRatios entry (already in `layer.ratio`) — no libm (AD-7). The read
    // is the pinned linear interpolation (floor/ceil lerp of the fractional
    // read position — pure +−×÷, bit-identical on every target) and the loop
    // wraps loopEnd → loopStart while the voice is active (the sustain).
    // `note` is the PITCH key (the zone-select's clamped boundary key); the
    // voice's note-off IDENTITY is `offNote` — the ORIGINAL note the hit
    // carried, so releaseNotesOf matches a clamped note's voice (the clamp
    // changes the pitch, never the note's identity).
    bool startZone (const SamplePool::Entry* entry, int velocity, int stripIndex, int padId,
                    int note, int offNote, const SnapshotLayer& zone,
                    int startOffsetSamples = 0, int gateFrames = 0) noexcept;

    // RT. The note-off path (story 12): every ACTIVE melodic voice of exactly
    // this (pad, note) enters the authored release (the shared amp envelope
    // fades over the program's releaseMs). A voice already releasing is never
    // restarted; a releaseMs of 0 ends the voice through the shared fast cut
    // ramp (a 0 ms release is a stop, documented). Drum/plain voices are
    // untouched — the drum path has no note-off.
    void releaseNotesOf (int padId, int note) noexcept;

    // RT. Renders every active voice into the mixer in voice-index order — the
    // fixed accumulation order (AD-7) — and releases each finished voice's pool
    // entry (AD-19: the release is the RT side's last touch of the entry). Each
    // voice's trigger-time strip index is revalidated against the RENDERING
    // snapshot's strip count (a strip can disappear mid-ring when a track is
    // undone); a vanished strip routes the voice straight to master, so it stays
    // audible and the accumulation order stays deterministic.
    void render (MixerGraph& mixer, const EngineSnapshot& snapshot, int frames) noexcept;

    // RT (buffer boundary): the cut paths. Pad mute, choke groups and mute
    // groups all enter the ONE kVoiceCutRampSamples fast ramp (the authored
    // release shapes normal playback only); the ramp's last rendered frame
    // lands at exactly zero and unmute never resurrects a cut voice (the slot
    // is simply free again). A voice already cutting is never restarted.
    void cutPads (const PadMask& muteMask) noexcept;
    void cutChokeGroup (int chokeGroup) noexcept;
    void cutMuteGroups (const MuteGroupMask& activeMask) noexcept;
    // Story 22 (project reset): every active voice enters the shared fast ramp
    // — the whole project's audio ends at the next buffer boundary. The reset
    // is the only caller; a stopped pool is a silent no-op.
    void cutAll() noexcept;

    // RT (buffer boundary, story 11): the audition-stop cut (AD-18 — the
    // non-RT stopHashVoices request's RT decision, the pad-mute mechanism
    // class). Every active voice of exactly this pool entry (the entry the
    // snapshot's pool map resolves the hash to) enters the ONE shared fast
    // ramp; other hashes' voices are untouched. A null entry (the hash is not
    // in this buffer's pool map) cuts nothing — no voice of it can be active.
    void cutHash (const SamplePool::Entry* entry) noexcept;

    // RT (end of buffer, story 6): the playing mask — pads with an active
    // voice at this instant. The caller publishes it as RT telemetry (AD-24).
    void buildActivePadMask (PadMask& out) const noexcept;

    // RT: the pad's active voice count — the 32-per-program budget's input
    // (AD-5: both ceilings are checked before any voice of a hit starts).
    [[nodiscard]] int padVoiceCount (int padId) const noexcept;
    [[nodiscard]] int freeCount() const noexcept { return kMaxVoices - activeCount_; }
    [[nodiscard]] int activeCount() const noexcept { return activeCount_; }
    [[nodiscard]] int maxVoicesSeen() const noexcept { return maxVoicesSeen_; }

private:
    // Envelope stages. kEnvPlain is the story-6 identity path: level 1.0 for
    // the whole one-shot, no authored release (the voice ends at data's end).
    static constexpr int kEnvPlain = 0;
    static constexpr int kEnvAttack = 1;
    static constexpr int kEnvDecay = 2;
    static constexpr int kEnvSustain = 3;
    static constexpr int kEnvRelease = 4;

    struct Voice
    {
        const SamplePool::Entry* entry = nullptr;
        const float* channelData[2] = { nullptr, nullptr };
        double readPos = 0.0;               // fractional read position, advanced by `ratio`
        std::int64_t length = 0;            // the entry's PCM length in samples
        float gainL = 0.0f;                 // (velocity mapping ×) level × pan gains
        float gainR = 0.0f;
        double ratio = 1.0;                 // the literal tuning table's entry
        int stripIndex = -1;
        int padId = -1;
        int layerIndex = -1;                // the doc layer order index (-1: the plain path)
        int chokeGroup = 0;                 // inherited from the layer (0 = none)
        int muteGroup = 0;
        // Filter state (the two-one-pole cascade; bypassed when filterType == 0):
        // one state per output channel — a stereo blob's channels filter
        // independently, in the same fixed per-frame order.
        int filterType = 0;
        float filterF1 = 0.0f;
        float filterG = 0.0f;
        float lp1[2] = { 0.0f, 0.0f };
        float lp2[2] = { 0.0f, 0.0f };
        // Envelope state (the authored ADSR):
        int envStage = kEnvPlain;
        float envLevel = 1.0f;
        float envAttackInc = 0.0f;
        float envDecayInc = 0.0f;
        float envSustainLevel = 1.0f;
        int releaseFrames = 0;              // 0 = the voice ends at the data's end
        int releaseRemaining = 0;
        float releaseStartLevel = 0.0f;
        // The one fast cut ramp (pad mute / choke / mute-group alike):
        int cutRemaining = 0;               // > 0: cutting; counts down, the voice releases after
        // Story 9: the sequenced hit's sample-exact start and its step gate.
        // startDelay > 0 outputs silence for that many frames (the attack lands
        // on the resolved transport time); gateRemaining > 0 self-cuts after
        // that many OUTPUT frames (the scheduled gate cut beside choke/mute).
        int startDelay = 0;
        int gateRemaining = 0;
        // Story 12: the melodic voice's extras. interpolate selects the pinned
        // linear-interpolated read (the melodic path ONLY — the drum/plain
        // read stays bit-identical, the golden); the loop wraps readPos
        // loopEnd → loopStart while the voice is active (project-rate frames,
        // loopEnd 0 = none); note matches the note-off (releaseNotesOf; −1 for
        // the drum/plain paths).
        bool interpolate = false;
        std::int64_t loopStart = 0;
        std::int64_t loopEnd = 0;
        int note = -1;
        bool active = false;
    };

    // Releases one voice back to the pool: entry refcount, bookkeeping, slot.
    void releaseVoice (Voice& voice) noexcept;
    // Starts the shared fast cut ramp on one voice (a no-op when already cutting).
    static void beginCut (Voice& voice) noexcept;
    // The layer filter's per-frame step for one channel: the two-one-pole
    // cascade with the bounded mid-band boost as resonance (`low = lp2 +
    // g·(lp1−lp2)`), LP the low band, HP the complement `in − low`, and OFF a
    // pass-through. Fixed accumulation order (AD-7).
    static float filterSample (Voice& voice, float raw, int channel) noexcept;

    Voice voices_[kMaxVoices] {};
    int activeCount_ = 0;
    int maxVoicesSeen_ = 0;
};
} // namespace gc::core::engine

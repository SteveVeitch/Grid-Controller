#pragma once

#include "Constants.h"

namespace gc::core::engine
{
class MixerGraph;
struct EngineSnapshot;
struct SnapshotPoolEntry;
struct PadMask;
} // namespace gc::core::engine

#include "engine/SamplePool.h"

namespace gc::core::engine
{
// AD-5/AD-18: kMaxVoices preallocated stereo one-shot voices. Trigger, cut and
// steal decisions happen ONLY here, on the RT side, against immutable snapshot
// data — the single enforcement point for live hits (AD-23 ingress) and, from
// story 9, sequenced hits alike. A voice is a stereo one-shot with a
// velocity-derived gain; there is no pitch handling, no choke groups, no
// stealing: a trigger past the budget is refused with a visible telemetry reason
// and every active voice is unaffected.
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
class VoicePool
{
public:
    // RT. Trigger a one-shot from a pool entry into a strip (-1: straight to
    // master). `padId` is the hit's pad (-1: not a pad hit). False when all
    // kMaxVoices voices are active — the caller (the engine's RT path)
    // publishes the voiceBudgetExhausted telemetry refusal. Acquires the
    // entry's RT refcount (AD-19) before the first render.
    bool trigger (const SamplePool::Entry* entry, int velocity, int stripIndex, int padId) noexcept;

    // RT. Renders every active voice into the mixer in voice-index order — the
    // fixed accumulation order (AD-7) — and releases each finished voice's pool
    // entry (AD-19: the release is the RT side's last touch of the entry). Each
    // voice's trigger-time strip index is revalidated against the RENDERING
    // snapshot's strip count (a strip can disappear mid-ring when a track is
    // undone); a vanished strip routes the voice straight to master, so it stays
    // audible and the accumulation order stays deterministic.
    void render (MixerGraph& mixer, const EngineSnapshot& snapshot, int frames) noexcept;

    // RT (buffer boundary, story 6): mute cut — releases every active voice
    // whose pad is set in the snapshot's mute mask. Unmute never resurrects a
    // cut voice (the one documented semantics).
    void cutPads (const PadMask& muteMask) noexcept;

    // RT (end of buffer, story 6): the playing mask — pads with an active
    // voice at this instant. The caller publishes it as RT telemetry (AD-24).
    void buildActivePadMask (PadMask& out) const noexcept;

    [[nodiscard]] int activeCount() const noexcept { return activeCount_; }
    [[nodiscard]] int maxVoicesSeen() const noexcept { return maxVoicesSeen_; }

private:
    struct Voice
    {
        const SamplePool::Entry* entry = nullptr;
        const float* channelData[2] = { nullptr, nullptr };
        std::int64_t position = 0;
        std::int64_t remaining = 0;
        float gain = 0.0f;
        int stripIndex = -1;
        int padId = -1;
        bool active = false;
    };

    // Releases one voice back to the pool: entry refcount, bookkeeping, slot.
    void releaseVoice (Voice& voice) noexcept;

    Voice voices_[kMaxVoices] {};
    int activeCount_ = 0;
    int maxVoicesSeen_ = 0;
};
} // namespace gc::core::engine

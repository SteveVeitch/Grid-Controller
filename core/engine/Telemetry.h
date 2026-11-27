#pragma once

#include <atomic>
#include <bit>
#include <cstdint>
#include <type_traits>

#include "Constants.h"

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
    voiceBudgetExhausted,   // numberA: the active voice count (always kMaxVoices)
    hydrationFailed,        // detail: the hash hex the failure names; pool-budget
                            // refusals surface here too, the numbers in the logged reason
    commandRefused,         // detail: the first bytes of the refusing reason
    ingressQueueFull        // numberA: the count of dropped note-ingress hits
};

struct Refusal
{
    RefusalCode code = RefusalCode::none;
    std::uint64_t stamp = 0;    // monotonic refusal counter — a new refusal is always visibly newer
    std::int64_t numberA = 0;
    std::int64_t numberB = 0;
    char detail[65] {};         // fixed char slot (e.g. a 64-digit hash hex + NUL); never a heap string

    void setDetail (const char* text) noexcept
    {
        static_assert (std::is_trivially_copyable_v<Refusal>, "the seqlock copies Refusal by bytes");
        for (int i = 0; i < 64; ++i)
        {
            detail[i] = text[i] != '\0' ? text[i] : '\0';
            if (text[i] == '\0')
                return;
        }
        detail[64] = '\0';
    }
};

// RT-side frame — written by the audio callback thread only.
struct RtTelemetryFrame
{
    std::int64_t playheadSamples = 0;       // AD-4: the sample-position derivation, the only UI time source
    std::int64_t streamPosition = 0;        // the callback's samplePosition at the last rendered buffer end
    bool playing = false;
    std::int32_t activeVoices = 0;
    std::int32_t maxVoicesSeen = 0;         // the active/max pair (AD-5 budget visibility)
    std::uint32_t snapshotGeneration = 0;   // the generation the RT last rendered against (pool-reclaim input, AD-19)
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

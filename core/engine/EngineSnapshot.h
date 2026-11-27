#pragma once

#include <atomic>
#include <cstdint>

#include "Constants.h"
#include "engine/SamplePool.h"
#include "engine/Telemetry.h"

namespace gc::core::engine
{

// FNV-1a 64 over the lowercase hex hash — the snapshot pool map's key (see
// SamplePool.h for the collision argument). Defined in SamplePool.cpp.
[[nodiscard]] std::uint64_t fnv1a64 (const char* text) noexcept;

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
struct SnapshotStrip
{
    std::int64_t trackId = 0;
    float gainL = 0.0f;
    float gainR = 0.0f;
    float sendGain[kMaxSendBuses] {};   // indexed bus-1; 0.0f when unused
};

// One hash→entry row of the RT's pool view. The entry object is a preallocated,
// stable-address pool slot (AD-5); its PCM is immutable once published.
struct SnapshotPoolEntry
{
    std::uint64_t hashKey = 0;
    const SamplePool::Entry* entry = nullptr;
};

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

    SnapshotStrip strips[kMaxTracks] {};
    int stripCount = 0;                         // doc tracks with a strip (extras are refused visibly)

    SnapshotPoolEntry poolMap[kMaxSamplePoolEntries] {};
    int poolMapCount = 0;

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

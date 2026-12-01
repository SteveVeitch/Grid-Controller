#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include <juce_core/juce_core.h>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"

namespace gc::core::engine
{
// AD-6/AD-19: the bounded RAM sample pool. Voice-playable sample data is
// immutable and shared: entries are hydrated ONCE (engine thread, at first use)
// by the guarded decode machinery the importer uses plus one deterministic
// resample to the project rate, voices reference entries without copying, and
// the kSamplePoolBytes bound is enforced with a visible refusal carrying the
// numbers — before any allocation, with the existing entries intact.
//
// Refcount lifetime (AD-19): the RT voice pool acquires on trigger and releases
// on voice end; the engine thread reclaims an entry only after (a) the
// RT-visible refcount has reached zero AND (b) the RT has rendered past the
// snapshot generation that removed the entry from the map — so an entry an RT
// voice is playing can never be evicted under it. Re-hydration after reclaim is
// a clean re-decode.
class SamplePool
{
public:
    // The byte budget is injectable so tests can exercise the over-budget row
    // without a half-gigabyte fixture (the Importer caps set the precedent);
    // the default is the core budget, defined once in Constants.h (AD-8).
    explicit SamplePool (std::size_t maxBytes = kSamplePoolBytes) noexcept;

    struct Entry
    {
        // ---- RT-visible, immutable once `hydrated` (published via a snapshot) ----
        const float* channelData[2] = { nullptr, nullptr }; // planar; mono voices duplicate channelData[0]
        std::int64_t lengthSamples = 0;
        int channels = 0;
        // Story 12 (AD-6): the entry's STORED rate — the decode's own sample
        // rate before the hydration resample (equal to the project rate when
        // no resample ran). The melodic zone loop points persist in THIS
        // domain (the peaks/source-card's displayed domain); the engine's
        // derivation converts them to project-rate frames exactly once, from
        // this value — the RT never converts.
        int storedRateHz = 0;

        // ---- RT-visible refcount (AD-19): RT acquires/releases ----
        // mutable: the acquire/release pair is const-correct against the
        // snapshot's const entry pointers — the refcount is the one RT-mutated
        // word, the PCM stays immutable.
        mutable std::atomic<int> rtRefs { 0 };

        // ---- engine-thread-private ----
        std::unique_ptr<float[]> storage;   // planar: ch0[0..len), then ch1[0..len)
        std::uint64_t hashKey = 0;
        char hashHex[65] {};
        std::size_t pcmBytes = 0;
        bool hydrated = false;
        bool mapPresent = false;            // published in the current map (doc assets + requested hits)
        std::uint32_t removalGeneration = 0;// the generation that removed it from the map (0: still mapped)
    };

    // Engine thread. Hydrates `hashHex` from the blob store at first use:
    // bounded blob read, the shared guarded decode (project/GuardedDecode.h —
    // every guard intact), the pool-budget gate with the numbers BEFORE any
    // allocation, and one deterministic resample to `projectRateHz` when the
    // source rate differs (JUCE Catmull-Rom, fixed constants — AD-6/AD-7).
    // The conversion rule's ONE home is Importer.h's mintStreamCache comment
    // (story 15): speedRatio = srcRate / projectRate, outLen FLOORED as
    // srcLength * projectRate / srcRate, per-channel Catmull-Rom — this call
    // implements it verbatim.
    // An already-hydrated entry is re-marked present instead of re-decoded.
    [[nodiscard]] io::PortStatus hydrate (io::IFileAccessPort& storeFs, const juce::String& storeDirectory,
                                          const juce::String& hashHex, int projectRateHz);

    // Engine thread. Keeps exactly the given hash keys in the map; every other
    // hydrated entry leaves the map at `removalGeneration` (the generation of the
    // snapshot that will no longer publish it) and becomes reclaimable.
    void retainOnly (const std::uint64_t* keepKeys, int numKeys, std::uint32_t removalGeneration) noexcept;

    // Engine thread. Frees the PCM of entries that left the map once the RT has
    // rendered past their removal generation AND the RT refcount is zero
    // (AD-19: never under a playing voice). Frees restore the budget headroom.
    void reclaimEligible (std::uint32_t rtGeneration) noexcept;

    // Engine thread.
    [[nodiscard]] const Entry* entryFor (std::uint64_t hashKey) const noexcept;
    [[nodiscard]] bool isHydrated (std::uint64_t hashKey) const noexcept;
    [[nodiscard]] std::int64_t bytesUsed() const noexcept { return bytesUsed_; }
    [[nodiscard]] int hydratedCount() const noexcept;

    // Builds the snapshot's hash-keyed map (the RT's only view of the pool).
    [[nodiscard]] int fillMap (struct SnapshotPoolEntry* map, int capacity) const noexcept;

    // ---- RT side (audio callback thread) ----
    // Acquire raises the RT refcount before the first voice render; release
    // drops it after the last one. The PCM between the two is immutable.
    [[nodiscard]] static const Entry* acquire (const Entry* entry) noexcept;
    static void release (const Entry* entry) noexcept;

    static constexpr int capacity = kMaxSamplePoolEntries;

private:
    [[nodiscard]] Entry* findSlotFor (std::uint64_t hashKey) noexcept;
    [[nodiscard]] Entry* findFreeSlot() noexcept;

    std::size_t maxBytes_;
    std::int64_t bytesUsed_ = 0;
    Entry entries_[capacity];
};

// FNV-1a 64 over a NUL-terminated string — the snapshot pool map's key (the
// 64-digit lowercase hex hash). Colliding two distinct hashes onto the same key
// is ~2^-64 per pair against a 256-entry table: negligible, and the engine side
// always carries the full hex for storage and refusal naming.
[[nodiscard]] std::uint64_t fnv1a64 (const char* text) noexcept;

// Copies a hash hex into a fixed 65-byte slot (NUL-terminated, bounded) — the
// portable replacement for strncpy (MSVC deprecates it under /W4 /WX).
inline void copyHashHex (char (&destination)[65], const char* source) noexcept
{
    for (int i = 0; i < 64; ++i)
    {
        destination[i] = source[i];
        if (source[i] == '\0')
            return;
    }
    destination[64] = '\0';
}
} // namespace gc::core::engine

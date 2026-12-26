#include "engine/SamplePool.h"

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cstring>

#include "Constants.h"
#include "engine/EngineSnapshot.h"
#include "project/GuardedDecode.h"
#include "base/String.h"
#include "base/Path.h"
#include "base/AudioBuffer.h"
#include "base/Math.h"

namespace gc::core::engine
{
std::uint64_t fnv1a64 (const char* text) noexcept
{
    std::uint64_t hash = 0xcbf29ce484222325ull;   // FNV offset basis
    for (const char* p = text; *p != '\0'; ++p)
    {
        hash ^= (std::uint64_t) (std::uint8_t) *p;
        hash *= 0x100000001b3ull;                 // FNV prime
    }
    return hash;
}

SamplePool::SamplePool (std::size_t maxBytes) noexcept
    : maxBytes_ (maxBytes)
{
    for (auto& entry : entries_)
        entry.hashHex[0] = '\0';
}

const SamplePool::Entry* SamplePool::acquire (const Entry* entry) noexcept
{
    if (entry != nullptr)
        entry->rtRefs.fetch_add (1, std::memory_order_acq_rel);
    return entry;
}

void SamplePool::release (const Entry* entry) noexcept
{
    if (entry != nullptr)
        entry->rtRefs.fetch_sub (1, std::memory_order_acq_rel);
}

bool SamplePool::isHydrated (std::uint64_t hashKey) const noexcept
{
    const Entry* entry = entryFor (hashKey);
    return entry != nullptr && entry->hydrated;
}

const SamplePool::Entry* SamplePool::entryFor (std::uint64_t hashKey) const noexcept
{
    return const_cast<const Entry*> (const_cast<SamplePool*> (this)->findSlotFor (hashKey));
}

SamplePool::Entry* SamplePool::findSlotFor (std::uint64_t hashKey) noexcept
{
    for (auto& entry : entries_)
        if (entry.hydrated && entry.hashKey == hashKey)
            return &entry;
    return nullptr;
}

int SamplePool::hydratedCount() const noexcept
{
    int count = 0;
    for (const auto& entry : entries_)
        if (entry.hydrated)
            ++count;
    return count;
}

int SamplePool::fillMap (SnapshotPoolEntry* map, int capacityIn) const noexcept
{
    int count = 0;
    for (const auto& entry : entries_)
    {
        if (! entry.hydrated || ! entry.mapPresent || count >= capacityIn)
            continue;
        map[count].hashKey = entry.hashKey;
        map[count].entry = &entry;
        ++count;
    }
    return count;
}

void SamplePool::retainOnly (const std::uint64_t* keepKeys, int numKeys, std::uint32_t removalGeneration) noexcept
{
    for (auto& entry : entries_)
    {
        if (! entry.hydrated || ! entry.mapPresent)
            continue;
        bool keep = false;
        for (int i = 0; i < numKeys; ++i)
            if (keepKeys[i] == entry.hashKey)
            {
                keep = true;
                break;
            }
        if (! keep)
        {
            entry.mapPresent = false;
            entry.removalGeneration = removalGeneration;
        }
    }
}

void SamplePool::reclaimEligible (std::uint32_t rtGeneration) noexcept
{
    for (auto& entry : entries_)
    {
        if (! entry.hydrated || entry.mapPresent || entry.removalGeneration == 0)
            continue;
        // Wrap-safe generation compare: the RT must have rendered past the
        // generation that stopped publishing this entry (so no snapshot it can
        // still pick up references the entry) before the bytes may be freed.
        const bool rtIsPast = (std::uint32_t) (rtGeneration - entry.removalGeneration) < 0x80000000u
                              && rtGeneration != 0;
        if (! rtIsPast)
            continue;
        if (entry.rtRefs.load (std::memory_order_acquire) != 0)
            continue;   // AD-19: never reclaim an entry an RT voice is playing

        entry.storage.reset();
        entry.channelData[0] = nullptr;
        entry.channelData[1] = nullptr;
        entry.lengthSamples = 0;
        entry.channels = 0;
        bytesUsed_ -= (std::int64_t) entry.pcmBytes;
        entry.pcmBytes = 0;
        entry.hydrated = false;
        entry.removalGeneration = 0;
    }
}

SamplePool::Entry* SamplePool::findFreeSlot() noexcept
{
    for (auto& entry : entries_)
        if (! entry.hydrated)
            return &entry;
    return nullptr;
}

io::PortStatus SamplePool::hydrate (io::IFileAccessPort& storeFs, const gc::String& storeDirectory,
                                    const gc::String& hashHexIn, int projectRateHz)
{
    const gc::String hashHex = hashHexIn.toLowerCase();
    if (hashHex.length() != 64)
        return io::PortStatus::failure ("sample pool hydration refused: '" + hashHex
                                            + "' is not a 64-digit hex content hash (AD-9: assets are hex hashes, never paths)");
    for (const auto character : hashHex)
    {
        if (! ((character >= '0' && character <= '9') || (character >= 'a' && character <= 'f')))
            return io::PortStatus::failure ("sample pool hydration refused: '" + hashHex + "' is not lowercase hex");
    }

        const auto hashKey = fnv1a64 (hashHex.toRawUTF8());
    if (auto* existing = findSlotFor (hashKey); existing != nullptr)
    {
        existing->mapPresent = true;   // re-marked wanted: no re-decode (AD-6: decoded once at first use)
        return io::PortStatus::success();
    }

    // Bounded blob read through the port (the blob was written by the importer
    // from validated source bytes; the budget guard is defence in depth).
    const gc::String blobPath = gc::Path (storeDirectory).getChildFile (hashHex).getFullPathName();
    std::vector<char> bytes;
    {
        io::FileHandle handle = io::kInvalidFileHandle;
        if (auto s = storeFs.open (blobPath, io::FileAccessMode::read, handle); ! s.ok)
            return io::PortStatus::failure ("sample pool hydration of '" + hashHex + "': could not open the blob read-only: " + s.reason);

        char chunk[4096];
        for (;;)
        {
            std::size_t got = 0;
            if (auto s = storeFs.read (handle, chunk, sizeof (chunk), got); ! s.ok)
            {
                gc::ignoreUnused (storeFs.close (handle));
                return io::PortStatus::failure ("sample pool hydration of '" + hashHex + "': blob read failed: " + s.reason);
            }
            if (got == 0)
                break;
            bytes.insert (bytes.end(), chunk, chunk + got);
            if (bytes.size() > gc::core::kMaxImportBytes)
            {
                gc::ignoreUnused (storeFs.close (handle));
                return io::PortStatus::failure ("sample pool hydration of '" + hashHex + "': refused: the blob is "
                                                + gc::String ((std::int64_t) bytes.size()) + " bytes, above the "
                                                + gc::String ((std::int64_t) gc::core::kMaxImportBytes) + "-byte budget");
            }
        }
        if (auto s = storeFs.close (handle); ! s.ok)
            return io::PortStatus::failure ("sample pool hydration of '" + hashHex + "': blob close failed: " + s.reason);
    }
        if (bytes.empty())
        return io::PortStatus::failure ("sample pool hydration of '" + hashHex + "': refused: the blob is empty");

    project::GuardedReader guarded;
    gc::String reason;
    if (auto s = project::openGuardedReader (bytes, gc::core::kMaxDecodedSamples, guarded, reason); ! s.ok)
        return io::PortStatus::failure ("sample pool hydration of '" + hashHex + "': " + reason);

    const std::int64_t srcLength = guarded.lengthSamples;
    const std::int64_t srcRate = (std::int64_t) (guarded.sampleRate + 0.5);
    if (srcRate <= 0 || projectRateHz <= 0)
        return io::PortStatus::failure ("sample pool hydration of '" + hashHex + "': refused: non-positive rate");

    // AD-6/AD-19: decoded and resampled to the project rate ONCE, here. The
    // output length floors the exact conversion so the interpolator's input
    // request (speedRatio * outLen) always fits the decoded source.
    const std::int64_t outLen = srcLength * projectRateHz / srcRate;
    if (outLen <= 0)
        return io::PortStatus::failure ("sample pool hydration of '" + hashHex + "': refused: converts to no samples at "
                                        + gc::String (projectRateHz) + " Hz");
    const std::size_t pcmBytes = (std::size_t) outLen * (std::size_t) guarded.channels * sizeof (float);

    // The kSamplePoolBytes gate, with the numbers, BEFORE any allocation: the
    // existing entries stay intact (the over-budget matrix row).
    if (bytesUsed_ + (std::int64_t) pcmBytes > (std::int64_t) maxBytes_)
    {
        return io::PortStatus::failure ("sample pool: refusing '" + hashHex + "': "
                                        + gc::String (bytesUsed_) + " hydrated bytes + "
                                        + gc::String ((std::int64_t) pcmBytes) + " needed exceed the "
                                        + gc::String ((std::int64_t) maxBytes_) + "-byte pool budget");
    }

    Entry* slot = findFreeSlot();
    if (slot == nullptr)
        return io::PortStatus::failure (gc::String ("sample pool: refusing '") + hashHex + "': all "
                                        + gc::String (kMaxSamplePoolEntries) + " pool entries are in use");

    // Planar storage: ch0[0..outLen), then ch1[0..outLen) for stereo.
    auto storage = std::make_unique<float[]> ((std::size_t) outLen * (std::size_t) guarded.channels);

    if (srcRate == projectRateHz)
    {
        // Direct planar decode at the project rate (the golden determinism path).
        std::int64_t done = 0;
        while (done < srcLength)
        {
            const int chunk = (int) std::min<std::int64_t> (4096, srcLength - done);
            // Planar read pointers advance chunk by chunk (the importer's bounded
            // walk, keeping the PCM this time). The reader only dereferences the
            // first `channels` pointers, so the second pointer is only meaningful
            // (and only computed) for stereo sources.
            float* pointers[2] { storage.get() + done,
                                 storage.get() + (std::size_t) outLen + (guarded.channels > 1 ? done : 0) };
            if (! guarded.reader->read (pointers, guarded.channels, done, chunk))
                return io::PortStatus::failure ("sample pool hydration of '" + hashHex
                                                + "': decode failed mid-stream at sample " + gc::String ((std::int64_t) done));
            done += chunk;
        }
    }
    else
    {
        // One deterministic resample to the project rate (juce_audio_basics
        // Catmull-Rom — pure arithmetic, no lookup tables, AD-7), one
        // interpolator per channel as the module requires.
        gc::AudioBuffer<float> decoded (guarded.channels, (int) srcLength);
        std::int64_t done = 0;
        while (done < srcLength)
        {
            const int chunk = (int) std::min<std::int64_t> (4096, srcLength - done);
            // The reader writes at the destination pointers' index 0, so the
            // pointers must advance with `done` (the same discipline as the
            // direct branch). Reading every chunk into the start would leave
            // all but the first chunk's region uninitialised (static).
            float* pointers[2] { decoded.getWritePointer (0) + done,
                                 guarded.channels > 1 ? decoded.getWritePointer (1) + done : nullptr };
            if (! guarded.reader->read (pointers, guarded.channels, done, chunk))
                return io::PortStatus::failure ("sample pool hydration of '" + hashHex
                                                + "': decode failed mid-stream at sample " + gc::String ((std::int64_t) done));
            done += chunk;
        }
        const double speedRatio = (double) srcRate / (double) projectRateHz;   // input samples per output sample
        for (int ch = 0; ch < guarded.channels; ++ch)
        {
            juce::Interpolators::CatmullRom interpolator;
            interpolator.process (speedRatio, decoded.getReadPointer (ch), storage.get() + (std::size_t) ch * (std::size_t) outLen, (int) outLen);
        }
    }

        slot->storage = std::move (storage);
    slot->channelData[0] = slot->storage.get();
    slot->channelData[1] = guarded.channels > 1 ? slot->storage.get() + outLen : slot->storage.get();
    slot->lengthSamples = outLen;
    slot->channels = guarded.channels;
    slot->storedRateHz = (int) srcRate;   // story 12: the loop-domain fact (the stored-rate domain)
    slot->hashKey = hashKey;
    copyHashHex (slot->hashHex, hashHex.toRawUTF8());
    slot->pcmBytes = pcmBytes;
    slot->hydrated = true;
    slot->mapPresent = true;
    slot->removalGeneration = 0;
    bytesUsed_ += (std::int64_t) pcmBytes;
    return io::PortStatus::success();
}
} // namespace gc::core::engine


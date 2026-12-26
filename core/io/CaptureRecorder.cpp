#include "io/CaptureRecorder.h"

#include <algorithm>
#include <cstring>
#include "base/String.h"
#include "base/Math.h"

namespace gc::core::io
{
namespace
{
// The store's chunked-growth increment: about one second of audio at the
// pinned rate ceiling (AD-8's own number, so the chunk is target-identical).
constexpr std::int64_t kCaptureStoreChunkFrames = (std::int64_t) kDefaultSampleRateHz;
} // namespace

PortStatus CaptureRecorder::startCapture (double sampleRate, int channels, std::int64_t capFramesOverride)
{
    if (state_.load (std::memory_order_relaxed) == State::capturing)
        return PortStatus::failure ("capture recorder: start refused: a capture is already running (stop it first)");

    if (! (sampleRate > 0.0))
        return PortStatus::failure ("capture recorder: start refused: the granted rate must be positive");
    if (channels < 1 || channels > gc::core::kMaxImportChannels)
        return PortStatus::failure (gc::String ("capture recorder: start refused: ")
                                        + gc::String (channels) + " channels is outside the app's 1.."
                                        + gc::String (gc::core::kMaxImportChannels) + " mono/stereo convention");

    // The honest cap: whichever bound arrives first — the derived per-channel
    // sample cap (the pinned rate ceiling × 300 s) or 300 s at the granted
    // rate. The override exists for tests only (documented at the header).
    std::int64_t derived = (std::int64_t) ((double) kMaxCaptureSeconds * sampleRate + 0.5);
    if (derived > kMaxCaptureSamplesPerChannel)
        derived = kMaxCaptureSamplesPerChannel;
    capFrames_ = capFramesOverride > 0 ? std::min (capFramesOverride, derived) : derived;
    if (capFrames_ <= 0)
        return PortStatus::failure ("capture recorder: start refused: the derived take cap is empty");

    sampleRate_ = sampleRate;
    channels_ = channels;

    // Preallocation happens HERE, on the UI thread, before the stream can ever
    // call processInput — the RT path performs no allocation (AD-3).
    ring_.reset (new float [(std::size_t) channels * kCaptureRingFrames]);
    store_.assign ((std::size_t) channels, {});

    writeIndex_.store (0, std::memory_order_relaxed);
    readIndex_.store (0, std::memory_order_relaxed);
    droppedFrames_.store (0, std::memory_order_relaxed);
    storeFrames_.store (0, std::memory_order_relaxed);
    capReached_.store (false, std::memory_order_relaxed);

    state_.store (State::capturing, std::memory_order_relaxed);
    return PortStatus::success();
}

void CaptureRecorder::stopCapture()
{
    state_.store (State::idle, std::memory_order_relaxed);
}

void CaptureRecorder::reset()
{
    // Only legal while idle (the caller commits, then resets); the ring dies —
    // the next startCapture preallocates a fresh one.
    ring_.reset();
    store_.assign ((std::size_t) (channels_ > 0 ? channels_ : 1), {});
    writeIndex_.store (0, std::memory_order_relaxed);
    readIndex_.store (0, std::memory_order_relaxed);
    droppedFrames_.store (0, std::memory_order_relaxed);
    storeFrames_.store (0, std::memory_order_relaxed);
    capReached_.store (false, std::memory_order_relaxed);
    sampleRate_ = 0.0;
    channels_ = 0;
    capFrames_ = 0;
}

void CaptureRecorder::processInput (const float* const* planar, int frames, std::int64_t streamPosition)
{
    gc::ignoreUnused (streamPosition);   // the ring is the recorder's clock — the drain order IS capture order

    if (state_.load (std::memory_order_relaxed) != State::capturing || frames <= 0 || planar == nullptr)
        return;
    if (ring_ == nullptr || channels_ <= 0)
        return;   // belt and braces: an un-started recorder never receives input

    // SPSC free space: a relaxed read of the consumer's index understates it at
    // worst — a stale read can only cause a counted drop, never an overwrite.
    const std::int64_t write = writeIndex_.load (std::memory_order_relaxed);
    const std::int64_t read = readIndex_.load (std::memory_order_relaxed);
    const std::int64_t free_ = (std::int64_t) kCaptureRingFrames - (write - read);

    if ((std::int64_t) frames > free_)
    {
        // AD-3/AD-5: full = a COUNTED refusal, never a silent drop. The whole
        // block stays out (never a partial block — the stream position order
        // stays exact for everything that got in).
        droppedFrames_.fetch_add ((std::int64_t) frames, std::memory_order_relaxed);
        return;
    }

    const std::size_t base = (std::size_t) (write & (std::int64_t) kRingMask);
    const std::size_t firstRun = std::min ((std::size_t) frames, kCaptureRingFrames - base);

    for (int ch = 0; ch < channels_; ++ch)
    {
        const float* src = planar[ch];
        float* dest = ring_.get() + (std::size_t) ch * kCaptureRingFrames;
        std::memcpy (dest + base, src, firstRun * sizeof (float));
        if (firstRun < (std::size_t) frames)
            std::memcpy (dest, src + firstRun, ((std::size_t) frames - firstRun) * sizeof (float));
    }

    // Publish (release): the consumer's acquire read sees every byte above.
    writeIndex_.store (write + (std::int64_t) frames, std::memory_order_release);
}

std::int64_t CaptureRecorder::drain()
{
    // Drains regardless of the running state: the commit path stops the stream
    // and the recorder first, then drains what the ring still holds.
    const std::int64_t write = writeIndex_.load (std::memory_order_acquire);
    const std::int64_t read = readIndex_.load (std::memory_order_relaxed);
    const std::int64_t available = write - read;
    if (available <= 0)
        return 0;

    const std::int64_t stored = storeFrames_.load (std::memory_order_relaxed);
    const std::int64_t room = capFrames_ - stored;
    if (room <= 0)
    {
        // The cap was reached: keep what fits (already in the store); the
        // still-queued ring frames are a counted loss beyond the cap.
        capReached_.store (true, std::memory_order_relaxed);
        droppedFrames_.fetch_add (available, std::memory_order_relaxed);
        readIndex_.store (write, std::memory_order_release);
        return 0;
    }

    const std::int64_t take = std::min (available, room);

    // Chunked growth: about a second at a time, never past the cap.
    ensureStoreCapacity (stored + take);

    const std::size_t base = (std::size_t) (read & (std::int64_t) kRingMask);
    const std::size_t firstRun = (std::size_t) std::min<std::int64_t> ((std::int64_t) take, (std::int64_t) (kCaptureRingFrames - base));

    for (int ch = 0; ch < channels_; ++ch)
    {
        auto& dest = store_[(std::size_t) ch];
        const float* src = ring_.get() + (std::size_t) ch * kCaptureRingFrames;
        std::memcpy (dest.data() + (std::size_t) stored, src + base, firstRun * sizeof (float));
        if (firstRun < (std::size_t) take)
            std::memcpy (dest.data() + (std::size_t) stored + firstRun, src, ((std::size_t) take - firstRun) * sizeof (float));
    }

    storeFrames_.store (stored + take, std::memory_order_relaxed);

    if (stored + take >= capFrames_)
    {
        // The cap: the auto-stop point. The queued frames BEYOND what fit can
        // never enter the store — they are the counted loss (stated with the
        // numbers), consumed from the ring so no later drain re-counts them.
        capReached_.store (true, std::memory_order_relaxed);
        droppedFrames_.fetch_add (available - take, std::memory_order_relaxed);
        readIndex_.store (write, std::memory_order_release);
    }
    else
    {
        readIndex_.store (read + take, std::memory_order_release);
    }

    return take;
}

void CaptureRecorder::ensureStoreCapacity (std::int64_t neededFrames)
{
    // Chunked growth: resize (zero-fill is bounded — about a second at a time,
    // and the memcpy below overwrites it), never past the cap.
    const std::int64_t target = std::min (capFrames_, ((neededFrames + kCaptureStoreChunkFrames - 1)
                                                          / kCaptureStoreChunkFrames) * kCaptureStoreChunkFrames);
    for (auto& channel : store_)
        if ((std::int64_t) channel.size() < target)
            channel.resize ((std::size_t) target, 0.0f);
}
} // namespace gc::core::io

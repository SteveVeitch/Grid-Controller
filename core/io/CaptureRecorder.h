#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "Constants.h"
#include "io/IAudioCapturePort.h"
#include "io/PortStatus.h"

namespace gc::core::io
{
//==============================================================================
// Story 11 (CAP-3) — the ONE capture accumulator (AD-24: capture stream, ring
// and PCM store are recorder state — never persisted, never engine state).
//
// Thread discipline (AD-3): the input RT callback (processInput) performs no
// allocation, no locking, no file I/O and no blocking wait — it appends into
// the preallocated lock-free SPSC ring; a full ring is a COUNTED refusal (the
// dropped counter grows; never a silent drop). The non-RT side (the shells'
// existing 10 Hz UI tick — no new thread roles) calls drain() to move ring
// frames into the bounded planar PCM store, growing it in chunked increments
// up to the take cap (kMaxCaptureSamplesPerChannel / kMaxCaptureSeconds, AD-8);
// the cap reached = auto-stop (keep what fits, stated with the numbers).
//
// SPSC contract: exactly one RT producer (the adapter's input callback) and
// exactly one non-RT consumer (drain, on the UI thread). The indices are
// atomics; the producer reads the consumer's index with a relaxed load — a
// stale read only ever UNDERSTATES the free space, so the worst case is a
// counted drop, never a corrupted ring.
//
// The recorder is the capture port's client (AudioCaptureClientCallback): the
// shell opens the capture port WITH the recorder as the client, and the
// adapter's RT thread appends through processInput.
class CaptureRecorder final : public AudioCaptureClientCallback
{
public:
    enum class State : std::int32_t { idle = 0, capturing = 1 };

    // Non-RT (UI thread). Preallocates the ring and prepares the bounded
    // store; resets the counters. Refused visibly while already capturing
    // (stop first) and for a non-positive rate or a channel count outside the
    // app's mono/stereo convention (kMaxImportChannels). `capFramesOverride`
    // exists only so tests can exercise the cap matrix rows without a
    // 14.4-million-frame fixture (the Importer's injection-point precedent);
    // 0 derives the honest cap: min(kMaxCaptureSamplesPerChannel,
    // rate·kMaxCaptureSeconds).
    [[nodiscard]] PortStatus startCapture (double sampleRate, int channels,
                                           std::int64_t capFramesOverride = 0);

    // Non-RT (UI thread). State → idle; the PCM and the counters are KEPT for
    // the commit (the caller drains, commits, then reset()s). A no-op when
    // already idle.
    void stopCapture();

    // Non-RT (UI thread). Clears the PCM and the counters (a fresh take).
    void reset();

    // RT (the capture adapter's input callback): appends into the ring.
    // A block the ring cannot hold whole is refused COUNTED — droppedFrames
    // grows by the block's frame count, nothing partial enters the ring.
    void processInput (const float* const* planar, int frames, std::int64_t streamPosition) override;

    // Non-RT (UI thread, the shells' tick): moves every ring frame that fits
    // into the bounded store. Returns the frame count moved. When the store
    // reaches the cap the recorder flags capReached() — the shell's next
    // observation stops the capture and commits what fit (auto-stop, stated
    // with the numbers).
    std::int64_t drain();

    //==========================================================================
    // Accessors (non-RT reads; the counters are atomics).
    //==========================================================================
    [[nodiscard]] State state() const noexcept { return state_.load (std::memory_order_relaxed); }
    [[nodiscard]] bool capReached() const noexcept { return capReached_.load (std::memory_order_relaxed); }
    [[nodiscard]] std::int64_t capturedFrames() const noexcept
    {
        return storeFrames_.load (std::memory_order_relaxed);
    }
    [[nodiscard]] std::int64_t droppedFrames() const noexcept
    {
        return droppedFrames_.load (std::memory_order_relaxed);
    }
    [[nodiscard]] std::int64_t capFrames() const noexcept { return capFrames_; }
    [[nodiscard]] double sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] int channels() const noexcept { return channels_; }

    // The planar PCM store view for the commit (valid until reset(); the
    // caller commits on the UI thread, off the RT path). channelData(ch)
    // returns storeFrames() samples.
    [[nodiscard]] const float* channelData (int channel) const
    {
        return store_[(std::size_t) channel].data();
    }

private:
    static constexpr std::size_t kRingMask = kCaptureRingFrames - 1;

    // Grows the store's vectors in chunked increments (about a second at the
    // pinned ceiling) — never one realloc per drain, never past the cap.
    void ensureStoreCapacity (std::int64_t neededFrames);

    std::atomic<State> state_ { State::idle };
    std::atomic<std::int64_t> writeIndex_ { 0 };   // RT-only writer
    std::atomic<std::int64_t> readIndex_ { 0 };    // UI-only writer
    std::atomic<std::int64_t> droppedFrames_ { 0 };
    std::atomic<std::int64_t> storeFrames_ { 0 };
    std::atomic<bool> capReached_ { false };

    double sampleRate_ = 0.0;
    int channels_ = 0;
    std::int64_t capFrames_ = 0;

    std::unique_ptr<float[]> ring_;                // channels_ × kCaptureRingFrames (preallocated)
    std::vector<std::vector<float>> store_;        // bounded planar PCM (non-RT only)
};
} // namespace gc::core::io

#pragma once

#include <atomic>
#include <cstdint>
#include <vector>

#include <juce_core/juce_core.h>

#include "Constants.h"
#include "engine/MixerGraph.h"
#include "engine/Telemetry.h"
#include "io/IFileAccessPort.h"
#include "io/PortStatus.h"

namespace gc::core::engine
{
//==============================================================================
// Story 15 (AD-6/AD-20): the per-track audio streamer — ONE per doc track,
// preallocated at construction (heap, off-RT), never allocating on either
// side. The ENGINE THREAD fills a fixed position-addressed block pool (the
// kStreamRingFrames ring: kStreamRingFrames / kEngineSubBlockFrames blocks of
// kEngineSubBlockFrames interleaved-stereo frames — ≈ 6 MB total for 8
// tracks) from the asset's canonical PCM cache through the file port's seek +
// sequential reads (open + seek to the source offset, bounded reads, close
// when the region ends); the RT only COPIES from the pool into its track's
// strip accumulator inside the existing sub-block loop (D4). The RT path
// performs no allocation, no locking, no blocking, no file I/O, no decode
// (AD-3/AD-6).
//
// Position addressing: the frame for transport position P lives in block
// (P / kEngineSubBlockFrames) mod kStreamBlockCount, so producer and consumer
// never need a FIFO contract — each side walks transport time directly. A
// per-block epoch (odd = writing, even = stable — the seqlock pattern) keeps
// the RT from reading a torn block; a block whose epoch is odd, whose start
// does not match the expected position, or that is not yet written reads as a
// GAP (silence, the counted underrun).
//
// Fades and loop (D8) are applied by the PRODUCER (pure functions of the
// region's fields and the transport position), so the RT is a pure copy. The
// edit-during-playback seam (AD-20): every produced block carries the bounds
// VERSION that produced it; an edit publishes new bounds (the engine re-derives
// the region rows on the doc revision), the producer re-anchors its fill at
// the RT's validated cursor and re-issues reads from the NEW bounds, the RT
// finishes the current buffer on the old bounds and switches at the next
// buffer boundary with a fixed kStreamSeamFrames linear crossfade (old tail
// out, new in — the RT keeps a rolling tail of its last rendered frames).
// Transport ops (play/stop/locate) re-anchor the reads the same way (the
// story-14 locate discipline).
//
// Honest state (D12): idle (nothing to stream at the playhead), preparing
// (the fill has not reached the active region yet), ready (streaming),
// missing (the cache refused — a named refusal, the track silent, the
// "prepare" affordance is the shells' prewarm) and the counted underruns.
//==============================================================================
class TrackStreamer
{
public:
    // One region's derived bounds (the engine's per-revision derivation from
    // the doc's bar grid — Transport::barStartSamples). Trivially copyable.
    struct RegionRow
    {
        std::int64_t regionId = 0;
        std::int64_t trackId = 0;
        std::int64_t startSample = 0;   // the bar grid's start sample
        std::int64_t endSample = 0;     // startSample + lengthBars * barFrames
        std::int64_t sourceOffsetFrames = 0;
        std::int64_t sourceLengthFrames = 1;
        std::int64_t fadeInFrames = 0;
        std::int64_t fadeOutFrames = 0;
        int loop = 0;                   // 0/1 (D8)
        std::uint32_t version = 0;      // the bounds version (bumped per doc revision)
    };

    explicit TrackStreamer (std::int64_t trackIdIn);
    ~TrackStreamer() = default;

    TrackStreamer (const TrackStreamer&) = delete;
    TrackStreamer& operator= (const TrackStreamer&) = delete;

    //==========================================================================
    // ENGINE THREAD (the 1 ms poll): fills the pool ahead of the RT cursor.
    // `rows`/`cachePaths` are the track's regions (parallel arrays); the fill
    // picks the row covering each position as it advances. `originSample` is
    // the fill origin passed explicitly by the caller: the steady-state pass
    // passes max (rtCursor, playhead), and the locate prefill passes the
    // command's target (story 33, D33-b).
    //==========================================================================
    void service (io::IFileAccessPort& fs,
                  const juce::String* cachePaths, const RegionRow* rows, int count,
                  std::int64_t originSample, int rateHz, int tempoMilliBpm);

    // ENGINE THREAD: a transport op (play/stop/locate) re-anchors the reads —
    // a version bump so the RT switches with the defined seam, the fill
    // restarting at the RT's validated cursor.
    void reanchor();

    // ENGINE THREAD: the doc no longer names this track (a removal) — the fill
    // stops, the state goes idle, and the open cache handle closes.
    void retire (io::IFileAccessPort& fs);

    //==========================================================================
    // RT (audio callback): copy the pool's frames for
    // [transportStart, transportStart + frames) into the strip accumulator
    // (sample-exact start — a mid-sub-block start begins at its offset; the
    // AD-20 seam applies on a version switch). No allocation, no locking.
    //==========================================================================
    void mixInto (int stripIndex, MixerGraph& mixer, std::int64_t transportStart, int frames) noexcept;

    // ENGINE THREAD: the honest state row (the feed's source).
    [[nodiscard]] TrackAudioRow stateRow (std::int64_t playheadBar) const noexcept;

    // ENGINE THREAD: the RT cursor (the fill origin's validated bound).
    [[nodiscard]] std::int64_t rtCursor() const noexcept { return rtCursor_.load (std::memory_order_acquire); }

    // Story 33 (D33-a / the idle-rewrite test): a block's epoch (odd = writing,
    // even = stable) and how many blocks were rewritten since the last fill
    // reset. Producer-side reads for the headless cases only.
    [[nodiscard]] std::uint32_t blockEpoch (int blockIndex) const noexcept
    {
        return blocks_[(std::size_t) blockIndex].epoch.load (std::memory_order_acquire);
    }
    [[nodiscard]] int rewritesSinceReset() const noexcept { return rewritesSinceReset_; }

    static constexpr int kStreamBlockCount = kStreamRingFrames / kEngineSubBlockFrames;

private:
    // One pool block: kEngineSubBlockFrames interleaved-stereo frames, the
    // transport position of its first frame and the bounds version that
    // produced it. The epoch (odd = writing) is the block's seqlock.
    struct Block
    {
        std::atomic<std::uint32_t> epoch { 0u };   // even = stable, odd = writing
        std::int64_t startPos = -1;                // -1 = never written
        std::uint32_t version = 0;
        float samples[2][kEngineSubBlockFrames] {};
    };

    // ---- producer side (engine thread only) ----
    void openCache (io::IFileAccessPort& fs, const juce::String& cachePath);
    void closeCache (io::IFileAccessPort& fs);
    [[nodiscard]] bool readSourceFrames (io::IFileAccessPort& fs, std::int64_t firstFrame,
                                         std::int64_t count);   // into sourceScratch_
    void beginBlock (std::int64_t blockStart);
    void commitBlock (std::int64_t blockStart);
    void writeFrames (const float* interleaved, std::int64_t startPos, int count);

    // ---- state ----
    std::int64_t trackId_ = 0;

    // The pool (preallocated at construction — heap, off-RT; the RT only reads).
    std::vector<Block> blocks_;

    // The RT's cursor: the next transport position it will read (published at
    // each buffer start; the producer's validated fill origin — AD-20).
    std::atomic<std::int64_t> rtCursor_ { 0 };
    std::atomic<std::int32_t> underruns_ { 0 };
    // Story 33 (D33-c): the playhead (in samples) of the first and last
    // underrun counted (set at the three count sites; first only when it was 0).
    std::atomic<std::int64_t> firstUnderrunSample_ { 0 };
    std::atomic<std::int64_t> lastUnderrunSample_ { 0 };

    // Story 33 QA: the ONE underrun count site (producer gap, RT gap and the
    // RT torn-read fallback): counts, latches the first position and keeps the
    // last at the furthest position seen (a producer gap ahead of the cursor
    // never regresses when a later RT gap counts a lower timeline position).
    void recordUnderrun (std::int64_t position) noexcept;

    // Producer-side fill state.
    std::int64_t lastOrigin_ = -1;      // the previous fill origin (a BACKWARD move re-anchors)
    std::int64_t fillPos_ = 0;          // the next transport position to produce
    bool reanchorPending_ = false;      // story 33 (D33-a): a transport op re-anchors exactly once
    std::uint32_t lastTrackVersion_ = 0; // story 33: the bounds version the fill currently serves
    int rewritesSinceReset_ = 0;        // blocks begun since the last fill reset (the idle-rewrite test)
    std::uint32_t fillVersion_ = 0;     // the bounds version of the frames being produced
    RegionRow activeRow_ {};            // the row the current reads serve (invalid = none)
    bool activeRowValid_ = false;
    bool hasRegions_ = false;            // this track has at least one audio region (underruns gate it)
    bool cacheMissing_ = false;         // the named refusal's latch (re-checked periodically)
    int missingRecheck_ = 0;            // the missing-state re-check cadence
    juce::String requestedCachePath_ {};   // the ACTIVE row's real cache path (survives a failed open —
                                           // the missing-state re-check re-opens THIS path)
    bool producerGapOpen_ = false;      // the producer's read-failure per-gap edge (the RT's pattern)
    std::int64_t fileCursorBytes_ = -1; // the open handle's byte cursor (seeks only on a real jump)
    bool fileOpen_ = false;
    io::FileHandle fileHandle_ = io::kInvalidFileHandle;
    juce::String openPath_;
    std::int64_t scratchStartFrame_ = 0;   // the source frame of sourceScratch_[0]
    std::int64_t scratchCount_ = 0;        // valid frames in the scratch
    std::vector<float> sourceScratch_;     // preallocated (kStreamCacheChunkFrames × kStreamChannels)

    // The honest state (producer-side truth; the feed reads it).
    StreamState state_ = StreamState::idle;
    std::int64_t activeRegionId_ = 0;

    // ---- consumer side (RT only) ----
    std::uint32_t appliedVersion_ = 0;
    bool versionSeen_ = false;
    int seamRemaining_ = 0;
    float seamTail_[2][kStreamSeamFrames] {};   // the rolling tail (the next seam's old side)
    float seamCapture_[2][kStreamSeamFrames] {};   // the captured old tail at a version switch
    int seamTailPos_ = 0;                       // the tail ring's write cursor
    bool tailPrimed_ = false;
    int tailCount_ = 0;                         // valid frames in the tail ring (≤ kStreamSeamFrames)
    bool gapOpen_ = false;                      // the underrun counter's per-gap edge
};

} // namespace gc::core::engine

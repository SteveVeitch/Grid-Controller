#include "engine/TrackStreamer.h"

#include <algorithm>
#include <cstring>

#include "Constants.h"
#include "base/String.h"
#include "base/Math.h"

namespace gc::core::engine
{
TrackStreamer::TrackStreamer (std::int64_t trackIdIn)
    : trackId_ (trackIdIn),
      blocks_ ((std::size_t) kStreamBlockCount),
      sourceScratch_ ((std::size_t) gc::core::kStreamCacheChunkFrames
                          * (std::size_t) gc::core::kStreamChannels, 0.0f)
{
}

//==============================================================================
// Producer side (engine thread).
//==============================================================================
void TrackStreamer::openCache (io::IFileAccessPort& fs, const gc::String& cachePath)
{
    if (fileOpen_ && openPath_ == cachePath)
        return;   // already streaming this cache (the region's own handle)
    closeCache (fs);
    io::FileHandle handle = io::kInvalidFileHandle;
    if (auto s = fs.open (cachePath, io::FileAccessMode::read, handle); ! s.ok)
    {
        cacheMissing_ = true;
        return;
    }
    fileHandle_ = handle;
    openPath_ = cachePath;
    fileOpen_ = true;
    fileCursorBytes_ = -1;   // the next read's seek target is unknown until set
    cacheMissing_ = false;
}

void TrackStreamer::closeCache (io::IFileAccessPort& fs)
{
    if (fileOpen_)
        gc::ignoreUnused (fs.close (fileHandle_));
    fileHandle_ = io::kInvalidFileHandle;
    openPath_ = {};
    fileOpen_ = false;
}

bool TrackStreamer::readSourceFrames (io::IFileAccessPort& fs, std::int64_t firstFrame, std::int64_t count)
{
    const std::int64_t frameBytes = (std::int64_t) gc::core::kStreamChannels * 4;
    const std::int64_t cap = gc::core::kStreamCacheChunkFrames;
    const std::int64_t needEnd = firstFrame + count;

    // Served from the sliding scratch: inside its window.
    if (firstFrame >= scratchStartFrame_ && needEnd <= scratchStartFrame_ + scratchCount_)
        return true;
    if (! fileOpen_)
        return false;

    const auto seekTo = [&] (std::int64_t byteOffset) -> bool
    {
        if (fileCursorBytes_ == byteOffset)
            return true;
        if (auto s = fs.seek (fileHandle_, byteOffset); ! s.ok)
            return false;
        fileCursorBytes_ = byteOffset;
        return true;
    };

    if (firstFrame == scratchStartFrame_ + scratchCount_ && scratchCount_ < cap)
    {
        // Sequential continuation: append into the sliding scratch (bounded
        // chunk reads — the engine thread's disk cost stays chunked, AD-27).
        const std::int64_t take = std::min (cap - scratchCount_, (std::int64_t) cap);
        const std::int64_t readAt = scratchStartFrame_ + scratchCount_;
        if (! seekTo (readAt * frameBytes))
            return false;
        std::size_t done = 0;
        const std::size_t bytes = (std::size_t) (take * frameBytes);
        auto* dst = reinterpret_cast<char*> (sourceScratch_.data() + (std::size_t) scratchCount_ * 2);
        while (done < bytes)
        {
            std::size_t got = 0;
            if (auto s = fs.read (fileHandle_, dst + done, bytes - done, got); ! s.ok)
                return false;
            if (got == 0)
                break;   // the cache ended (shorter than the region's span)
            done += got;
        }
        fileCursorBytes_ = readAt * frameBytes + (std::int64_t) done;
        scratchCount_ += (std::int64_t) done / frameBytes;
    }
    else if (firstFrame != scratchStartFrame_)
    {
        // A jump (the region start, a loop wrap, a re-anchor — the port's
        // story-15 seek): refill the scratch at the new offset.
        if (! seekTo (firstFrame * frameBytes))
            return false;
        std::size_t done = 0;
        const std::size_t bytes = (std::size_t) (cap * frameBytes);
        auto* dst = reinterpret_cast<char*> (sourceScratch_.data());
        while (done < bytes)
        {
            std::size_t got = 0;
            if (auto s = fs.read (fileHandle_, dst + done, bytes - done, got); ! s.ok)
                return false;
            if (got == 0)
                break;
            done += got;
        }
        fileCursorBytes_ = firstFrame * frameBytes + (std::int64_t) done;
        scratchStartFrame_ = firstFrame;
        scratchCount_ = (std::int64_t) done / frameBytes;
    }

    return firstFrame >= scratchStartFrame_ && needEnd <= scratchStartFrame_ + scratchCount_;
}

void TrackStreamer::beginBlock (std::int64_t blockStart)
{
    auto& block = blocks_[(std::size_t) ((blockStart / kEngineSubBlockFrames) % (std::int64_t) kStreamBlockCount)];
    block.epoch.fetch_add (1, std::memory_order_acq_rel);   // odd: writing
    block.startPos = blockStart;
    block.version = fillVersion_;
    ++rewritesSinceReset_;
}

void TrackStreamer::commitBlock (std::int64_t blockStart)
{
    auto& block = blocks_[(std::size_t) ((blockStart / kEngineSubBlockFrames) % (std::int64_t) kStreamBlockCount)];
    block.epoch.fetch_add (1, std::memory_order_acq_rel);   // even: stable
}

void TrackStreamer::writeFrames (const float* interleaved, std::int64_t startPos, int count)
{
    auto& block = blocks_[(std::size_t) ((startPos / kEngineSubBlockFrames) % (std::int64_t) kStreamBlockCount)];
    const int offset = (int) (startPos - block.startPos);
    if (offset < 0 || offset + count > kEngineSubBlockFrames)
        return;   // never happens by construction (the fill walks block-sized runs)
    for (int i = 0; i < count; ++i)
    {
        block.samples[0][(std::size_t) (offset + i)] = interleaved[(std::size_t) i * 2];
        block.samples[1][(std::size_t) (offset + i)] = interleaved[(std::size_t) i * 2 + 1];
    }
}

void TrackStreamer::service (io::IFileAccessPort& fs,
                             const gc::String* cachePaths, const RegionRow* rows, int count,
                             std::int64_t originSample, int rateHz, int tempoMilliBpm)
{
    const std::int64_t barFrames = Transport::barLengthSamples (rateHz, tempoMilliBpm);
    if (barFrames <= 0)
        return;

    // The fill origin: never behind the RT's validated cursor (AD-20 — the
    // reads re-issue from validated bounds), and while the transport is
    // stopped the honest playhead anchors the prewarm (D5: a play from a
    // stopped position inside a region starts at the located source frame,
    // sample-exact — the fill pre-reads from there). The fill re-anchors ONLY
    // on a BACKWARD origin move (a transport op / locate), on the first
    // service call, or when no row is active (the transport op's
    // invalidation, or the walk ended in idle silence) — never merely because
    // the RT cursor advanced (that would discard and rewrite the whole ahead
    // fill every pass; the walking transition re-activates its row within
    // the same pass, so the ahead fill survives region-to-region).
    const std::int64_t cursor = rtCursor_.load (std::memory_order_acquire);
    std::int64_t origin = originSample;
    // All of a track's rows share the revision's version (the engine's
    // derivation); the silence blocks carry it too, so crossing in and out of
    // a region is never an RT "edit" (no seam — the region start stays
    // sample-exact, D5; only a BOUNDS EDIT switches with the seam, AD-20).
    //
    // A track with NO regions (a pad-only / empty audio track) has no audio to
    // stream, so its fill lag is not a dropout and must not be reported as one
    // (found by the story-19 acceptance leg: a pad-only track reported spurious
    // drops). The block version stays 0 so the RT simply writes its own silence
    // (unchanged story-15 behaviour); the reported underrun count is zeroed for
    // a region-less track in stateRow below — a "no drops on any lane" gate only
    // means the lanes that actually carry audio.
    const std::uint32_t trackVersion = count > 0 ? rows[0].version : 0u;
    if ((count > 0) != hasRegions_)
    {
        // The underrun telemetry belongs to the region-carrying lifetime only:
        // a lane that gains its first region starts clean (region-less fill
        // lags are not drops) and a lane whose regions left reports nothing.
        underruns_.store (0, std::memory_order_release);
        firstUnderrunSample_.store (0, std::memory_order_release);
        lastUnderrunSample_.store (0, std::memory_order_release);
    }
    hasRegions_ = count > 0;
    // Story 33 (D33-a): the fill re-anchors exactly once per transport op
    // (reanchorPending_), on a backward origin move, or on a bounds VERSION
    // change (the AD-20 edit seam — re-issued from the validated cursor) —
    // never merely because the walk currently has no active row (an idle track
    // keeps its ahead-fill instead of rewriting every block on every pass).
    const bool originReset = origin < lastOrigin_ || lastOrigin_ < 0 || reanchorPending_;
    const bool versionChanged = lastOrigin_ >= 0 && trackVersion != lastTrackVersion_;
    if (originReset || versionChanged)
    {
        reanchorPending_ = false;
        // Both resets anchor at the validated origin: in the steady pass that
        // is max(cursor, playhead) and in the locate target pass it is the
        // target - a version-only reset must not anchor at a stale cursor
        // that sits ahead of a pending locate target.
        fillPos_ = origin;
        activeRowValid_ = false;
        state_ = StreamState::idle;
        activeRegionId_ = 0;
        producerGapOpen_ = false;
        rewritesSinceReset_ = 0;
        if (versionChanged)
        {
            // A bounds edit re-anchors the read cursor; the sliding source
            // scratch must seek afresh.
            scratchCount_ = 0;
            scratchStartFrame_ = -1;
        }
    }
    lastOrigin_ = origin;
    lastTrackVersion_ = trackVersion;

    // The lookahead cap: the ring is kStreamRingFrames deep, so a 2-bar
    // lookahead at a very slow tempo must never exceed half the ring (the
    // producer would otherwise lap the RT's unread frames). The fill horizon
    // is the PLAY POSITION + lookahead — never fillPos_ + lookahead (the
    // fill must stay bounded ahead of the RT cursor, never lap the ring).
    const std::int64_t lookaheadFrames = std::min (kStreamLookaheadBars * barFrames,
                                                   (std::int64_t) kStreamRingFrames / 2);
    std::int64_t target = origin + lookaheadFrames;
    // Round the horizon up to a whole sub-block: a partial final block must
    // never be committed (the RT would serve its unwritten tail as valid
    // audio). The extra frames stay far inside the ring's half-ring cap.
    target = ((target + kEngineSubBlockFrames - 1) / kEngineSubBlockFrames) * kEngineSubBlockFrames;

    // The next row's start past the fill position (the silence runs never
    // overwrite a region's first frames — the runs are bounded by the region
    // start even mid-block).
    const auto nextRowStart = [&]() -> std::int64_t
    {
        std::int64_t best = -1;
        for (int i = 0; i < count; ++i)
            if (rows[i].startSample > fillPos_ && (best < 0 || rows[i].startSample < best))
                best = rows[i].startSample;
        return best;
    };

    while (fillPos_ < target)
    {
        // The row covering the fill position (the engine's rows are
        // non-overlapping on one track — D6).
        const RegionRow* row = nullptr;
        int rowIndex = -1;
        for (int i = 0; i < count; ++i)
            if (rows[i].startSample <= fillPos_ && fillPos_ < rows[i].endSample)
            {
                row = &rows[i];
                rowIndex = i;
                break;
            }

        // Two distinct cases (D5/AD-20):
        // - A row TRANSITION (the walk crossed into the next region): the new
        //   row activates below — NO re-anchor and NO seam (the rows share the
        //   revision's version; the boundary stays sample-exact). Resetting
        //   the fill to the RT cursor here would ping-pong forever when the
        //   RT cursor still sits behind the boundary.
        // - An EDIT of the active row (the same id's bounds/version changed
        //   under the RT): the reads re-issue from the RT's validated cursor —
        //   the ahead fill of old-bounds frames is dropped, and the RT does
        //   the defined seam at its next buffer boundary (AD-20).
        if (activeRowValid_ && row != nullptr)
        {
            if (activeRow_.regionId != row->regionId)
            {
                activeRowValid_ = false;   // the transition: the same walk re-activates the new row below
            }
            else if (activeRow_.version != row->version
                     || activeRow_.startSample != row->startSample || activeRow_.endSample != row->endSample
                     || activeRow_.sourceOffsetFrames != row->sourceOffsetFrames
                     || activeRow_.sourceLengthFrames != row->sourceLengthFrames
                     || activeRow_.fadeInFrames != row->fadeInFrames || activeRow_.fadeOutFrames != row->fadeOutFrames
                     || activeRow_.loop != row->loop)
            {
                fillPos_ = cursor;
                target = fillPos_ + lookaheadFrames;
                activeRowValid_ = false;
                // A bounds edit re-anchors the read cursor; the sliding source scratch must seek afresh (a stale window leaves rewritten blocks silent, with one counted underrun). AD-20.
                scratchCount_ = 0;
                scratchStartFrame_ = -1;
            }
        }

        if (row == nullptr)
        {
            // Outside any region: the honest idle state, silence blocks (the
            // RT reads silence — never a counted underrun for authored
            // silence), and the file closes when the region ends (D4).
            if (activeRowValid_)
            {
                closeCache (fs);
                activeRowValid_ = false;
                state_ = StreamState::idle;
                activeRegionId_ = 0;
            }
            fillVersion_ = trackVersion;
            const std::int64_t blockStart = (fillPos_ / kEngineSubBlockFrames) * kEngineSubBlockFrames;
            const std::int64_t rowStart = nextRowStart();
            const std::int64_t bound = rowStart >= 0 ? std::min (target, rowStart) : target;
            const int frames = (int) std::min<std::int64_t> (kEngineSubBlockFrames - (fillPos_ - blockStart),
                                                             bound - fillPos_);
            beginBlock (blockStart);
            const float silence[kStreamChannels] = { 0.0f, 0.0f };
            for (int i = 0; i < frames; ++i)
                writeFrames (silence, fillPos_ + i, 1);
            commitBlock (blockStart);
            fillPos_ += frames;
            continue;
        }

        // First activation (or the fill re-derives after a transport
        // re-anchor): the row becomes the active reads' job; the fill
        // continues from where it is (the silence blocks before the region
        // already carry this row's version — no RT seam, D5).
        if (! activeRowValid_)
        {
            fillVersion_ = row->version;
            activeRow_ = *row;
            activeRowValid_ = true;
            activeRegionId_ = row->regionId;
            scratchCount_ = 0;
            requestedCachePath_ = cachePaths != nullptr ? cachePaths[rowIndex] : gc::String();
            openCache (fs, requestedCachePath_);
            state_ = cacheMissing_ ? StreamState::missing : StreamState::preparing;
        }

        // The honest missing state: a missing cache is a named refusal, never
        // silent audio loss (D12). The track is silent with the state; the
        // shell's "prepare" affordance re-mints, and the fill re-checks
        // periodically by re-opening the ACTIVE row's real path.
        if (cacheMissing_)
        {
            if (++missingRecheck_ >= 64)
            {
                missingRecheck_ = 0;
                openCache (fs, requestedCachePath_);
                if (! cacheMissing_)
                    state_ = StreamState::preparing;
            }
            if (cacheMissing_)
            {
                state_ = StreamState::missing;
                const std::int64_t blockStart = (fillPos_ / kEngineSubBlockFrames) * kEngineSubBlockFrames;
                const int frames = (int) std::min<std::int64_t> (kEngineSubBlockFrames - (fillPos_ - blockStart),
                                                                 target - fillPos_);
                beginBlock (blockStart);
                const float silence[kStreamChannels] = { 0.0f, 0.0f };
                for (int i = 0; i < frames; ++i)
                    writeFrames (silence, fillPos_ + i, 1);
                commitBlock (blockStart);
                fillPos_ += frames;
                continue;
            }
        }

        // Produce one block-sized run inside the region (bounded by the
        // region's end — D8: off = the source plays once, cut at the region
        // end, with silence after if it is shorter than the region).
        const std::int64_t blockStart = (fillPos_ / kEngineSubBlockFrames) * kEngineSubBlockFrames;
        const int frames = (int) std::min<std::int64_t> (kEngineSubBlockFrames - (fillPos_ - blockStart),
                                                         std::min<std::int64_t> (target - fillPos_,
                                                                                 activeRow_.endSample - fillPos_));
        if (frames <= 0)
        {
            // The region ended: silence to the run's end (bounded by the next
            // row's start — a neighbouring region may begin mid-block), then
            // the walk re-picks (the close happens above on the next idle
            // pass).
            const std::int64_t boundedStart = (fillPos_ / kEngineSubBlockFrames) * kEngineSubBlockFrames;
            const std::int64_t rowStart = nextRowStart();
            const std::int64_t bound = rowStart >= 0 ? std::min (target, rowStart) : target;
            const int silenceFrames = (int) std::min<std::int64_t> (kEngineSubBlockFrames - (fillPos_ - boundedStart),
                                                                    bound - fillPos_);
            beginBlock (boundedStart);
            const float silence[kStreamChannels] = { 0.0f, 0.0f };
            for (int i = 0; i < silenceFrames; ++i)
                writeFrames (silence, fillPos_ + i, 1);
            commitBlock (boundedStart);
            fillPos_ += silenceFrames;
            continue;
        }

        state_ = StreamState::ready;
        beginBlock (blockStart);
        for (int i = 0; i < frames; ++i)
        {
            const std::int64_t position = fillPos_ + (std::int64_t) i;
            // The source frame (D8's loop semantics): on = the trimmed source
            // repeats from the trim start until lengthBars elapse (the last
            // repetition truncates at the region end); off = plays once, and
            // positions past the trimmed source end trail SILENCE.
            std::int64_t sourceFrame = activeRow_.sourceOffsetFrames + (position - activeRow_.startSample);
            const bool pastSource = activeRow_.loop == 0
                                        && sourceFrame >= activeRow_.sourceOffsetFrames
                                                           + activeRow_.sourceLengthFrames;
            if (activeRow_.loop != 0 && activeRow_.sourceLengthFrames > 0)
                sourceFrame = activeRow_.sourceOffsetFrames
                                  + ((position - activeRow_.startSample) % activeRow_.sourceLengthFrames);
            // The outer-edge fades (D8): linear over the region's OUTER
            // timeline edges, clamped to the region's total frames; loop
            // repetitions carry no internal fades (the fade is a function of
            // the TIMELINE position only).
            float gain = 1.0f;
            if (activeRow_.fadeInFrames > 0)
            {
                const std::int64_t in = position - activeRow_.startSample;
                if (in < activeRow_.fadeInFrames)
                    gain = std::min (gain, (float) in / (float) activeRow_.fadeInFrames);
            }
            if (activeRow_.fadeOutFrames > 0)
            {
                const std::int64_t out = activeRow_.endSample - position;
                if (out < activeRow_.fadeOutFrames)
                    gain = std::min (gain, (float) out / (float) activeRow_.fadeOutFrames);
            }
            gain = std::max (0.0f, std::min (1.0f, gain));

            // The cache read: sequential within the region (a bounded chunk in
            // the scratch), a seek on any jump (the region start, a loop wrap,
            // a re-anchor — the port's story-15 seek).
            if (pastSource)
            {
                // D8: the source played once and ended — the region's tail is
                // SILENCE (authored, never a counted underrun).
                producerGapOpen_ = false;
                const float silence[kStreamChannels] = { 0.0f, 0.0f };
                writeFrames (silence, position, 1);
                continue;
            }
            if (! readSourceFrames (fs, sourceFrame, 1))
            {
                // A read failure publishes a counted underrun (ONE per
                // contiguous failing span — the RT's gap-edge pattern) and the
                // track continues on the ring's remaining frames, then silence
                // (the I/O matrix's read-failure row).
                if (! producerGapOpen_)
                {
                    producerGapOpen_ = true;
                    recordUnderrun (position);
                }
                const float silence[kStreamChannels] = { 0.0f, 0.0f };
                writeFrames (silence, position, 1);
                continue;
            }
            producerGapOpen_ = false;
            const std::size_t index = (std::size_t) (sourceFrame - scratchStartFrame_) * 2;
            const float left = sourceScratch_[index] * gain;
            const float right = sourceScratch_[index + 1] * gain;
            const float pair[kStreamChannels] = { left, right };
            writeFrames (pair, position, 1);
        }
        commitBlock (blockStart);
        fillPos_ += frames;
    }

    // The honest state reflects the PLAYHEAD's context (D12): the walk's own
    // end state can differ (the fill may sit past the region's end while the
    // playhead is still inside it, or vice versa). The playhead's covering
    // row decides:
    //   none            → idle;
    //   not the reads'  → preparing (the fill has not reached the playhead's
    //     row yet) — its own activation decides the missing refusal;
    //   the active row  → the row's own state: missing (the named refusal)
    //     or ready (the fill is at/ahead of the playhead).
    std::int64_t coveringIndex = -1;
    for (int i = 0; i < count; ++i)
        if (rows[i].startSample <= origin && origin < rows[i].endSample)
        {
            coveringIndex = i;
            break;
        }
    if (coveringIndex < 0)
    {
        state_ = StreamState::idle;
        activeRegionId_ = 0;
    }
    else if (! activeRowValid_ || activeRow_.regionId != rows[coveringIndex].regionId)
    {
        // The playhead's row is not the reads' active row: the fill either
        // already walked past it (the playhead's frame is on the ring — the
        // lookahead's next region holds the reads) or has not reached it yet.
        state_ = fillPos_ > origin ? StreamState::ready : StreamState::preparing;
        activeRegionId_ = rows[coveringIndex].regionId;
    }
    else
    {
        state_ = cacheMissing_ ? StreamState::missing
                                : (fillPos_ >= origin ? StreamState::ready : StreamState::preparing);
        activeRegionId_ = activeRow_.regionId;
    }
}

void TrackStreamer::reanchor()
{
    // A transport op (play/stop/locate): the reads re-anchor at the RT's
    // validated cursor with a fresh version — the RT does the seam at its
    // next buffer boundary. Story 33 (D33-a): the reset happens exactly once,
    // on the next service pass (the pending flag), so an idle track's fill is
    // never rewritten on every pass.
    fillPos_ = std::max (rtCursor_.load (std::memory_order_acquire), fillPos_);
    ++fillVersion_;
    activeRowValid_ = false;   // the next service re-derives the reads
    producerGapOpen_ = false;
    state_ = StreamState::idle;
    activeRegionId_ = 0;
    reanchorPending_ = true;
}

void TrackStreamer::retire (io::IFileAccessPort& fs)
{
    closeCache (fs);   // a removed track's handle closes (never leaked until slot reuse)
    fillPos_ = rtCursor_.load (std::memory_order_acquire);
    activeRowValid_ = false;
    producerGapOpen_ = false;
    cacheMissing_ = false;
    missingRecheck_ = 0;
    state_ = StreamState::idle;
    activeRegionId_ = 0;
    // Story 33 QA: a retired strip must not leak its underrun counts or
    // positions into the next track that reuses the slot, and a later
    // service starts from a fresh anchor.
    lastOrigin_ = -1;
    lastTrackVersion_ = 0;
    reanchorPending_ = false;
    hasRegions_ = false;
    underruns_.store (0, std::memory_order_release);
    firstUnderrunSample_.store (0, std::memory_order_release);
    lastUnderrunSample_.store (0, std::memory_order_release);
}

//==============================================================================
// Consumer side (RT only) — the pure copy with the defined seam.
//==============================================================================
void TrackStreamer::mixInto (int stripIndex, MixerGraph& mixer, std::int64_t transportStart, int frames) noexcept
{
    if (frames <= 0)
        return;
    // The validated bound publishes FIRST: the producer's next fill re-anchors
    // from exactly this cursor (AD-20).
    rtCursor_.store (transportStart, std::memory_order_release);

    std::int64_t position = transportStart;
    int done = 0;
    while (done < frames)
    {
        const std::int64_t blockStart = (position / kEngineSubBlockFrames) * kEngineSubBlockFrames;
        auto& block = blocks_[(std::size_t) ((blockStart / kEngineSubBlockFrames) % (std::int64_t) kStreamBlockCount)];
        const std::uint32_t epoch = block.epoch.load (std::memory_order_acquire);
        const bool stable = (epoch % 2) == 0 && block.startPos == blockStart && block.version != 0;

        if (! stable)
        {
            // A gap (not yet produced, or mid-write): silence for this run,
            // one counted underrun per contiguous gap (the honest starvation
            // readout — authored silence outside regions is never counted,
            // because the producer writes silence blocks for those spans).
            if (! gapOpen_)
            {
                gapOpen_ = true;
                recordUnderrun (position);
            }
            const int run = (int) std::min<std::int64_t> (blockStart + kEngineSubBlockFrames - position,
                                                          (std::int64_t) (frames - done));
            position += run;
            done += run;
            continue;
        }
        gapOpen_ = false;

        // The AD-20 seam: a version switch (an edit's new bounds, a transport
        // re-anchor) applies at this boundary — the old tail (the last
        // kStreamSeamFrames rendered frames) blends out linearly over the new
        // stream's first seam frames.
        if (! versionSeen_ || block.version != appliedVersion_)
        {
            appliedVersion_ = block.version;
            versionSeen_ = true;
            seamRemaining_ = tailPrimed_ ? kStreamSeamFrames : 0;
            if (seamRemaining_ > 0)
            {
                // Capture the old tail oldest→newest into the seam capture
                // (a separate buffer — the ring is still being written): the
                // full ring's oldest slot is the write cursor itself; a
                // partially-filled ring's oldest is slot 0. Frames beyond the
                // captured count blend from silence (the defined seam never
                // fabricates old audio).
                const int base = tailCount_ == kStreamSeamFrames ? seamTailPos_ : 0;
                for (int i = 0; i < kStreamSeamFrames; ++i)
                {
                    if (i < tailCount_)
                    {
                        const int src = (base + i) % kStreamSeamFrames;
                        seamCapture_[0][i] = seamTail_[0][src];
                        seamCapture_[1][i] = seamTail_[1][src];
                    }
                    else
                    {
                        seamCapture_[0][i] = 0.0f;
                        seamCapture_[1][i] = 0.0f;
                    }
                }
                seamRemaining_ = kStreamSeamFrames;
            }
        }

        const int blockOffset = (int) (position - blockStart);
        const int run = (int) std::min<std::int64_t> (kEngineSubBlockFrames - blockOffset,
                                                      (std::int64_t) (frames - done));
        // The staged copy (the seqlock read): the blended values are computed
        // BEFORE any side effect; the epoch re-check after the copy validates
        // the read — a producer rewrite landing mid-copy re-reads once, then
        // degrades to silence (counted) rather than committing torn samples.
        // The seam counter advances only on the COMMIT (a re-read re-blends
        // from the same window). Stack locals only — no allocation (AD-3).
        float staged[2][kEngineSubBlockFrames];
        int committed = 0;
        for (int pass = 0; pass < 2; ++pass)
        {
            const std::uint32_t epochBefore = block.epoch.load (std::memory_order_acquire);
            if ((epochBefore % 2) != 0 || block.startPos != blockStart || block.version == 0)
                break;   // became unstable between the pre-check and here: the gap path below
            for (int i = 0; i < run; ++i)
            {
                float left = block.samples[0][(std::size_t) (blockOffset + i)];
                float right = block.samples[1][(std::size_t) (blockOffset + i)];
                if (seamRemaining_ > 0)
                {
                    // Old tail out, new in: a fixed linear crossfade over the
                    // defined seam window (computed, not yet consumed).
                    const int seamIndex = kStreamSeamFrames - seamRemaining_;
                    const float w = (float) (seamIndex + 1) / (float) kStreamSeamFrames;
                    left = seamCapture_[0][seamIndex] * (1.0f - w) + left * w;
                    right = seamCapture_[1][seamIndex] * (1.0f - w) + right * w;
                }
                staged[0][i] = left;
                staged[1][i] = right;
            }
            const std::uint32_t epochAfter = block.epoch.load (std::memory_order_acquire);
            if (epochAfter == epochBefore)
            {
                // The read is clean: commit the side effects.
                for (int i = 0; i < run; ++i)
                {
                    const int frame = done + i;
                    mixer.addToStrip (stripIndex, 0, frame, staged[0][i]);
                    mixer.addToStrip (stripIndex, 1, frame, staged[1][i]);
                    // The rolling tail (the next seam's old side).
                    seamTail_[0][seamTailPos_] = staged[0][i];
                    seamTail_[1][seamTailPos_] = staged[1][i];
                    seamTailPos_ = (seamTailPos_ + 1) % kStreamSeamFrames;
                    tailCount_ = std::min (tailCount_ + 1, kStreamSeamFrames);
                    tailPrimed_ = true;
                    if (seamRemaining_ > 0)
                        --seamRemaining_;
                }
                committed = run;
                gapOpen_ = false;
                break;
            }
            // Torn: pass 2 re-reads; a second torn read degrades to silence
            // for this run (counted — the same gap edge).
        }
        if (committed == 0)
        {
            if (! gapOpen_)
            {
                gapOpen_ = true;
                recordUnderrun (position);
            }
        }
        position += run;
        done += run;
    }
    rtCursor_.store (transportStart + frames, std::memory_order_release);
}

TrackAudioRow TrackStreamer::stateRow (std::int64_t playheadBar) const noexcept
{
    TrackAudioRow row;
    row.trackId = trackId_;
    row.state = state_;
    row.activeRegionId = activeRegionId_;
    // A track with no audio regions streams nothing, so any fill lag is not a
    // dropout - report zero and no positions (see service()). A track WITH
    // regions reports the real counted starvation.
    if (hasRegions_)
    {
        row.underruns = underruns_.load (std::memory_order_acquire);
        row.firstUnderrunSample = firstUnderrunSample_.load (std::memory_order_acquire);
        row.lastUnderrunSample = lastUnderrunSample_.load (std::memory_order_acquire);
    }
    row.playheadBar = playheadBar;
    return row;
}

void TrackStreamer::recordUnderrun (std::int64_t position) noexcept
{
    if (underruns_.fetch_add (1, std::memory_order_acq_rel) == 0)
        firstUnderrunSample_.store (position, std::memory_order_release);
    std::int64_t previous = lastUnderrunSample_.load (std::memory_order_relaxed);
    while (position > previous
           && ! lastUnderrunSample_.compare_exchange_weak (previous, position,
                                                           std::memory_order_release,
                                                           std::memory_order_relaxed))
    {
    }
}

} // namespace gc::core::engine

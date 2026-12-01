#include "engine/Transport.h"

#include "Constants.h"
#include "engine/MixerGraph.h"
#include "seq/Sequencer.h"

namespace gc::core::engine
{
namespace
{
// floor division on non-negative numerators is plain division; the helper keeps
// the beat math exact for the (documented) non-negative transport domain.
[[nodiscard]] constexpr std::int64_t divFloor (std::int64_t numerator, std::int64_t denominator) noexcept
{
    const std::int64_t quotient = numerator / denominator;
    if ((numerator % denominator) != 0 && ((numerator < 0) != (denominator < 0)))
        return quotient - 1;
    return quotient;
}

[[nodiscard]] constexpr std::int64_t divCeil (std::int64_t numerator, std::int64_t denominator) noexcept
{
    const std::int64_t quotient = numerator / denominator;
    if ((numerator % denominator) != 0 && ! ((numerator < 0) != (denominator < 0)))
        return quotient + 1;
    return quotient;
}
} // namespace

void Transport::applyPlay (std::int64_t streamPosition) noexcept
{
    // Playing continues from the current (stop- or locate-anchored) position:
    // only the anchor moves to this boundary.
    anchorStream_ = streamPosition;
    playing_ = true;
}

void Transport::applyPlayAt (std::int64_t anchorStreamPosition) noexcept
{
    // Story 10: the count-in's scheduled completion — the same continuation
    // as applyPlay, anchored at the SCHEDULED sample (mid-buffer possible), so
    // the playhead sits at the locate point exactly there.
    anchorStream_ = anchorStreamPosition;
    playing_ = true;
}

void Transport::applyStop (std::int64_t streamPosition) noexcept
{
    // Freeze the position exactly where the playhead is at this boundary.
    posAtAnchor_ = transportPositionAt (streamPosition);
    anchorStream_ = streamPosition;
    playing_ = false;
}

void Transport::applyLocate (std::int64_t targetSamples, std::int64_t streamPosition) noexcept
{
    posAtAnchor_ = targetSamples;
    anchorStream_ = streamPosition;
}

std::int64_t Transport::transportPositionAt (std::int64_t streamPosition) const noexcept
{
    if (! playing_)
        return posAtAnchor_;
    return posAtAnchor_ + (streamPosition - anchorStream_);
}

//==============================================================================
// Story 15 (AD-4): the ONE bar-grid helper — the free functions the clip
// scheduler and the audio regions share (Transport.h's comment holds the
// derivation; the 16th grid's sixteenthTime is the ONE authority underneath,
// seq::sixteenthTime).
//==============================================================================
std::int64_t Transport::barStartSamples (int bar, int rateHz, int tempoMilliBpm) noexcept
{
    if (bar <= 0 || rateHz <= 0 || tempoMilliBpm <= 0)
        return 0;
    return seq::sixteenthTime (rateHz, tempoMilliBpm, (std::int64_t) bar * 16);
}

std::int64_t Transport::barLengthSamples (int rateHz, int tempoMilliBpm) noexcept
{
    return barStartSamples (1, rateHz, tempoMilliBpm);
}

std::int64_t Transport::barIndexAtSamples (std::int64_t transportSamples, int rateHz, int tempoMilliBpm) noexcept
{
    if (rateHz <= 0 || tempoMilliBpm <= 0 || transportSamples < 0)
        return 0;
    return seq::sixteenthIndexAt (rateHz, tempoMilliBpm, transportSamples) / 16;
}

void Transport::renderMetronome (MixerGraph& mixer, std::int64_t streamPosition, int frames,
                                 int tempoMilliBpm, int rateHz, bool enabled) noexcept
{
    // Stopped renders silence: a stopped position sitting on a beat boundary
    // must not re-trigger the click every buffer.
    if (! enabled || ! playing_ || tempoMilliBpm <= 0 || rateHz <= 0 || frames <= 0)
        return;

    const std::int64_t p0 = transportPositionAt (streamPosition);

    // Integer-exact beat grid (never any floating accumulation): seconds per
    // beat = 60'000 / tempoMilliBpm, so samples per beat = rateHz * 60'000 /
    // tempoMilliBpm (beat k sits at floor(k * rateHz * 60'000 / tempoMilliBpm)).
    // The Design Note's `rate * 60'000'000 / tempoMilliBpm` carries a stray
    // factor of 1000 (at 48 kHz and 120 BPM it computes 24,000,000 samples per
    // beat — 500 seconds); the grid here is the mathematically correct one and
    // this note records the correction for the story's change log.
    const std::int64_t numerator = (std::int64_t) rateHz * 60000;
    const std::int64_t denominator = tempoMilliBpm;

    // First beat at or after p0, then every beat boundary inside the window —
    // starting one beat EARLIER, because a click whose 240-sample tail crosses
    // the window start must be continued here (identical shape wherever the
    // beat falls, across sub-blocks and buffers alike).
    const std::int64_t kStart = divCeil (p0 * denominator, numerator);
    for (std::int64_t k = (kStart > 0 ? kStart - 1 : kStart); ; ++k)
    {
        const std::int64_t beatPosition = divFloor (k * numerator, denominator);
        if (beatPosition >= p0 + (std::int64_t) frames)
            break;
        if (beatPosition + kMetronomeClickLengthSamples <= p0)
            continue;   // the click already finished before this window

        const bool accent = (k % (std::int64_t) kMetronomeBeatsPerBar) == 0;
        const float gain = accent ? kMetronomeClickAccentGain : kMetronomeClickBeatGain;
        renderClick (mixer, beatPosition, p0, frames, gain);
    }
}

void Transport::renderClick (MixerGraph& mixer, std::int64_t clickStart, std::int64_t windowStart,
                             int frames, float gain) noexcept
{
    // The click: alternating polarity under a squared linear decay — pure
    // arithmetic, deterministic on every target (AD-7). Only the samples that
    // fall inside [windowStart, windowStart + frames) render, so a click whose
    // tail crosses a boundary is continued by the next window, never truncated
    // and never double-rendered.
    const std::int64_t clickStartInWindow = clickStart - windowStart;   // may be negative
    const std::int64_t firstClickIndex = clickStartInWindow < 0 ? -clickStartInWindow : 0;

    for (std::int64_t i = firstClickIndex; i < kMetronomeClickLengthSamples; ++i)
    {
        const std::int64_t frame = clickStartInWindow + i;
        if (frame >= (std::int64_t) frames)
            break;
        const float decay = 1.0f - (float) i / (float) kMetronomeClickLengthSamples;
        const float burst = ((i & 1) != 0 ? -1.0f : 1.0f) * decay * decay * gain;
        mixer.addToMaster (0, (int) frame, burst);
        mixer.addToMaster (1, (int) frame, burst);
    }
}

void Transport::renderScheduledClicks (MixerGraph& mixer, std::int64_t streamPosition, int frames,
                                       const ScheduledClick* clicks, int count) noexcept
{
    // The engine-scheduled count-in clicks (stream time, ascending): each
    // click renders the portion that falls inside this window with the SAME
    // shape as the metronome's own click, wherever it falls. No toggle check
    // here — the count forces the click on during the count (the metronome
    // toggle rules the click during capture through renderMetronome).
    if (clicks == nullptr || count <= 0 || frames <= 0)
        return;
    for (int i = 0; i < count; ++i)
    {
        const std::int64_t clickStart = clicks[i].streamTime;
        if (clickStart >= streamPosition + (std::int64_t) frames)
            break;   // the schedule is ascending: nothing later falls in this window
        if (clickStart + kMetronomeClickLengthSamples <= streamPosition)
            continue;   // the click already finished before this window
        renderClick (mixer, clickStart, streamPosition, frames, clicks[i].gain);
    }
}
} // namespace gc::core::engine

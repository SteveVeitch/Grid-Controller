#pragma once

#include <cstdint>

namespace gc::core::engine
{
class MixerGraph;

// Story 10: one ENGINE-SCHEDULED count-in click — the stream time it sounds
// at and its fixed gain (the metronome accent cycle, engine-computed; the RT
// renders the shape as scheduled). Trivially copyable: it travels inside the
// engine snapshot's fixed schedule.
struct ScheduledClick
{
    std::int64_t streamTime = 0;
    float gain = 0.0f;
};

// AD-4: the transport's only time authority is the audio stream's sample
// position — the callback's `samplePosition` argument. The playhead is always
// the anchored derivation
//     position(streamPos) = posAtAnchor + (playing ? streamPos - anchorStream : 0)
// so stop preserves position, locate re-anchors, and a device reopen (the stream
// counter keeps counting) cannot drift it. Play/stop/locate apply at buffer
// boundaries as one-shot ops keyed by their command sequence (AD-22).
//
// Beat grid: integer-exact — beat k sits at floor(k * rateHz * 60'000 /
// tempoMilliBpm) transport samples, re-derived from the anchored position every
// sub-block, so a tempo change can never drift the grid. The int64 bound is
// comfortable: transport positions realistic for a session keep k*rateHz*60'000
// (≈ position × tempoMilliBpm) far below 2^63.
//
// The metronome voice is preallocated HERE, outside the 64-voice user budget
// (AD-5), and renders deterministic clicks straight to the master bus: an
// alternating-polarity burst under a squared linear decay — pure arithmetic
// (multiply/divide on IEEE floats, no libm transcendentals), bit-identical on
// every target (AD-7). Character refinements land with the metronome's own
// story.
//
// Story 10 (AD-4): the count-in's clicks are ENGINE-SCHEDULED in stream time
// (the transport is stopped while the playhead holds, so the metronome's own
// path is silent) and rendered by the SAME click shape through the scheduled
// path below — one click shape, two schedules.
class Transport
{
public:
    using ScheduledClick = ::gc::core::engine::ScheduledClick;   // the snapshot's click slot type (one definition above)
    // RT one-shot ops (applied at the boundary; `streamPosition` is the
    // callback's sample position for the buffer being started).
    void applyPlay (std::int64_t streamPosition) noexcept;
    // Story 10: the count-in's completion starts the transport at the
    // SCHEDULED stream sample (not the buffer boundary), keeping the playhead
    // at the locate point exactly there — the mid-buffer boundary split in
    // Engine's RT path calls this. Playing continues from the current
    // position with the anchor moved to this sample.
    void applyPlayAt (std::int64_t anchorStreamPosition) noexcept;
    void applyStop (std::int64_t streamPosition) noexcept;
    void applyLocate (std::int64_t targetSamples, std::int64_t streamPosition) noexcept;

    [[nodiscard]] bool isPlaying() const noexcept { return playing_; }

    // AD-4: the playhead derivation — the only time source the UI ever sees
    // (through telemetry).
    [[nodiscard]] std::int64_t transportPositionAt (std::int64_t streamPosition) const noexcept;

    //==========================================================================
    // Story 15 (AD-4): the ONE bar-grid helper — extracted from story 14's
    // inline math and shared by the clips' boundary scheduler and the
    // audio regions' placement. Bar b starts at
    //     floor(4b · rateHz · 60'000 / tempoMilliBpm)
    // transport samples (the 16th grid's bar line, sixteenthTime(16·b)) —
    // integer-exact, re-derived from the anchored position, never stored as a
    // sample index (D2: a whole-bar move stays sample-aligned across save and
    // reload BY CONSTRUCTION). The inverse (the bar an occupied position sits
    // in) is floor(position's sixteenth index / 16), shared with the clip
    // scheduler's sixteenthIndexAt path.
    //==========================================================================
    [[nodiscard]] static std::int64_t barStartSamples (int bar, int rateHz, int tempoMilliBpm) noexcept;
    [[nodiscard]] static std::int64_t barLengthSamples (int rateHz, int tempoMilliBpm) noexcept;
    [[nodiscard]] static std::int64_t barIndexAtSamples (std::int64_t transportSamples, int rateHz, int tempoMilliBpm) noexcept;

    // RT: renders the metronome clicks for the transport window
    // [transportPositionAt(streamPosition), +frames) into the mixer's master
    // bus. Silent while the transport is stopped (a stopped position on a beat
    // must not re-trigger the click every buffer). Accent on the bar start
    // (beat k with k % kMetronomeBeatsPerBar == 0).
    void renderMetronome (MixerGraph& mixer, std::int64_t streamPosition, int frames,
                          int tempoMilliBpm, int rateHz, bool enabled) noexcept;

    // Story 10 (AD-4): the ENGINE-SCHEDULED count-in clicks (stream time,
    // ascending) rendered with the same click shape wherever they fall. The
    // schedule is engine-computed (one click per count-in beat, the metronome
    // accent cycle); the count forces the click ON during the count — this
    // path never checks the metronome toggle — while the metronome toggle
    // rules the click during capture (renderMetronome's own path).
    void renderScheduledClicks (MixerGraph& mixer, std::int64_t streamPosition, int frames,
                                const ScheduledClick* clicks, int count) noexcept;

private:
    // Renders the portion of one click (starting at `clickStart`, which may
    // lie before the window) that falls inside [windowStart, windowStart +
    // frames) — the click shape is identical wherever it falls. `clickStart`
    // and `windowStart` share one clock (transport time for the metronome,
    // stream time for the scheduled count-in clicks).
    static void renderClick (MixerGraph& mixer, std::int64_t clickStart, std::int64_t windowStart,
                             int frames, float gain) noexcept;

private:
    bool playing_ = false;
    std::int64_t anchorStream_ = 0;    // stream position the transport was last (re)anchored at
    std::int64_t posAtAnchor_ = 0;     // transport position at that anchor
};
} // namespace gc::core::engine

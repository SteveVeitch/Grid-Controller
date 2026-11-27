#pragma once

#include <cstdint>

namespace gc::core::engine
{
class MixerGraph;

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
class Transport
{
public:
    // RT one-shot ops (applied at the boundary; `streamPosition` is the
    // callback's sample position for the buffer being started).
    void applyPlay (std::int64_t streamPosition) noexcept;
    void applyStop (std::int64_t streamPosition) noexcept;
    void applyLocate (std::int64_t targetSamples, std::int64_t streamPosition) noexcept;

    [[nodiscard]] bool isPlaying() const noexcept { return playing_; }

    // AD-4: the playhead derivation — the only time source the UI ever sees
    // (through telemetry).
    [[nodiscard]] std::int64_t transportPositionAt (std::int64_t streamPosition) const noexcept;

    // RT: renders the metronome clicks for the transport window
    // [transportPositionAt(streamPosition), +frames) into the mixer's master
    // bus. Silent while the transport is stopped (a stopped position on a beat
    // must not re-trigger the click every buffer). Accent on the bar start
    // (beat k with k % kMetronomeBeatsPerBar == 0).
    void renderMetronome (MixerGraph& mixer, std::int64_t streamPosition, int frames,
                          int tempoMilliBpm, int rateHz, bool enabled) noexcept;

private:
    // Renders the portion of one click (starting at transport position
    // `beatPosition`, which may lie before the window) that falls inside
    // [0, frames) — the click shape is identical wherever the beat falls.
    static void renderClick (MixerGraph& mixer, std::int64_t beatPosition, std::int64_t windowStart,
                             int frames, float gain) noexcept;

private:
    bool playing_ = false;
    std::int64_t anchorStream_ = 0;    // stream position the transport was last (re)anchored at
    std::int64_t posAtAnchor_ = 0;     // transport position at that anchor
};
} // namespace gc::core::engine

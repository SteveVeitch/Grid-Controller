#pragma once

#include <juce_core/juce_core.h>

#include <cmath>
#include <cstdint>

namespace gc::core::io
{
// AD-4: the ONE documented input-latency model, defined once in the core and
// identical per platform. The shell stamps each touch from the OS event
// timestamp via its audio adapter's (stream position, monotonic clock) anchor
// pair; the UI never synthesises musical time.
//
//   capture = anchorPos + (touchMs − anchorMs) × rate / 1000
//
// Clock contract (both stamps live in the SAME timebase — the JUCE monotonic ms
// counter, juce::Time::getMillisecondCounterHiRes()):
//
//  * anchorMs is read back-to-back with the adapter's continuous sample
//    position (IAudioIoPort::renderedSamplePosition — the same counter the RT
//    callback hands its client), so the pair is one instant.
//  * touchMs is the OS event timestamp expressed in that monotonic timebase.
//    JUCE hands mouse/touch events a juce::Time (wall ms), so the shells
//    convert with eventMsToMonotonic below: the event's age is applied to the
//    monotonic counter read at the handler. The model only ever consumes
//    DIFFERENCES (touchMs − anchorMs), so any constant offset between the two
//    timebases cancels; only clock adjustments inside one event's age can
//    perturb it (bounded by the dispatch jitter the story-2 spike measured).
//    Handler-time stamping is what this conversion prevents: the story-2 spike
//    measured message-thread dispatch jitter up to 17.5 ms on the software
//    renderer, and stamping there would bake that jitter into every capture.
//
// The RT side clamps (documented, AD-4): a capture stamped ahead of the
// consuming boundary starts immediately; a stale capture shows up as a larger
// measured delta, bounded by the ring depth — never a refusal.
struct InputLatencyAnchor
{
    std::int64_t streamPosition = 0;   // the stream's sample position at anchorMs
    double anchorMs = 0.0;             // the monotonic ms counter at that read
};

// Converts a JUCE event-time stamp (wall ms, as juce::Time hands it to mouse
// callbacks) into the monotonic-ms timebase the anchor pair uses. See the clock
// contract above.
inline double eventMsToMonotonic (juce::int64 eventWallMs) noexcept
{
    return juce::Time::getMillisecondCounterHiRes()
         + ((double) eventWallMs - (double) juce::Time::currentTimeMillis());
}

// The model. `touchMs` must come from eventMsToMonotonic (same timebase as the
// anchor); `sampleRateHz` is the project/stream rate. Integer samples out.
inline std::int64_t captureStreamPosition (const InputLatencyAnchor& anchor,
                                           double touchMs, int sampleRateHz) noexcept
{
    const double deltaSamples = (touchMs - anchor.anchorMs) * (double) sampleRateHz / 1000.0;
    return anchor.streamPosition + (std::int64_t) std::llround (deltaSamples);
}
} // namespace gc::core::io

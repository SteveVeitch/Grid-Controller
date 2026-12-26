#pragma once


#include <cmath>
#include <cstdint>
#include "base/Time.h"

namespace gc::core::io
{
// AD-4: the ONE documented input-latency model, defined once in the core and
// identical per platform. The shell stamps each touch from the OS event
// timestamp via its audio adapter's (stream position, monotonic clock) anchor
// pair; the UI never synthesises musical time.
//
//   capture = anchorPos + (touchMs − anchorMs) × rate / 1000
//
// Clock contract (both stamps live in the SAME timebase — the toolkit's
// monotonic ms counter, gc::Time::getMillisecondCounterHiRes()):
//
//  * anchorMs is read back-to-back with the adapter's continuous sample
//    position (IAudioIoPort::renderedSamplePosition — the same counter the RT
//    callback hands its client), so the pair is one instant.
//  * touchMs is the OS event timestamp expressed in that monotonic timebase.
//    The toolkit hands mouse/touch events a gc::Time (wall ms), so the shells
//    convert with eventMsToMonotonic below: the event's age is applied to the
//    monotonic counter read at the handler. The model only ever consumes
//    DIFFERENCES (touchMs − anchorMs), so any constant offset between the two
//    timebases cancels; only clock adjustments inside one event's age can
//    perturb it (bounded by the dispatch jitter the story-2 spike measured).
//    Handler-time stamping is what this conversion prevents: the story-2 spike
//    measured message-thread dispatch jitter up to 17.5 ms on the software
//    renderer, and stamping there would bake that jitter into every capture.
//
// The consuming-boundary clamp (documented once, AD-4): a capture stamped
// AHEAD of the consuming boundary starts immediately — the RT clamps it to the
// boundary (delta 0), never a refusal. A STALE capture (behind the boundary)
// is NOT clamped or bounded: the hit still triggers (staleness is unbounded —
// ring depth bounds waiting, not stamp age), and the staleness shows up in the
// MEASURED delta the RT publishes (lastTriggerDeltaSamples). Both targets'
// latency legs print those deltas; the numbers are recorded, never assumed.
struct InputLatencyAnchor
{
    std::int64_t streamPosition = 0;   // the stream's sample position at anchorMs
    double anchorMs = 0.0;             // the monotonic ms counter at that read
};

// Converts a toolkit event-time stamp into the monotonic-ms timebase the anchor
// pair uses. See the clock contract above.
//
// Which base the platform stamps events with is NOT uniform: the toolkit hands
// WALL ms (Time::currentTimeMillis) on some targets and the MONOTONIC counter
// on others
// (measured on the Fold7, 2026-12-10: an event stamp of 229,439,834 ms arrived
// 61 ms before an anchor read of 229,439,895 ms in the HiRes counter's base).
// The model therefore picks the base the stamp is CLOSEST to — wall and
// monotonic differ by decades, so the choice is unambiguous — and applies that
// base's age to the monotonic counter read here, which is what the model needs
// (only differences matter).
//
// Two guards, both about stamp VALIDITY rather than latency: an unfilled stamp
// (0 / negative) carries no age, and a stamp whose age against BOTH bases
// exceeds kMaxEventAgeMs is not a real UI event stamp (a fallback, a wrong
// timebase, or a clock step). In both cases the hit is stamped at the handler
// instant (zero age) — never decades in the past, which would publish an
// epoch-scale delta whatever the real jank was. The ±5 ms envelope still
// measures the truth; these guards only stop nonsense stamps from poisoning it.
inline constexpr double kMaxEventAgeMs = 60000.0;   // a UI event older than this is not a stamp

inline double eventMsToMonotonic (std::int64_t eventStampMs) noexcept
{
    const double monotonicNow = gc::Time::getMillisecondCounterHiRes();
    if (eventStampMs <= 0)
        return monotonicNow;   // no stamp: no age

    const double stamp = (double) eventStampMs;
    const double ageWall = (double) gc::Time::currentTimeMillis() - stamp;
    const double ageMonotonic = monotonicNow - stamp;
    const double age = std::abs (ageWall) <= std::abs (ageMonotonic) ? ageWall : ageMonotonic;

    if (! (age >= -kMaxEventAgeMs && age <= kMaxEventAgeMs))   // NaN-safe
        return monotonicNow;                                   // untrustworthy stamp: no age

    return monotonicNow - age;
}

// The model. `touchMs` must come from eventMsToMonotonic (same timebase as the
// anchor); `sampleRateHz` is the project/stream rate. Integer samples out. The
// ahead-of-boundary clamp itself lives on the RT side (the consuming boundary
// is known only there); this function's output is the raw stamp.
inline std::int64_t captureStreamPosition (const InputLatencyAnchor& anchor,
                                           double touchMs, int sampleRateHz) noexcept
{
    const double deltaSamples = (touchMs - anchor.anchorMs) * (double) sampleRateHz / 1000.0;
    return anchor.streamPosition + (std::int64_t) std::llround (deltaSamples);
}
} // namespace gc::core::io

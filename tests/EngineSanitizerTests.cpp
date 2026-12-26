// S4 (hands-check 2026-12-05): the pure arrangement-take timeline sanitizer.
// Engine::sanitizeArrangementTake is public (a pure function) so the headless
// tests drive it directly.

#include <doctest/doctest.h>

#include "engine/Engine.h"
#include "ToolkitTextBridge.h"

TEST_CASE ("hands-check S4: the pure take sanitizer drops past-end launches, clamps overruns, leaves malformed spans alone")
{
    using gc::core::engine::Engine;
    using gc::core::project::ArrangementSpan;

    const std::vector<ArrangementSpan> taken =
    {
        { 7, 250, 300 },   // overrun: clamp to bar 256
        { 9, 256, 258 },   // starts at the end: drop
        { 11, 10, 20 },    // untouched
        { 13, 5, 5 },      // malformed: left for the command validator
    };
    Engine::ArrangeTakeTrim trim;
    const auto sanitized = Engine::sanitizeArrangementTake (taken, trim);

    REQUIRE (sanitized.size() == 3);
    CHECK (sanitized[0] == ArrangementSpan { 7, 250, gc::core::kMaxArrangementBars });
    CHECK (sanitized[1] == ArrangementSpan { 11, 10, 20 });
    CHECK (sanitized[2] == ArrangementSpan { 13, 5, 5 });
    CHECK (trim.droppedSpans == 1);
    CHECK (trim.clampedSpans == 1);
}

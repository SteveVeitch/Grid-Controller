#pragma once

//==============================================================================
// Story 19 (A1-A7): the shell-shared acceptance scenario.
//
// A deterministic 8-track fixture set, the ONE setup command sequence that
// builds it, the eight mid-run mix gestures, and the pure assertions the
// on-device acceptance leg (SpikeUi.cpp) evaluates. This file has NO JNI and
// no Android API: it compiles into both the Android shell and gc_core_tests
// (the PlainFsAdapter precedent) so the setup/gesture/reload logic is verified
// headlessly on Windows while the live leg proves the real engine + AAudio
// path.
//
// Nothing here touches the golden scenario (EngineScenario.h) or the engine
// render path: it only produces commands and pure comparisons, so the pinned
// golden affb3e0eddf2a747 is unaffected.
//==============================================================================

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <juce_core/juce_core.h>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "project/ProjectDoc.h"
#include "undo/DocCommands.h"
#include "base/String.h"

namespace gc::acceptance
{
namespace project = gc::core::project;
namespace undo = gc::core::undo;
namespace engine = gc::core::engine;

//==============================================================================
// The synthesized fixtures (48 kHz mono 16-bit PCM WAV bytes). Reruns are
// idempotent: the same fixture name produces byte-identical output.
//==============================================================================
struct Fixture
{
    const char* name;       // "kick" | "snare" | "hat" | "bass" | "chord" | "tone"
    double seconds;         // length
    double hz[3];           // partials (0 = unused)
    double decay;           // exponential decay rate (0 = sustained)
};

inline constexpr int kFixtureCount = 6;
extern const std::array<Fixture, kFixtureCount> kFixtures;

const Fixture& fixtureAt (int index);
[[nodiscard]] std::vector<char> makeFixtureWavBytes (const Fixture& fixture);

//==============================================================================
// The scenario shape.
//==============================================================================
inline constexpr int kTrackCount = 8;
std::array<const char*, kTrackCount> trackNames();   // "Drums" .. "Audio 8"

// fixture display name -> canonical lowercase content hash (from the device
// library index after import).
using Hashes = std::map<gc::String, gc::String>;

// The full setup command sequence: tempo, pattern length, eight tracks, six
// assets, five pad programs, one CommitTakeCommand carrying every step record,
// five audio regions, two clips and their two spans. Clip ids are 1 then 2 on a
// fresh doc, so the spans reference them directly. Deterministic and identical
// whether applied on the engine thread (live) or an UndoStack (tests/verify).
[[nodiscard]] std::vector<std::unique_ptr<undo::UndoCommand>> makeSetupCommands (const Hashes& hashes);
[[nodiscard]] int setupCommandCount();

//==============================================================================
// The eight mid-run mix gestures (A3) and their one-command factories (A4).
//==============================================================================
enum class GestureKind { levelPan, send, insertType, insertParam, masterLevel };

struct Gesture
{
    const char* label;
    GestureKind kind;
    std::int64_t trackId;   // kNoTrackId for the master
    int bus = 0;            // 1..kMaxSendBuses
    int slot = 0;
    int param = 0;
    int beforeLevel = 0, beforePan = 0, afterLevel = 0, afterPan = 0;
    int beforeParam = 0, afterParam = 0;
    int beforeType = 0, afterType = 0;
    int masterBefore = 0, masterAfter = 0;
};

inline constexpr int kGestureCount = 8;
const std::array<Gesture, kGestureCount>& mixGestures();
[[nodiscard]] std::unique_ptr<undo::UndoCommand> makeGestureCommand (const Gesture& gesture);

//==============================================================================
// Pure feed assertions. All return true on a match and fill outReason on a
// mismatch (naming the field, the expected and the actual value).
//==============================================================================
// The mixer feed row (or master) equals the gesture's `after` (or `before`)
// value.
[[nodiscard]] bool feedMatchesGesture (const engine::MixerFeed& feed, const Gesture& gesture,
                                       bool after, gc::String& outReason);

// Two mixer feeds agree on everything except docRevision.
[[nodiscard]] bool sameMixerState (const engine::MixerFeed& a, const engine::MixerFeed& b,
                                   gc::String& outReason);

// Two engine frames agree on the persisted arrangement/session/pattern content
// (spans, regions, clip static fields, step records, tempo/rate) — ignoring the
// playhead, the outline state, counters and revisions.
[[nodiscard]] bool sameArrangement (const engine::EngineTelemetryFrame& a,
                                    const engine::EngineTelemetryFrame& b,
                                    gc::String& outReason);

//==============================================================================
// Reproduce the exact doc the live leg builds (setup + spans + all eight
// gestures) through an UndoStack, for A7's save/reload equality check.
//==============================================================================
[[nodiscard]] bool buildExpectedDoc (const Hashes& hashes, project::ProjectDoc& out, gc::String& outReason);

//==============================================================================
// The transport continuity monitor (A1/A3/A5/A6): against the first playing
// sample, the playhead must track wall-clock time within a tolerance; a stall,
// a jump or an unexpected stop is a violation. Gaps where the observer was not
// called (screen off) are tolerated as long as the playhead still matches wall
// time when it resumes.
//==============================================================================
class ClockMonitor
{
public:
    struct Violation
    {
        const char* what = "none";
        std::int64_t atMs = 0, expected = 0, actual = 0;
    };

    // Returns false on the first violation (and records it).
    bool observe (std::int64_t nowMs, std::int64_t playheadSamples, bool playing, int rateHz);
    bool failed() const noexcept { return failed_; }
    const Violation& violation() const noexcept { return violation_; }

private:
    bool baseline_ = false;
    bool failed_ = false;
    std::int64_t baseMs_ = 0;
    std::int64_t basePos_ = 0;
    Violation violation_ {};
};
} // namespace gc::acceptance

//==============================================================================
// Story 19 (A1-A7): headless verification of the acceptance scenario module —
// the fixtures, the setup commands, the mix gestures, the pure feed assertions
// and the continuity monitor. The live engine + AAudio drive is verified by the
// on-device acceptance leg (AndroidShell.cpp); this proves the logic it depends on.
//==============================================================================

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <cstdint>
#include <memory>
#include <vector>

#include "AcceptanceScenario.h"
#include "PlainFsAdapter.h"
#include "TestSupport.h"
#include "project/ProjectController.h"
#include "undo/UndoStack.h"
#include "base/String.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

using gc::core::project::ProjectDoc;
using gc::core::undo::UndoStack;
using gc::testsupport::LogRecorder;
using namespace gc::acceptance;

namespace
{
juce::File scratchDir (const char* name)
{
    return gc::testsupport::scratchDirUnder ("gc-acceptance-", name);
}

Hashes fixtureHashes()
{
    Hashes hashes;
    for (int i = 0; i < kFixtureCount; ++i)
    {
        const auto letter = gc::String::charToString ((char32_t) ('a' + i));
        hashes[gc::String (kFixtures[(std::size_t) i].name)] = gc::String::repeatedString (letter, 64);
    }
    return hashes;
}

// Applies a fresh setup + gestures through an UndoStack and returns the doc.
ProjectDoc buildViaStack (const Hashes& hashes, bool withGestures)
{
    ProjectDoc doc;
    UndoStack stack (doc);
    for (auto& command : makeSetupCommands (hashes))
        REQUIRE (stack.push (std::move (command)).ok);
    if (withGestures)
        for (const auto& gesture : mixGestures())
            REQUIRE (stack.push (makeGestureCommand (gesture)).ok);
    return doc;
}
} // namespace

TEST_CASE ("acceptance fixtures are well formed WAVs")
{
    for (int i = 0; i < kFixtureCount; ++i)
    {
        const auto& fixture = kFixtures[(std::size_t) i];
        const auto bytes = makeFixtureWavBytes (fixture);

        REQUIRE (bytes.size() > 44);
        CHECK (std::memcmp (bytes.data(), "RIFF", 4) == 0);
        CHECK (std::memcmp (bytes.data() + 8, "WAVE", 4) == 0);
        CHECK (std::memcmp (bytes.data() + 12, "fmt ", 4) == 0);
        CHECK (std::memcmp (bytes.data() + 36, "data", 4) == 0);

        const int frames = (int) std::lround (fixture.seconds * 48000.0);
        CHECK (bytes.size() == (std::size_t) (44 + frames * 2));

        // Non-silent, bounded.
        double peak = 0.0;
        for (int n = 0; n < frames; ++n)
        {
            const auto sample = (std::int16_t) ((std::uint8_t) bytes[(std::size_t) (44 + n * 2)]
                                                | ((std::uint8_t) bytes[(std::size_t) (44 + n * 2 + 1)] << 8));
            peak = gc::maxOf (peak, std::abs ((double) sample));
        }
        CHECK (peak > 0.0);
        CHECK (peak <= 32767.0 * 0.96);

        // Byte-identical across calls (idempotent import).
        const auto again = makeFixtureWavBytes (fixture);
        CHECK (again == bytes);
    }
}

TEST_CASE ("acceptance setup builds the intended doc")
{
    const auto hashes = fixtureHashes();
    ProjectDoc doc;
    gc::String reason;
    REQUIRE_MESSAGE (buildExpectedDoc (hashes, doc, reason), reason.toStdString());

    CHECK (doc.tempoMilliBpm == 100000);
    CHECK (doc.pattern.length == gc::core::kMaxPatternLength);
    CHECK ((int) doc.tracks.size() == kTrackCount);
    CHECK ((int) doc.assets.size() == kFixtureCount);
    CHECK ((int) doc.pads.size() == 5);
    CHECK ((int) doc.pattern.steps.size() == 88);
    CHECK ((int) doc.regions.size() == 5);
    CHECK ((int) doc.clips.size() == 2);
    CHECK ((int) doc.arrangement.size() == 2);

    // Routing: drums -> track 1, bass -> 2, chords -> 3.
    for (const auto& program : doc.pads)
    {
        if (program.pad <= 2) CHECK (program.outputTrackId == 1);
        else if (program.pad == 3) CHECK (program.outputTrackId == 2);
        else CHECK (program.outputTrackId == 3);
    }
}

TEST_CASE ("acceptance gestures are one command each and undo/redo exactly")
{
    const auto hashes = fixtureHashes();
    ProjectDoc doc;
    UndoStack stack (doc);
    for (auto& command : makeSetupCommands (hashes))
        REQUIRE (stack.push (std::move (command)).ok);

    const ProjectDoc before = doc;
    const int setupDepth = stack.depth();

    for (const auto& gesture : mixGestures())
        REQUIRE (stack.push (makeGestureCommand (gesture)).ok);
    CHECK (stack.depth() == setupDepth + kGestureCount);

    const ProjectDoc after = doc;

    // The after state landed in the doc.
    const auto track = [&] (std::int64_t id) -> const gc::core::project::Track&
    {
        for (const auto& t : doc.tracks)
            if (t.id == id)
                return t;
        return doc.tracks.front();
    };
    const auto sendAmount = [&] (std::int64_t id, int bus)
    {
        for (const auto& s : track (id).sends)
            if (s.bus == bus)
                return s.amount;
        return -1;
    };
    CHECK (track (1).level == 700);
    CHECK (track (1).pan == -40);
    CHECK (sendAmount (2, 1) == 90);
    CHECK (track (3).inserts.at (0).type == gc::core::kEffectReverb);
    CHECK (track (3).inserts.at (0).params[0] == 80);
    CHECK (doc.master.level == 800);
    CHECK (doc.master.inserts[0].type == gc::core::kEffectCompressor);
    CHECK (sendAmount (5, 2) == 64);
    CHECK (track (8).level == 600);

    for (int i = 0; i < kGestureCount; ++i)
        REQUIRE (stack.undo().ok);
    CHECK (doc == before);

    for (int i = 0; i < kGestureCount; ++i)
        REQUIRE (stack.redo().ok);
    CHECK (doc == after);
}

TEST_CASE ("sameMixerState ignores the revision and names a mismatch")
{
    gc::core::engine::MixerFeed a;
    a.trackCount = 1;
    a.tracks[0].trackId = 1;
    a.tracks[0].level = 700;
    a.docRevision = 5;

    auto b = a;
    b.docRevision = 99;
    gc::String reason;
    CHECK (sameMixerState (a, b, reason));

    b.masterLevel = 123;
    CHECK_FALSE (sameMixerState (a, b, reason));
    CHECK (reason.contains ("master level"));
}

TEST_CASE ("sameArrangement ignores the playhead but catches a step change")
{
    gc::core::engine::EngineTelemetryFrame a;
    a.arrangeFeed.spanCount = 1;
    a.arrangeFeed.spans[0] = { 1, 16, 32 };
    a.patternFeed.stepCount = 1;
    a.patternFeed.steps[0].bank = 0;
    a.patternFeed.steps[0].pad = 0;
    a.patternFeed.steps[0].step = 0;
    a.patternFeed.steps[0].on = 1;
    a.patternFeed.steps[0].velocity = 100;
    a.tempoMilliBpm = 100000;

    auto b = a;
    b.arrangeFeed.playheadBar = 12;
    b.arrangeFeed.docRevision = 44;
    b.docRevision = 44;
    gc::String reason;
    CHECK (sameArrangement (a, b, reason));

    b.patternFeed.steps[0].velocity = 90;
    CHECK_FALSE (sameArrangement (a, b, reason));
    CHECK (reason.contains ("step"));
}

TEST_CASE ("ClockMonitor passes steady, flags stall, jump and stop")
{
    ClockMonitor steady;
    CHECK (steady.observe (0, 0, false, 48000));       // waiting
    for (int ms = 0; ms <= 20000; ms += 50)
        CHECK (steady.observe (1000 + ms, (std::int64_t) (ms * 48), true, 48000));
    CHECK_FALSE (steady.failed());

    ClockMonitor stall;
    CHECK (stall.observe (0, 0, true, 48000));
    CHECK (stall.observe (1000, 48000, true, 48000));
    CHECK_FALSE (stall.observe (2000, 48000, true, 48000));   // playhead froze
    CHECK (stall.failed());
    CHECK (gc::String (stall.violation().what) == "stall");

    ClockMonitor jump;
    CHECK (jump.observe (0, 0, true, 48000));
    CHECK (jump.observe (1000, 48000, true, 48000));
    CHECK_FALSE (jump.observe (1100, 48000 * 4, true, 48000));   // leapt 4x
    CHECK (gc::String (jump.violation().what) == "jump");

    ClockMonitor stop;
    CHECK (stop.observe (0, 0, true, 48000));
    CHECK_FALSE (stop.observe (1000, 48000, false, 48000));
    CHECK (gc::String (stop.violation().what) == "unexpectedStop");
}

TEST_CASE ("acceptance doc saves and reopens equal to the expected doc")
{
    const auto hashes = fixtureHashes();
    const auto dir = scratchDir ("reopen");
    LogRecorder services;
    services.appData = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("appdata")));
    gc::toolkitFile (services.appData).createDirectory();

    gc::shell::windows::PlainFsAdapter fs;
    const auto project = dir.getChildFile (gc::toolkitText ("acceptance.gcp"));

    ProjectDoc expected;
    gc::String reason;
    REQUIRE (buildExpectedDoc (hashes, expected, reason));

    {
        gc::core::project::ProjectController controller (fs, services);
        REQUIRE (controller.create (gc::toolkitFullPath (project)).ok);
        for (auto& command : makeSetupCommands (hashes))
            REQUIRE (controller.undo().push (std::move (command)).ok);
        for (const auto& gesture : mixGestures())
            REQUIRE (controller.undo().push (makeGestureCommand (gesture)).ok);
        REQUIRE (controller.save().ok);
    }

    gc::core::project::ProjectController reopened (fs, services);
    REQUIRE (reopened.openOrRestore (gc::toolkitFullPath (project)).ok);
    CHECK (reopened.doc() == expected);
}

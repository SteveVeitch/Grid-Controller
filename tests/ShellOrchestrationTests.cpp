// Story 27 (Epic 1 retro A10): headless tests for the shared shell
// orchestration moved from the two shell twins into ui/ShellOrchestration.
// The doctest main lives in PadGridTests.cpp (this TU is a case file for
// gc_ui_tests). Every case pins the EXISTING shell behaviour the extraction
// moved - no new behaviour is invented here.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include "Constants.h"
#include "PlainFsAdapter.h"
#include "TestSupport.h"
#include "engine/Telemetry.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "ui/ShellOrchestration.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"

namespace
{
namespace engine = gc::core::engine;
namespace shell = gc::ui::shell;
namespace project = gc::core::project;
namespace undo = gc::core::undo;

juce::File scratchDir (const char* name)
{
    return gc::testsupport::scratchDirUnder ("gc-story27-", name);
}

// A minimal open, quiescent controller over a fresh scratch project file.
struct ControllerFixture
{
    ControllerFixture (const char* name)
        : dir (scratchDir (name)),
          controller (fs, services)
    {
        services.appData = dir.getFullPathName();
        REQUIRE (controller.create (dir.getChildFile ("project.gcp").getFullPathName()).ok);
    }

    juce::File dir;
    gc::shell::windows::PlainFsAdapter fs;
    gc::testsupport::LogRecorder services;
    project::ProjectController controller;
};
} // namespace

//==============================================================================
// 27-A: support helpers.
//==============================================================================

TEST_CASE ("refusalTextFor materialises each RefusalCode with its detail")
{
    engine::Refusal r;
    CHECK (shell::refusalTextFor (r).isEmpty());

    r.code = engine::RefusalCode::voiceBudgetExhausted;
    r.numberA = 64;
    r.numberB = 33;
    CHECK (shell::refusalTextFor (r)
           == "voice budget: 64 active of 64 (pad at 33 of 32) - hit refused");

    r = engine::Refusal {};
    r.code = engine::RefusalCode::hydrationFailed;
    r.setDetail ("abc123");
    CHECK (shell::refusalTextFor (r) == "hydration failed: abc123");

    r = engine::Refusal {};
    r.code = engine::RefusalCode::ingressQueueFull;
    r.numberA = 5;
    CHECK (shell::refusalTextFor (r) == "ingress ring full: 5 dropped hits");

    r = engine::Refusal {};
    r.code = engine::RefusalCode::seqWindowOverflow;
    r.numberA = 10;
    r.numberB = 4096;
    CHECK (shell::refusalTextFor (r) == "sequencer window overflow: 10 events against 4096 capacity - refused");

    r = engine::Refusal {};
    r.code = engine::RefusalCode::recordRingFull;
    r.numberA = 3;
    CHECK (shell::refusalTextFor (r) == "record ring full: 3 recorded hits dropped");

    r = engine::Refusal {};
    r.code = engine::RefusalCode::repeatWindowOverflow;
    r.numberA = 7;
    r.numberB = 2048;
    CHECK (shell::refusalTextFor (r) == "note-repeat window overflow: 7 events against 2048 capacity - refused");

    r = engine::Refusal {};
    r.code = engine::RefusalCode::commandRefused;
    r.setDetail ("note move refused");
    CHECK (shell::refusalTextFor (r) == "refused: note move refused");
    r = engine::Refusal {};
    r.code = engine::RefusalCode::commandRefused;
    CHECK (shell::refusalTextFor (r) == "command refused");

    r = engine::Refusal {};
    r.code = engine::RefusalCode::performanceRefused;
    r.numberA = 12;
    CHECK (shell::refusalTextFor (r)
           == "playback-only (Bluetooth): performance hit refused - 12 dropped this session");

    r = engine::Refusal {};
    r.code = engine::RefusalCode::recordPairTableFull;
    r.numberA = 4;
    CHECK (shell::refusalTextFor (r)
           == "record pairing table full: 4 recorded press(es) unpaired (committed at natural length)");
}

//==============================================================================
// 27-B: ShellMirrors and the mirror verdict services.
//==============================================================================

TEST_CASE ("resyncMirrorsFromFeed replaces pattern, count-in, strength and tier mirrors")
{
    shell::ShellMirrors mirrors;
    CHECK (mirrors.captureTier == gc::core::kDefaultCaptureVelocity);

    engine::PatternFeed feed;
    feed.length = 32;
    feed.swing = 58;
    feed.countInBars = 2;
    feed.quantiseStrength = 75;
    feed.captureVelocity = gc::core::kCaptureTierHardVelocity;
    project::PatternStep step;
    step.bank = 1;
    step.pad = 2;
    step.step = 3;
    step.on = 1;
    step.velocity = 100;
    feed.steps[0] = step;
    feed.stepCount = 1;

    gc::testsupport::LogRecorder noControllerServices;
    shell::resyncMirrorsFromFeed (mirrors, feed, nullptr, noControllerServices);
    CHECK (noControllerServices.entries.empty());

    CHECK (mirrors.patternMirror.length == 32);
    CHECK (mirrors.patternMirror.swing == 58);
    REQUIRE (mirrors.patternMirror.steps.size() == 1);
    CHECK (mirrors.patternMirror.steps[0].bank == 1);
    CHECK (mirrors.patternMirror.steps[0].pad == 2);
    CHECK (mirrors.patternMirror.steps[0].step == 3);
    CHECK (mirrors.patternMirror.steps[0].velocity == 100);
    CHECK (mirrors.countInBarsMirror == 2);
    CHECK (mirrors.quantiseStrengthMirror == 75);
    CHECK (mirrors.captureTier == gc::core::kCaptureTierHardVelocity);

    // An invalid tier velocity leaves the tier mirror untouched (the one
    // isValidTier rule in PadGrid).
    feed.captureVelocity = 91;
    gc::testsupport::LogRecorder services;
    shell::resyncMirrorsFromFeed (mirrors, feed, nullptr, services);
    CHECK (mirrors.captureTier == gc::core::kCaptureTierHardVelocity);
}

TEST_CASE ("the bank-name mirror re-seeds on the feed re-sync")
{
    ControllerFixture f ("resync-bank-names");

    std::array<juce::String, gc::core::kPadBanks> before {};
    std::array<juce::String, gc::core::kPadBanks> after = before;
    after[0] = "Alpha Kit";
    REQUIRE (f.controller.undo().push (std::make_unique<undo::ImportPadKitCommand> (
                 std::vector<project::AssetRef> {}, std::vector<undo::ImportPadKitCommand::Slot> {},
                 before, after)).ok);

    shell::ShellMirrors mirrors;
    CHECK (mirrors.bankNamesMirror[0].isEmpty());

    engine::PatternFeed feed;
    shell::resyncMirrorsFromFeed (mirrors, feed, &f.controller, f.services);

    // The F9 regression (epic-1 retro A4): the bank-name mirror rides the same
    // gate-checked re-sync as tracks and clips.
    CHECK (mirrors.bankNamesMirror[0] == "Alpha Kit");
    CHECK (mirrors.bankNamesMirror == f.controller.doc().bankNames);
    CHECK (mirrors.tracksMirror == f.controller.doc().tracks);
    CHECK (mirrors.clipsMirror == f.controller.doc().clips);
}

TEST_CASE ("a busy gate defers the doc read and the next call re-seeds")
{
    ControllerFixture f ("resync-busy-gate");

    std::array<juce::String, gc::core::kPadBanks> before {};
    std::array<juce::String, gc::core::kPadBanks> after = before;
    after[2] = "Busy Bank";
    REQUIRE (f.controller.undo().push (std::make_unique<undo::ImportPadKitCommand> (
                 std::vector<project::AssetRef> {}, std::vector<undo::ImportPadKitCommand::Slot> {},
                 before, after)).ok);

    shell::ShellMirrors mirrors;
    engine::PatternFeed feed;

    f.controller.undo().gate().beginCommand();
    shell::resyncMirrorsFromFeed (mirrors, feed, &f.controller, f.services);
    CHECK (mirrors.bankNamesMirror[2].isEmpty());   // the doc read was deferred
    CHECK (mirrors.tracksMirror.empty());

    f.controller.undo().gate().endCommand();
    shell::resyncMirrorsFromFeed (mirrors, feed, &f.controller, f.services);
    CHECK (mirrors.bankNamesMirror[2] == "Busy Bank");
    CHECK (mirrors.bankNamesMirror == f.controller.doc().bankNames);
}

TEST_CASE ("reseedStaleProgramMirrors writes only on a real change")
{
    ControllerFixture f ("reseed-stale");

    {
        shell::ShellMirrors mirrors;
        mirrors.programMirrorStale[0] = true;

        // No doc program for pad 0 and the mirror is empty too: the stale flag
        // clears, nothing changes and nothing is logged.
        const std::size_t linesBefore = f.services.entries.size();
        const bool changed = shell::reseedStaleProgramMirrors (mirrors, &f.controller, f.services);
        CHECK_FALSE (changed);
        CHECK_FALSE (mirrors.programMirrorStale[0]);
        CHECK (f.services.entries.size() == linesBefore);
    }
    {
        // A real doc program for pad 0: the mirror copy is replaced and the
        // change is logged once.
        project::PadProgram program = project::migrateLegacyPadProgram (0, 0, juce::String::repeatedString ("a", 64));
        undo::SetPadProgramCommand::Slot beforeSlot;
        undo::SetPadProgramCommand::Slot afterSlot;
        afterSlot.present = true;
        afterSlot.program = program;
        REQUIRE (f.controller.undo().push (std::make_unique<undo::SetPadProgramCommand> (
                     0, 0, beforeSlot, afterSlot)).ok);

        shell::ShellMirrors mirrors;
        mirrors.programMirrorStale[0] = true;
        const bool changed = shell::reseedStaleProgramMirrors (mirrors, &f.controller, f.services);
        CHECK (changed);
        CHECK_FALSE (mirrors.programMirrorStale[0]);
        CHECK (mirrors.programs[0] == program);
        CHECK (f.services.hasLine ("program mirrors re-seeded from the doc"));

        // A second pass with a fresh stale flag but an identical mirror copy:
        // the flag clears and no further log line is written.
        const std::size_t linesBefore = f.services.entries.size();
        mirrors.programMirrorStale[0] = true;
        CHECK_FALSE (shell::reseedStaleProgramMirrors (mirrors, &f.controller, f.services));
        CHECK_FALSE (mirrors.programMirrorStale[0]);
        CHECK (f.services.entries.size() == linesBefore);
    }
}

TEST_CASE ("reseedStaleProgramMirrors returns false when the gate is busy")
{
    ControllerFixture f ("reseed-busy-gate");
    shell::ShellMirrors mirrors;
    mirrors.programMirrorStale[1] = true;
    f.controller.undo().gate().beginCommand();
    CHECK_FALSE (shell::reseedStaleProgramMirrors (mirrors, &f.controller, f.services));
    CHECK (mirrors.programMirrorStale[1]);   // retried on the next tick
    f.controller.undo().gate().endCommand();
    CHECK_FALSE (shell::reseedStaleProgramMirrors (mirrors, &f.controller, f.services));
    CHECK_FALSE (mirrors.programMirrorStale[1]);
}

TEST_CASE ("serviceTempoMirror keeps the optimistic value for two ticks then adopts the feed")
{
    shell::ShellMirrors mirrors;
    gc::testsupport::LogRecorder services;
    mirrors.tempoMirrorMilli = 120000;
    mirrors.tempoCommandsInFlight = 2;

    // Tick 1: still inside the optimistic window - the mirror keeps its value.
    shell::serviceTempoMirror (mirrors, 96000, services);
    CHECK (mirrors.tempoMirrorMilli == 120000);
    CHECK (mirrors.tempoCommandsInFlight == 1);
    CHECK (services.entries.empty());

    // Tick 2: the window expires and a differing feed value is adopted, with
    // the warning line (the mirror can never stick).
    shell::serviceTempoMirror (mirrors, 96000, services);
    CHECK (mirrors.tempoMirrorMilli == 96000);
    CHECK (mirrors.tempoCommandsInFlight == 0);
    REQUIRE (services.entries.size() == 1);
    CHECK (services.entries[0].first == gc::core::io::LogSeverity::warning);
    CHECK (services.entries[0].second.contains ("tempo mirror re-seeded from the feed (96000 mBPM)"));

    // No command outstanding: the feed is the truth, silently.
    shell::serviceTempoMirror (mirrors, 100000, services);
    CHECK (mirrors.tempoMirrorMilli == 100000);
    CHECK (services.entries.size() == 1);
}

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
#include "engine/Transport.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "ui/ShellOrchestration.h"
#include "ui/AssignPane.h"
#include "ui/PlatformPickers.h"
#include "ui/fw/All.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"
#include "base/String.h"
#include "ToolkitTextBridge.h"
#include "FwTestFonts.h"
#include "MainViewHarness.h"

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
        services.appData = gc::toolkitFullPath (dir);
        REQUIRE (controller.create (gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("project.gcp")))).ok);
    }

    juce::File dir;
    gc::shell::windows::PlainFsAdapter fs;
    gc::testsupport::LogRecorder services;
    project::ProjectController controller;
};

// A fixed sample-name table for the preset planner (the shell's
// index.nameFor behind the SampleNameLookup interface).
struct FixedNameLookup final : shell::SampleNameLookup
{
    std::map<gc::String, gc::String> names;

    [[nodiscard]] gc::String sampleNameFor (const gc::String& hashHex) const override
    {
        const auto it = names.find (hashHex);
        return it == names.end() ? gc::String() : it->second;
    }
};

// A drum program on pad padId with a layer whose hash maps to `sampleName`.
void assignDrumPad (shell::ShellMirrors& mirrors, FixedNameLookup& names, int padId,
                    const gc::String& sampleName)
{
    const gc::String hash = "hash-" + gc::String (padId);
    mirrors.programs[(std::size_t) padId] = project::migrateLegacyPadProgram (
        padId / gc::core::kPadsPerBank, padId % gc::core::kPadsPerBank, hash);
    names.names[hash] = sampleName;
}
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

    std::array<gc::String, gc::core::kPadBanks> before {};
    std::array<gc::String, gc::core::kPadBanks> after = before;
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

    std::array<gc::String, gc::core::kPadBanks> before {};
    std::array<gc::String, gc::core::kPadBanks> after = before;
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
        project::PadProgram program = project::migrateLegacyPadProgram (0, 0, gc::String::repeatedString ("a", 64));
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

//==============================================================================
// 27-C: preset planning.
//==============================================================================

namespace
{
// Bank 2 with a full 7-role kit on pads 0..6.
void fillFullKit (shell::ShellMirrors& mirrors, FixedNameLookup& names, int bank)
{
    const int base = bank * gc::core::kPadsPerBank;
    assignDrumPad (mirrors, names, base + 0, "Kick");
    assignDrumPad (mirrors, names, base + 1, "Snare");
    assignDrumPad (mirrors, names, base + 2, "Clap");
    assignDrumPad (mirrors, names, base + 3, "Closed Hat");
    assignDrumPad (mirrors, names, base + 4, "Open Hat");
    assignDrumPad (mirrors, names, base + 5, "Perc");
    assignDrumPad (mirrors, names, base + 6, "Bass");
}
} // namespace

TEST_CASE ("the role mapping prefers the specific role and the lowest pad")
{
    shell::ShellMirrors mirrors;
    FixedNameLookup names;
    // Bank 0: "Bass Drum" is a kick (not a bass), "Open Hat" is an open hat
    // (not a closed hat); pad 2 is also a kick but pad 0 is the lower pad.
    assignDrumPad (mirrors, names, 0, "Bass Drum");
    assignDrumPad (mirrors, names, 1, "Open Hat");
    assignDrumPad (mirrors, names, 2, "Kick 808");
    assignDrumPad (mirrors, names, 5, "Bass");
    // A melodic program's zones are not drum roles (ignored).
    project::PadProgram melodic;
    melodic.bank = 0;
    melodic.pad = 3;
    melodic.kind = gc::core::kPadProgramKindMelodic;
    project::InstrumentZone zone;
    zone.hashHex = "zone-hash";
    zone.keyLow = 60;
    zone.keyHigh = 72;
    melodic.zones.push_back (zone);
    mirrors.programs[3] = melodic;
    names.names["zone-hash"] = "Kick";

    const auto mapping = shell::presetRoleMappingForBank (mirrors, 0, names);
    CHECK (mapping.pad[(std::size_t) gc::core::seq::StepPresetRole::kick] == 0);
    CHECK (mapping.pad[(std::size_t) gc::core::seq::StepPresetRole::openHat] == 1);
    CHECK (mapping.pad[(std::size_t) gc::core::seq::StepPresetRole::bass] == 5);
    CHECK (mapping.pad[(std::size_t) gc::core::seq::StepPresetRole::closedHat] == -1);
    CHECK (mapping.pad[(std::size_t) gc::core::seq::StepPresetRole::snare] == -1);
}

TEST_CASE ("planPreset is identity when the bank already matches")
{
    shell::ShellMirrors mirrors;
    FixedNameLookup names;
    fillFullKit (mirrors, names, 2);
    // A dangling record on another bank must not enter the plan's before side.
    project::PatternStep otherBank;
    otherBank.bank = 3;
    otherBank.pad = 0;
    otherBank.step = 1;
    otherBank.on = 1;
    otherBank.velocity = 90;
    mirrors.patternMirror.steps.push_back (otherBank);

    const auto plan = shell::planPreset (mirrors, 2, 0, names);
    REQUIRE (plan.preset != nullptr);
    CHECK (plan.refusal.isEmpty());
    CHECK_FALSE (plan.identity);
    CHECK_FALSE (plan.build.steps.empty());
    for (const auto& step : plan.before.bankSteps)
        CHECK (step.bank == 2);

    // Apply the plan's exact end state to the mirror and re-plan: the preset
    // now matches (the UI's OVERWRITE confirm gate skips the prompt).
    mirrors.patternMirror.length = plan.after.length;
    mirrors.patternMirror.swing = plan.after.swing;
    mirrors.tempoMirrorMilli = plan.after.tempoMilliBpm;
    std::vector<project::PatternStep> merged;
    for (const auto& step : mirrors.patternMirror.steps)
        if (step.bank != 2)
            merged.push_back (step);
    for (const auto& step : plan.after.bankSteps)
        merged.push_back (step);
    mirrors.patternMirror.steps = merged;

    const auto again = shell::planPreset (mirrors, 2, 0, names);
    REQUIRE (again.preset != nullptr);
    CHECK (again.refusal.isEmpty());
    CHECK (again.identity);
    CHECK (again.before == again.after);
    CHECK (again.build.steps == plan.build.steps);

    // An unknown preset id is a null plan (no refusal, no build).
    const auto unknown = shell::planPreset (mirrors, 2, 999, names);
    CHECK (unknown.preset == nullptr);
    CHECK_FALSE (unknown.identity);
}

TEST_CASE ("planPreset names the missing roles for an unmapped bank")
{
    shell::ShellMirrors mirrors;
    FixedNameLookup names;

    const auto plan = shell::planPreset (mirrors, 0, 0, names);
    REQUIRE (plan.preset != nullptr);
    CHECK (plan.build.steps.empty());
    CHECK_FALSE (plan.identity);
    CHECK (plan.refusal.startsWith ("refused: bank 0 has no recognisable role names - missing: "));
    REQUIRE_FALSE (plan.build.unmatched.empty());
    for (const auto role : plan.build.unmatched)
        CHECK (plan.refusal.contains (gc::core::seq::stepPresetRoleName (role)));
    CHECK (plan.refusal.contains ("Kick"));

    // A partial kit builds what it can and names only the unmatched roles.
    shell::ShellMirrors partial;
    FixedNameLookup partialNames;
    assignDrumPad (partial, partialNames, 0, "Kick");
    const auto partialPlan = shell::planPreset (partial, 0, 0, partialNames);
    REQUIRE (partialPlan.preset != nullptr);
    CHECK (partialPlan.refusal.isEmpty());
    CHECK_FALSE (partialPlan.build.steps.empty());
    CHECK_FALSE (partialPlan.build.unmatched.empty());
    for (const auto& step : partialPlan.build.steps)
        CHECK (step.pad == 0);   // only the mapped kick sounds
}

//==============================================================================
// 27-D: the verdict watchers.
//==============================================================================

TEST_CASE ("reset verdict: applied on a generation move")
{
    shell::ResetVerdictPending pending;
    engine::EngineTelemetryFrame frame;

    // Inactive: no verdict and no state change.
    CHECK (shell::judgeResetVerdict (pending, frame) == shell::ResetVerdict::none);
    CHECK_FALSE (pending.active);

    pending.active = true;
    pending.generation = 3;
    pending.stamp = 10;
    frame.resetGeneration = 4;
    CHECK (shell::judgeResetVerdict (pending, frame) == shell::ResetVerdict::applied);
    CHECK_FALSE (pending.active);
}

TEST_CASE ("reset verdict: refused on a newer commandRefused")
{
    shell::ResetVerdictPending pending;
    pending.active = true;
    pending.generation = 3;
    pending.stamp = 10;

    engine::EngineTelemetryFrame frame;
    frame.resetGeneration = 3;
    // An older refusal stamp is not a verdict; the tick budget counts.
    frame.refusal.code = engine::RefusalCode::commandRefused;
    frame.refusal.stamp = 10;
    CHECK (shell::judgeResetVerdict (pending, frame) == shell::ResetVerdict::none);
    CHECK (pending.active);
    CHECK (pending.ticks == 1);

    // A newer commandRefused refusal is the refusal.
    frame.refusal.stamp = 11;
    CHECK (shell::judgeResetVerdict (pending, frame) == shell::ResetVerdict::refused);
    CHECK_FALSE (pending.active);
}

TEST_CASE ("reset verdict: timed out after 30 ticks")
{
    shell::ResetVerdictPending pending;
    pending.active = true;
    pending.generation = 0;
    pending.stamp = 5;
    engine::EngineTelemetryFrame frame;
    // A different refusal code is never the reset's refusal.
    frame.refusal.code = engine::RefusalCode::voiceBudgetExhausted;
    frame.refusal.stamp = 6;

    for (int tick = 1; tick <= 30; ++tick)
    {
        CHECK (shell::judgeResetVerdict (pending, frame) == shell::ResetVerdict::none);
        CHECK (pending.active);
        CHECK (pending.ticks == tick);
    }
    CHECK (shell::judgeResetVerdict (pending, frame) == shell::ResetVerdict::timedOut);
    CHECK_FALSE (pending.active);
}

TEST_CASE ("preset verdict: applied on a doc-revision move")
{
    shell::PresetApplyPending pending;
    engine::Refusal refusal;

    CHECK (shell::judgePresetVerdict (pending, 7, refusal) == shell::PresetVerdict::none);
    CHECK_FALSE (pending.active);

    pending.active = true;
    pending.revision = 7;
    pending.stamp = 2;
    CHECK (shell::judgePresetVerdict (pending, 8, refusal) == shell::PresetVerdict::applied);
    CHECK_FALSE (pending.active);
}

TEST_CASE ("preset verdict: refused on a newer commandRefused")
{
    shell::PresetApplyPending pending;
    pending.active = true;
    pending.revision = 7;
    pending.stamp = 2;

    engine::Refusal refusal;
    refusal.code = engine::RefusalCode::commandRefused;
    refusal.stamp = 2;   // the same refusal the enqueue already saw: not newer
    CHECK (shell::judgePresetVerdict (pending, 7, refusal) == shell::PresetVerdict::none);
    CHECK (pending.active);
    CHECK (pending.ticks == 1);

    refusal.stamp = 3;
    CHECK (shell::judgePresetVerdict (pending, 7, refusal) == shell::PresetVerdict::refused);
    CHECK_FALSE (pending.active);

    // A refusal of another code is never the preset's refusal.
    shell::PresetApplyPending pending2;
    pending2.active = true;
    pending2.revision = 7;
    pending2.stamp = 2;
    engine::Refusal other;
    other.code = engine::RefusalCode::seqWindowOverflow;
    other.stamp = 99;
    CHECK (shell::judgePresetVerdict (pending2, 7, other) == shell::PresetVerdict::none);
    CHECK (pending2.active);
}

TEST_CASE ("preset verdict: timed out after 30 ticks")
{
    shell::PresetApplyPending pending;
    pending.active = true;
    pending.revision = 7;
    pending.stamp = 2;
    engine::Refusal refusal;

    for (int tick = 1; tick <= 30; ++tick)
    {
        CHECK (shell::judgePresetVerdict (pending, 7, refusal) == shell::PresetVerdict::none);
        CHECK (pending.active);
        CHECK (pending.ticks == tick);
    }
    CHECK (shell::judgePresetVerdict (pending, 7, refusal) == shell::PresetVerdict::timedOut);
    CHECK_FALSE (pending.active);
}

//==============================================================================
// 27-E: the import feed gate and the reset card feed.
//==============================================================================

TEST_CASE ("a queued progress feed is taken once")
{
    shell::ImportFeedGate gate;
    gc::ui::LibraryPane::ImportFeed out;
    CHECK_FALSE (gate.take (out));   // nothing queued

    gc::ui::LibraryPane::ImportFeed progress;
    progress.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
    progress.busyWhat = "importing samples";
    progress.filesProcessed = 2;
    progress.filesTotal = 5;
    gate.queue (progress);

    gc::ui::LibraryPane::ImportFeed taken;
    REQUIRE (gate.take (taken));
    CHECK (taken.phase == gc::ui::LibraryPane::ImportFeed::Phase::importing);
    CHECK (taken.busyWhat == "importing samples");
    CHECK (taken.filesProcessed == 2);
    CHECK (taken.filesTotal == 5);

    // The pending slot was consumed: a second take sees nothing.
    CHECK_FALSE (gate.take (taken));

    // The tick's guarded application consumes the snapshot through the gate
    // (a null mainView only skips the pane setter, never the clear).
    gate.queue (progress);
    shell::pushPendingImportFeed (nullptr, gate);
    CHECK_FALSE (gate.take (taken));

    // mutate() changes the pending snapshot in place and marks it dirty.
    gate.queue (progress);
    gate.mutate ([] (gc::ui::LibraryPane::ImportFeed& feed)
    {
        feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
        feed.busyWhat = "importing documents";
        feed.filesProcessed = 3;
        feed.filesTotal = 9;
    });
    REQUIRE (gate.take (taken));
    CHECK (taken.busyWhat == "importing documents");
    CHECK (taken.filesProcessed == 3);
    CHECK (taken.filesTotal == 9);
}

TEST_CASE ("a terminal feed clears the pending snapshot")
{
    shell::ImportFeedGate gate;
    gc::ui::LibraryPane::ImportFeed progress;
    progress.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
    progress.busyWhat = "importing samples";
    gate.queue (progress);

    gc::ui::LibraryPane::ImportFeed terminal;
    terminal.phase = gc::ui::LibraryPane::ImportFeed::Phase::done;
    terminal.title = "PROJECT RESET:";
    terminal.summaryLines.add ("Project reset - sample library kept");

    // The terminal application clears the pending slot in the same step (a
    // stale busy snapshot can never overwrite the terminal card).
    shell::pushImportFeedToPane (nullptr, gate, terminal);
    gc::ui::LibraryPane::ImportFeed out;
    CHECK_FALSE (gate.take (out));

    // clear() alone does the same.
    gate.queue (progress);
    gate.clear();
    CHECK_FALSE (gate.take (out));
}

TEST_CASE ("makeResetFeed builds the reset card's done and refused feeds")
{
    const auto done = shell::makeResetFeed (true, {}, "PROJECT RESET:", "RESET REFUSED:");
    CHECK (done.phase == gc::ui::LibraryPane::ImportFeed::Phase::done);
    CHECK (done.title == "PROJECT RESET:");
    REQUIRE (done.summaryLines.size() == 1);
    CHECK (done.summaryLines[0] == "Project reset - sample library kept");
    CHECK (done.refusalLines.isEmpty());

    const auto refused = shell::makeResetFeed (false, "the engine refused the reset",
                                               "PROJECT RESET:", "RESET REFUSED:");
    CHECK (refused.phase == gc::ui::LibraryPane::ImportFeed::Phase::error);
    CHECK (refused.title == "RESET REFUSED:");
    REQUIRE (refused.refusalLines.size() == 1);
    CHECK (refused.refusalLines[0] == "reset refused: the engine refused the reset");
    CHECK (refused.summaryLines.isEmpty());
}

//==============================================================================
// 27-G: the project browser glue (story 35).
//==============================================================================

namespace
{
struct ProjectPaneListenerStub final : public gc::ui::ProjectPane::Listener
{
    void projectOpenRequested (const gc::String&) override {}
    void projectCreateRequested() override {}
    void projectRenameRequested (const gc::String&) override {}
    void projectDuplicateRequested() override {}
    void projectDeleteRequested (const gc::String&) override {}
    void projectResetRequested() override {}
};
} // namespace

TEST_CASE ("refreshProjectList pushes names and the active project")
{
    const auto dir = scratchDir ("story35-refresh");
    gc::shell::windows::PlainFsAdapter fs;
    gc::testsupport::LogRecorder services;
    services.appData = gc::toolkitFullPath (dir);
    REQUIRE (gc::toolkitFile (project::ProjectController::projectsDirectoryFor (services)).createDirectory().wasOk());

    project::ProjectController controller (fs, services);
    REQUIRE (controller.createNamed ("Song-One").ok);
    REQUIRE (controller.close().ok);
    REQUIRE (controller.createNamed ("Song-Two").ok);

    ProjectPaneListenerStub listener;
    gc::ui::ProjectPane pane (listener);
    shell::refreshProjectList (controller, pane);
    CHECK (pane.projects().size() == 2);
    CHECK (pane.projects().contains ("Song-One"));
    CHECK (pane.projects().contains ("Song-Two"));
    CHECK (pane.activeProject() == "Song-Two");
    CHECK (pane.selectedProject() == "Song-Two");
}

TEST_CASE ("makeProjectFeed carries its title")
{
    const auto done = shell::makeProjectFeed (gc::ui::ProjectPane::projectsCardTitle(), "Opened Song One");
    CHECK (done.phase == gc::ui::LibraryPane::ImportFeed::Phase::done);
    CHECK (done.title == "PROJECTS:");
    REQUIRE (done.summaryLines.size() == 1);
    CHECK (done.summaryLines[0] == "Opened Song One");
    CHECK (done.refusalLines.isEmpty());

    const auto refused = shell::makeProjectFeed (gc::ui::ProjectPane::projectRefusedCardTitle(),
                                                 "rename refused: the name 'Set' is already used");
    CHECK (refused.phase == gc::ui::LibraryPane::ImportFeed::Phase::error);
    CHECK (refused.title == "PROJECT REFUSED:");
    REQUIRE (refused.refusalLines.size() == 1);
    CHECK (refused.refusalLines[0] == "rename refused: the name 'Set' is already used");
    CHECK (refused.summaryLines.isEmpty());
}

//==============================================================================
// 27-F: the pane feeds.
//==============================================================================

TEST_CASE ("gridProgramVector copies the mirrors")
{
    shell::ShellMirrors mirrors;
    FixedNameLookup names;

    // Pad 0 (bank 0, pad 0): one drum layer with a choke and a mute group.
    {
        project::PadProgram program = project::migrateLegacyPadProgram (0, 0, "h-kick");
        program.layers[0].chokeGroup = 1;
        program.layers[0].muteGroup = 2;
        mirrors.programs[0] = program;
        names.names["h-kick"] = "Kick";
    }
    // Pad 1: two drum layers sharing a choke group, distinct mute groups; the
    // name comes from the first layer and the groups are de-duplicated in
    // order.
    {
        project::PadProgram program = project::migrateLegacyPadProgram (0, 1, "h-hat");
        project::PadLayer second;
        second.hashHex = "h-hat2";
        second.chokeGroup = 3;
        second.muteGroup = 4;
        program.layers[0].chokeGroup = 3;
        program.layers[0].muteGroup = 0;
        program.layers.push_back (second);
        mirrors.programs[1] = program;
        names.names["h-hat"] = "Closed Hat";
        names.names["h-hat2"] = "Open Hat";
    }
    // Pad 17 (bank 1, pad 1): a melodic program with two zones; keyBase is the
    // lowest zone's keyLow and the name comes from the first zone's hash.
    {
        project::PadProgram program;
        program.bank = 1;
        program.pad = 1;
        program.kind = gc::core::kPadProgramKindMelodic;
        project::InstrumentZone first;
        first.hashHex = "h-bass";
        first.keyLow = 60;
        first.keyHigh = 72;
        project::InstrumentZone second;
        second.hashHex = "h-bass2";
        second.keyLow = 48;
        second.keyHigh = 59;
        program.zones.push_back (first);
        program.zones.push_back (second);
        mirrors.programs[17] = program;
        names.names["h-bass"] = "Bass";
        names.names["h-bass2"] = "Bass Low";
    }

    const auto rows = shell::gridProgramVector (mirrors, names);
    REQUIRE (rows.size() == 3);

    CHECK (rows[0].bank == 0);
    CHECK (rows[0].pad == 0);
    CHECK (rows[0].kind == gc::core::kPadProgramKindDrum);
    CHECK (rows[0].layerCount == 1);
    CHECK (rows[0].name == "Kick");
    CHECK (rows[0].chokeGroups == std::vector<int> { 1 });
    CHECK (rows[0].muteGroups == std::vector<int> { 2 });

    CHECK (rows[1].pad == 1);
    CHECK (rows[1].layerCount == 2);
    CHECK (rows[1].name == "Closed Hat");
    CHECK (rows[1].chokeGroups == std::vector<int> { 3 });
    CHECK (rows[1].muteGroups == std::vector<int> { 4 });

    CHECK (rows[2].bank == 1);
    CHECK (rows[2].pad == 1);
    CHECK (rows[2].kind == gc::core::kPadProgramKindMelodic);
    CHECK (rows[2].zoneCount == 2);
    CHECK (rows[2].keyBase == 48);
    CHECK (rows[2].layerCount == 0);
    CHECK (rows[2].name == "Bass");
    CHECK (rows[2].chokeGroups.empty());
    CHECK (rows[2].muteGroups.empty());
}

TEST_CASE ("completeArrangeFeed carries track ids and names")
{
    ControllerFixture f ("arrange-feed");

    engine::EngineTelemetryFrame frame;
    const auto setName = [] (auto& slot, const char* text)
    {
        gc::String (text).copyToUTF8 (slot, (int) sizeof (slot));
    };
    frame.sessionFeed.trackCount = 2;
    frame.sessionFeed.tracks[0].trackId = 11;
    setName (frame.sessionFeed.tracks[0].name, "Drums");
    frame.sessionFeed.tracks[0].slots[0].clipId = 101;
    setName (frame.sessionFeed.tracks[0].slots[0].name, "Clip One");
    frame.sessionFeed.tracks[0].slots[0].lengthBars = 2;
    frame.sessionFeed.tracks[0].slots[2].clipId = 102;
    setName (frame.sessionFeed.tracks[0].slots[2].name, "Clip Two");
    frame.sessionFeed.tracks[0].slots[2].lengthBars = 4;
    frame.sessionFeed.tracks[1].trackId = 22;
    setName (frame.sessionFeed.tracks[1].name, "Bass");
    frame.sessionFeed.captureArmed = true;
    frame.sessionFeed.captureActive = false;

    frame.trackAudioFeed.trackCount = 2;
    frame.trackAudioFeed.tracks[0].trackId = 11;
    frame.trackAudioFeed.tracks[0].state = engine::StreamState::ready;
    frame.trackAudioFeed.tracks[0].underruns = 2;
    frame.trackAudioFeed.tracks[1].trackId = 22;
    frame.trackAudioFeed.tracks[1].state = engine::StreamState::idle;
    frame.trackAudioFeed.tracks[1].underruns = 0;

    const std::map<std::int64_t, std::array<float, 64>> regionPeaks;
    const std::map<std::int64_t, std::int64_t> regionSourceTotals;
    gc::ui::ArrangeTimeline::Feed::ExportState exportState;
    exportState.busy = true;
    exportState.done = false;
    exportState.framesDone = 5;
    exportState.framesTotal = 9;
    exportState.filesWritten = 1;
    exportState.message = "rendering";

    gc::ui::ArrangeTimeline::Feed feed;
    feed.arrange = frame.arrangeFeed;
    feed.trackIds = { 11, 22 };
    feed.trackNames = { "Drums", "Bass" };

    shell::completeArrangeFeed (&f.controller, frame, feed, regionPeaks, regionSourceTotals,
                                101, 0, "the slot is empty", exportState);

    // The clips carry the session feed's ids, names, lengths and track ids.
    CHECK (feed.clipIds == std::vector<std::int64_t> { 101, 102 });
    REQUIRE (feed.clipNames.size() == 2);
    CHECK (feed.clipNames[0] == "Clip One");
    CHECK (feed.clipNames[1] == "Clip Two");
    CHECK (feed.clipLengths == std::vector<int> { 2, 4 });
    CHECK (feed.clipTracks == std::vector<std::int64_t> { 11, 11 });

    // The doc's bar scale and the frame's stream states/underruns ride the
    // same feed.
    const auto& doc = f.controller.doc();
    CHECK (feed.barFrames == engine::Transport::barLengthSamples (doc.sampleRate, doc.tempoMilliBpm));
    CHECK (feed.trackStreamStates == std::vector<int> { (int) engine::StreamState::ready,
                                                         (int) engine::StreamState::idle });
    CHECK (feed.trackUnderruns == std::vector<std::int32_t> { 2, 0 });
    CHECK (feed.regionRecords.empty());   // no doc regions in this fixture

    // The UI-transient selections, the hint, the capture flags and the export
    // state are copied through.
    CHECK (feed.selectedClipId == 101);
    CHECK (feed.selectedRegionId == 0);
    CHECK (feed.captureArmed);
    CHECK_FALSE (feed.captureActive);
    CHECK (feed.hint == "the slot is empty");
    CHECK (feed.exportState == exportState);

    // A closed/absent controller leaves the feed untouched.
    gc::ui::ArrangeTimeline::Feed untouched;
    shell::completeArrangeFeed (nullptr, frame, untouched, regionPeaks, regionSourceTotals,
                                101, 0, "hint", exportState);
    CHECK (untouched.clipIds.empty());
    CHECK (untouched.hint.isEmpty());
}

//==============================================================================
// Story 29 (Epic 2 W1): the transport strip's undo/redo depths feed.
//==============================================================================

TEST_CASE ("story 29: fillHistoryCells copies both depths")
{
    gc::ui::MainView::TransportState state;
    state.undoDepth = 9;
    state.redoDepth = 9;

    engine::EngineTelemetryFrame frame;
    frame.undoDepth = 3;
    frame.redoDepth = 2;
    shell::fillHistoryCells (state, frame);
    CHECK (state.undoDepth == 3);
    CHECK (state.redoDepth == 2);

    // A fresh frame (no history) clears both.
    const engine::EngineTelemetryFrame empty;
    shell::fillHistoryCells (state, empty);
    CHECK (state.undoDepth == 0);
    CHECK (state.redoDepth == 0);
}

//==============================================================================
// Story 39 (Epic 2 W5): pattern files - the mirror snapshot, the identity rule
// and the store directory.
//==============================================================================
TEST_CASE ("patternFileFromMirror carries the bank's records and the pad roles")
{
    shell::ShellMirrors mirrors;
    FixedNameLookup names;
    assignDrumPad (mirrors, names, 2 * gc::core::kPadsPerBank + 0, "808 Kick");
    assignDrumPad (mirrors, names, 2 * gc::core::kPadsPerBank + 1, "808 Snare");
    assignDrumPad (mirrors, names, 2 * gc::core::kPadsPerBank + 5, "808 Bass");
    assignDrumPad (mirrors, names, 0 * gc::core::kPadsPerBank + 0, "Kick");
    mirrors.patternMirror.length = 32;
    mirrors.patternMirror.swing = 58;

    project::PatternStep inBank;
    inBank.bank = 2;
    inBank.pad = 1;
    inBank.step = 4;
    inBank.velocity = 100;
    inBank.on = 1;
    project::PatternStep noteInBank;
    noteInBank.bank = 2;
    noteInBank.pad = 5;
    noteInBank.step = 2;
    noteInBank.note = 60;
    noteInBank.on = 1;
    project::PatternStep otherBank;
    otherBank.bank = 0;
    otherBank.pad = 0;
    otherBank.step = 0;
    otherBank.on = 1;
    mirrors.patternMirror.steps = { inBank, otherBank, noteInBank };

    const auto data = shell::patternFileFromMirror (mirrors, 2, "Pattern-1", names);
    CHECK (data.name == "Pattern-1");
    CHECK (data.length == 32);
    CHECK (data.swing == 58);
    REQUIRE (data.steps.size() == 2);
    CHECK (data.steps[0].pad == 1);
    CHECK (data.steps[0].step == 4);
    CHECK (data.steps[0].velocity == 100);
    CHECK (data.steps[1].pad == 5);
    CHECK (data.steps[1].step == 2);
    CHECK (data.steps[1].note == 60);
    CHECK (data.padRoles[0] == "Kick");
    CHECK (data.padRoles[1] == "Snare");
    CHECK (data.padRoles[5] == "Bass");
    CHECK (data.padRoles[2].isEmpty());
    CHECK (data.padRoles[15].isEmpty());
}

TEST_CASE ("planPatternFile is identity when the bank already equals the file")
{
    shell::ShellMirrors mirrors;
    FixedNameLookup names;
    assignDrumPad (mirrors, names, gc::core::kPadsPerBank + 0, "Kick");
    mirrors.patternMirror.length = 16;
    mirrors.patternMirror.swing = 50;
    project::PatternStep step;
    step.bank = 1;
    step.pad = 0;
    step.step = 3;
    step.velocity = 90;
    step.on = 1;
    project::PatternStep step2;
    step2.bank = 1;
    step2.pad = 0;
    step2.step = 7;
    step2.on = 1;
    project::PatternStep other;
    other.bank = 0;
    other.pad = 0;
    other.step = 0;
    other.on = 1;
    mirrors.patternMirror.steps = { step, other, step2 };

    const auto file = shell::patternFileFromMirror (mirrors, 1, "Pattern-1", names);
    CHECK (shell::planPatternFile (mirrors, 1, file));

    // The name and the role table never decide identity; another bank's
    // records never decide it either.
    auto renamed = file;
    renamed.name = "Other";
    renamed.padRoles[0] = "Something";
    CHECK (shell::planPatternFile (mirrors, 1, renamed));

    // Record order never decides identity: the comparison is over the sorted set.
    auto reversed = file;
    std::swap (reversed.steps[0], reversed.steps[1]);
    CHECK (shell::planPatternFile (mirrors, 1, reversed));

    auto differentVelocity = file;
    differentVelocity.steps[0].velocity = 100;
    CHECK_FALSE (shell::planPatternFile (mirrors, 1, differentVelocity));
    auto differentLength = file;
    differentLength.length = 32;
    CHECK_FALSE (shell::planPatternFile (mirrors, 1, differentLength));
    auto differentSwing = file;
    differentSwing.swing = 60;
    CHECK_FALSE (shell::planPatternFile (mirrors, 1, differentSwing));
    auto extraStep = file;
    project::PatternFileStep extra;
    extra.pad = 1;
    extra.step = 0;
    extra.on = 1;
    extraStep.steps.push_back (extra);
    CHECK_FALSE (shell::planPatternFile (mirrors, 1, extraStep));
}

TEST_CASE ("patternsDirectoryFor is the patterns folder inside the app data directory")
{
    gc::testsupport::LogRecorder services;
    services.appData = gc::toolkitFullPath (scratchDir ("story39-patterns"));
    const auto dir = shell::patternsDirectoryFor (services);
    CHECK (dir == gc::toolkitFullPath (gc::toolkitFile (services.appData).getChildFile (gc::toolkitText ("patterns"))));
    CHECK (shell::patternFilePathFor (services, "Pattern-1")
           == gc::toolkitFullPath (gc::toolkitFile (dir).getChildFile (gc::toolkitText ("Pattern-1.gcpat"))));

    // The refresh creates a missing directory; the listing is sorted and
    // ignores anything that is not a valid .gcpat file.
    gc::shell::windows::PlainFsAdapter fs;
    const auto freshDir = gc::toolkitFullPath (scratchDir ("story39-refresh-fresh").getChildFile (gc::toolkitText ("patterns")));
    gc::testsupport::LogRecorder freshServices;
    freshServices.appData = gc::toolkitFullPath (gc::toolkitFile (freshDir).getParentDirectory());
    shell::refreshPatternFiles (fs, freshServices, nullptr);
    CHECK (gc::toolkitFile (freshDir).exists());

    REQUIRE (gc::toolkitFile (dir).createDirectory().wasOk());
    REQUIRE (gc::toolkitFile (dir).getChildFile (gc::toolkitText ("b-file.gcpat")).replaceWithText ("{}"));
    REQUIRE (gc::toolkitFile (dir).getChildFile (gc::toolkitText ("A-file.gcpat")).replaceWithText ("{}"));
    REQUIRE (gc::toolkitFile (dir).getChildFile (gc::toolkitText ("notes.txt")).replaceWithText ("x"));
    REQUIRE (gc::toolkitFile (dir).getChildFile (gc::toolkitText ("bad name.gcpat")).replaceWithText ("{}"));
    const auto listed = shell::storedPatternNames (fs, services);
    REQUIRE (listed.size() == 2);
    CHECK (listed[0] == "A-file");
    CHECK (listed[1] == "b-file");
}

TEST_CASE ("story 39: pattern files export from and import into the patterns store")
{
    const auto dir = scratchDir ("story39-export-import");
    gc::shell::windows::PlainFsAdapter fs;
    gc::testsupport::LogRecorder services;
    services.appData = gc::toolkitFullPath (dir);
    REQUIRE (gc::toolkitFile (shell::patternsDirectoryFor (services)).createDirectory().wasOk());

    project::PatternFileData data;
    data.name = "Pattern-1";
    data.length = 16;
    data.swing = 50;
    project::PatternFileStep step;
    step.pad = 1;
    step.step = 4;
    step.velocity = 100;
    step.on = 1;
    data.steps.push_back (step);
    REQUIRE (project::PatternFile::writePatternFile (fs, shell::patternFilePathFor (services, "Pattern-1"), data).ok);

    const auto exported = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("exported.gcpat")));
    shell::patternShellExportTo (nullptr, fs, services, "Pattern-1", fs, exported);
    REQUIRE (gc::toolkitFile (exported).existsAsFile());
    project::PatternFileData roundTrip;
    gc::String reason;
    REQUIRE (project::PatternFile::readPatternFile (fs, exported, roundTrip, reason).ok);
    CHECK (roundTrip == data);

    // Export of a missing stored file refuses (nothing written).
    const auto missing = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("missing.gcpat")));
    shell::patternShellExportTo (nullptr, fs, services, "Nope", fs, missing);
    CHECK_FALSE (gc::toolkitFile (missing).existsAsFile());

    // Import stores the picked file under its own name, ready to list and load.
    project::PatternFileData other;
    other.name = "Imported-1";
    other.steps = data.steps;
    const auto source = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("picked.gcpat")));
    REQUIRE (project::PatternFile::writePatternFile (fs, source, other).ok);
    shell::patternShellImportFrom (nullptr, fs, source, fs, services);
    const auto stored = shell::patternFilePathFor (services, "Imported-1");
    REQUIRE (gc::toolkitFile (stored).existsAsFile());
    project::PatternFileData loaded;
    REQUIRE (project::PatternFile::readPatternFile (fs, stored, loaded, reason).ok);
    CHECK (loaded == other);

    // QA: re-importing a file whose embedded name already exists is refused
    // visibly and leaves the stored pattern untouched (never a silent overwrite).
    const auto beforeBytes = gc::toolkitFile (stored).loadFileAsString();
    shell::patternShellImportFrom (nullptr, fs, source, fs, services);
    CHECK (gc::toolkitFile (stored).loadFileAsString() == beforeBytes);
    CHECK (services.hasLine ("already exists"));

    // QA: a corrupt stored file yields the -1 sentinel (no bogus "0 step(s)").
    REQUIRE (gc::toolkitFile (shell::patternFilePathFor (services, "Broken")).replaceWithText ("not json"));
    CHECK (shell::patternShellStepCount (fs, services, "Broken") == -1);
    CHECK (shell::patternShellStepCount (fs, services, "Missing") == -1);

    // QA: the Windows/local export path is an atomic write (no temp left
    // behind, the file parses back).
    const auto atomicDest = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("atomic.gcpat")));
    shell::patternShellExportTo (nullptr, fs, services, "Pattern-1", fs, atomicDest, true);
    REQUIRE (gc::toolkitFile (atomicDest).existsAsFile());
    CHECK_FALSE (gc::toolkitFile (atomicDest + ".tmp").exists());
    project::PatternFileData atomicRound;
    REQUIRE (project::PatternFile::readPatternFile (fs, atomicDest, atomicRound, reason).ok);
    CHECK (atomicRound == data);
}

TEST_CASE ("story 34/35 QA: projectLaunchOpen composes migration, registry and fallbacks")
{
    // A first run with nothing stored creates the default named project.
    {
        const auto dir = scratchDir ("story35-launch-first");
        gc::shell::windows::PlainFsAdapter fs;
        gc::testsupport::LogRecorder services;
        services.appData = gc::toolkitFullPath (dir);
        REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
        REQUIRE (gc::toolkitFile (project::ProjectController::projectsDirectoryFor (services)).createDirectory().wasOk());
        project::ProjectController controller (fs, services);
        const auto launch = shell::projectLaunchOpen (controller, services,
                                                      gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("ui-grid.gcp"))));
        REQUIRE (launch.ok);
        CHECK (launch.createdNewProject);
        CHECK (controller.isOpen());
        CHECK (controller.projectName() == "Project-1");
        CHECK (gc::toolkitFile (launch.projectLogicalPath).existsAsFile());
    }

    // A damaged/missing active entry never creates a new project over a
    // non-empty store: it falls back to a stored project.
    {
        const auto dir = scratchDir ("story35-launch-fallback");
        gc::shell::windows::PlainFsAdapter fs;
        gc::testsupport::LogRecorder services;
        services.appData = gc::toolkitFullPath (dir);
        REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
        REQUIRE (gc::toolkitFile (project::ProjectController::projectsDirectoryFor (services)).createDirectory().wasOk());
        {
            project::ProjectController seed (fs, services);
            REQUIRE (seed.createNamed ("Song-One").ok);
            REQUIRE (seed.close().ok);
        }
        REQUIRE (gc::toolkitFile (services.appData).getChildFile (gc::toolkitText ("projects.json"))
                     .replaceWithText ("{\"format\":1,\"active\":\"Ghost\",\"recent\":[]}"));
        project::ProjectController controller (fs, services);
        const auto launch = shell::projectLaunchOpen (controller, services,
                                                      gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("ui-grid.gcp"))));
        REQUIRE (launch.ok);
        CHECK_FALSE (launch.createdNewProject);
        CHECK (controller.projectName() == "Song-One");
        CHECK (controller.activeProjectName() == "Song-One");

        // An active name with path characters is ignored by the registry load.
        REQUIRE (gc::toolkitFile (services.appData).getChildFile (gc::toolkitText ("projects.json"))
                     .replaceWithText ("{\"format\":1,\"active\":\"../evil\",\"recent\":[]}"));
        project::ProjectController reader (fs, services);
        CHECK (reader.activeProjectName().isEmpty());
    }

    // D34-h: a refused legacy migration continues on the legacy path.
    {
        const auto dir = scratchDir ("story35-launch-legacy");
        gc::shell::windows::PlainFsAdapter realFs;
        gc::testsupport::LogRecorder services;
        services.appData = gc::toolkitFullPath (dir);
        REQUIRE (gc::toolkitFile (services.appData).createDirectory().wasOk());
        REQUIRE (gc::toolkitFile (project::ProjectController::projectsDirectoryFor (services)).createDirectory().wasOk());
        const auto legacyPath = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("ui-grid.gcp")));
        {
            project::ProjectController legacy (realFs, services);
            REQUIRE (legacy.create (legacyPath).ok);
            REQUIRE (legacy.save().ok);
            REQUIRE (legacy.close().ok);
        }
        // A conflicting target blocks the migration (it fails soft); the launch
        // continues on the legacy path rather than stranding the old project.
        REQUIRE (gc::toolkitFile (project::ProjectController::projectPathFor (services, "Project-1"))
                     .createDirectory().wasOk());
        project::ProjectController controller (realFs, services);
        const auto launch = shell::projectLaunchOpen (controller, services, legacyPath);
        REQUIRE (launch.ok);
        CHECK_FALSE (launch.createdNewProject);
        CHECK (launch.projectLogicalPath == legacyPath);
        CHECK (controller.projectName() == "ui-grid");
        CHECK (gc::toolkitFile (legacyPath).existsAsFile());
    }
}

TEST_CASE ("story 37 QA: bucketPeaks aggregates the shell's peak feed into the editor's requested buckets")
{
    const std::vector<gc::ui::SampleEditor::Peak> four { { -0.5f, 0.25f }, { -0.2f, 0.75f }, { -0.1f, 0.4f }, { -0.9f, 0.1f } };
    const auto identity = shell::bucketPeaks (four, 4);
    REQUIRE (identity.size() == 4);
    for (std::size_t i = 0; i < four.size(); ++i)
    {
        CHECK (identity[i].minV == four[i].minV);
        CHECK (identity[i].maxV == four[i].maxV);
    }

    const auto halved = shell::bucketPeaks (four, 2);
    REQUIRE (halved.size() == 2);
    CHECK (halved[0].minV == -0.5f);
    CHECK (halved[0].maxV == 0.75f);
    CHECK (halved[1].minV == -0.9f);
    CHECK (halved[1].maxV == 0.4f);

    CHECK (shell::bucketPeaks (four, 0).empty());
    CHECK (shell::bucketPeaks (std::vector<gc::ui::SampleEditor::Peak> {}, 4).empty());

    const std::vector<gc::core::project::Importer::PeakBucket> importer { { -0.3f, 0.6f }, { -0.1f, 0.2f } };
    const auto mapped = shell::bucketPeaks (importer, 1);
    REQUIRE (mapped.size() == 1);
    CHECK (mapped[0].minV == -0.3f);
    CHECK (mapped[0].maxV == 0.6f);
}

//==============================================================================
// Story 48 (Epic 3 P4, D48-c): the shared in-app remove-track confirmation card
// and the platform picker's pure helpers.
//==============================================================================

TEST_SUITE ("story 48 confirm card")
{
namespace
{
bool docHasTrack (const project::ProjectDoc& doc, std::int64_t id)
{
    for (const auto& track : doc.tracks)
        if (track.id == id)
            return true;
    return false;
}

// A fresh project with one track (id 3) in the doc and in the shell's mirrors.
struct RemoveTrackFixture : gc::test::MainViewFixture
{
    ControllerFixture controller { "story48-remove-track" };
    shell::ShellMirrors mirrors;
    gc::ui::ConfirmCard* card = nullptr;

    RemoveTrackFixture (int width = 1180, int height = 900,
                        const char* scratchName = "story48-remove-track")
        : gc::test::MainViewFixture (width, height), controller (scratchName)
    {
        REQUIRE (controller.controller.undo().push (
            std::make_unique<undo::AddTrackCommand> (gc::testsupport::makeTrack (3, "Bass"))).ok);
        mirrors.tracksMirror = controller.controller.doc().tracks;
        shell::requestRemoveTrackConfirm (view, mirrors, 3);
        card = gc::test::findConfirmCard (view);
        REQUIRE (card != nullptr);
    }

    void tap (const gc::Rect<int>& cell) const
    {
        const gc::Point<float> centre = cell.getCentre().toFloat();
        card->mouseDown (gc::test::makeMouseEvent (*card, centre, 1000));
        card->mouseUp (gc::test::makeMouseEvent (*card, centre, 1001));
    }
};
} // namespace

TEST_CASE ("removeTrackPromptText and removeTrackConfirmKey pin the exact dialog wording")
{
    shell::ShellMirrors mirrors;
    CHECK (gc::String (shell::removeTrackConfirmKey()) == "remove-track");
    CHECK (shell::removeTrackPromptText (mirrors, 3)
           == "Remove track 3? No pads are routed to it.");

    // bank 0 pad 1 -> padId 1; bank 1 pad 2 -> padId 16 + 2 = 18.
    mirrors.programs[1].outputTrackId = 3;
    mirrors.programs[1].layers.push_back ({});
    mirrors.programs[18].outputTrackId = 3;
    mirrors.programs[18].layers.push_back ({});
    CHECK (shell::removeTrackPromptText (mirrors, 3)
           == "Remove track 3? Pads routed to it fall back to Master: bank 0 pad 1, bank 1 pad 2.");

    // A routed program with no layers is not a hit.
    mirrors.programs[1].layers.clear();
    CHECK (shell::removeTrackPromptText (mirrors, 3)
           == "Remove track 3? Pads routed to it fall back to Master: bank 1 pad 2.");
}

TEST_CASE ("story 48: Cancel on the remove-track card closes it and commits nothing")
{
    RemoveTrackFixture f;
    REQUIRE (f.view.confirmOpen());
    CHECK (f.view.openConfirmKey() == "remove-track");
    CHECK (f.card->title() == "Remove track");
    CHECK (f.card->message() == "Remove track 3? No pads are routed to it.");
    CHECK (f.card->confirmLabel() == "Remove");
    CHECK (f.card->cancelLabel() == "Cancel");

    f.tap (f.card->cancelCell());
    CHECK_FALSE (f.view.confirmOpen());
    REQUIRE (f.mainListener.confirmChoices.size() == 1);
    CHECK (f.mainListener.confirmChoices[0].key == "remove-track");
    CHECK_FALSE (f.mainListener.confirmChoices[0].confirmed);

    shell::resolveRemoveTrackConfirm (nullptr, f.mirrors, 3, false);
    CHECK (f.controller.controller.undo().depth() == 1);   // only the AddTrackCommand
    CHECK (docHasTrack (f.controller.controller.doc(), 3));
}

TEST_CASE ("story 48: Remove issues one undoable RemoveTrackCommand and a release outside the pressed cell fires nothing")
{
    RemoveTrackFixture f;
    const auto confirm = f.card->confirmCell();
    const auto cancel = f.card->cancelCell();

    // Press Remove, release over Cancel: no decision, card stays open.
    f.card->mouseDown (gc::test::makeMouseEvent (*f.card, confirm.getCentre().toFloat(), 1000));
    f.card->mouseUp (gc::test::makeMouseEvent (*f.card, cancel.getCentre().toFloat(), 1001));
    CHECK (f.mainListener.confirmChoices.empty());
    CHECK (f.view.confirmOpen());

    // Press and release inside Remove: one (key, true) decision, card closes.
    f.tap (confirm);
    CHECK_FALSE (f.view.confirmOpen());
    REQUIRE (f.mainListener.confirmChoices.size() == 1);
    CHECK (f.mainListener.confirmChoices[0].key == "remove-track");
    CHECK (f.mainListener.confirmChoices[0].confirmed);

    auto command = shell::removeTrackCommandFor (f.mirrors, 3);
    REQUIRE (command != nullptr);
    CHECK (dynamic_cast<undo::RemoveTrackCommand*> (command.get()) != nullptr);
    REQUIRE (f.controller.controller.undo().push (std::move (command)).ok);
    CHECK (f.controller.controller.undo().depth() == 2);
    CHECK_FALSE (docHasTrack (f.controller.controller.doc(), 3));
    REQUIRE (f.controller.controller.undo().undo().ok);
    CHECK (docHasTrack (f.controller.controller.doc(), 3));
}

TEST_CASE ("story 48: the confirmation card covers the pane, strip and tabs, stops above the warning band, and keeps 44 px cells")
{
    RemoveTrackFixture f;
    CHECK (f.view.confirmCardBounds() == f.view.getLocalBounds());

    gc::ui::MainView::TransportState playbackOnly;
    playbackOnly.playbackOnly = true;
    f.view.setTransportState (playbackOnly);
    REQUIRE (f.view.warningVisible());
    CHECK (f.view.confirmCardBounds().getBottom() == f.view.warningBounds().getY());
    CHECK_FALSE (f.view.confirmCardBounds().intersects (f.view.warningBounds()));

    for (const auto& cell : { f.card->confirmCell(), f.card->cancelCell() })
        CHECK (cell.getHeight() >= 44);
    CHECK_FALSE (f.card->confirmCell().intersects (f.card->cancelCell()));

    // Narrow cover width: the two cells stay separated and touch-target sized.
    RemoveTrackFixture narrow (355, 832, "story48-remove-track-narrow");
    for (const auto& cell : { narrow.card->confirmCell(), narrow.card->cancelCell() })
        CHECK (cell.getHeight() >= 44);
    CHECK_FALSE (narrow.card->confirmCell().intersects (narrow.card->cancelCell()));
}

TEST_CASE ("story 48: the card paint tokens, Escape key and overlay tab lock")
{
    if (! gc::Font::systemFontsLoaded())
        REQUIRE (gc::test::installTestFonts());

    RemoveTrackFixture f;
    gc::Image image (f.card->getWidth(), f.card->getHeight());
    gc::Graphics g (image);
    f.card->paint (g);

    const auto confirm = f.card->confirmCell();
    const auto cancel = f.card->cancelCell();
    // Sample near the cell's left edge, away from the centred text glyphs.
    CHECK (image.getPixelAt (confirm.getX() + 4, confirm.getCentreY()).getARGB()
           == gc::ui::PadUiColours::dangerRefusal);
    CHECK (image.getPixelAt (cancel.getX() + 4, cancel.getCentreY()).getARGB()
           == gc::ui::PadUiColours::buttonIdle);

    // Escape cancels with the same key, and the overlay blocks taps on the tab bar.
    const int tabBarH = 48;
    const int cellW = f.view.getWidth() / gc::ui::MainView::tabCount;
    const gc::Point<float> mixTab { (float) (cellW * 2 + cellW / 2), (float) (f.view.getHeight() - tabBarH / 2) };
    f.view.mouseDown (gc::test::makeMouseEvent (f.view, mixTab, 2000));
    CHECK (f.view.getTab() == gc::ui::MainView::Tab::perform);

    CHECK (f.card->keyPressed (gc::Key::escape));
    CHECK_FALSE (f.view.confirmOpen());
    REQUIRE (f.mainListener.confirmChoices.size() == 1);
    CHECK (f.mainListener.confirmChoices[0].key == "remove-track");
    CHECK_FALSE (f.mainListener.confirmChoices[0].confirmed);
}

TEST_CASE ("story 48: splitFilterPatterns and withSuffixIfMissing implement the picker filter and save suffix rules")
{
    const auto patterns = gc::ui::splitFilterPatterns (gc::String ("*.wav;*.aif;*.aiff;*.mp3;*.xpa"));
    REQUIRE (patterns.size() == 5);
    CHECK (patterns[0] == "*.wav");
    CHECK (patterns[1] == "*.aif");
    CHECK (patterns[2] == "*.aiff");
    CHECK (patterns[3] == "*.mp3");
    CHECK (patterns[4] == "*.xpa");

    const auto messy = gc::ui::splitFilterPatterns (gc::String ("  *.wav ; ;  *.gcpat.json  ; "));
    REQUIRE (messy.size() == 2);
    CHECK (messy[0] == "*.wav");
    CHECK (messy[1] == "*.gcpat.json");
    CHECK (gc::ui::splitFilterPatterns (gc::String()).isEmpty());

    CHECK (gc::ui::withSuffixIfMissing ("Pattern-1", ".gcpat") == "Pattern-1.gcpat");
    CHECK (gc::ui::withSuffixIfMissing ("Pattern-1.gcpat", ".gcpat") == "Pattern-1.gcpat");
    CHECK (gc::ui::withSuffixIfMissing ("Pattern-1.GCPAT", ".gcpat") == "Pattern-1.GCPAT");
    CHECK (gc::ui::withSuffixIfMissing ("", ".gcpat").isEmpty());
}
} // TEST_SUITE ("story 48 confirm card")

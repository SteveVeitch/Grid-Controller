// Story 27 (Epic 1 retro A10): headless tests for the shared shell
// orchestration moved from the two shell twins into ui/ShellOrchestration.
// The doctest main lives in PadGridTests.cpp (this TU is a case file for
// gc_ui_tests). Every case pins the EXISTING shell behaviour the extraction
// moved - no new behaviour is invented here.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "ui/ShellOrchestration.h"

namespace
{
namespace engine = gc::core::engine;
namespace shell = gc::ui::shell;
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

// Story 21: recorded note length — the container v11 -> v12 migration, the
// strict v12 step record (pattern + clip), the persisted-history codec, the
// ONE scheduler's length cut, and the recorded-hold conversion. Headless core
// tests: no device, no message loop, no engine thread.
//
// The bit-identity pins are deliberate: a v11 gate of 100 reads as natural and
// a gate of 1..99 keeps its number, so every pre-existing project resolves to
// exactly the same event times and gate frames as before the story.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cstdint>

#include "Constants.h"
#include "PlainFsAdapter.h"
#include "TestSupport.h"
#include "project/AtomicFile.h"
#include "project/Container.h"
#include "project/ProjectDoc.h"
#include "seq/Sequencer.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"
#include "base/String.h"
#include "ToolkitTextBridge.h"

namespace
{
using gc::core::project::ProjectDoc;
using gc::testsupport::scratchDirUnder;

juce::File scratchDir (const char* name)
{
    return scratchDirUnder ("gc-story21-", name);
}

// A complete minimal v11 container with exactly one pattern step whose JSON
// fields are the given gate/length keys. `extra` is spliced into the step
// object so the strict-missing-key cases can delete a field without duplicating
// the whole prologue.
[[nodiscard]] gc::String docJson (int formatVersion, const gc::String& stepKeys,
                                    const gc::String& clips = R"([])",
                                    const gc::String& arrangement = R"([])")
{
    gc::String json = R"({ "format_version": )" + gc::String (formatVersion)
        + R"(, "sample_rate": 48000, "tempo": 120000, "capture_velocity": 90,
               "count_in_bars": 1, "quantise_strength": 100,
               "tracks": [ { "id": 1, "name": "Kick", "level": 1000, "pan": 0, "sends": [], "inserts": [] } ],
               "master": { "level": 1000, "inserts": [ { "slot": 0, "type": 0, "params": [0,0,0,0] },
                                                        { "slot": 1, "type": 0, "params": [0,0,0,0] } ] },
               "assets": [ { "hash": "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" } ],
               "pads": [],
               "patterns": { "length": 16, "swing": 50, "seed": 1, "steps": [ )" + stepKeys + R"( ] },
               "clips": )" + clips + R"(, "arrangement": )" + arrangement + R"(, "regions": [],
               "bank_names": ["", "", "", "", "", "", "", ""] })";
    return json;
}

// The mandatory fields of a v7+ step record, with the caller's length/gate
// key(s) appended.
[[nodiscard]] gc::String stepJson (const gc::String& lengthKey, int pad = 0, int step = 0)
{
    return gc::String (R"({ "bank": 0, "pad": )") + gc::String (pad)
        + R"(, "step": )" + gc::String (step) + R"(, "on": 1, "velocity": 90,
                             "probability": 100, "ratchet": 1)" + (lengthKey.isEmpty() ? gc::String() : ", " + lengthKey)
        + R"(, "offset": 0, "note": -1 })";
}

[[nodiscard]] gc::core::project::PatternStep makeStep (int length, int stepIndex = 0)
{
    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = stepIndex;
    step.on = 1;
    step.velocity = 90;
    step.length = length;
    return step;
}

[[nodiscard]] bool saveAndLoad (gc::shell::windows::PlainFsAdapter& fs, const juce::File& file,
                                const ProjectDoc& doc, ProjectDoc& out, gc::String& reason)
{
    return gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok
        && gc::core::project::Container::load (fs, gc::toolkitFullPath (file), out, nullptr, reason).ok;
}

// An AUTHENTIC v11 clip fixture: the clip's step carries a legacy gate key,
// proving clipFromVar threads the container version through to the step codec.
[[nodiscard]] gc::String clipJson()
{
    return R"([ { "id": 1, "trackId": 1, "name": "Clip 1", "lengthBars": 2, "follow": 0,
                  "pads": [0], "steps": [ { "bank": 0, "pad": 0, "step": 0, "on": 1, "velocity": 90,
                                           "probability": 100, "ratchet": 1, "gate": 100, "offset": 0,
                                           "note": -1 } ] } ])";
}
} // namespace

TEST_CASE ("story 21: the v11 to v12 migration maps gate 100 to natural and gate g to the same cut point")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v11-step-migration");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // Four steps at four legacy gate values in ONE v11 file.
    const auto v11 = docJson (11,
        stepJson (R"("gate": 100)", 0, 0) + ", " + stepJson (R"("gate": 1)", 0, 1)
        + ", " + stepJson (R"("gate": 50)", 0, 2) + ", " + stepJson (R"("gate": 99)", 0, 3));
    REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), v11).ok);

    ProjectDoc doc;
    gc::String reason;
    INFO (reason);
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
    REQUIRE (doc.pattern.steps.size() == 4);
    CHECK (doc.formatVersion == 11);
    CHECK (doc.pattern.steps[0].length == gc::core::kStepLengthNatural);
    CHECK (doc.pattern.steps[1].length == 1);
    CHECK (doc.pattern.steps[2].length == 50);
    CHECK (doc.pattern.steps[3].length == 99);

    // The next save stamps 12, writes "length" and never "gate"; reloading is
    // an exact doc equality (the migrated lengths are the persisted truth).
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);
    const auto savedBytes = gc::testsupport::readFileBytes (fs, gc::toolkitFullPath (file));
    const gc::String saved = gc::String::fromUTF8 (savedBytes.data(), (int) savedBytes.size());
    CHECK (saved.contains ("\"length\""));
    CHECK_FALSE (saved.contains ("\"gate\""));
    ProjectDoc reloaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), reloaded, nullptr, reason).ok);
    CHECK (reloaded.formatVersion == gc::core::project::kCurrentFormatVersion);
    CHECK (reloaded == doc);
    dir.deleteRecursively();
}

TEST_CASE ("story 21: a v12 container round-trips step lengths exactly - zero is natural, 6400 is the cap")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v12-step-roundtrip");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    int stepIndex = 0;
    for (int length : { 0, 1, 100, 250, gc::core::kMaxStepLengthPercent })
        doc.pattern.steps.push_back (makeStep (length, stepIndex++));
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, nullptr).ok);

    ProjectDoc loaded;
    gc::String reason;
    INFO (reason);
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    REQUIRE (loaded.pattern.steps.size() == doc.pattern.steps.size());
    for (std::size_t i = 0; i < loaded.pattern.steps.size(); ++i)
        CHECK (loaded.pattern.steps[i].length == doc.pattern.steps[i].length);

    // A fresh document defaults to natural.
    ProjectDoc fresh;
    CHECK (fresh.pattern.steps.empty());
    CHECK (makeStep (0).length == gc::core::kStepLengthNatural);
    dir.deleteRecursively();
}

TEST_CASE ("story 21: the strict v12 step record requires an integer length; the retired gate key is optional and legacy values migrate")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("v12-strict-step");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    const auto tryLoad = [&] (const gc::String& json, gc::String& reason)
    {
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), json).ok);
        ProjectDoc doc;
        return gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok;
    };
    gc::String reason;

    // 1. A v12 step with no length and no gate is refused naming the field.
    CHECK_FALSE (tryLoad (docJson (12, stepJson ("")), reason));
    CHECK (reason.contains ("pattern step record lacks the integer 'length' field"));
    CHECK (reason.contains ("bad pattern step entry"));

    // 1b. QA-1: a v12 step carrying ONLY the retired gate key refuses too — the
    // migration is a PRE-v12 rule and must not silently rescue a v12 gap.
    CHECK_FALSE (tryLoad (docJson (12, stepJson (R"("gate": 100)")), reason));
    CHECK (reason.contains ("pattern step record lacks the integer 'length' field"));
    CHECK_FALSE (tryLoad (docJson (12, stepJson (R"("gate": 50)")), reason));
    CHECK (reason.contains ("pattern step record lacks the integer 'length' field"));

    // 2. A non-integer length is refused.
    CHECK_FALSE (tryLoad (docJson (12, stepJson (R"("length": "x")")), reason));
    CHECK (reason.contains ("'length' is not an integer"));

    // 3. An out-of-range length is refused by the ONE validator.
    CHECK_FALSE (tryLoad (docJson (12, stepJson (R"("length": 6401)")), reason));
    CHECK (reason.contains ("pattern step length 6401 is outside 0..6400"));

    // 4. A v12 step carrying BOTH keys reads length and ignores an integer gate.
    ProjectDoc both;
    REQUIRE (tryLoad (docJson (12, stepJson (R"("length": 70, "gate": 100)")), reason));
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), both, nullptr, reason).ok);
    REQUIRE (both.pattern.steps.size() == 1);
    CHECK (both.pattern.steps[0].length == 70);

    // 5. A non-integer gate is still refused even beside a valid length.
    CHECK_FALSE (tryLoad (docJson (12, stepJson (R"("length": 70, "gate": "x")")), reason));
    CHECK (reason.contains ("'gate' is not an integer"));

    // 6. A v11 step with a gate migrates via D2.
    ProjectDoc legacy;
    REQUIRE (tryLoad (docJson (11, stepJson (R"("gate": 100)")), reason));
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), legacy, nullptr, reason).ok);
    REQUIRE (legacy.pattern.steps.size() == 1);
    CHECK (legacy.pattern.steps[0].length == gc::core::kStepLengthNatural);

    dir.deleteRecursively();
}

TEST_CASE ("story 21: a legacy gate outside 1..100 still refuses naming the field")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("legacy-gate-range");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    for (int bad : { 0, 101, 500 })
    {
        const auto json = docJson (11, stepJson (R"("gate": )" + gc::String (bad)));
        REQUIRE (gc::core::project::writeAtomically (fs, gc::toolkitFullPath (file), json).ok);
        ProjectDoc doc;
        gc::String reason;
        CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), doc, nullptr, reason).ok);
        CHECK (reason.contains ("pattern step gate " + gc::String (bad)));
        CHECK (reason.contains ("is outside 1..100"));
    }
    dir.deleteRecursively();
}

TEST_CASE ("story 21: clip steps thread the container version - a v11 clip with gate keys loads, a v12 clip step requires length")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("clip-step-version");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    // A v11 clip with the retired gate key still loads (R2's regression pin).
    REQUIRE (gc::core::project::writeAtomically (
                 fs, gc::toolkitFullPath (file), docJson (11, stepJson (R"("gate": 100)"), clipJson())).ok);
    ProjectDoc loaded;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, nullptr, reason).ok);
    REQUIRE (loaded.clips.size() == 1);
    REQUIRE (loaded.clips[0].steps.size() == 1);
    CHECK (loaded.clips[0].steps[0].length == gc::core::kStepLengthNatural);

    // A v12 clip step missing length refuses with the compound prefix.
    const auto v12Clip = clipJson().replace (R"("gate": 100)", R"("marker": 100)");
    REQUIRE (gc::core::project::writeAtomically (
                 fs, gc::toolkitFullPath (file), docJson (12, stepJson (R"("length": 0)"), v12Clip)).ok);
    ProjectDoc refused;
    CHECK_FALSE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), refused, nullptr, reason).ok);
    CHECK (reason.contains ("bad clip entry: bad clip step entry"));
    CHECK (reason.contains ("'length'"));

    dir.deleteRecursively();
}

TEST_CASE ("story 21: the persisted history reads pre-v12 step records through the gate migration and new records through length")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("step-length-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

    ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    const auto authored = makeStep (50);
    REQUIRE (stack.push (std::make_unique<gc::core::undo::SetStepCommand> (
                 0, 0, 0, gc::core::undo::SetStepCommand::Slot {},
                 gc::core::undo::SetStepCommand::Slot { true, authored })).ok);
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);

    // The saved record uses the new key and rebuilds exactly.
    juce::var history;
    gc::String reason;
    ProjectDoc loaded;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, &history, reason).ok);
    gc::core::undo::UndoStack restored (loaded);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == 1);
    REQUIRE (restored.undo().ok);
    CHECK (loaded.pattern.steps.empty());
    REQUIRE (restored.redo().ok);
    REQUIRE (loaded.pattern.steps.size() == 1);
    CHECK (loaded.pattern.steps[0].length == 50);

    // A hand-built legacy record with a gate key (50 -> length 50) rebuilds
    // through the migration and applies against a migrated doc (undo is exact).
    auto* record = new juce::DynamicObject();
    record->setProperty ("bank", 0);
    record->setProperty ("pad", 0);
    record->setProperty ("step", 0);
    // The record's step object must be a real JSON object, not the whole doc
    // fixture — build it from the codec then swap in the legacy gate key.
    // The owning var stays alive: getDynamicObject() on a temporary dangles.
    juce::var legacyVar = gc::core::project::patternStepToVar (makeStep (gc::core::kStepLengthNatural));
    auto* legacyStep = legacyVar.getDynamicObject();
    REQUIRE (legacyStep != nullptr);
    legacyStep->removeProperty ("length");
    legacyStep->setProperty ("gate", 50);
    record->setProperty ("after", legacyVar);
    gc::core::undo::CommandPair pair;
    REQUIRE (gc::core::undo::makeCommandPairFromRecord ("setStep", juce::var (record), pair, reason));
    ProjectDoc replay;
    INFO (reason);
    REQUIRE (pair.forward->apply (replay, reason) != nullptr);
    REQUIRE (replay.pattern.steps.size() == 1);
    CHECK (replay.pattern.steps[0].length == 50);
    REQUIRE (pair.inverse->apply (replay, reason) != nullptr);
    CHECK (replay.pattern.steps.empty());

    dir.deleteRecursively();
}

TEST_CASE ("story 21: resolveWindow cuts a length-g step at the pre-story-21 gate point for g=1..99 at 20, 120, 174 and 300 BPM")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::ResolvedWindow;
    using gc::core::seq::resolveWindow;
    using gc::core::seq::sixteenthTime;

    constexpr int rateHz = 48000;
    for (int tempo : { 20000, 120000, 174000, 300000 })
        for (int g : { 1, 25, 50, 99 })
        {
            gc::core::project::Pattern pattern;
            pattern.length = 16;
            pattern.swing = 50;
            auto step = makeStep (g);
            step.step = 2;
            pattern.steps.push_back (step);

            ResolveInput input;
            input.pattern = &pattern;
            input.rateHz = rateHz;
            input.tempoMilliBpm = tempo;
            input.firstSixteenth = 0;
            input.horizonSixteenth = 16;
            ResolvedWindow window;
            resolveWindow (input, window);
            REQUIRE_FALSE (window.refused);
            REQUIRE (window.count == 1);

            const std::int64_t span = sixteenthTime (rateHz, tempo, 3) - sixteenthTime (rateHz, tempo, 2);
            CHECK (window.events[0].transportTime == sixteenthTime (rateHz, tempo, 2));
            CHECK (window.events[0].gateFrames
                   == std::max<std::int64_t> (1, (std::int64_t) g * span / 100));

            // Natural (0) cuts nothing.
            pattern.steps[0].length = gc::core::kStepLengthNatural;
            resolveWindow (input, window);
            REQUIRE (window.count == 1);
            CHECK (window.events[0].gateFrames == 0);
        }
}

TEST_CASE ("story 21: a length past one 16th resolves to a cut end across the pass boundary and the cut belongs to its own event")
{
    using gc::core::seq::ResolveInput;
    using gc::core::seq::ResolvedWindow;
    using gc::core::seq::resolveWindow;
    using gc::core::seq::sixteenthTime;

    constexpr int rateHz = 48000;
    gc::core::project::Pattern pattern;
    pattern.length = 16;   // a pass is 16 sixteenths
    pattern.swing = 50;
    auto step = makeStep (400);   // four 16ths: sounds past slot 15 into the next pass
    step.step = 12;
    pattern.steps.push_back (step);

    ResolveInput input;
    input.pattern = &pattern;
    input.rateHz = rateHz;
    input.tempoMilliBpm = 120000;
    input.firstSixteenth = 0;
    input.horizonSixteenth = 32;   // two passes
    ResolvedWindow window;
    resolveWindow (input, window);
    REQUIRE_FALSE (window.refused);
    REQUIRE (window.count == 2);   // one event per pass at slot 12

    const std::int64_t span = sixteenthTime (rateHz, 120000, 13) - sixteenthTime (rateHz, 120000, 12);
    for (int i = 0; i < 2; ++i)
    {
        CHECK (window.events[i].transportTime == sixteenthTime (rateHz, 120000, 12 + 16 * i));
        CHECK (window.events[i].gateFrames == 4 * span);
    }
    // No event or cut lands at the next pass's slot 0: the cut rides the event.
    for (int i = 0; i < window.count; ++i)
        CHECK (window.events[i].transportTime != sixteenthTime (rateHz, 120000, 16));
}

TEST_CASE ("story 21: lengthPercentForHold rounds to the nearest percent of a 16th, floors at 1 and clamps at the cap")
{
    using gc::core::seq::lengthPercentForHold;
    // At 120 BPM a 16th is 6000 samples.
    CHECK (lengthPercentForHold (15000, 48000, 120000) == 250);
    CHECK (lengthPercentForHold (3000, 48000, 120000) == 50);
    CHECK (lengthPercentForHold (1, 48000, 120000) == 1);
    CHECK (lengthPercentForHold (0, 48000, 120000) == gc::core::kStepLengthNatural);
    CHECK (lengthPercentForHold (-1, 48000, 120000) == gc::core::kStepLengthNatural);
    CHECK (lengthPercentForHold ((std::int64_t) 48000 * 60 * 10, 48000, 120000)
           == gc::core::kMaxStepLengthPercent);
    CHECK (lengthPercentForHold (3000, 48000, 0) == gc::core::kStepLengthNatural);
}

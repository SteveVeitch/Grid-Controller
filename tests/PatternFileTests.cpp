// Story 38 core tests (Epic 2 W5): the portable pattern file format - strict
// ASCII JSON round trip, table-driven refusals naming the field, duplicate
// (pad, step, note), non-ASCII refusal, the size cap and an empty step list.
// No audio device, no shell, no platform code.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "Constants.h"
#include "PlainFsAdapter.h"
#include "TestSupport.h"
#include "project/PatternFile.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"
#include "base/String.h"
#include "ToolkitTextBridge.h"

namespace
{
namespace project = gc::core::project;

juce::File scratchDir (const char* name)
{
    return gc::testsupport::scratchDirUnder ("gc-story38-", name);
}

project::PatternFileStep makeStep (int pad, int step, int note = gc::core::kNoteUnset,
                                   int velocity = 90, int on = 1)
{
    project::PatternFileStep s;
    s.pad = pad;
    s.step = step;
    s.note = note;
    s.velocity = velocity;
    s.on = on;
    return s;
}

project::PatternFileData makeData()
{
    project::PatternFileData data;
    data.name = "Pattern-1";
    data.length = 32;
    data.swing = 58;
    for (int i = 0; i < 16; ++i)
        data.padRoles[i] = i == 0 ? "kick" : (i == 1 ? "snare" : "");
    data.steps.push_back (makeStep (0, 4));
    auto melodic = makeStep (5, 15, 60, 120, 0);
    melodic.offset = -12;
    melodic.probability = 75;
    melodic.ratchet = 2;
    melodic.length = 88;
    data.steps.push_back (melodic);
    return data;
}
} // namespace

TEST_CASE ("story 38: a serialised file parses back to the same data")
{
    const auto data = makeData();
    const gc::String text = project::PatternFile::serialisePatternFile (data);
    for (const unsigned char c : std::string (text.toRawUTF8()))
        CHECK (c <= 0x7F);

    project::PatternFileData parsed;
    gc::String reason;
    REQUIRE (project::PatternFile::parsePatternFile (text, parsed, reason));
    CHECK (parsed == data);
    CHECK (parsed.steps.size() == 2);
    CHECK (parsed.steps[1].offset == -12);

    // The file write/read round trip is atomic and returns the same data.
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("round-trip");
    const auto file = dir.getChildFile (gc::toolkitText ("Pattern-1.gcpat"));
    REQUIRE (project::PatternFile::writePatternFile (fs, gc::toolkitFullPath (file), data).ok);
    CHECK_FALSE (gc::toolkitFile (gc::toolkitFullPath (file) + ".tmp").exists());

    project::PatternFileData readBack;
    REQUIRE (project::PatternFile::readPatternFile (fs, gc::toolkitFullPath (file), readBack, reason).ok);
    CHECK (readBack == data);

    dir.deleteRecursively();
}

TEST_CASE ("story 38: every missing, unknown and out-of-range key refuses naming the field")
{
    const auto base = makeData();
    struct Row
    {
        const char* name;
        std::function<void (juce::var&)> mutate;
        const char* field;
    };

    std::vector<Row> rows;
    auto rootMutate = [&rows] (const char* name, std::function<void (juce::DynamicObject*)> fn, const char* field)
    {
        rows.push_back (Row { name, [fn] (juce::var& root)
        {
            auto* object = root.getDynamicObject();
            REQUIRE (object != nullptr);
            fn (object);
        }, field });
    };
    auto stepMutate = [&rows] (const char* name, std::function<void (juce::DynamicObject*)> fn, const char* field)
    {
        rows.push_back (Row { name, [fn] (juce::var& root)
        {
            auto* object = root.getDynamicObject();
            REQUIRE (object != nullptr);
            auto* steps = object->getProperty ("steps").getArray();
            REQUIRE (steps != nullptr);
            auto* step = steps->getReference (0).getDynamicObject();
            REQUIRE (step != nullptr);
            fn (step);
        }, field });
    };

    // Top-level missing, unknown and out-of-range fields.
    rootMutate ("missing format", [] (juce::DynamicObject* o) { o->removeProperty ("format"); }, "format");
    rootMutate ("wrong format", [] (juce::DynamicObject* o) { o->setProperty ("format", "other"); }, "format");
    rootMutate ("missing format_version", [] (juce::DynamicObject* o) { o->removeProperty ("format_version"); }, "format_version");
    rootMutate ("unsupported format_version", [] (juce::DynamicObject* o) { o->setProperty ("format_version", 2); }, "format_version");
    rootMutate ("missing name", [] (juce::DynamicObject* o) { o->removeProperty ("name"); }, "name");
    rootMutate ("name too long", [] (juce::DynamicObject* o) { o->setProperty ("name", gc::toolkitText (gc::String::repeatedString ("a", gc::core::kMaxPatternFileNameChars + 1))); }, "name");
    rootMutate ("missing length", [] (juce::DynamicObject* o) { o->removeProperty ("length"); }, "length");
    rootMutate ("length too low", [] (juce::DynamicObject* o) { o->setProperty ("length", 0); }, "length");
    rootMutate ("length too high", [] (juce::DynamicObject* o) { o->setProperty ("length", gc::core::kMaxPatternLength + 1); }, "length");
    rootMutate ("missing swing", [] (juce::DynamicObject* o) { o->removeProperty ("swing"); }, "swing");
    rootMutate ("swing too low", [] (juce::DynamicObject* o) { o->setProperty ("swing", 49); }, "swing");
    rootMutate ("swing too high", [] (juce::DynamicObject* o) { o->setProperty ("swing", 101); }, "swing");
    rootMutate ("unknown top key", [] (juce::DynamicObject* o) { o->setProperty ("tempo", 120000); }, "tempo");
    rootMutate ("missing pad_roles", [] (juce::DynamicObject* o) { o->removeProperty ("pad_roles"); }, "pad_roles");
    rootMutate ("pad_roles wrong count", [] (juce::DynamicObject* o)
    {
        auto* roles = o->getProperty ("pad_roles").getArray();
        REQUIRE (roles != nullptr);
        roles->remove (15);
    }, "pad_roles");
    rootMutate ("pad_roles entry too long", [] (juce::DynamicObject* o)
    {
        auto* roles = o->getProperty ("pad_roles").getArray();
        REQUIRE (roles != nullptr);
        roles->set (0, gc::toolkitText (gc::String::repeatedString ("r", gc::core::kMaxPatternFilePadRoleChars + 1)));
    }, "pad_roles");
    rootMutate ("pad_roles entry not a string", [] (juce::DynamicObject* o)
    {
        auto* roles = o->getProperty ("pad_roles").getArray();
        REQUIRE (roles != nullptr);
        roles->set (0, 12);
    }, "pad_roles");
    rootMutate ("missing steps", [] (juce::DynamicObject* o) { o->removeProperty ("steps"); }, "steps");
    rootMutate ("steps not an array", [] (juce::DynamicObject* o) { o->setProperty ("steps", "none"); }, "steps");
    rootMutate ("step not an object", [] (juce::DynamicObject* o) { o->setProperty ("steps", juce::Array<juce::var> { juce::var (7) }); }, "step");

    // Per-step missing keys.
    for (const char* key : { "pad", "step", "note", "velocity", "offset", "probability", "ratchet", "length", "on" })
    {
        const gc::String field (key);
        rows.push_back (Row { "missing step field", [field] (juce::var& root)
        {
            auto* object = root.getDynamicObject();
            REQUIRE (object != nullptr);
            auto* steps = object->getProperty ("steps").getArray();
            REQUIRE (steps != nullptr);
            auto* step = steps->getReference (0).getDynamicObject();
            REQUIRE (step != nullptr);
            step->removeProperty (juce::Identifier (gc::toolkitText (field)));
        }, key });
    }

    // Per-step out-of-range and unknown fields.
    stepMutate ("step pad out of range", [] (juce::DynamicObject* o) { o->setProperty ("pad", 16); }, "pad");
    stepMutate ("step index out of range", [] (juce::DynamicObject* o) { o->setProperty ("step", gc::core::kMaxPatternLength); }, "step");
    stepMutate ("step note out of range", [] (juce::DynamicObject* o) { o->setProperty ("note", 128); }, "note");
    stepMutate ("step velocity low", [] (juce::DynamicObject* o) { o->setProperty ("velocity", 0); }, "velocity");
    stepMutate ("step velocity high", [] (juce::DynamicObject* o) { o->setProperty ("velocity", 128); }, "velocity");
    stepMutate ("step offset out of range", [] (juce::DynamicObject* o) { o->setProperty ("offset", (long long) (gc::core::kMaxStepOffsetAbsSamples + 1)); }, "offset");
    stepMutate ("step probability high", [] (juce::DynamicObject* o) { o->setProperty ("probability", 101); }, "probability");
    stepMutate ("step ratchet high", [] (juce::DynamicObject* o) { o->setProperty ("ratchet", gc::core::kMaxRatchet + 1); }, "ratchet");
    stepMutate ("step length high", [] (juce::DynamicObject* o) { o->setProperty ("length", gc::core::kMaxStepLengthPercent + 1); }, "length");
    stepMutate ("step on out of range", [] (juce::DynamicObject* o) { o->setProperty ("on", 2); }, "on");
    stepMutate ("step unknown key", [] (juce::DynamicObject* o) { o->setProperty ("bank", 1); }, "bank");

    for (const auto& row : rows)
    {
        juce::var root = juce::JSON::parse (gc::toolkitText (project::PatternFile::serialisePatternFile (base)));
        REQUIRE (root.getDynamicObject() != nullptr);
        row.mutate (root);
        const gc::String text = gc::fromToolkitText (juce::JSON::toString (root, false));

        project::PatternFileData parsed;
        gc::String reason;
        INFO (row.name);
        CHECK_FALSE (project::PatternFile::parsePatternFile (text, parsed, reason));
        CHECK (reason.contains (row.field));
    }
}

TEST_CASE ("story 38: a duplicate (pad, step, note) refuses")
{
    auto data = makeData();
    data.steps.clear();
    data.steps.push_back (makeStep (3, 7));
    data.steps.push_back (makeStep (3, 7, gc::core::kNoteUnset, 120));   // same pad/step/note

    project::PatternFileData parsed;
    gc::String reason;
    CHECK_FALSE (project::PatternFile::parsePatternFile (project::PatternFile::serialisePatternFile (data), parsed, reason));
    CHECK (reason.contains ("duplicate"));

    // Same pad/step with a different note (a chord) is legal.
    auto chord = makeData();
    chord.steps.clear();
    chord.steps.push_back (makeStep (3, 7, gc::core::kNoteUnset));
    chord.steps.push_back (makeStep (3, 7, 60));
    REQUIRE (project::PatternFile::parsePatternFile (project::PatternFile::serialisePatternFile (chord), parsed, reason));
    CHECK (parsed.steps.size() == 2);
}

TEST_CASE ("story 38: non-ASCII bytes refuse")
{
    const auto base = makeData();
    const gc::String asciiText = project::PatternFile::serialisePatternFile (base);
    const gc::String nonAscii = asciiText.replace ("\"Pattern-1\"",
                                                     "\"" + gc::String::fromUTF8 ("Caf\xC3\xA9") + "\"");

    project::PatternFileData parsed;
    gc::String reason;
    CHECK_FALSE (project::PatternFile::parsePatternFile (nonAscii, parsed, reason));
    CHECK (reason.contains ("non-ASCII"));
}

TEST_CASE ("story 38: a file above the size cap refuses before it is read")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("cap");
    const auto file = dir.getChildFile (gc::toolkitText ("huge.gcpat"));

    // A file one byte past the cap, containing no JSON at all: the refusal is
    // the cap guard, not a parse error.
    const std::string bytes (gc::core::kMaxPatternFileBytes + 1, 'x');
    REQUIRE (gc::testsupport::writeFileBytes (fs, gc::toolkitFullPath (file), bytes.data(), bytes.size()));

    project::PatternFileData parsed;
    gc::String reason;
    const auto status = project::PatternFile::readPatternFile (fs, gc::toolkitFullPath (file), parsed, reason);
    CHECK_FALSE (status.ok);
    CHECK (reason.contains ("load guard"));

    // parsePatternFile defends the same cap on an in-memory text.
    const gc::String big = gc::String::repeatedString ("x", (int) gc::core::kMaxPatternFileBytes + 1);
    CHECK_FALSE (project::PatternFile::parsePatternFile (big, parsed, reason));
    CHECK (reason.contains ("cap"));

    dir.deleteRecursively();
}

TEST_CASE ("story 38: a file's steps build a command that the core accepts")
{
    // End to end from file text: text -> parse -> ImportPatternCommand -> core.
    auto data = makeData();
    data.length = 16;
    data.swing = 62;
    data.steps.clear();
    data.steps.push_back (makeStep (2, 0, gc::core::kNoteUnset, 100));
    data.steps.push_back (makeStep (2, 8, gc::core::kNoteUnset, 80));
    data.steps.push_back (makeStep (4, 12, 63, 110));
    data.steps.back().length = 250;

    const gc::String text = project::PatternFile::serialisePatternFile (data);
    project::PatternFileData parsed;
    gc::String reason;
    REQUIRE (project::PatternFile::parsePatternFile (text, parsed, reason));

    project::ProjectDoc doc;
    gc::core::undo::UndoStack stack (doc);
    const auto original = doc;
    const auto pushed = stack.push (std::make_unique<gc::core::undo::ImportPatternCommand> (2, parsed));
    REQUIRE (pushed.ok);

    CHECK (doc.pattern.length == 16);
    CHECK (doc.pattern.swing == 62);
    REQUIRE (doc.pattern.steps.size() == 3);
    for (const auto& step : doc.pattern.steps)
    {
        CHECK (step.bank == 2);
        CHECK (project::isValidPatternStep (step, reason));
    }
    CHECK (doc.pattern.steps[1] == parsed.steps[1].toPatternStep (2));
    CHECK (doc.pattern.steps[2].note == 63);
    CHECK (doc.pattern.steps[2].length == 250);

    REQUIRE (stack.undo().ok);
    CHECK (doc == original);
    REQUIRE (stack.redo().ok);
    CHECK (doc.pattern.steps.size() == 3);
}

TEST_CASE ("story 38: an empty step list is a valid file")
{
    project::PatternFileData data;
    data.name = "Empty";
    data.length = 16;
    data.swing = 50;

    const gc::String text = project::PatternFile::serialisePatternFile (data);
    project::PatternFileData parsed;
    parsed.steps.push_back (makeStep (0, 0));   // proves the parse clears prior state
    gc::String reason;
    REQUIRE (project::PatternFile::parsePatternFile (text, parsed, reason));
    CHECK (parsed.steps.empty());
    CHECK (parsed == data);
}

TEST_CASE ("story 38 QA: the writer refuses data the parser would refuse (one strict rule)")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("writer-validation");
    const auto file = gc::toolkitFullPath (dir.getChildFile (gc::toolkitText ("out.gcpat")));

    auto refused = [&] (const project::PatternFileData& bad, const char* expected)
    {
        const auto status = project::PatternFile::writePatternFile (fs, file, bad);
        INFO (expected);
        CHECK_FALSE (status.ok);
        CHECK (status.reason.contains (expected));
        CHECK_FALSE (gc::toolkitFile (file).existsAsFile());
    };

    auto badName = makeData();
    badName.name = "bad name";
    refused (badName, "name");
    auto emptyName = makeData();
    emptyName.name = "";
    refused (emptyName, "name");
    auto badLength = makeData();
    badLength.length = 0;
    refused (badLength, "length");
    auto badStep = makeData();
    badStep.steps[0].velocity = 0;
    refused (badStep, "step 0");
    auto duplicate = makeData();
    duplicate.steps.push_back (duplicate.steps[0]);
    refused (duplicate, "duplicate");
    auto tooMany = makeData();
    tooMany.steps.clear();
    for (int i = 0; i < gc::core::kMaxPatternSteps + 1; ++i)
        tooMany.steps.push_back (makeStep (0, i % gc::core::kMaxPatternLength, i / gc::core::kMaxPatternLength));
    refused (tooMany, "budget");

    // The strict parser applies the same name rule.
    auto badNameText = project::PatternFile::serialisePatternFile (badName);
    project::PatternFileData parsed;
    gc::String reason;
    CHECK_FALSE (project::PatternFile::parsePatternFile (badNameText, parsed, reason));
    CHECK (reason.contains ("name"));
}

// Story 20 core tests: the 13 genre/subgenre presets (one table, one role
// matcher, one step builder), the ONE undoable ApplyStepPresetCommand (inverse
// diff, pre-state verification, all-or-nothing budget, exact undo/redo), the
// persisted-history factory, and the save/reload round trip with no version
// bump. No audio device, no shell, no platform code — the doctest main lives in
// PadGridTests.cpp (this TU is an additional case file for gc_core_tests).

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <utility>
#include <vector>

#include "Constants.h"
#include "PlainFsAdapter.h"
#include "TestSupport.h"
#include "project/Container.h"
#include "project/ProjectDoc.h"
#include "seq/StepPresets.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"

namespace
{
namespace seq = gc::core::seq;
namespace project = gc::core::project;
namespace undo = gc::core::undo;

using project::PatternStep;
using project::ProjectDoc;
using seq::StepPresetRole;

// A unique scratch directory per test (the ProjectTests precedent).
juce::File scratchDir (const char* name)
{
    return gc::testsupport::scratchDirUnder ("gc-story20-", name);
}

// A full 7-role mapping where role r maps to pad r (all eligible).
[[nodiscard]] seq::RoleMapping fullMapping()
{
    seq::RoleMapping m;
    for (int r = 0; r < seq::kStepPresetRoleCount; ++r)
        m.pad[(std::size_t) r] = r;
    return m;
}

// Add a drum record to the doc with a SetStepCommand (AD-10 — every doc
// mutation goes through the stack, even in a test fixture).
void addDrumStep (ProjectDoc& doc, undo::UndoStack& stack, int bank, int pad, int step, int velocity = 90)
{
    PatternStep s;
    s.bank = bank;
    s.pad = pad;
    s.step = step;
    s.on = 1;
    s.velocity = velocity;
    REQUIRE (stack.push (std::make_unique<undo::SetStepCommand> (
                 bank, pad, step,
                 undo::SetStepCommand::Slot {},
                 undo::SetStepCommand::Slot { true, s })).ok);
    (void) doc;
}
} // namespace

//==============================================================================
// 1. The table's build gate + the frozen labels/ranges.
//==============================================================================

TEST_CASE ("story 20: the preset table is well-formed - 13 unique ids and ASCII labels inside every persisted range")
{
    CHECK (seq::kStepPresetCount == 13);
    CHECK (seq::kStepPresets.size() == 13);
    CHECK (seq::stepPresetTableWellFormed());
    for (int i = 0; i < seq::kStepPresetCount; ++i)
    {
        const auto& p = seq::kStepPresets[(std::size_t) i];
        CHECK (p.id == i);
        CHECK (p.nativeMilliBpm >= gc::core::kTempoControlMinMilliBpm);
        CHECK (p.nativeMilliBpm <= gc::core::kTempoControlMaxMilliBpm);
        for (const char* c = p.label; *c != 0; ++c)
        {
            CHECK (*c >= 32);
            CHECK (*c <= 126);
        }
        for (const char* c = p.subgenre; *c != 0; ++c)
        {
            CHECK (*c >= 32);
            CHECK (*c <= 126);
        }
    }
    CHECK (std::strcmp (seq::kStepPresets[0].label, "Drum & Bass - Liquid") == 0);
    CHECK (std::strcmp (seq::kStepPresets[12].label, "Hardstyle - Gabba") == 0);
}

//==============================================================================
// 2. The frozen skeleton row by row (counts from the table's composition).
//==============================================================================

TEST_CASE ("story 20: the preset table matches the frozen story skeleton row by row")
{
    struct Row { int bpm; int swing; int count; };
    constexpr std::array<Row, 13> expected {{
        { 174000, 50, 23 }, { 165000, 52, 26 }, { 174000, 50, 22 },
        { 174000, 50, 25 }, { 174000, 50, 23 }, { 87000, 50, 12 },
        { 122000, 54, 18 }, { 126000, 52, 28 }, { 120000, 56, 14 },
        { 150000, 50, 27 }, { 155000, 50, 26 }, { 175000, 50, 27 },
        { 190000, 50, 22 }
    }};
    for (int i = 0; i < seq::kStepPresetCount; ++i)
    {
        const auto& p = seq::kStepPresets[(std::size_t) i];
        CHECK (p.nativeMilliBpm == expected[(std::size_t) i].bpm);
        CHECK (p.swing == expected[(std::size_t) i].swing);
        CHECK (p.length == 16);
        CHECK (p.stepCount == expected[(std::size_t) i].count);
    }

    // Spot checks across the families.
    const auto& liquid = seq::kStepPresets[0];
    CHECK (seq::ps (0, StepPresetRole::kick, 122) == liquid.steps[0]);
    CHECK (seq::ps (10, StepPresetRole::kick, 112) == liquid.steps[1]);
    CHECK (seq::ps (7, StepPresetRole::snare, 45, 60) == liquid.steps[4]);
    CHECK (seq::ps (0, StepPresetRole::closedHat, 92, 45) == liquid.steps[6]);
    CHECK (seq::ps (1, StepPresetRole::closedHat, 78, 45) == liquid.steps[7]);

    const auto& halftime = seq::kStepPresets[5];
    for (int i = 0; i < 10; ++i)   // the eight hats start at step 4 (indices 3..10)
        if (halftime.steps[(std::size_t) i].role == StepPresetRole::closedHat)
            CHECK (halftime.steps[(std::size_t) i].step % 2 == 0);

    const auto& deep = seq::kStepPresets[6];
    bool sawPerc70 = false;
    for (int i = 0; i < (int) deep.stepCount; ++i)
        if (deep.steps[(std::size_t) i].role == StepPresetRole::perc)
        {
            CHECK (deep.steps[(std::size_t) i].length == 70);
            sawPerc70 = true;
        }
    CHECK (sawPerc70);

    CHECK (seq::ps (15, StepPresetRole::snare, 112, 50, 2) == seq::kStepPresets[9].steps[26]);
    CHECK (seq::ps (14, StepPresetRole::snare, 118, 50, 2) == seq::kStepPresets[11].steps[26]);
    for (int i = 0; i < (int) seq::kStepPresets[12].stepCount; ++i)
        CHECK (seq::kStepPresets[12].steps[(std::size_t) i].role != StepPresetRole::bass);
}

//==============================================================================
// 3-5. The role matcher.
//==============================================================================

TEST_CASE ("story 20: the role matcher is case-insensitive, normalises separators and puts specific before generic")
{
    struct NameRole { const char* name; StepPresetRole role; };
    constexpr std::array<NameRole, 10> cases {{
        { "OPEN_Hat-02", StepPresetRole::openHat },
        { "909 Hat", StepPresetRole::closedHat },
        { "Clap.sd", StepPresetRole::clap },
        { "Bass Drum", StepPresetRole::kick },
        { "Sub Bass", StepPresetRole::bass },
        { "KICK_808.wav", StepPresetRole::kick },
        { "OH", StepPresetRole::openHat },
        { "CH", StepPresetRole::closedHat },
        // The kit abbreviation "Op Hat" / "OP HH" is an open hat, never a closed one.
        { "Op Hat", StepPresetRole::openHat },
        { "OP HH", StepPresetRole::openHat }
    }};
    for (const auto& c : cases)
    {
        std::array<juce::String, gc::core::kPadsPerBank> names;
        std::array<bool, gc::core::kPadsPerBank> eligible {};
        names.fill ("");
        eligible.fill (true);
        names[3] = c.name;
        const auto mapping = seq::mapPresetRoles (names, eligible);
        CHECK (mapping.pad[(std::size_t) c.role] == 3);
    }
}

TEST_CASE ("story 20: the role matcher keeps the lowest pad on duplicates and gives one pad one role")
{
    std::array<juce::String, gc::core::kPadsPerBank> names;
    std::array<bool, gc::core::kPadsPerBank> eligible {};
    names.fill ("");
    eligible.fill (true);
    names[2] = "Kick 808";
    names[7] = "Bass Drum";      // also kick — pad 2 wins (lowest)
    names[5] = "Clap.sd";        // claims clap, not snare
    const auto mapping = seq::mapPresetRoles (names, eligible);
    CHECK (mapping.pad[(std::size_t) StepPresetRole::kick] == 2);
    CHECK (mapping.pad[(std::size_t) StepPresetRole::clap] == 5);
    CHECK (mapping.pad[(std::size_t) StepPresetRole::snare] == -1);
    CHECK (mapping.matchedCount() == 2);
}

TEST_CASE ("story 20: the role matcher leaves unmatched roles at -1 and skips empty or ineligible pads")
{
    std::array<juce::String, gc::core::kPadsPerBank> names;
    std::array<bool, gc::core::kPadsPerBank> eligible {};
    names.fill ("");
    eligible.fill (true);
    names[1] = "Kick";
    eligible[1] = false;    // ineligible pad — skipped
    names[4] = "unknown sample";
    const auto mapping = seq::mapPresetRoles (names, eligible);
    CHECK (mapping.pad[(std::size_t) StepPresetRole::kick] == -1);
    CHECK (mapping.matchedCount() == 0);
}

//==============================================================================
// 6. The step builder.
//==============================================================================

TEST_CASE ("story 20: the step builder drops unmatched roles, stamps bank/pad/sentinel note and sorts canonically")
{
    auto mapping = fullMapping();
    mapping.pad[(std::size_t) StepPresetRole::openHat] = -1;   // unmapped
    const auto build = seq::buildPresetSteps (seq::kStepPresets[0], 2, mapping);
    CHECK (build.steps.size() == 22);   // 23 - the one open-hat step
    for (const auto& s : build.steps)
    {
        CHECK (s.bank == 2);
        CHECK (s.note == gc::core::kNoteUnset);
        CHECK (s.on == 1);
        CHECK (s.probability == gc::core::kDefaultStepProbability);
        CHECK (s.offset == 0);
    }
    REQUIRE (build.unmatched.size() == 1);
    CHECK (build.unmatched[0] == StepPresetRole::openHat);
    // The confirm card's count is the BUILT count — it always equals the
    // builder's record count, never the preset's raw stepCount.
    CHECK (seq::builtStepCount (seq::kStepPresets[0], mapping) == (int) build.steps.size());
    CHECK (seq::builtStepCount (seq::kStepPresets[0], fullMapping()) == (int) seq::kStepPresets[0].stepCount);
    for (std::size_t i = 1; i < build.steps.size(); ++i)
    {
        const auto& a = build.steps[i - 1];
        const auto& b = build.steps[i];
        CHECK (a.step <= b.step);
        if (a.step == b.step)
        {
            CHECK (a.bank <= b.bank);
            if (a.bank == b.bank)
            {
                CHECK (a.pad <= b.pad);
                if (a.pad == b.pad)
                    CHECK (a.note <= b.note);
            }
        }
    }
}

//==============================================================================
// 7-10. The command.
//==============================================================================

TEST_CASE ("story 20: ApplyStepPresetCommand replaces length, swing, tempo and the selected bank's drum records in ONE entry; undo and redo are exact")
{
    ProjectDoc doc;
    undo::UndoStack stack (doc);
    REQUIRE (stack.push (std::make_unique<undo::SetTempoCommand> (120000, 100000)).ok);
    REQUIRE (stack.push (std::make_unique<undo::SetPatternLengthCommand> (16, 8)).ok);
    REQUIRE (stack.push (std::make_unique<undo::SetSwingCommand> (50, 60)).ok);
    addDrumStep (doc, stack, 1, 0, 0, 70);
    addDrumStep (doc, stack, 1, 1, 4, 80);

    const ProjectDoc original = doc;
    const int depthBefore = stack.depth();

    undo::ApplyStepPresetCommand::State before;
    before.length = doc.pattern.length;
    before.swing = doc.pattern.swing;
    before.tempoMilliBpm = doc.tempoMilliBpm;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == 1)
            before.bankSteps.push_back (s);

    const auto build = seq::buildPresetSteps (seq::kStepPresets[0], 1, fullMapping());
    undo::ApplyStepPresetCommand::State after;
    after.length = seq::kStepPresets[0].length;
    after.swing = seq::kStepPresets[0].swing;
    after.tempoMilliBpm = seq::kStepPresets[0].nativeMilliBpm;
    after.bankSteps = build.steps;

    REQUIRE (stack.push (std::make_unique<undo::ApplyStepPresetCommand> (1, before, after)).ok);
    CHECK (stack.depth() == depthBefore + 1);
    CHECK (doc.pattern.length == after.length);
    CHECK (doc.pattern.swing == after.swing);
    CHECK (doc.tempoMilliBpm == after.tempoMilliBpm);
    CHECK (doc.pattern.steps.size() == build.steps.size());
    for (const auto& s : doc.pattern.steps)
    {
        CHECK (s.bank == 1);
        CHECK (s.note == gc::core::kNoteUnset);
    }

    REQUIRE (stack.undo().ok);
    CHECK (doc == original);
    REQUIRE (stack.redo().ok);
    CHECK (doc.pattern.length == after.length);
    CHECK (doc.tempoMilliBpm == after.tempoMilliBpm);
    CHECK (doc.pattern.steps == build.steps);
}

TEST_CASE ("story 20/21: ApplyStepPresetCommand replaces ALL of the selected bank's records (drum and note-keyed) and leaves other banks untouched")
{
    ProjectDoc doc;
    undo::UndoStack stack (doc);
    addDrumStep (doc, stack, 0, 0, 1, 60);
    addDrumStep (doc, stack, 2, 3, 7, 70);
    // A note-keyed (melodic) record on bank 2 as well: OTHER banks keep theirs.
    PatternStep otherBankNote;
    otherBankNote.bank = 2;
    otherBankNote.pad = 5;
    otherBankNote.step = 9;
    otherBankNote.on = 1;
    otherBankNote.velocity = 80;
    otherBankNote.note = 62;
    REQUIRE (stack.push (std::make_unique<undo::SetStepCommand> (
                 2, 5, 9, 62,
                 undo::SetStepCommand::Slot {},
                 undo::SetStepCommand::Slot { true, otherBankNote })).ok);
    // The selected bank carries a stale note-keyed record with a long recorded
    // length (the story-21 take leftover) plus a drum record.
    PatternStep melodic;
    melodic.bank = 1;
    melodic.pad = 4;
    melodic.step = 2;
    melodic.on = 1;
    melodic.velocity = 90;
    melodic.note = 60;
    melodic.length = 2200;
    REQUIRE (stack.push (std::make_unique<undo::SetStepCommand> (
                 1, 4, 2, 60,
                 undo::SetStepCommand::Slot {},
                 undo::SetStepCommand::Slot { true, melodic })).ok);
    addDrumStep (doc, stack, 1, 2, 3, 80);
    const ProjectDoc original = doc;

    undo::ApplyStepPresetCommand::State before;
    before.length = doc.pattern.length;
    before.swing = doc.pattern.swing;
    before.tempoMilliBpm = doc.tempoMilliBpm;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == 1)
            before.bankSteps.push_back (s);

    const auto build = seq::buildPresetSteps (seq::kStepPresets[8], 1, fullMapping());
    undo::ApplyStepPresetCommand::State after;
    after.length = seq::kStepPresets[8].length;
    after.swing = seq::kStepPresets[8].swing;
    after.tempoMilliBpm = seq::kStepPresets[8].nativeMilliBpm;
    after.bankSteps = build.steps;
    REQUIRE (stack.push (std::make_unique<undo::ApplyStepPresetCommand> (1, before, after)).ok);

    // The selected bank is now EXACTLY the preset: the stale note-keyed record
    // (and its LEN 2200) is gone, the bank's drum records are the preset's.
    int bank1Count = 0;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == 1)
        {
            ++bank1Count;
            CHECK (s.note == gc::core::kNoteUnset);
            CHECK (std::find (build.steps.begin(), build.steps.end(), s) != build.steps.end());
        }
    CHECK (bank1Count == (int) build.steps.size());
    CHECK (std::none_of (doc.pattern.steps.begin(), doc.pattern.steps.end(),
                         [] (const PatternStep& s) { return s.bank == 1 && s.note == 60; }));

    // Every other bank's records — drum AND note-keyed — survive untouched.
    const auto bank0 = std::find_if (doc.pattern.steps.begin(), doc.pattern.steps.end(),
                                     [] (const PatternStep& s) { return s.bank == 0; });
    REQUIRE (bank0 != doc.pattern.steps.end());
    CHECK (bank0->pad == 0);
    CHECK (bank0->step == 1);
    const auto bank2 = std::find_if (doc.pattern.steps.begin(), doc.pattern.steps.end(),
                                     [] (const PatternStep& s) { return s.bank == 2 && s.note == gc::core::kNoteUnset; });
    REQUIRE (bank2 != doc.pattern.steps.end());
    CHECK (bank2->pad == 3);
    CHECK (bank2->step == 7);
    const auto otherNote = std::find_if (doc.pattern.steps.begin(), doc.pattern.steps.end(),
                                         [] (const PatternStep& s) { return s.bank == 2 && s.note == 62; });
    REQUIRE (otherNote != doc.pattern.steps.end());
    CHECK (otherNote->pad == 5);
    CHECK (otherNote->step == 9);

    // Undo restores the pre-state exactly (the stale note-keyed record included).
    REQUIRE (stack.undo().ok);
    CHECK (doc == original);
    REQUIRE (stack.redo().ok);
    int redoBank1 = 0;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == 1)
            ++redoBank1;
    CHECK (redoBank1 == (int) build.steps.size());
}

TEST_CASE ("story 20/21: a preset state may carry drum and note-keyed records on the same pad/step (a chord slot)")
{
    ProjectDoc doc;
    undo::UndoStack stack (doc);
    undo::ApplyStepPresetCommand::State before;
    before.length = 16;
    before.swing = 50;
    before.tempoMilliBpm = 120000;
    // A drum record and a note-keyed record share (bank 1, pad 0, step 0): legal.
    PatternStep drum;
    drum.bank = 1;
    drum.pad = 0;
    drum.step = 0;
    drum.on = 1;
    PatternStep note = drum;
    note.note = 60;
    before.bankSteps.push_back (drum);
    before.bankSteps.push_back (note);
    REQUIRE (stack.push (std::make_unique<undo::SetStepCommand> (
                 1, 0, 0, gc::core::kNoteUnset,
                 undo::SetStepCommand::Slot {},
                 undo::SetStepCommand::Slot { true, drum })).ok);
    REQUIRE (stack.push (std::make_unique<undo::SetStepCommand> (
                 1, 0, 0, 60,
                 undo::SetStepCommand::Slot {},
                 undo::SetStepCommand::Slot { true, note })).ok);

    undo::ApplyStepPresetCommand::State after;
    after.length = 16;
    after.swing = 50;
    after.tempoMilliBpm = 130000;
    REQUIRE (stack.push (std::make_unique<undo::ApplyStepPresetCommand> (1, before, after)).ok);
    CHECK (doc.tempoMilliBpm == 130000);
    CHECK (std::none_of (doc.pattern.steps.begin(), doc.pattern.steps.end(),
                         [] (const PatternStep& s) { return s.bank == 1; }));
    REQUIRE (stack.undo().ok);
    int restored = 0;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == 1)
            ++restored;
    CHECK (restored == 2);
}

TEST_CASE ("story 20: ApplyStepPresetCommand refuses identity, drifted pre-states and out-of-range values - naming the reason")
{
    auto goodState = [] () {
        undo::ApplyStepPresetCommand::State s;
        s.length = 16;
        s.swing = 50;
        s.tempoMilliBpm = 120000;
        return s;
    };
    auto drumStep = [] (int bank, int pad, int step, int note = gc::core::kNoteUnset) {
        PatternStep s;
        s.bank = bank;
        s.pad = pad;
        s.step = step;
        s.on = 1;
        s.note = note;
        return s;
    };

    auto expectRefusal = [&] (std::unique_ptr<undo::ApplyStepPresetCommand> command, const char* needle) {
        ProjectDoc doc;
        juce::String reason;
        const auto inverse = command->apply (doc, reason);
        CHECK (inverse == nullptr);
        CHECK (reason.isNotEmpty());
        if (needle != nullptr)
            CHECK (reason.contains (needle));
    };

    auto before = goodState();
    auto after = goodState();
    after.tempoMilliBpm = 174000;

    // Bank out of range.
    expectRefusal (std::make_unique<undo::ApplyStepPresetCommand> (8, before, after), "bank 8");
    // Length out of range.
    auto lenState = before;
    lenState.length = 65;
    expectRefusal (std::make_unique<undo::ApplyStepPresetCommand> (1, lenState, after), "length 65");
    // Swing out of range.
    auto swingState = before;
    swingState.swing = 49;
    expectRefusal (std::make_unique<undo::ApplyStepPresetCommand> (1, swingState, after), "swing 49");
    // Tempo not positive.
    auto tempoState = before;
    tempoState.tempoMilliBpm = 0;
    expectRefusal (std::make_unique<undo::ApplyStepPresetCommand> (1, tempoState, after), "tempo 0");
    // A step on a foreign bank.
    auto foreign = after;
    foreign.bankSteps.push_back (drumStep (2, 0, 0));
    expectRefusal (std::make_unique<undo::ApplyStepPresetCommand> (1, before, foreign), "bank 2");
    // A step outside the length.
    auto outOfRange = after;
    outOfRange.bankSteps.push_back (drumStep (1, 0, 16));
    expectRefusal (std::make_unique<undo::ApplyStepPresetCommand> (1, before, outOfRange), "16");
    // Duplicate (pad, step, note).
    auto duplicate = after;
    duplicate.bankSteps.push_back (drumStep (1, 2, 3));
    duplicate.bankSteps.push_back (drumStep (1, 2, 3));
    expectRefusal (std::make_unique<undo::ApplyStepPresetCommand> (1, before, duplicate), "duplicate");
    // Duplicate note-keyed records on one (pad, step, note).
    auto duplicateNote = after;
    duplicateNote.bankSteps.push_back (drumStep (1, 2, 3, 60));
    duplicateNote.bankSteps.push_back (drumStep (1, 2, 3, 60));
    expectRefusal (std::make_unique<undo::ApplyStepPresetCommand> (1, before, duplicateNote), "duplicate");

    // A drifted doc's scalars/records.
    {
        ProjectDoc doc;
        doc.tempoMilliBpm = 100000;   // no longer the recorded 120000
        juce::String reason;
        auto command = std::make_unique<undo::ApplyStepPresetCommand> (1, before, after);
        CHECK (command->apply (doc, reason) == nullptr);
        CHECK (reason.contains ("no longer matches"));
    }
    {
        ProjectDoc doc;
        undo::UndoStack stack (doc);
        addDrumStep (doc, stack, 1, 5, 5, 99);   // an unrecorded target-bank record
        juce::String reason;
        auto command = std::make_unique<undo::ApplyStepPresetCommand> (1, before, after);
        CHECK (command->apply (doc, reason) == nullptr);
        CHECK (reason.contains ("no longer match"));
    }
    // Identity before == after.
    {
        ProjectDoc doc;
        juce::String reason;
        auto command = std::make_unique<undo::ApplyStepPresetCommand> (1, before, before);
        CHECK (command->apply (doc, reason) == nullptr);
        CHECK (reason.contains ("identical"));
    }
}

TEST_CASE ("story 20: ApplyStepPresetCommand's step budget is all-or-nothing with the numbers")
{
    ProjectDoc doc;
    // Fill banks 0 and 2 to the budget with distinct (bank, pad, step) records.
    for (int i = 0; i < (int) gc::core::kMaxPatternSteps; ++i)
    {
        PatternStep s;
        s.bank = i % 2 == 0 ? 0 : 2;
        s.pad = i % gc::core::kPadsPerBank;
        s.step = (i / gc::core::kPadsPerBank) % gc::core::kMinPatternLength;
        s.on = 1;
        s.note = i % 2 == 0 ? gc::core::kNoteUnset : 60;   // note-keyed on bank 2 to avoid duplicates
        doc.pattern.steps.push_back (s);
    }
    doc.pattern.length = gc::core::kMinPatternLength;   // 16 slots, 32 pads → no duplicates per bank/note

    undo::ApplyStepPresetCommand::State before;
    before.length = doc.pattern.length;
    before.swing = doc.pattern.swing;
    before.tempoMilliBpm = doc.tempoMilliBpm;

    undo::ApplyStepPresetCommand::State after = before;
    after.tempoMilliBpm = 174000;
    after.bankSteps.push_back ([] () { PatternStep s; s.bank = 1; s.pad = 0; s.step = 0; s.on = 1; return s; } ());

    const ProjectDoc snapshot = doc;
    juce::String reason;
    auto command = std::make_unique<undo::ApplyStepPresetCommand> (1, before, after);
    CHECK (command->apply (doc, reason) == nullptr);
    CHECK (reason.contains ("512"));
    CHECK (doc == snapshot);
}

//==============================================================================
// 11. The persisted record round-trips through the factory.
//==============================================================================

TEST_CASE ("story 20: the applyStepPreset record rebuilds both directions through the factory and refuses malformed records")
{
    undo::ApplyStepPresetCommand::State before;
    before.length = 16;
    before.swing = 50;
    before.tempoMilliBpm = 120000;
    undo::ApplyStepPresetCommand::State after = before;
    after.tempoMilliBpm = 174000;

    undo::ApplyStepPresetCommand command (1, before, after);
    const juce::var record = command.record();
    CHECK (command.op() == "applyStepPreset");

    undo::CommandPair pair;
    juce::String reason;
    REQUIRE (undo::makeCommandPairFromRecord ("applyStepPreset", record, pair, reason));
    REQUIRE (pair.forward != nullptr);
    REQUIRE (pair.inverse != nullptr);
    CHECK (pair.forward->op() == "applyStepPreset");
    CHECK (pair.inverse->op() == "applyStepPreset");

    ProjectDoc doc;
    const ProjectDoc original = doc;
    REQUIRE (pair.forward->apply (doc, reason) != nullptr);
    CHECK (doc.tempoMilliBpm == 174000);
    REQUIRE (pair.inverse->apply (doc, reason) != nullptr);
    CHECK (doc == original);

    // Malformed records.
    auto* object = record.getDynamicObject();
    REQUIRE (object != nullptr);
    {
        auto bad = new juce::DynamicObject();
        bad->setProperty ("before", undo::ApplyStepPresetCommand::stateToVar (before));
        bad->setProperty ("after", command.record().getDynamicObject()->getProperty ("after"));
        undo::CommandPair out;
        CHECK_FALSE (undo::makeCommandPairFromRecord ("applyStepPreset", juce::var (bad), out, reason));
        CHECK (reason.contains ("bank"));
    }
    {
        auto* bad = new juce::DynamicObject();
        bad->setProperty ("bank", "not-an-integer");
        bad->setProperty ("before", command.record().getDynamicObject()->getProperty ("before"));
        bad->setProperty ("after", command.record().getDynamicObject()->getProperty ("after"));
        undo::CommandPair out;
        CHECK_FALSE (undo::makeCommandPairFromRecord ("applyStepPreset", juce::var (bad), out, reason));
        CHECK (reason.isNotEmpty());
    }
    {
        auto* bad = new juce::DynamicObject();
        bad->setProperty ("bank", 1);
        auto* state = new juce::DynamicObject();
        state->setProperty ("length", 16);
        state->setProperty ("swing", 50);
        state->setProperty ("tempo", 120000);
        juce::Array<juce::var> steps;
        PatternStep foreign;
        foreign.bank = 2;
        foreign.pad = 0;
        foreign.step = 0;
        foreign.on = 1;
        steps.add (project::patternStepToVar (foreign));
        state->setProperty ("steps", steps);
        bad->setProperty ("before", juce::var (state));
        bad->setProperty ("after", command.record().getDynamicObject()->getProperty ("after"));
        undo::CommandPair out;
        CHECK_FALSE (undo::makeCommandPairFromRecord ("applyStepPreset", juce::var (bad), out, reason));
        CHECK (reason.contains ("bank"));
    }
    {
        // Identity: before == after.
        auto* stateObj = new juce::DynamicObject();
        stateObj->setProperty ("length", 16);
        stateObj->setProperty ("swing", 50);
        stateObj->setProperty ("tempo", 120000);
        stateObj->setProperty ("steps", juce::Array<juce::var>());
        auto* bad = new juce::DynamicObject();
        bad->setProperty ("bank", 1);
        bad->setProperty ("before", juce::var (stateObj));
        auto* afterState = new juce::DynamicObject();
        afterState->setProperty ("length", 16);
        afterState->setProperty ("swing", 50);
        afterState->setProperty ("tempo", 120000);
        afterState->setProperty ("steps", juce::Array<juce::var>());
        bad->setProperty ("after", juce::var (afterState));
        undo::CommandPair out;
        CHECK_FALSE (undo::makeCommandPairFromRecord ("applyStepPreset", juce::var (bad), out, reason));
        CHECK (reason.contains ("identity"));
    }
}

//==============================================================================
// 12. Save/reload: no version bump; the restored undo is exact.
//==============================================================================

TEST_CASE ("story 20: the preset apply survives save/reload with no version bump and the restored undo is exact")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("preset-save-reload");
    const auto file = dir.getChildFile ("proj.gcp");

    ProjectDoc doc;
    undo::UndoStack stack (doc);
    addDrumStep (doc, stack, 1, 0, 0, 70);

    undo::ApplyStepPresetCommand::State before;
    before.length = doc.pattern.length;
    before.swing = doc.pattern.swing;
    before.tempoMilliBpm = doc.tempoMilliBpm;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == 1)
            before.bankSteps.push_back (s);
    const auto build = seq::buildPresetSteps (seq::kStepPresets[0], 1, fullMapping());
    undo::ApplyStepPresetCommand::State after;
    after.length = seq::kStepPresets[0].length;
    after.swing = seq::kStepPresets[0].swing;
    after.tempoMilliBpm = seq::kStepPresets[0].nativeMilliBpm;
    after.bankSteps = build.steps;
    const ProjectDoc preApply = doc;

    REQUIRE (stack.push (std::make_unique<undo::ApplyStepPresetCommand> (1, before, after)).ok);
    REQUIRE (gc::core::project::Container::save (fs, file.getFullPathName(), doc, &stack).ok);

    ProjectDoc loaded;
    juce::var history;
    juce::String reason;
    REQUIRE (gc::core::project::Container::load (fs, file.getFullPathName(), loaded, &history, reason).ok);
    CHECK (loaded.formatVersion == gc::core::project::kCurrentFormatVersion);
    CHECK (loaded == doc);

    undo::UndoStack restored (loaded);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == stack.depth());
    REQUIRE (restored.undo().ok);
    CHECK (loaded == preApply);
    REQUIRE (restored.redo().ok);
    CHECK (loaded == doc);

    dir.deleteRecursively();
}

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
#include <type_traits>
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
#include "base/String.h"
#include "ToolkitTextBridge.h"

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

// Add a note-keyed (melodic) record through the 4-arg SetStepCommand form.
void addNoteStep (undo::UndoStack& stack, int bank, int pad, int step, int note, int length = 0)
{
    PatternStep s;
    s.bank = bank;
    s.pad = pad;
    s.step = step;
    s.note = note;
    s.on = 1;
    s.velocity = 90;
    s.length = length;
    REQUIRE (stack.push (std::make_unique<undo::SetStepCommand> (
                 bank, pad, step, note,
                 undo::SetStepCommand::Slot {},
                 undo::SetStepCommand::Slot { true, s })).ok);
}

// Collect a bank's records from the doc into a preset State (before/after).
undo::ApplyStepPresetCommand::State stateForBank (const ProjectDoc& doc, int bank)
{
    undo::ApplyStepPresetCommand::State state;
    state.length = doc.pattern.length;
    state.swing = doc.pattern.swing;
    state.tempoMilliBpm = doc.tempoMilliBpm;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == bank)
            state.bankSteps.push_back (s);
    return state;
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
        std::array<gc::String, gc::core::kPadsPerBank> names;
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
    std::array<gc::String, gc::core::kPadsPerBank> names;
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
    std::array<gc::String, gc::core::kPadsPerBank> names;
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
        gc::String reason;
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
    // Epic-1 retro A6 (F5): a slot at/after the state's length is DORMANT but
    // legal doc state (step 16 in a length-16 preset state is fine). The bound
    // is the persisted slot range 0..kMaxPatternLength-1 (63), so step 64 is
    // refused by isValidPatternStep, naming the index and the range.
    auto outOfRange = after;
    outOfRange.bankSteps.push_back (drumStep (1, 0, gc::core::kMaxPatternLength));
    auto outOfRangeCommand = std::make_unique<undo::ApplyStepPresetCommand> (1, before, outOfRange);
    {
        ProjectDoc doc;
        gc::String reason;
        CHECK (outOfRangeCommand->apply (doc, reason) == nullptr);
        CHECK (reason.contains ("64"));
        CHECK (reason.contains ("0..63"));
    }
    // A dormant slot (step 40 in a length-16 state) is legal state: the
    // command validates it and applies (no "index ... outside" refusal).
    auto dormant = after;
    dormant.bankSteps.push_back (drumStep (1, 0, 40));
    {
        ProjectDoc doc;
        gc::String reason;
        auto command = std::make_unique<undo::ApplyStepPresetCommand> (1, before, dormant);
        CHECK (command->apply (doc, reason) != nullptr);
        CHECK_FALSE (reason.contains ("index"));
        CHECK (std::any_of (doc.pattern.steps.begin(), doc.pattern.steps.end(),
                            [] (const PatternStep& s) { return s.step == 40; }));
    }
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
        gc::String reason;
        auto command = std::make_unique<undo::ApplyStepPresetCommand> (1, before, after);
        CHECK (command->apply (doc, reason) == nullptr);
        CHECK (reason.contains ("no longer matches"));
    }
    {
        ProjectDoc doc;
        undo::UndoStack stack (doc);
        addDrumStep (doc, stack, 1, 5, 5, 99);   // an unrecorded target-bank record
        gc::String reason;
        auto command = std::make_unique<undo::ApplyStepPresetCommand> (1, before, after);
        CHECK (command->apply (doc, reason) == nullptr);
        CHECK (reason.contains ("no longer match"));
    }
    // Identity before == after.
    {
        ProjectDoc doc;
        gc::String reason;
        auto command = std::make_unique<undo::ApplyStepPresetCommand> (1, before, before);
        CHECK (command->apply (doc, reason) == nullptr);
        CHECK (reason.contains ("identical"));
    }
}

TEST_CASE ("story 20: ApplyStepPresetCommand's step budget is all-or-nothing with the numbers")
{
    ProjectDoc doc;
    // Fill banks 0 and 2 to the budget with distinct (bank, pad, step) records; 32 steps x 16 pads per bank.
    for (int i = 0; i < (int) gc::core::kMaxPatternSteps; ++i)
    {
        PatternStep s;
        s.bank = i % 2 == 0 ? 0 : 2;
        s.pad = i % gc::core::kPadsPerBank;
        s.step = (i / gc::core::kPadsPerBank) % gc::core::kMaxPatternLength;
        s.on = 1;
        s.note = i % 2 == 0 ? gc::core::kNoteUnset : 60;   // note-keyed on bank 2 to avoid duplicates
        doc.pattern.steps.push_back (s);
    }
    doc.pattern.length = gc::core::kMaxPatternLength;   // 64 slots: distinct (bank, pad, step) records; 32 steps x 16 pads per bank

    undo::ApplyStepPresetCommand::State before;
    before.length = doc.pattern.length;
    before.swing = doc.pattern.swing;
    before.tempoMilliBpm = doc.tempoMilliBpm;

    undo::ApplyStepPresetCommand::State after = before;
    after.tempoMilliBpm = 174000;
    after.bankSteps.push_back ([] () { PatternStep s; s.bank = 1; s.pad = 0; s.step = 0; s.on = 1; return s; } ());

    const ProjectDoc snapshot = doc;
    gc::String reason;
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
    gc::String reason;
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
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));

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
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);

    ProjectDoc loaded;
    juce::var history;
    gc::String reason;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, &history, reason).ok);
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

//==============================================================================
// 13. Epic-1 retro A6 / F5: dormant records (slot >= the state's length) are
// legal doc state on BOTH sides of the inverse diff — the preset replaces the
// whole selected bank, including records past the pattern length, and the
// history path round-trips them exactly.
//==============================================================================

namespace
{
// The T1 fixture: bank 1 carries an active drum, a dormant drum (step 40) and
// a dormant note-keyed record with a long recorded length (step 33, note 60,
// LEN 2200); bank 2 carries one record that must survive untouched.
void buildDormantFixture (ProjectDoc& doc, undo::UndoStack& stack)
{
    REQUIRE (doc.pattern.length == gc::core::kDefaultPatternLength);
    addDrumStep (doc, stack, 1, 0, 3, 100);         // active
    addDrumStep (doc, stack, 1, 2, 40, 90);         // dormant drum (slot >= length 16)
    addNoteStep (stack, 1, 4, 33, 60, 2200);        // dormant note-keyed with LEN
    addDrumStep (doc, stack, 2, 1, 50, 80);         // other bank — preserved
}

undo::ApplyStepPresetCommand::State presetStateFrom (const seq::StepPreset& p)
{
    undo::ApplyStepPresetCommand::State s;
    s.length = p.length;
    s.swing = p.swing;
    s.tempoMilliBpm = p.nativeMilliBpm;
    return s;
}
} // namespace

TEST_CASE ("A6/F5: a preset replaces dormant bank records (past the pattern length) and undoes/redoes exactly")
{
    ProjectDoc doc;
    undo::UndoStack stack (doc);
    buildDormantFixture (doc, stack);
    const ProjectDoc original = doc;

    const auto before = stateForBank (doc, 1);
    REQUIRE (before.bankSteps.size() == 3);
    CHECK (std::any_of (before.bankSteps.begin(), before.bankSteps.end(),
                        [] (const PatternStep& s) { return s.step == 40; }));
    CHECK (std::any_of (before.bankSteps.begin(), before.bankSteps.end(),
                        [] (const PatternStep& s) { return s.step == 33 && s.note == 60 && s.length == 2200; }));

    const auto build = seq::buildPresetSteps (seq::kStepPresets[0], 1, fullMapping());
    auto after = presetStateFrom (seq::kStepPresets[0]);
    after.bankSteps = build.steps;

    REQUIRE (stack.push (std::make_unique<undo::ApplyStepPresetCommand> (1, before, after)).ok);

    // Bank 1 is EXACTLY the preset: the dormant drum and the dormant note
    // record are gone, not refused.
    std::vector<PatternStep> bank1;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == 1)
            bank1.push_back (s);
    CHECK (bank1 == build.steps);
    CHECK (std::none_of (doc.pattern.steps.begin(), doc.pattern.steps.end(),
                         [] (const PatternStep& s) { return s.bank == 1 && s.step >= 16; }));

    // Bank 2's dormant record survives untouched.
    const auto other = std::find_if (doc.pattern.steps.begin(), doc.pattern.steps.end(),
                                     [] (const PatternStep& s) { return s.bank == 2; });
    REQUIRE (other != doc.pattern.steps.end());
    CHECK (other->pad == 1);
    CHECK (other->step == 50);

    REQUIRE (stack.undo().ok);
    CHECK (doc == original);
    REQUIRE (stack.redo().ok);
    CHECK (doc.pattern.steps == [&] () {
        std::vector<PatternStep> merged;
        for (const auto& s : original.pattern.steps)
            if (s.bank != 1)
                merged.push_back (s);
        merged.insert (merged.end(), build.steps.begin(), build.steps.end());
        std::sort (merged.begin(), merged.end(), [] (const PatternStep& a, const PatternStep& b) {
            if (a.step != b.step) return a.step < b.step;
            if (a.bank != b.bank) return a.bank < b.bank;
            if (a.pad != b.pad) return a.pad < b.pad;
            return a.note < b.note;
        });
        return merged;
    } ());
}

TEST_CASE ("A6/F5: a shorter preset replaces records beyond the enlarged current pattern length")
{
    ProjectDoc doc;
    undo::UndoStack stack (doc);
    // Current length 32 (enlarged from 16); bank 1 has an active step 2 and
    // a step 20 that is active under length 32 but dormant under the preset's 16.
    REQUIRE (stack.push (std::make_unique<undo::SetPatternLengthCommand> (16, 32)).ok);
    addDrumStep (doc, stack, 1, 0, 2, 100);
    addDrumStep (doc, stack, 1, 1, 20, 90);
    CHECK (doc.pattern.length == 32);

    const auto before = stateForBank (doc, 1);
    REQUIRE (before.bankSteps.size() == 2);
    const auto build = seq::buildPresetSteps (seq::kStepPresets[0], 1, fullMapping());
    auto after = presetStateFrom (seq::kStepPresets[0]);
    after.bankSteps = build.steps;

    REQUIRE (stack.push (std::make_unique<undo::ApplyStepPresetCommand> (1, before, after)).ok);
    CHECK (doc.pattern.length == 16);
    std::vector<PatternStep> bank1;
    for (const auto& s : doc.pattern.steps)
        if (s.bank == 1)
            bank1.push_back (s);
    CHECK (bank1 == build.steps);

    REQUIRE (stack.undo().ok);
    CHECK (doc.pattern.length == 32);
    CHECK (doc.pattern.steps == before.bankSteps);
    REQUIRE (stack.redo().ok);
    CHECK (doc.pattern.length == 16);
}

TEST_CASE ("A6/F5: dormant records round-trip through the applyStepPreset factory and save/reload history")
{
    gc::shell::windows::PlainFsAdapter fs;
    const auto dir = scratchDir ("preset-dormant-history");
    const auto file = dir.getChildFile (gc::toolkitText ("proj.gcp"));
    ProjectDoc doc;
    undo::UndoStack stack (doc);
    buildDormantFixture (doc, stack);

    const auto before = stateForBank (doc, 1);
    const auto build = seq::buildPresetSteps (seq::kStepPresets[0], 1, fullMapping());
    auto after = presetStateFrom (seq::kStepPresets[0]);
    after.bankSteps = build.steps;
    const ProjectDoc original = doc;

    // (a) Direct persisted-record factory rebuild.
    undo::ApplyStepPresetCommand direct (1, before, after);
    gc::String reason;
    undo::CommandPair pair;
    REQUIRE (undo::makeCommandPairFromRecord ("applyStepPreset", direct.record(), pair, reason));
    ProjectDoc forward = original;
    REQUIRE (pair.forward->apply (forward, reason) != nullptr);
    std::vector<PatternStep> bank1;
    for (const auto& s : forward.pattern.steps)
        if (s.bank == 1)
            bank1.push_back (s);
    CHECK (bank1 == build.steps);
    REQUIRE (pair.inverse->apply (forward, reason) != nullptr);
    CHECK (forward == original);

    // (b) Save/reload history: the inverse restores the dormant records.
    REQUIRE (stack.push (std::make_unique<undo::ApplyStepPresetCommand> (1, before, after)).ok);
    const ProjectDoc applied = doc;
    REQUIRE (gc::core::project::Container::save (fs, gc::toolkitFullPath (file), doc, &stack).ok);
    ProjectDoc loaded;
    juce::var history;
    REQUIRE (gc::core::project::Container::load (fs, gc::toolkitFullPath (file), loaded, &history, reason).ok);
    undo::UndoStack restored (loaded);
    REQUIRE (restored.restoreHistory (history, reason).ok);
    CHECK (restored.depth() == stack.depth());
    REQUIRE (restored.undo().ok);
    CHECK (loaded == original);
    REQUIRE (restored.redo().ok);
    CHECK (loaded == applied);

    dir.deleteRecursively();
}

//==============================================================================
// 14. Epic-1 retro A6 / F7: PresetStep::length is an int over the doc's full
// 0..6400 % range, and the table gate is independently pinnable.
//==============================================================================

static_assert (std::is_same_v<decltype (seq::PresetStep::length), int>,
               "PresetStep::length must be an int over the doc's 0..kMaxStepLengthPercent range");

TEST_CASE ("A6/F7: stepPresetWellFormed pins the length range boundary and the retired gate cap no longer applies")
{
    constexpr auto withLength = [] (int length) constexpr {
        auto p = seq::kStepPresets[0];
        p.steps[0].length = length;
        return p;
    };
    static_assert (seq::stepPresetWellFormed (withLength (101)),
                   "101 % is inside the doc's length range; the retired 100 % gate cap must not apply");
    static_assert (seq::stepPresetWellFormed (withLength (gc::core::kMaxStepLengthPercent)),
                   "6400 % is the maximum legal length");
    static_assert (! seq::stepPresetWellFormed (withLength (gc::core::kMaxStepLengthPercent + 1)),
                   "6401 % is above the max");
    static_assert (! seq::stepPresetWellFormed (withLength (gc::core::kStepLengthNatural - 1)),
                   "-1 % is below the natural-decay sentinel");
    CHECK (seq::stepPresetWellFormed (withLength (101)));
    CHECK_FALSE (seq::stepPresetWellFormed (withLength (gc::core::kMaxStepLengthPercent + 1)));
}

TEST_CASE ("A6/F7: large preset lengths are copied into built records and all 13 presets build inside the slot range")
{
    auto preset = seq::kStepPresets[6];   // Deep House — 18 steps, has a perc line
    preset.steps[0].length = 233;
    preset.steps[1].length = 6400;
    const auto build = seq::buildPresetSteps (preset, 1, fullMapping());
    CHECK (build.steps.size() == preset.stepCount);
    CHECK (std::any_of (build.steps.begin(), build.steps.end(),
                        [] (const PatternStep& s) { return s.length == 233; }));
    CHECK (std::any_of (build.steps.begin(), build.steps.end(),
                        [] (const PatternStep& s) { return s.length == 6400; }));

    for (int i = 0; i < seq::kStepPresetCount; ++i)
    {
        const auto& p = seq::kStepPresets[(std::size_t) i];
        const auto built = seq::buildPresetSteps (p, 3, fullMapping());
        REQUIRE (built.steps.size() == (std::size_t) p.stepCount);
        for (const auto& s : built.steps)
        {
            gc::String reason;
            CHECK (gc::core::project::isValidPatternStep (s, reason));
            CHECK (s.step < p.length);
            CHECK (s.bank == 3);
        }
    }
}

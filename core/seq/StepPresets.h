#pragma once

//==============================================================================
// Story 20 (CAP-16, post-v1): step pattern starting points.
//
// The ONE home for the 13 presets (family / subgenre), their deterministic
// one-bar skeletons, the time feel (swing), the native tempo, and the role to
// pad mapping. The presets are `constexpr` tables: the UI displays them, the
// shells map roles from the assigned SAMPLE names, and the ONE undoable
// ApplyStepPresetCommand (DocCommands.h) writes the result.
//
// Roles exist because presets must land on whatever kit the owner imported: a
// pad's role is inferred from its assigned sample's display name (case-
// insensitive aliases, specific before generic), never from the bank name. A
// role with no pad is silent and reported; a bank with no role at all is
// refused by the caller.
//==============================================================================

#include <array>
#include <cstdint>
#include <vector>

#include <juce_core/juce_core.h>

#include "Constants.h"
#include "project/ProjectDoc.h"

namespace gc::core::seq
{
//==============================================================================
enum class StepPresetRole : std::uint8_t
{
    kick = 0,
    snare,
    clap,
    closedHat,
    openHat,
    perc,
    bass
};

inline constexpr int kStepPresetRoleCount = 7;

enum class StepPresetFamily : std::uint8_t
{
    drumAndBass = 0,
    house,
    hardstyle
};

inline constexpr int kStepPresetFamilyCount = 3;

inline constexpr int kStepPresetCount = 13;
inline constexpr int kMaxStepPresetSteps = 32;

struct PresetStep
{
    std::uint8_t step = 0;
    StepPresetRole role = StepPresetRole::kick;
    std::uint8_t velocity = 100;
    int length = gc::core::kStepLengthNatural;   // story 21: % of one 16th (0 = natural decay); int: the doc's range is 0..kMaxStepLengthPercent (6400)
    std::uint8_t ratchet = 1;     // sub-hits per step

    bool operator== (const PresetStep&) const = default;
};

struct StepPreset
{
    int id = 0;                       // stable 0..12 (the listener and tests name it)
    StepPresetFamily family = StepPresetFamily::drumAndBass;
    const char* label = "";           // "Drum & Bass - Liquid" (ASCII, single line)
    const char* subgenre = "";        // "Liquid"
    int nativeMilliBpm = gc::core::kDefaultTempoMilliBpm;
    int length = gc::core::kDefaultPatternLength;
    int swing = gc::core::kDefaultSwingPercent;
    std::uint8_t stepCount = 0;
    std::array<PresetStep, kMaxStepPresetSteps> steps {};
};

// The table authoring helper (constexpr so the static_assert below is a build
// gate, not a test).
[[nodiscard]] constexpr PresetStep ps (int step, StepPresetRole role, int velocity,
                                       int length = gc::core::kStepLengthNatural, int ratchet = 1) noexcept
{
    return { (std::uint8_t) step, role, (std::uint8_t) velocity,
             length, (std::uint8_t) ratchet };
}

//==============================================================================
// The 13 presets. Steps are 0-based 16th slots; the story file lists them 1-based.
// Every preset is one bar (length 16). Probabilities are 100 by construction;
// ratchet is 1 except the Euphoric / Hardcore snare rolls.
//==============================================================================
inline constexpr std::array<StepPreset, kStepPresetCount> kStepPresets {{
    // 0 - Drum & Bass - Liquid (174 BPM, swing 50)
    { 0, StepPresetFamily::drumAndBass, "Drum & Bass - Liquid", "Liquid", 174000, 16, 50, 23, {{
        ps (0, StepPresetRole::kick, 122), ps (10, StepPresetRole::kick, 112),
        ps (4, StepPresetRole::snare, 120), ps (12, StepPresetRole::snare, 120),
        ps (7, StepPresetRole::snare, 45, 60), ps (15, StepPresetRole::snare, 42, 60),
        ps (0, StepPresetRole::closedHat, 92, 45), ps (1, StepPresetRole::closedHat, 78, 45),
        ps (2, StepPresetRole::closedHat, 78, 45), ps (3, StepPresetRole::closedHat, 78, 45),
        ps (4, StepPresetRole::closedHat, 92, 45), ps (5, StepPresetRole::closedHat, 78, 45),
        ps (6, StepPresetRole::closedHat, 78, 45), ps (7, StepPresetRole::closedHat, 78, 45),
        ps (8, StepPresetRole::closedHat, 92, 45), ps (9, StepPresetRole::closedHat, 78, 45),
        ps (10, StepPresetRole::closedHat, 78, 45), ps (11, StepPresetRole::closedHat, 78, 45),
        ps (12, StepPresetRole::closedHat, 92, 45), ps (13, StepPresetRole::closedHat, 78, 45),
        ps (14, StepPresetRole::closedHat, 78, 45), ps (15, StepPresetRole::closedHat, 78, 45),
        ps (14, StepPresetRole::openHat, 88, 60)
    }} },

    // 1 - Drum & Bass - Jungle (165 BPM, swing 52)
    { 1, StepPresetFamily::drumAndBass, "Drum & Bass - Jungle", "Jungle", 165000, 16, 52, 26, {{
        ps (0, StepPresetRole::kick, 124), ps (6, StepPresetRole::kick, 118), ps (10, StepPresetRole::kick, 110),
        ps (4, StepPresetRole::snare, 122), ps (12, StepPresetRole::snare, 122),
        ps (2, StepPresetRole::snare, 50), ps (8, StepPresetRole::snare, 48), ps (14, StepPresetRole::snare, 46),
        ps (0, StepPresetRole::closedHat, 70, 40), ps (1, StepPresetRole::closedHat, 70, 40),
        ps (2, StepPresetRole::closedHat, 70, 40), ps (3, StepPresetRole::closedHat, 70, 40),
        ps (4, StepPresetRole::closedHat, 70, 40), ps (5, StepPresetRole::closedHat, 70, 40),
        ps (6, StepPresetRole::closedHat, 70, 40), ps (7, StepPresetRole::closedHat, 70, 40),
        ps (8, StepPresetRole::closedHat, 70, 40), ps (9, StepPresetRole::closedHat, 70, 40),
        ps (10, StepPresetRole::closedHat, 70, 40), ps (11, StepPresetRole::closedHat, 70, 40),
        ps (12, StepPresetRole::closedHat, 70, 40), ps (13, StepPresetRole::closedHat, 70, 40),
        ps (14, StepPresetRole::closedHat, 70, 40), ps (15, StepPresetRole::closedHat, 70, 40),
        ps (1, StepPresetRole::perc, 64), ps (9, StepPresetRole::perc, 60)
    }} },

    // 2 - Drum & Bass - Neurofunk (174 BPM, swing 50)
    { 2, StepPresetFamily::drumAndBass, "Drum & Bass - Neurofunk", "Neurofunk", 174000, 16, 50, 22, {{
        ps (0, StepPresetRole::kick, 126), ps (10, StepPresetRole::kick, 118),
        ps (4, StepPresetRole::snare, 124), ps (12, StepPresetRole::snare, 124), ps (7, StepPresetRole::snare, 52),
        ps (0, StepPresetRole::closedHat, 74, 35), ps (1, StepPresetRole::closedHat, 74, 35),
        ps (2, StepPresetRole::closedHat, 74, 35), ps (3, StepPresetRole::closedHat, 74, 35),
        ps (4, StepPresetRole::closedHat, 74, 35), ps (5, StepPresetRole::closedHat, 74, 35),
        ps (6, StepPresetRole::closedHat, 74, 35), ps (7, StepPresetRole::closedHat, 74, 35),
        ps (8, StepPresetRole::closedHat, 74, 35), ps (9, StepPresetRole::closedHat, 74, 35),
        ps (10, StepPresetRole::closedHat, 74, 35), ps (11, StepPresetRole::closedHat, 74, 35),
        ps (12, StepPresetRole::closedHat, 74, 35), ps (13, StepPresetRole::closedHat, 74, 35),
        ps (14, StepPresetRole::closedHat, 74, 35), ps (15, StepPresetRole::closedHat, 74, 35),
        ps (14, StepPresetRole::openHat, 90, 55)
    }} },

    // 3 - Drum & Bass - Roller (174 BPM, swing 50)
    { 3, StepPresetFamily::drumAndBass, "Drum & Bass - Roller", "Roller", 174000, 16, 50, 25, {{
        ps (0, StepPresetRole::kick, 124), ps (6, StepPresetRole::kick, 116), ps (10, StepPresetRole::kick, 118),
        ps (4, StepPresetRole::snare, 120), ps (12, StepPresetRole::snare, 120), ps (7, StepPresetRole::snare, 46),
        ps (0, StepPresetRole::closedHat, 90, 40), ps (1, StepPresetRole::closedHat, 76, 40),
        ps (2, StepPresetRole::closedHat, 76, 40), ps (3, StepPresetRole::closedHat, 76, 40),
        ps (4, StepPresetRole::closedHat, 90, 40), ps (5, StepPresetRole::closedHat, 76, 40),
        ps (6, StepPresetRole::closedHat, 76, 40), ps (7, StepPresetRole::closedHat, 76, 40),
        ps (8, StepPresetRole::closedHat, 90, 40), ps (9, StepPresetRole::closedHat, 76, 40),
        ps (10, StepPresetRole::closedHat, 76, 40), ps (11, StepPresetRole::closedHat, 76, 40),
        ps (12, StepPresetRole::closedHat, 90, 40), ps (13, StepPresetRole::closedHat, 76, 40),
        ps (14, StepPresetRole::closedHat, 76, 40), ps (15, StepPresetRole::closedHat, 76, 40),
        ps (14, StepPresetRole::openHat, 86, 60),
        ps (2, StepPresetRole::perc, 60), ps (10, StepPresetRole::perc, 60)
    }} },

    // 4 - Drum & Bass - Techstep (174 BPM, swing 50)
    { 4, StepPresetFamily::drumAndBass, "Drum & Bass - Techstep", "Techstep", 174000, 16, 50, 23, {{
        ps (0, StepPresetRole::kick, 126), ps (10, StepPresetRole::kick, 118),
        ps (4, StepPresetRole::snare, 122), ps (12, StepPresetRole::snare, 122), ps (7, StepPresetRole::snare, 48),
        ps (0, StepPresetRole::closedHat, 72, 35), ps (1, StepPresetRole::closedHat, 72, 35),
        ps (2, StepPresetRole::closedHat, 72, 35), ps (3, StepPresetRole::closedHat, 72, 35),
        ps (4, StepPresetRole::closedHat, 72, 35), ps (5, StepPresetRole::closedHat, 72, 35),
        ps (6, StepPresetRole::closedHat, 72, 35), ps (7, StepPresetRole::closedHat, 72, 35),
        ps (8, StepPresetRole::closedHat, 72, 35), ps (9, StepPresetRole::closedHat, 72, 35),
        ps (10, StepPresetRole::closedHat, 72, 35), ps (11, StepPresetRole::closedHat, 72, 35),
        ps (12, StepPresetRole::closedHat, 72, 35), ps (13, StepPresetRole::closedHat, 72, 35),
        ps (14, StepPresetRole::closedHat, 72, 35), ps (15, StepPresetRole::closedHat, 72, 35),
        ps (14, StepPresetRole::openHat, 84, 55),
        ps (6, StepPresetRole::perc, 62)
    }} },

    // 5 - Drum & Bass - Halftime (87 BPM, swing 50)
    { 5, StepPresetFamily::drumAndBass, "Drum & Bass - Halftime", "Halftime", 87000, 16, 50, 12, {{
        ps (0, StepPresetRole::kick, 124), ps (6, StepPresetRole::kick, 116),
        ps (8, StepPresetRole::snare, 122),
        ps (0, StepPresetRole::closedHat, 80, 45), ps (2, StepPresetRole::closedHat, 80, 45),
        ps (4, StepPresetRole::closedHat, 80, 45), ps (6, StepPresetRole::closedHat, 80, 45),
        ps (8, StepPresetRole::closedHat, 80, 45), ps (10, StepPresetRole::closedHat, 80, 45),
        ps (12, StepPresetRole::closedHat, 80, 45), ps (14, StepPresetRole::closedHat, 80, 45),
        ps (14, StepPresetRole::openHat, 84, 60)
    }} },

    // 6 - House - Deep (122 BPM, swing 54)
    { 6, StepPresetFamily::house, "House - Deep", "Deep", 122000, 16, 54, 18, {{
        ps (0, StepPresetRole::kick, 120), ps (4, StepPresetRole::kick, 120),
        ps (8, StepPresetRole::kick, 120), ps (12, StepPresetRole::kick, 120),
        ps (4, StepPresetRole::clap, 108), ps (12, StepPresetRole::clap, 108),
        ps (2, StepPresetRole::closedHat, 84, 50), ps (6, StepPresetRole::closedHat, 84, 50),
        ps (10, StepPresetRole::closedHat, 84, 50), ps (14, StepPresetRole::closedHat, 84, 50),
        ps (1, StepPresetRole::perc, 64, 70), ps (5, StepPresetRole::perc, 64, 70),
        ps (9, StepPresetRole::perc, 64, 70), ps (13, StepPresetRole::perc, 64, 70),
        ps (2, StepPresetRole::openHat, 76, 65), ps (6, StepPresetRole::openHat, 76, 65),
        ps (10, StepPresetRole::openHat, 76, 65), ps (14, StepPresetRole::openHat, 76, 65)
    }} },

    // 7 - House - Tech (126 BPM, swing 52)
    { 7, StepPresetFamily::house, "House - Tech", "Tech", 126000, 16, 52, 28, {{
        ps (0, StepPresetRole::kick, 122), ps (4, StepPresetRole::kick, 122),
        ps (8, StepPresetRole::kick, 122), ps (12, StepPresetRole::kick, 122),
        ps (4, StepPresetRole::clap, 112), ps (12, StepPresetRole::clap, 112),
        ps (0, StepPresetRole::closedHat, 72, 40), ps (1, StepPresetRole::closedHat, 72, 40),
        ps (2, StepPresetRole::closedHat, 72, 40), ps (3, StepPresetRole::closedHat, 72, 40),
        ps (4, StepPresetRole::closedHat, 72, 40), ps (5, StepPresetRole::closedHat, 72, 40),
        ps (6, StepPresetRole::closedHat, 72, 40), ps (7, StepPresetRole::closedHat, 72, 40),
        ps (8, StepPresetRole::closedHat, 72, 40), ps (9, StepPresetRole::closedHat, 72, 40),
        ps (10, StepPresetRole::closedHat, 72, 40), ps (11, StepPresetRole::closedHat, 72, 40),
        ps (12, StepPresetRole::closedHat, 72, 40), ps (13, StepPresetRole::closedHat, 72, 40),
        ps (14, StepPresetRole::closedHat, 72, 40), ps (15, StepPresetRole::closedHat, 72, 40),
        ps (2, StepPresetRole::openHat, 86, 60), ps (6, StepPresetRole::openHat, 86, 60),
        ps (10, StepPresetRole::openHat, 86, 60), ps (14, StepPresetRole::openHat, 86, 60),
        ps (6, StepPresetRole::perc, 70, 50), ps (14, StepPresetRole::perc, 70, 50)
    }} },

    // 8 - House - Chicago (120 BPM, swing 56)
    { 8, StepPresetFamily::house, "House - Chicago", "Chicago", 120000, 16, 56, 14, {{
        ps (0, StepPresetRole::kick, 118), ps (4, StepPresetRole::kick, 118),
        ps (8, StepPresetRole::kick, 118), ps (12, StepPresetRole::kick, 118),
        ps (4, StepPresetRole::clap, 106), ps (12, StepPresetRole::clap, 106),
        ps (2, StepPresetRole::closedHat, 88, 55), ps (6, StepPresetRole::closedHat, 88, 55),
        ps (10, StepPresetRole::closedHat, 88, 55), ps (14, StepPresetRole::closedHat, 88, 55),
        ps (1, StepPresetRole::perc, 60, 70), ps (5, StepPresetRole::perc, 60, 70),
        ps (9, StepPresetRole::perc, 60, 70), ps (13, StepPresetRole::perc, 60, 70)
    }} },

    // 9 - Hardstyle - Euphoric (150 BPM, swing 50)
    { 9, StepPresetFamily::hardstyle, "Hardstyle - Euphoric", "Euphoric", 150000, 16, 50, 27, {{
        ps (0, StepPresetRole::kick, 127), ps (4, StepPresetRole::kick, 127),
        ps (8, StepPresetRole::kick, 127), ps (12, StepPresetRole::kick, 127),
        ps (2, StepPresetRole::bass, 120), ps (6, StepPresetRole::bass, 120),
        ps (10, StepPresetRole::bass, 120), ps (14, StepPresetRole::bass, 120),
        ps (4, StepPresetRole::clap, 118), ps (12, StepPresetRole::clap, 118),
        ps (0, StepPresetRole::closedHat, 66, 30), ps (1, StepPresetRole::closedHat, 66, 30),
        ps (2, StepPresetRole::closedHat, 66, 30), ps (3, StepPresetRole::closedHat, 66, 30),
        ps (4, StepPresetRole::closedHat, 66, 30), ps (5, StepPresetRole::closedHat, 66, 30),
        ps (6, StepPresetRole::closedHat, 66, 30), ps (7, StepPresetRole::closedHat, 66, 30),
        ps (8, StepPresetRole::closedHat, 66, 30), ps (9, StepPresetRole::closedHat, 66, 30),
        ps (10, StepPresetRole::closedHat, 66, 30), ps (11, StepPresetRole::closedHat, 66, 30),
        ps (12, StepPresetRole::closedHat, 66, 30), ps (13, StepPresetRole::closedHat, 66, 30),
        ps (14, StepPresetRole::closedHat, 66, 30), ps (15, StepPresetRole::closedHat, 66, 30),
        ps (15, StepPresetRole::snare, 112, 50, 2)
    }} },

    // 10 - Hardstyle - Rawstyle (155 BPM, swing 50)
    { 10, StepPresetFamily::hardstyle, "Hardstyle - Rawstyle", "Rawstyle", 155000, 16, 50, 26, {{
        ps (0, StepPresetRole::kick, 127), ps (4, StepPresetRole::kick, 127),
        ps (8, StepPresetRole::kick, 127), ps (12, StepPresetRole::kick, 127),
        ps (2, StepPresetRole::bass, 124), ps (6, StepPresetRole::bass, 124),
        ps (10, StepPresetRole::bass, 124), ps (14, StepPresetRole::bass, 124),
        ps (4, StepPresetRole::clap, 122), ps (12, StepPresetRole::clap, 122),
        ps (0, StepPresetRole::closedHat, 70, 25), ps (1, StepPresetRole::closedHat, 70, 25),
        ps (2, StepPresetRole::closedHat, 70, 25), ps (3, StepPresetRole::closedHat, 70, 25),
        ps (4, StepPresetRole::closedHat, 70, 25), ps (5, StepPresetRole::closedHat, 70, 25),
        ps (6, StepPresetRole::closedHat, 70, 25), ps (7, StepPresetRole::closedHat, 70, 25),
        ps (8, StepPresetRole::closedHat, 70, 25), ps (9, StepPresetRole::closedHat, 70, 25),
        ps (10, StepPresetRole::closedHat, 70, 25), ps (11, StepPresetRole::closedHat, 70, 25),
        ps (12, StepPresetRole::closedHat, 70, 25), ps (13, StepPresetRole::closedHat, 70, 25),
        ps (14, StepPresetRole::closedHat, 70, 25), ps (15, StepPresetRole::closedHat, 70, 25)
    }} },

    // 11 - Hardstyle - Hardcore (175 BPM, swing 50)
    { 11, StepPresetFamily::hardstyle, "Hardstyle - Hardcore", "Hardcore", 175000, 16, 50, 27, {{
        ps (0, StepPresetRole::kick, 127), ps (4, StepPresetRole::kick, 127),
        ps (8, StepPresetRole::kick, 127), ps (12, StepPresetRole::kick, 127),
        ps (2, StepPresetRole::bass, 122), ps (6, StepPresetRole::bass, 122),
        ps (10, StepPresetRole::bass, 122), ps (14, StepPresetRole::bass, 122),
        ps (4, StepPresetRole::clap, 122), ps (12, StepPresetRole::clap, 122),
        ps (0, StepPresetRole::closedHat, 68, 28), ps (1, StepPresetRole::closedHat, 68, 28),
        ps (2, StepPresetRole::closedHat, 68, 28), ps (3, StepPresetRole::closedHat, 68, 28),
        ps (4, StepPresetRole::closedHat, 68, 28), ps (5, StepPresetRole::closedHat, 68, 28),
        ps (6, StepPresetRole::closedHat, 68, 28), ps (7, StepPresetRole::closedHat, 68, 28),
        ps (8, StepPresetRole::closedHat, 68, 28), ps (9, StepPresetRole::closedHat, 68, 28),
        ps (10, StepPresetRole::closedHat, 68, 28), ps (11, StepPresetRole::closedHat, 68, 28),
        ps (12, StepPresetRole::closedHat, 68, 28), ps (13, StepPresetRole::closedHat, 68, 28),
        ps (14, StepPresetRole::closedHat, 68, 28), ps (15, StepPresetRole::closedHat, 68, 28),
        ps (14, StepPresetRole::snare, 118, 50, 2)
    }} },

    // 12 - Hardstyle - Gabba (190 BPM, swing 50)
    { 12, StepPresetFamily::hardstyle, "Hardstyle - Gabba", "Gabba", 190000, 16, 50, 22, {{
        ps (0, StepPresetRole::kick, 127), ps (4, StepPresetRole::kick, 127),
        ps (8, StepPresetRole::kick, 127), ps (12, StepPresetRole::kick, 127),
        ps (4, StepPresetRole::clap, 124), ps (12, StepPresetRole::clap, 124),
        ps (0, StepPresetRole::closedHat, 60, 20), ps (1, StepPresetRole::closedHat, 60, 20),
        ps (2, StepPresetRole::closedHat, 60, 20), ps (3, StepPresetRole::closedHat, 60, 20),
        ps (4, StepPresetRole::closedHat, 60, 20), ps (5, StepPresetRole::closedHat, 60, 20),
        ps (6, StepPresetRole::closedHat, 60, 20), ps (7, StepPresetRole::closedHat, 60, 20),
        ps (8, StepPresetRole::closedHat, 60, 20), ps (9, StepPresetRole::closedHat, 60, 20),
        ps (10, StepPresetRole::closedHat, 60, 20), ps (11, StepPresetRole::closedHat, 60, 20),
        ps (12, StepPresetRole::closedHat, 60, 20), ps (13, StepPresetRole::closedHat, 60, 20),
        ps (14, StepPresetRole::closedHat, 60, 20), ps (15, StepPresetRole::closedHat, 60, 20)
    }} }
}};

//==============================================================================
// The table's build gate (constexpr; no juce::String here so it can run in a
// static_assert).
//==============================================================================
[[nodiscard]] constexpr bool sameChars (const char* a, const char* b) noexcept
{
    if (a == nullptr || b == nullptr)
        return false;
    while (*a != 0 && *b != 0)
    {
        if (*a != *b)
            return false;
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

// The per-preset body of the table gate (epic-1 retro A6 / F7: pinnable from
// the tests — a pure constexpr predicate over one preset).
[[nodiscard]] constexpr bool stepPresetWellFormed (const StepPreset& p) noexcept
{
    if (p.label == nullptr || p.label[0] == 0 || p.subgenre == nullptr || p.subgenre[0] == 0)
        return false;
    for (const char* c = p.label; *c != 0; ++c)
        if (*c < 32 || *c > 126)
            return false;
    for (const char* c = p.subgenre; *c != 0; ++c)
        if (*c < 32 || *c > 126)
            return false;
    if (p.nativeMilliBpm < gc::core::kTempoControlMinMilliBpm
        || p.nativeMilliBpm > gc::core::kTempoControlMaxMilliBpm)
        return false;
    if (p.length < gc::core::kMinPatternLength || p.length > gc::core::kMaxPatternLength)
        return false;
    if (p.swing < gc::core::kMinSwingPercent || p.swing > gc::core::kMaxSwingPercent)
        return false;
    if (p.stepCount > kMaxStepPresetSteps)
        return false;
    for (int j = 0; j < (int) p.stepCount; ++j)
    {
        const auto& s = p.steps[(std::size_t) j];
        if ((int) s.step >= p.length || s.velocity < gc::core::kMinStepVelocity
            || s.velocity > gc::core::kMaxVelocity
            || s.length < gc::core::kStepLengthNatural || s.length > gc::core::kMaxStepLengthPercent
            || s.ratchet < gc::core::kMinRatchet || s.ratchet > gc::core::kMaxRatchet)
            return false;
        for (int k = 0; k < j; ++k)
        {
            const auto& t = p.steps[(std::size_t) k];
            if (t.step == s.step && t.role == s.role)
                return false;
        }
    }
    return true;
}

[[nodiscard]] constexpr bool stepPresetTableWellFormed() noexcept
{
    for (int i = 0; i < kStepPresetCount; ++i)
    {
        const auto& p = kStepPresets[(std::size_t) i];
        if (p.id != i)
            return false;
        if (! stepPresetWellFormed (p))
            return false;
        for (int j = 0; j < i; ++j)
            if (sameChars (p.label, kStepPresets[(std::size_t) j].label))
                return false;
    }
    return true;
}

static_assert (stepPresetTableWellFormed(), "the story-20 preset table is malformed");

[[nodiscard]] constexpr const StepPreset* stepPresetById (int id) noexcept
{
    return id >= 0 && id < kStepPresetCount ? &kStepPresets[(std::size_t) id] : nullptr;
}

[[nodiscard]] constexpr const char* stepPresetRoleName (StepPresetRole role) noexcept
{
    switch (role)
    {
        case StepPresetRole::kick:      return "Kick";
        case StepPresetRole::snare:     return "Snare";
        case StepPresetRole::clap:      return "Clap";
        case StepPresetRole::closedHat: return "Closed Hat";
        case StepPresetRole::openHat:   return "Open Hat";
        case StepPresetRole::perc:      return "Perc";
        case StepPresetRole::bass:      return "Bass";
    }
    return "?";
}

//==============================================================================
// The role -> pad mapping over the SELECTED bank's assigned SAMPLE names.
//==============================================================================
struct RoleMapping
{
    std::array<int, kStepPresetRoleCount> pad {};   // -1 = unmatched

    [[nodiscard]] bool matched (StepPresetRole role) const noexcept
    {
        return pad[(std::size_t) role] >= 0;
    }

    [[nodiscard]] int matchedCount() const noexcept
    {
        int n = 0;
        for (const int p : pad)
            n += p >= 0 ? 1 : 0;
        return n;
    }
};

// names[p] is the library display name of the pad's assigned sample ("" = none);
// eligible[p] excludes melodic programs and empty pads. Pure and deterministic.
[[nodiscard]] RoleMapping mapPresetRoles (const std::array<juce::String, gc::core::kPadsPerBank>& names,
                                         const std::array<bool, gc::core::kPadsPerBank>& eligible) noexcept;

struct PresetStepBuild
{
    std::vector<project::PatternStep> steps;    // sorted canonically (step, bank, pad, note)
    std::vector<StepPresetRole> unmatched;      // roles the preset uses that have no pad, enum order
};

[[nodiscard]] PresetStepBuild buildPresetSteps (const StepPreset& preset, int bank, const RoleMapping& mapping);

// The number of records buildPresetSteps would emit (one per preset step whose
// role is mapped). The confirm card states THIS count, never the preset's raw
// stepCount, so a partial kit's prompt never overstates the overwrite.
[[nodiscard]] int builtStepCount (const StepPreset& preset, const RoleMapping& mapping) noexcept;


} // namespace gc::core::seq

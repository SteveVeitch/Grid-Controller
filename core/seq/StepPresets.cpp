#include "seq/StepPresets.h"

#include <algorithm>

namespace gc::core::seq
{
namespace
{
// Lowercase, unify separators to spaces, pad with spaces so token checks are
// exact ("hat" never matches inside "what").
[[nodiscard]] juce::String normalisedName (const juce::String& raw)
{
    auto s = raw.toLowerCase();
    s = s.replaceCharacter ('_', ' ').replaceCharacter ('-', ' ').replaceCharacter ('.', ' ');
    while (s.contains ("  "))
        s = s.replace ("  ", " ");
    return " " + s.trim() + " ";
}

[[nodiscard]] bool hasToken (const juce::String& padded, const char* alias)
{
    return padded.contains (juce::String (" ") + alias + " ");
}

[[nodiscard]] bool hasSub (const juce::String& normalised, const char* alias)
{
    return normalised.contains (alias);
}

// The role a sample name claims, or -1. Rules run specific -> generic, so
// "open hat" wins before "hat" and "bass drum" wins before "bass".
[[nodiscard]] int roleForName (const juce::String& raw)
{
    if (raw.trim().isEmpty())
        return -1;
    const auto padded = normalisedName (raw);
    const auto norm = padded.trim();
    const bool hatish = hasSub (norm, "hat") || hasToken (padded, "hh") || hasToken (padded, "hihat")
                        || hasToken (padded, "hi hat");

    // "Op Hat" / "OP HH" are the common kit abbreviation for an open hat; the
    // padded token check keeps "op" from matching inside another word.
    const bool openish = (hasSub (norm, "open") && hatish) || hasToken (padded, "oh") || hasToken (padded, "op");
    if (openish)
        return (int) StepPresetRole::openHat;
    if ((hatish || hasSub (norm, "closed") || hasToken (padded, "ch")) && ! openish)
        return (int) StepPresetRole::closedHat;
    if (hasSub (norm, "clap") || hasToken (padded, "cp"))
        return (int) StepPresetRole::clap;
    if (hasSub (norm, "snare") || hasToken (padded, "sd"))
        return (int) StepPresetRole::snare;
    if (hasSub (norm, "kick") || hasSub (norm, "bass drum") || hasSub (norm, "bassdrum")
        || hasSub (norm, "bdrum") || hasToken (padded, "bd"))
        return (int) StepPresetRole::kick;
    if (hasSub (norm, "bass") || hasSub (norm, "sub") || hasSub (norm, "reese"))
        return (int) StepPresetRole::bass;
    if (hasSub (norm, "perc") || hasSub (norm, "tom") || hasSub (norm, "rim") || hasSub (norm, "shaker")
        || hasSub (norm, "conga") || hasSub (norm, "bongo") || hasSub (norm, "cowbell")
        || hasSub (norm, "clave") || hasSub (norm, "block") || hasSub (norm, "wood")
        || hasSub (norm, "tamb") || hasSub (norm, "cabasa") || hasSub (norm, "guiro"))
        return (int) StepPresetRole::perc;
    return -1;
}
} // namespace

RoleMapping mapPresetRoles (const std::array<juce::String, gc::core::kPadsPerBank>& names,
                            const std::array<bool, gc::core::kPadsPerBank>& eligible) noexcept
{
    RoleMapping mapping;
    mapping.pad.fill (-1);
    for (int pad = 0; pad < gc::core::kPadsPerBank; ++pad)
    {
        if (! eligible[(std::size_t) pad])
            continue;
        const int role = roleForName (names[(std::size_t) pad]);
        if (role < 0 || mapping.pad[(std::size_t) role] >= 0)
            continue;   // an unmatched name, or the role already claimed by a lower pad
        mapping.pad[(std::size_t) role] = pad;   // one pad holds one role; lowest pad wins
    }
    return mapping;
}

PresetStepBuild buildPresetSteps (const StepPreset& preset, int bank, const RoleMapping& mapping)
{
    PresetStepBuild build;
    std::array<bool, kStepPresetRoleCount> used {};

    for (int i = 0; i < (int) preset.stepCount; ++i)
    {
        const auto& s = preset.steps[(std::size_t) i];
        used[(std::size_t) s.role] = true;
        const int pad = mapping.pad[(std::size_t) s.role];
        if (pad < 0)
            continue;   // unmatched: silent, reported below

        project::PatternStep step;
        step.bank = bank;
        step.pad = pad;
        step.step = (int) s.step;
        step.on = 1;
        step.velocity = (int) s.velocity;
        step.probability = gc::core::kDefaultStepProbability;
        step.ratchet = (int) s.ratchet;
        step.length = (int) s.length;
        step.offset = 0;
        step.note = gc::core::kNoteUnset;
        build.steps.push_back (step);
    }

    std::sort (build.steps.begin(), build.steps.end(), [] (const project::PatternStep& a, const project::PatternStep& b)
    {
        if (a.step != b.step) return a.step < b.step;
        if (a.bank != b.bank) return a.bank < b.bank;
        if (a.pad != b.pad) return a.pad < b.pad;
        return a.note < b.note;
    });

    for (int r = 0; r < kStepPresetRoleCount; ++r)
        if (used[(std::size_t) r] && mapping.pad[(std::size_t) r] < 0)
            build.unmatched.push_back ((StepPresetRole) r);

    return build;
}

int builtStepCount (const StepPreset& preset, const RoleMapping& mapping) noexcept
{
    int n = 0;
    for (int i = 0; i < (int) preset.stepCount; ++i)
    {
        const auto role = preset.steps[(std::size_t) i].role;
        n += mapping.pad[(std::size_t) role] >= 0 ? 1 : 0;
    }
    return n;
}

} // namespace gc::core::seq

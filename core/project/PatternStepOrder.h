#pragma once

#include <algorithm>
#include <vector>

#include "project/ProjectDoc.h"

namespace gc::core::project
{
// The canonical pattern-step order: (step, bank, pad, note). The ONE comparator
// for the doc's canonical order, the loader/commands' set comparisons and the
// preset builder (Epic 1 retro A11 / F13).
[[nodiscard]] inline bool stepOrderLess (const PatternStep& a, const PatternStep& b) noexcept
{
    if (a.step != b.step) return a.step < b.step;
    if (a.bank != b.bank) return a.bank < b.bank;
    if (a.pad != b.pad) return a.pad < b.pad;
    return a.note < b.note;
}

inline void sortStepsCanonical (std::vector<PatternStep>& steps)
{
    std::sort (steps.begin(), steps.end(), stepOrderLess);
}
} // namespace gc::core::project

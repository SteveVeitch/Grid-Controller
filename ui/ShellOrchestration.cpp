#include "ui/ShellOrchestration.h"

#include <algorithm>

namespace gc::ui::shell
{
//==============================================================================
// Section 27-A: support helpers.
//==============================================================================

const gc::core::project::PatternStep* findStep (const gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex)
{
    for (const auto& step : pattern.steps)
        if (step.bank == bank && step.pad == pad && step.step == stepIndex)
            return &step;
    return nullptr;
}

const gc::core::project::PatternStep* findNoteRecord (const gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex, int note)
{
    for (const auto& step : pattern.steps)
        if (step.bank == bank && step.pad == pad && step.step == stepIndex && step.note == note)
            return &step;
    return nullptr;
}

void eraseNoteRecord (gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex, int note)
{
    for (auto it = pattern.steps.begin(); it != pattern.steps.end(); ++it)
        if (it->bank == bank && it->pad == pad && it->step == stepIndex && it->note == note)
        {
            pattern.steps.erase (it);
            return;
        }
}

void eraseStep (gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex)
{
    for (auto it = pattern.steps.begin(); it != pattern.steps.end(); ++it)
        if (it->bank == bank && it->pad == pad && it->step == stepIndex)
        {
            pattern.steps.erase (it);
            return;
        }
}

juce::String refusalTextFor (const gc::core::engine::Refusal& refusal)
{
    switch (refusal.code)
    {
        case gc::core::engine::RefusalCode::voiceBudgetExhausted:
            return juce::String::formatted ("voice budget: %d active of %d (pad at %d of %d) - hit refused",
                                            (int) refusal.numberA, (int) gc::core::kMaxVoices,
                                            (int) refusal.numberB, (int) gc::core::kMaxVoicesPerProgram);
        case gc::core::engine::RefusalCode::hydrationFailed:
            return juce::String ("hydration failed: ") + juce::String (refusal.detail);
        case gc::core::engine::RefusalCode::ingressQueueFull:
            return juce::String::formatted ("ingress ring full: %d dropped hits", (int) refusal.numberA);
        case gc::core::engine::RefusalCode::seqWindowOverflow:
            return juce::String::formatted ("sequencer window overflow: %d events against %d capacity - refused",
                                            (int) refusal.numberA, (int) refusal.numberB);
        case gc::core::engine::RefusalCode::recordRingFull:
            return juce::String::formatted ("record ring full: %d recorded hits dropped",
                                            (int) refusal.numberA);
        case gc::core::engine::RefusalCode::repeatWindowOverflow:
            return juce::String::formatted ("note-repeat window overflow: %d events against %d capacity - refused",
                                            (int) refusal.numberA, (int) refusal.numberB);
        case gc::core::engine::RefusalCode::commandRefused:
        {
            const juce::String detail (refusal.detail);
            return detail.isNotEmpty() ? juce::String ("refused: ") + detail
                                       : juce::String ("command refused");
        }
        case gc::core::engine::RefusalCode::performanceRefused:
            return juce::String::formatted ("playback-only (Bluetooth): performance hit refused - %d dropped this session",
                                            (int) refusal.numberA);
        case gc::core::engine::RefusalCode::recordPairTableFull:
            return juce::String::formatted ("record pairing table full: %d recorded press(es) unpaired (committed at natural length)",
                                            (int) refusal.numberA);
        case gc::core::engine::RefusalCode::none:
        default:
            return {};
    }
}
} // namespace gc::ui::shell

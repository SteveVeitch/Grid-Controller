#pragma once

// The persisted-history factory (Epic 1 retro A11, story 26.3): one rebuild
// function per record shape and one handler row per op string (each op
// occurs in exactly one branch, so first-match order never mattered). The 25
// branch bodies were moved verbatim from makeCommandPairFromRecord; every
// refusal text and return value is unchanged.

#include <juce_core/juce_core.h>

#include <array>

#include "undo/DocCommandsSupport.h"
#include "undo/UndoCommand.h"

namespace gc::core::undo
{
namespace detail
{
using RecordRebuilder = bool (*) (const juce::String& op, const juce::var& record,
                                    CommandPair& outPair, juce::String& outReason);

[[nodiscard]] bool rebuildSetTempoRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetCaptureTierRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetTrackMixerRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildAddTrackRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetInsertRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetMasterMixerRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetSendRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildAddAssetRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetPadProgramRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetStepRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetStepNoteRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetPatternLengthRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetCountInBarsRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildCommitTakeRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildQuantiseRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildImportPadKitRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetPadAssignmentRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildAddClipRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetClipRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildLoadClipRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildCommitArrangementRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetSpanRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildAddRegionRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildSetRegionRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildApplyStepPresetRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);
[[nodiscard]] bool rebuildImportPatternRecord (const juce::String& op, const juce::var& record,
                          CommandPair& outPair, juce::String& outReason);

} // namespace detail

struct DocCommandRecordHandler
{
    const char* op;
    detail::RecordRebuilder rebuild;
};

// One row per op string, in the factory's original branch order.
inline constexpr std::array<DocCommandRecordHandler, 32> kDocCommandRecordHandlers = {{
    { "setTempo", &detail::rebuildSetTempoRecord },
    { "setCaptureTier", &detail::rebuildSetCaptureTierRecord },
    { "setTrackMixer", &detail::rebuildSetTrackMixerRecord },
    { "addTrack", &detail::rebuildAddTrackRecord },
    { "removeTrack", &detail::rebuildAddTrackRecord },
    { "setInsert", &detail::rebuildSetInsertRecord },
    { "setMasterMixer", &detail::rebuildSetMasterMixerRecord },
    { "setSend", &detail::rebuildSetSendRecord },
    { "addAsset", &detail::rebuildAddAssetRecord },
    { "removeAsset", &detail::rebuildAddAssetRecord },
    { "setPadProgram", &detail::rebuildSetPadProgramRecord },
    { "setStep", &detail::rebuildSetStepRecord },
    { "setStepNote", &detail::rebuildSetStepNoteRecord },
    { "setPatternLength", &detail::rebuildSetPatternLengthRecord },
    { "setSwing", &detail::rebuildSetPatternLengthRecord },
    { "setCountInBars", &detail::rebuildSetCountInBarsRecord },
    { "setQuantiseStrength", &detail::rebuildSetCountInBarsRecord },
    { "commitTake", &detail::rebuildCommitTakeRecord },
    { "quantise", &detail::rebuildQuantiseRecord },
    { "importPadKit", &detail::rebuildImportPadKitRecord },
    { "setPadAssignment", &detail::rebuildSetPadAssignmentRecord },
    { "addClip", &detail::rebuildAddClipRecord },
    { "removeClip", &detail::rebuildAddClipRecord },
    { "setClip", &detail::rebuildSetClipRecord },
    { "loadClip", &detail::rebuildLoadClipRecord },
    { "commitArrangement", &detail::rebuildCommitArrangementRecord },
    { "setSpan", &detail::rebuildSetSpanRecord },
    { "addRegion", &detail::rebuildAddRegionRecord },
    { "removeRegion", &detail::rebuildAddRegionRecord },
    { "setRegion", &detail::rebuildSetRegionRecord },
    { "applyStepPreset", &detail::rebuildApplyStepPresetRecord },
    { "importPattern", &detail::rebuildImportPatternRecord }
}};

[[nodiscard]] bool makeCommandPairFromRecord (const juce::String& op, const juce::var& record,
                                              CommandPair& outPair, juce::String& outReason);

} // namespace gc::core::undo

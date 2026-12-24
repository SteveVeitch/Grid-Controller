#pragma once

// Story 27 (Epic 1 retro A10): the shared shell orchestration that used to be
// duplicated between shells/windows/main.cpp (class UiSession) and
// shells/android/SpikeUi.cpp (class PadSession). Every function here is the
// common body of an identical shell-twin pair; anything genuinely platform-
// specific (pickers, JNI, the audio port, the adapter types) stays in the
// shell as an argument or a callback. Behaviour-identical extraction: no
// string, order or default changes.
//
// The tree includes core headers and ui/ headers only (AD-1) - never a shell
// header. Both shells and gc_ui_tests link gc_ui.

#include <juce_core/juce_core.h>

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "io/IPlatformServicesPort.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "ui/MainView.h"

namespace gc::ui::shell
{
//==============================================================================
// Section 27-A: support helpers (the pattern mirror's slot lookup/clear and
// the refusal readout the transport strip shows).
//==============================================================================

// Story 9: the pattern mirror's slot lookup/clear (at most one record per
// (bank, pad, step) - the doc invariant the ONE validator and the commands
// maintain; the mirror obeys the same shape).
[[nodiscard]] const gc::core::project::PatternStep* findStep (const gc::core::project::Pattern& pattern,
                                                              int bank, int pad, int stepIndex);

// Story 12: the NOTE-QUALIFIED lookup/clear (the note editor's and the
// NOTE-mode takes' record identity - a chord on one pad is several note-keyed
// records on the same slot).
[[nodiscard]] const gc::core::project::PatternStep* findNoteRecord (const gc::core::project::Pattern& pattern,
                                                                    int bank, int pad, int stepIndex, int note);

void eraseNoteRecord (gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex, int note);

void eraseStep (gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex);

// The refusal readout the transport strip shows (the UI materialises the
// string from telemetry - never on RT). The code names the budget; the
// numbers carry the 64/32 story-7 pair for the voice budget, and the story-9
// pair (attempted/capacity) for the sequencer window.
[[nodiscard]] juce::String refusalTextFor (const gc::core::engine::Refusal& refusal);
} // namespace gc::ui::shell

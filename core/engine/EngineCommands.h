#pragma once

#include <cstdint>
#include <memory>

#include "undo/UndoCommand.h"

namespace gc::core::engine
{
// AD-22: every engine command carries an explicit target end-state (never a bare
// toggle) and a monotonic sequence number minted by the producer. The engine
// applies each command at most once (a stale duplicate whose sequence is at or
// below the applied watermark is dropped) and telemetry carries the last-applied
// watermark so the UI never issues a command based on state older than its last
// acknowledgement.
//
// These are ENGINE commands, not project commands (DocCommands.h stays the doc
// side): transport position/state is engine state, snapshot/telemetry-exchanged
// and never undoable (AD-24). The one engine command that touches project state
// is docCommand — it carries an undo::UndoCommand and is applied on the engine
// thread through the undo stack, which makes the engine thread the single doc
// mutator while it runs (AD-3: command producers serialise onto the engine
// thread; the QuiescenceGate discipline inside push carries over unchanged).
enum class CommandKind : std::uint8_t
{
    transportPlay,      // target end-state: transport playing
    transportStop,      // target end-state: transport stopped (position preserved)
    transportLocate,    // target end-state: playhead at positionSamples (>= 0)
    metronomeSet,       // target end-state: metronome explicitly on/off
    mixerPreviewSet,    // target end-state: the track's live level/pan (a non-undoable gesture preview, AD-10)
    mixerPreviewClear,  // target end-state: no live preview on the track
    padMuteSet,         // target end-state: the pad explicitly muted/unmuted (story 6, AD-22/AD-24)
    docCommand          // apply the carried project command on the engine thread
};

struct EngineCommand
{
    std::uint64_t sequence = 0;                 // monotonic, producer-minted (AD-22)
    CommandKind kind = CommandKind::transportStop;

    // transportLocate target (integer samples at the project rate):
    std::int64_t positionSamples = 0;
    // metronomeSet / padMuteSet target:
    bool enable = false;
    // mixer preview target (the doc's persisted ranges: level 0..1000, pan -100..100):
    std::int64_t trackId = 0;
    int level = 0;
    int pan = 0;
    // padMuteSet target (padId = bank * kPadsPerBank + pad, 0..kPadCount-1):
    int padId = -1;
    // docCommand payload (applied through the undo stack on the engine thread):
    std::unique_ptr<undo::UndoCommand> doc;
};
} // namespace gc::core::engine

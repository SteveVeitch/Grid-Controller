#pragma once

#include <cstdint>
#include <memory>

#include <juce_core/juce_core.h>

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
    // Story 13 (AD-10): the send drag's and the insert editor's non-undoable
    // previews — one live drag per track (the mixer pane's slots), applied
    // into the STAGING snapshot at publish; cleared by the committing doc
    // revision or an explicit clear. Send: trackId + `group` (the bus 1..4) +
    // `value` (the amount 0..127). Insert: trackId (kNoTrackId = master) +
    // `layerIndex` (the slot) + `paramId` (−1 = the type switch, `value` the
    // type; 0..3 the parameter index) + `value`.
    mixerSendPreviewSet,
    mixerSendPreviewClear,
    insertPreviewSet,
    insertPreviewClear,
    padMuteSet,         // target end-state: the pad explicitly muted/unmuted (story 6, AD-22/AD-24)
    // Story 7 (AD-10): the editor's non-undoable layer-parameter previews —
    // one live drag per pad, applied into the STAGING snapshot at publish with
    // the playback data re-derived on the engine thread; cleared by the
    // committing doc revision or an explicit clear.
    padProgramPreviewSet,
    padProgramPreviewClear,
    // Story 7 (AD-22/AD-24): mute-group ACTIVITY is engine state with an
    // explicit target end-state and a sequence number, exactly like pad mute.
    setMuteGroup,
    // Story 10 (AD-22/AD-24): record arm and note repeat are engine state with
    // explicit target end-states (the padMuteSet pattern — commanded-overlay
    // derivation, never stale telemetry); the held-pad mask is the note-repeat
    // scheduler's input (`enable` carries the hold state, `value` the velocity
    // a held pad re-fires at).
    recordArmSet,
    noteRepeatSet,
    padHeldSet,
    // Story 11 (AD-21/AD-22): the mic-capture gate is ONE engine-owned flag —
    // a target-state command (the padMuteSet pattern), evaluated per buffer
    // (the RT acquires the snapshot carrying it every buffer), published in
    // telemetry with a gate generation so the shells never act on stale state.
    // Commanded state, never telemetry-derived; the shells execute the
    // finalise but never own the gate truth. NOT a seqDirty_ op: the gate
    // touches no musical time. Dormant (allowed) until story 18's route
    // detection drives it.
    micCaptureGateSet,
    // Story 11 (AD-18/AD-22): the audition-stop request — the sanctioned
    // non-RT termination path. The RT applies the cut at its next buffer
    // (the pad-mute cut mechanism class: the shared fast ramp, voices for
    // that hash only); the non-RT side never models or mutates voice state.
    // A stop with nothing playing is a silent no-op.
    stopHashVoices,
    // Story 13 (D4/AD-22/AD-24): track MUTE and SOLO are ENGINE state (never
    // persisted, never undoable) — the padMuteSet pattern with an explicit
    // target state + sequence. Solo derives a mask on the RT side (any soloed
    // track silences the others; the soloed track's own send returns keep
    // ringing). `trackId` carries the target track, `enable` the target state.
    trackMuteSet,
    trackSoloSet,
    // Story 10 (AD-10): the undo/redo ops — applied ON the engine thread (the
    // same single-doc-mutator discipline as docCommand); the revision notice
    // re-syncs the sequencer feed and the shells' pattern mirror from the
    // snapshot/telemetry feed.
    undoDoc,
    redoDoc,
    // Story 14 (AD-22/AD-24): clip launch/stop, the armed capture and the
    // arrangement-play flag are ENGINE state with explicit target end-states
    // (the padMuteSet pattern — never persisted, never undoable). clipStateSet
    // carries the target track (`trackId`) and the target clip (`clipId`;
    // 0 = the track's base rows — the stop target, D9); captureArmSet carries
    // `enable` (arm/disarm the arrangement capture); arrangementPlaySet
    // carries `enable`.
    clipStateSet,
    captureArmSet,
    arrangementPlaySet,
    // Story 18 (AD-12/AD-21/AD-22/AD-24): the playback-only output mode —
    // ONE engine-owned flag (the padMuteSet pattern), driven by the shells'
    // route detection. While set, live performance input is refused, the
    // note-repeat firings are suppressed, the mic-capture gate is closed
    // through the SAME published flag (no second gate) and an in-progress
    // capture is finalised at the activation boundary. Playback (transport,
    // regions, audition, mixer, doc commands) is untouched.
    playbackOnlySet,
    // Story 22 (owner request 2026-12-15): reset to a brand-new empty project.
    // One target-state command applied on the engine thread: it clears every
    // engine-only performance/clip state, stops the transport at bar 0, cuts
    // all voices, asks the controller for the fresh doc (clearing the undo
    // history and saving it immediately) and bumps a reset generation so the
    // shells re-seed every mirror even when the doc revision lands on a value
    // they have already seen. Not undoable (a lifecycle transition, AD-10/24).
    projectReset,
    // Story 34 (D34-g): switch the open project to another logical path. One
    // command applied on the engine thread: the controller switches FIRST (it
    // autosaves the outgoing project, releases its lock and restores the
    // target); only on success does the engine clear its performance/clip
    // state, stop at bar 0, cut voices and bump resetGeneration; a refusal
    // leaves everything untouched. Not undoable (a lifecycle transition).
    projectOpen,
    docCommand          // apply the carried project command on the engine thread
};

struct EngineCommand
{
    std::uint64_t sequence = 0;                 // monotonic, producer-minted (AD-22)
    CommandKind kind = CommandKind::transportStop;

    // transportLocate target (integer samples at the project rate):
    std::int64_t positionSamples = 0;
    // metronomeSet / padMuteSet / setMuteGroup / recordArmSet / noteRepeatSet /
    // padHeldSet target:
    bool enable = false;
    // mixer preview target (the doc's persisted ranges: level 0..1000, pan -100..100):
    std::int64_t trackId = 0;
    int level = 0;
    int pan = 0;
    // trackMuteSet / trackSoloSet target (story 13, D4): the target track's id
    // (the doc's once-only allocator — never recycled) and `enable` the target
    // state.
    // padMuteSet / padProgramPreview* target (padId = bank * kPadsPerBank + pad, 0..kPadCount-1):
    int padId = -1;
    // setMuteGroup target (1..kMuteGroups):
    int group = 0;
    // padProgramPreviewSet target: the layer index (0..kMaxLayersPerPad-1), the
    // ProgramEditor's parameter id (0..13, see ProjectDoc.h's isLayerFieldInRange)
    // and the persisted integer value:
    int layerIndex = 0;
    int paramId = 0;
    int value = 0;
    // padHeldSet target: the velocity a held pad re-fires at (1..127, the pad's
    // hit velocity at hold time):
    int velocity = 0;
    // padHeldSet's story-12 extension: the held pad's NOTE (the note-repeat
    // window re-fires the held note's pitch; kNoteUnset for a drum hold —
    // an additive field, CommandKind unchanged).
    int note = -1;
    // clipStateSet's story-14 target: the target clip id (0 = the track's base
    // rows — the stop target, D9). The engine validates it against the doc's
    // clips (an unknown id refuses naming it).
    std::int64_t clipId = 0;
    // stopHashVoices target (story 11): the audition-stop request's 64-digit
    // hex hash, in a fixed 65-byte slot — never a heap string on the RT side
    // (the same fixed-buffer discipline as the ingress NoteEvent).
    char hashHex[65] {};
    // Story 34: projectOpen's target logical path. The command already carries
    // a non-trivial payload (doc's unique_ptr), travels the SPSC channel by
    // move and is handled on the engine thread only — never on the RT path.
    juce::String projectPath;
    // docCommand payload (applied through the undo stack on the engine thread):
    std::unique_ptr<undo::UndoCommand> doc;
};
} // namespace gc::core::engine

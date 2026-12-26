#pragma once

// Story 27 (Epic 1 retro A10): the shared shell orchestration that used to be
// duplicated between shells/windows/main.cpp (class UiSession) and
// shells/android/AndroidShell.cpp (class PadSession). Every function here is the
// common body of an identical shell-twin pair; anything genuinely platform-
// specific (pickers, JNI, the audio port, the adapter types) stays in the
// shell as an argument or a callback. Behaviour-identical extraction: no
// string, order or default changes.
//
// The tree includes core headers and ui/ headers only (AD-1) - never a shell
// header. Both shells and gc_ui_tests link gc_ui.

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

#include "Constants.h"
#include "engine/Telemetry.h"
#include "io/IOutputRouteSource.h"
#include "io/IPlatformServicesPort.h"
#include "project/PatternStepOrder.h"
#include "project/PatternFile.h"
#include "project/Importer.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "seq/StepPresets.h"
#include "ui/MainView.h"
#include "ui/SampleEditor.h"
#include "undo/DocCommands.h"
#include "base/String.h"
#include "base/StringArray.h"

namespace gc::core::io
{
class IAudioCapturePort;
class CaptureRecorder;
} // namespace gc::core::io

namespace gc::core::project
{
class LibraryIndex;
} // namespace gc::core::project

namespace gc::core::engine
{
class Engine;
} // namespace gc::core::engine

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
[[nodiscard]] gc::String refusalTextFor (const gc::core::engine::Refusal& refusal);

//==============================================================================
// Section 27-B: the shell mirrors (the doc mirrors the shells re-sync from
// the engine's pattern feed and update from their own accepted commands) and
// the mirror verdict services (the F9/A4 class).
//==============================================================================
struct ShellMirrors
{
    // The rendered program mirror (story 7): seeded from the doc before the
    // engine starts, then updated from the commands the shell issues. An
    // empty layers list = the pad is unassigned.
    std::array<gc::core::project::PadProgram, gc::core::kPadCount> programs {};
    // Story 16a (D6): the banks' display-name mirror - PROJECT state, seeded
    // before the engine starts and updated only from accepted
    // ImportPadKitCommands (the story-7 mirror pattern).
    std::array<gc::String, gc::core::kPadBanks> bankNamesMirror {};
    // Story 13: the tracks mirror (the Out selector's feed and the mixer
    // commands' doc rows; re-seeded with the pattern feed's revision).
    std::vector<gc::core::project::Track> tracksMirror;
    // Story 14: the clips mirror (the Session pane's edit commands' doc rows;
    // the same gate-checked re-seed).
    std::vector<gc::core::project::Clip> clipsMirror;
    // Story 9 (AD-24): the pattern's doc mirror - PROJECT state, seeded before
    // engine.start() and updated ONLY from the step/length/swing commands this
    // shell issued (the story-7 mirror pattern) plus the story-10 feed
    // re-sync. No engine-side component reads it.
    gc::core::project::Pattern patternMirror {};
    // Story 8 (AD-24): the capture tier's doc mirror.
    int captureTier = gc::core::kDefaultCaptureVelocity;
    // Story 10 (AD-24): the record surfaces' doc mirrors.
    int countInBarsMirror = gc::core::kDefaultCountInBars;
    int tempoMirrorMilli = gc::core::kDefaultTempoMilliBpm;   // the tempo drawer's doc mirror
    int tempoCommandsInFlight = 0;      // ticks of optimistic tolerance after an enqueue
    int quantiseStrengthMirror = gc::core::kDefaultQuantiseStrength;
    // Story 12: the program digest mirror + the stale flags - the pattern
    // feed's per-pad digest is compared on every revision change; a flagged
    // pad's full copy re-seeds through the gate-checked doc read.
    std::array<gc::core::engine::ProgramDigestRow, gc::core::kPadCount> programDigestMirror {};
    std::array<bool, gc::core::kPadCount> programMirrorStale {};
    // Story 28.2 (Epic 1 retro A14): the last classified output route and its
    // device name - the transport strip's output cell feed (serviceOutputRoute).
    gc::core::io::OutputRoute lastOutputRoute = gc::core::io::OutputRoute::unknown;
    gc::String lastOutputRouteName;
};

// Story 10 (AD-24): the mirror re-sync - the engine's pattern feed is the
// exchanged copy the shells re-sync from on a doc-revision change. The
// mirrors are replaced wholesale: length/swing/steps (offsets included), the
// count-in and strength mirrors, and the capture tier. The trailing view
// push (pushProgramsToViews) stays in the shell, called immediately after.
void resyncMirrorsFromFeed (ShellMirrors& mirrors, const gc::core::engine::PatternFeed& feed,
                            gc::core::project::ProjectController* controller,
                            gc::core::io::IPlatformServicesPort& services);

// The stale program mirrors' re-seed: a GATE-CHECKED doc read. A busy gate
// retries on the next tick. Returns whether the mirror actually changed (the
// log line is written only on a real change).
[[nodiscard]] bool reseedStaleProgramMirrors (ShellMirrors& mirrors,
                                              gc::core::project::ProjectController* controller,
                                              gc::core::io::IPlatformServicesPort& services);

// The tempo mirror's verdict service (2026-12-05): with no tempo command
// outstanding the feed is the truth; for the two ticks after an enqueue the
// optimistic base is kept so rapid taps chain in order, then a still-
// differing feed value is adopted (an engine-side refusal, or a doc change
// this shell did not issue) so the mirror never sticks.
void serviceTempoMirror (ShellMirrors& mirrors, int feedMilliBpm, gc::core::io::IPlatformServicesPort& services);

//==============================================================================
// Section 27-C: preset planning (story 20) - the selected bank's role mapping
// and the ONE preset plan (the identity test the UI's confirm gate and the
// apply path both use).
//==============================================================================

// The sample-name lookup a preset planner reads (the shell's index.nameFor).
// Kept as an interface so gc_ui stays free of LibraryIndex and the planner is
// testable with a fixed table.
struct SampleNameLookup
{
    virtual ~SampleNameLookup() = default;
    [[nodiscard]] virtual gc::String sampleNameFor (const gc::String& hashHex) const = 0;
};

// The shell-side adapter over its LibraryIndex (nameFor), templated so the
// header never names LibraryIndex.
template <typename IndexT>
struct IndexSampleNameLookup final : SampleNameLookup
{
    explicit IndexSampleNameLookup (const IndexT& indexIn) : index (indexIn) {}

    [[nodiscard]] gc::String sampleNameFor (const gc::String& hashHex) const override
    {
        return index.nameFor (hashHex);
    }

    const IndexT& index;
};
template <typename IndexT>
IndexSampleNameLookup (const IndexT&) -> IndexSampleNameLookup<IndexT>;

// Story 20: the ONE preset plan - the identity test (the UI's confirm gate)
// and the apply path both use it, so a no-op never prompts and never issues a
// command. The plan is derived from the authoritative mirror.
struct PresetPlan
{
    const gc::core::seq::StepPreset* preset = nullptr;
    gc::core::seq::PresetStepBuild build {};
    gc::core::undo::ApplyStepPresetCommand::State before, after;
    bool identity = false;
    gc::String refusal;   // non-empty: the bank has no matched role
};

// Story 20: the selected bank's role mapping from the assigned sample names
// (drum programs only; a melodic program's zones are not drum roles).
[[nodiscard]] gc::core::seq::RoleMapping presetRoleMappingForBank (const ShellMirrors& mirrors, int bank,
                                                                  const SampleNameLookup& names);

[[nodiscard]] PresetPlan planPreset (const ShellMirrors& mirrors, int bank, int presetId,
                                     const SampleNameLookup& names);

//==============================================================================
// Section 27-D: the verdict watchers - the pending state structs and the pure
// decision halves of serviceResetVerdict / servicePresetVerdict. The side
// effects (showResetResult, the logs, the commanded-overlay restore, the
// mirror restore) stay in the shell.
//==============================================================================

// Story 20: the preset verdict watcher's state. The enqueue is not the
// verdict: a doc-revision move is the applied signal; a new commandRefused
// refusal (or a 3 s timeout) restores the mirror and reports the reason.
struct PresetApplyPending
{
    bool active = false;
    int presetId = -1;
    int bank = 0;
    std::int64_t revision = 0;
    std::uint64_t stamp = 0;
    int ticks = 0;
    int stepCount = 0;
    std::vector<int> unmatched;
    gc::core::project::Pattern beforePattern {};
    int beforeTempo = gc::core::kDefaultTempoMilliBpm;
    // Story 39: non-empty for a pattern-file load (the same watcher serves
    // both); empty for a preset apply.
    gc::String patternName;
};

enum class PresetVerdict { none, applied, refused, timedOut };

[[nodiscard]] PresetVerdict judgePresetVerdict (PresetApplyPending& pending, std::int64_t docRevision,
                                                const gc::core::engine::Refusal& refusal);

// Story 22 / epic-1 retro A3 (F2): the reset verdict watcher's state. The
// enqueue is not the verdict: the engine frame's resetGeneration move is the
// applied signal; a newer engine-side commandRefused refusal is the refusal;
// 30 ticks (3 s) with neither is a timeout.
struct ResetVerdictPending
{
    bool active = false;
    std::uint32_t generation = 0;   // resetGeneration sampled at issue
    std::uint64_t stamp = 0;        // engine refusal stamp sampled at issue
    int ticks = 0;
    bool micTakeCommitted = false;  // an open mic take went into the kept library first
    // Story 35: the same watcher and verdict rule serve a project open (the
    // engine's projectOpen command bumps resetGeneration on success and sets
    // commandRefused on refusal). An empty projectName = a project reset.
    gc::String projectName;
    bool projectCreated = false;    // the open created the project (Created vs Opened)
};

enum class ResetVerdict { none, applied, refused, timedOut };

[[nodiscard]] ResetVerdict judgeResetVerdict (ResetVerdictPending& pending,
                                              const gc::core::engine::EngineTelemetryFrame& frame);

//==============================================================================
// Section 27-E: the import feed gate and the reset card feed (story 16a /
// story 22). The gate is the guarded import-feed channel: the background
// import thread queues progress/terminal feeds, the 10 Hz tick takes one, and
// a terminal feed clears any stale pending snapshot in the same step.
//==============================================================================
struct ImportFeedGate
{
    // Replace the pending snapshot with a fresh feed (dirty = true).
    void queue (const LibraryPane::ImportFeed& feed);
    // Mutate the pending snapshot in place under the lock (progress rows) and
    // mark it dirty.
    void mutate (const std::function<void (LibraryPane::ImportFeed&)>& fn);
    // Take the pending snapshot once; false when nothing was queued.
    [[nodiscard]] bool take (LibraryPane::ImportFeed& feed);
    // Drop the pending snapshot (the terminal feed's clear).
    void clear();

private:
    mutable std::mutex mutex_;
    LibraryPane::ImportFeed pending_ {};
    bool dirty_ = false;
};

// Story 22 / retro A3: the reset cards ride the import card's feed path. The
// title strings stay shell-side literals (the callers pass "PROJECT RESET:" /
// "RESET REFUSED:", exactly as the card has always shown them).
[[nodiscard]] LibraryPane::ImportFeed makeResetFeed (bool ok, const gc::String& reason,
                                                     const gc::String& okTitle,
                                                     const gc::String& refusedTitle);

// Story 16a: the pane application of a feed. A terminal feed (done/error)
// clears the pending snapshot in the same step that shows the terminal state
// (a stale "importing" snapshot the 10 Hz tick may still hold must never
// overwrite it). A null mainView is inert.
void pushImportFeedToPane (MainView* mainView, ImportFeedGate& gate, const LibraryPane::ImportFeed& feed);

// The 10 Hz tick's guarded-feed application (the busy state's observable
// contract - the thread never touches the components): take the pending
// snapshot once and apply it when dirty.
void pushPendingImportFeed (MainView* mainView, ImportFeedGate& gate);

//==============================================================================
// Section 27-G: the project browser glue (story 35, Epic 2 W2). The shared
// shell logic for the ProjectPane overlay: the list refresh, the result cards
// (title literals live in ui/ProjectPane), the project-swap quiesce preamble
// and the open/create/rename/duplicate/delete operations. The shells keep
// one-line forwards only; the engine verdict shares ResetVerdictPending and
// judgeResetVerdict (see applyResetVerdict).
//==============================================================================

// The shell-owned jobs stopped before a project swap: export cancels, an
// import aborts/joins, an open microphone take commits into the kept library.
struct ProjectSwapJobs
{
    bool exportBusy = false;
    bool importThreadAlive = false;
    bool micCapturing = false;
    std::function<void()> cancelExport;
    std::function<void()> cancelImport;
    std::function<void (const gc::String&)> commitMicCapture;
};

// Returns true when an open microphone take was committed (the caller folds
// in its own captureCommitFailed_ flag for the verdict note).
[[nodiscard]] bool quiesceForProjectSwap (const ProjectSwapJobs& jobs, const gc::String& micCommitReason);

// Lists through the controller and pushes the names plus the open project's
// name into the pane (selection follows the active project).
void refreshProjectList (const gc::core::project::ProjectController& controller, ProjectPane& pane);

// Builds a project result card feed (the makeResetFeed shape): a refused
// title yields the error phase and its line in refusalLines, otherwise the
// done phase and summaryLines.
[[nodiscard]] LibraryPane::ImportFeed makeProjectFeed (const gc::String& title, const gc::String& line);

void showProjectPending (MainView* mainView, ImportFeedGate& gate, const gc::String& what);
void showProjectResult (MainView* mainView, ImportFeedGate& gate, bool ok, const gc::String& line);

// Samples the verdict watermarks, arms the shared watcher and enqueues the
// engine's ONE projectOpen command (D34-g) for `name`. `created` makes the
// applied card say Created rather than Opened.
[[nodiscard]] gc::core::io::PortStatus requestProjectOpen (gc::core::project::ProjectController& controller,
                                                           gc::core::engine::Engine& engine,
                                                           gc::core::io::IPlatformServicesPort& services,
                                                           ResetVerdictPending& pending,
                                                           const gc::String& name,
                                                           bool created,
                                                           bool micTakeCommitted,
                                                           std::uint32_t lastSeenResetGeneration,
                                                           std::uint64_t lastRefusalStamp);

// The shell operation bodies (both shells call these from their one-line
// listener forwards). Null pointers are inert.
void projectShellCreate (gc::core::project::ProjectController* controller,
                         gc::core::engine::Engine* engine,
                         gc::core::io::IFileAccessPort* fs,
                         gc::core::io::IPlatformServicesPort& services,
                         ResetVerdictPending& pending,
                         MainView* mainView,
                         ImportFeedGate& gate,
                         bool captureCommitFailed,
                         std::uint32_t lastSeenResetGeneration,
                         std::uint64_t lastRefusalStamp,
                         const ProjectSwapJobs& jobs);

void projectShellOpen (gc::core::project::ProjectController* controller,
                       gc::core::engine::Engine* engine,
                       gc::core::io::IPlatformServicesPort& services,
                       ResetVerdictPending& pending,
                       MainView* mainView,
                       ImportFeedGate& gate,
                       bool captureCommitFailed,
                       std::uint32_t lastSeenResetGeneration,
                       std::uint64_t lastRefusalStamp,
                       const ProjectSwapJobs& jobs,
                       const gc::String& name);

void projectShellRename (gc::core::project::ProjectController* controller,
                         gc::core::io::IPlatformServicesPort& services,
                         MainView* mainView,
                         ImportFeedGate& gate,
                         const ResetVerdictPending& pending,
                         const gc::String& newName);

void projectShellDuplicate (gc::core::project::ProjectController* controller,
                            gc::core::io::IPlatformServicesPort& services,
                            MainView* mainView,
                            ImportFeedGate& gate,
                            const ResetVerdictPending& pending);

void projectShellDelete (gc::core::project::ProjectController* controller,
                         gc::core::io::IPlatformServicesPort& services,
                         MainView* mainView,
                         ImportFeedGate& gate,
                         const ResetVerdictPending& pending,
                         const gc::String& name);

// Story 34/35 QA: the launch/resume open composition (migration, registry
// active lookup, stored-project fallback, first-run create) - one shared body
// for both shells. D34-h: a refused migration continues on the legacy path.
struct ProjectLaunchResult
{
    bool ok = false;
    gc::String projectLogicalPath;
    bool createdNewProject = false;
    gc::String reason;
};

[[nodiscard]] ProjectLaunchResult projectLaunchOpen (gc::core::project::ProjectController& controller,
                                                     gc::core::io::IPlatformServicesPort& services,
                                                     const gc::String& legacyLogicalPath);

// The full verdict side effects for the shared watcher (reset and project
// open): refresh the project list and show the project card for an open, or
// invoke showResetResult for a reset; restore the commanded toggles on a
// non-applied verdict. Shells keep serviceResetVerdict as a thin forward so
// the existing call site stays.
void applyResetVerdict (ResetVerdictPending& pending,
                        const gc::core::engine::EngineTelemetryFrame& frame,
                        bool& commandedRecordArm,
                        bool& commandedNoteRepeat,
                        MainView* mainView,
                        ImportFeedGate& gate,
                        gc::core::project::ProjectController* controller,
                        const std::function<void (bool, const gc::String&)>& showResetResult,
                        gc::core::io::IPlatformServicesPort& services);

//==============================================================================
// Section 27-F: the pane feeds (the Perform/Program/Steps/Library/Arrange
// feeds derived from the mirrors, the index, the controller and the frames).
//==============================================================================

// The rendered program mirror as the PadGrid's feed rows (the chord/mute
// badges and names; a melodic pad carries its zone count and key base).
[[nodiscard]] std::vector<PadGrid::ProgramInfo> gridProgramVector (const ShellMirrors& mirrors,
                                                                  const SampleNameLookup& names);

// The selected pad's editor summary (the empty summary drives the editor's
// "no pad selected" state). The selection's ONE home is the pad grid (the
// last-touched pad, every mode) - the shell reads it here, never a second
// owner.
[[nodiscard]] ProgramEditor::PadSummary editorSummary (const ShellMirrors& mirrors, int selectedPadId,
                                                       const SampleNameLookup& names);

// Story 9 (AD-24): the Steps pane's pattern feed - the doc mirror (the seeded
// pre-start copy updated by the shell's own accepted commands and re-synced
// from the engine's feed on a doc-revision change). Story 10: the record row's
// display values ride the same push. Story 12: the note editor's feeds - the
// selected row's melodic truth and the instrument's chromatic base.
void pushPatternToViews (MainView* mainView, const ShellMirrors& mirrors, bool commandedNoteRepeat);

// The capture card's feed (the recorder's state; the gate's refusal names
// itself - the engine telemetry is the gate's observation channel) plus the
// Library rows and the chooser's TRACK targets (story 15 D9).
void pushLibraryFeeds (MainView* mainView,
                       const gc::core::project::ProjectController* controller,
                       const gc::core::project::LibraryIndex& index,
                       const gc::core::io::IAudioCapturePort& capturePort,
                       const gc::core::io::CaptureRecorder& recorder,
                       const gc::core::engine::Engine* engine,
                       bool captureCommitFailed,
                       const gc::String& captureOpenRefusal);

// The Arrange pane's feed completion: the clips (from the session feed's
// rows), the doc's regions (the full records + the shells' peak cache), the
// stream states (by trackId), the bar scale and the UI-transient selection/hint.
void completeArrangeFeed (const gc::core::project::ProjectController* controller,
                          const gc::core::engine::EngineTelemetryFrame& engineFrame,
                          ArrangeTimeline::Feed& arrangeFeed,
                          const std::map<std::int64_t, std::array<float, 64>>& regionPeaks,
                          const std::map<std::int64_t, std::int64_t>& regionSourceTotals,
                          std::int64_t selectedSessionClipId,
                          std::int64_t selectedArrangeRegionId,
                          const gc::String& sessionHintText,
                          const ArrangeTimeline::Feed::ExportState& exportFeedState);

// Story 28.2 (Epic 1 retro A14): copies the chrome honesty cells into the
// transport state - the classified output route and device name (the shell's
// last serviceOutputRoute result), the granted device buffer in frames and the
// controller's save state (ProjectController::saveState, story 28.1). One home
// so the two shells cannot drift on the cell feed.
void fillStreamCells (MainView::TransportState& state,
                      gc::core::io::OutputRoute route, const gc::String& routeName,
                      int bufferFrames, std::int64_t docRevision,
                      const gc::core::project::ProjectController* controller);

// Story 29 (Epic 2 W1): copies the undo/redo depths into the transport state
// from the engine telemetry frame (the engine thread reads the stack - never
// the message thread; AD-24).
void fillHistoryCells (MainView::TransportState& state,
                       const gc::core::engine::EngineTelemetryFrame& frame);

// Story 29 (Epic 2 W1): the transport strip's play and redo forwards. One home
// so the two shells stay one-line identical forwards (the shell-twin ratchet).
void playTransport (gc::core::engine::Engine& engine,
                    gc::core::io::IPlatformServicesPort& services);
void redoLastDocCommand (gc::core::engine::Engine& engine,
                         gc::core::io::IPlatformServicesPort& services);

// The output route's classification handler (the story-18 AD-12/AD-21 body
// that used to be the identical applyOutputRoute twin in both shells; extracted
// here in story 28.2 because it grew its route/name memory). Remembers the
// route and name for the chrome, logs the classification reason on change,
// keeps the last KNOWN gate state on an `unknown` result, and sends the
// engine's playback-only target state (the shell reports; the engine owns the
// truth). Identity polls send nothing.
void serviceOutputRoute (gc::core::io::IPlatformServicesPort& services,
                         gc::core::engine::Engine* engine,
                         ShellMirrors& mirrors,
                         const gc::core::io::OutputRouteChange& change);

// Story 28.3 (Epic 1 retro A14): latches the Steps pane's refused-note-move
// reason into the transport strip's message slot for three seconds (30 ticks
// at the 10 Hz tick - the assign notice's countdown). Returns the text to feed
// into TransportState::paneRefusalText.
gc::String servicePaneRefusal (const Sequencer& stepsPane, int& refusalTicks, gc::String& refusalText);

// Story 37 (D37-c): the sample editor's waveform buckets - min/max aggregation
// of `peaks` into exactly `count` buckets (identity when the source already
// has `count` buckets). One home so both shells feed the same 512-bucket
// waveform to the editor.
[[nodiscard]] std::vector<SampleEditor::Peak> bucketPeaks (const std::vector<SampleEditor::Peak>& peaks, int count);
[[nodiscard]] std::vector<SampleEditor::Peak> bucketPeaks (
    const std::vector<gc::core::project::Importer::PeakBucket>& peaks, int count);

//==============================================================================
// Section 27-H: pattern files (story 39, Epic 2 W5). The shared bodies behind
// the Steps pane's SAVE FILE / LOAD FILE cards and the platform export/import
// pickers. Both shells keep one-line forwards for the store side; only the
// two platform picker callbacks differ (INTENTIONAL_DIFFERENCES).
//==============================================================================

// Story 39: the selected bank's pattern as a portable pattern-file value.
// Records come from the pattern mirror (every bank record, drum and note
// keyed); each pad's role comes from its assigned sample's name through the
// one role-name rule (via mapPresetRoles per pad), empty when unmatched; the
// file's name is `name`.
[[nodiscard]] gc::core::project::PatternFileData patternFileFromMirror (const ShellMirrors& mirrors,
                                                                        int bank, const gc::String& name,
                                                                        const SampleNameLookup& names);

// Story 39 (D39-d): the ONE pattern-file identity rule (the PresetPlan rule):
// true when the bank already equals what importing the file would write
// (length, swing and the canonically sorted bank records all equal).
[[nodiscard]] bool planPatternFile (const ShellMirrors& mirrors, int bank,
                                    const gc::core::project::PatternFileData& file);

// Story 39 (D39-b): saved pattern files live in <appData>/patterns/<name>.gcpat.
[[nodiscard]] gc::String patternsDirectoryFor (const gc::core::io::IPlatformServicesPort& services);
[[nodiscard]] gc::String patternFilePathFor (const gc::core::io::IPlatformServicesPort& services,
                                               const gc::String& name);

// Story 39: creates the patterns directory (the projects store's precedent),
// lists the stored .gcpat file names sorted and pushes them into the Steps
// pane's chooser.
[[nodiscard]] gc::StringArray storedPatternNames (gc::core::io::IFileAccessPort& fs,
                                                    const gc::core::io::IPlatformServicesPort& services);

void refreshPatternFiles (gc::core::io::IFileAccessPort& fs,
                          gc::core::io::IPlatformServicesPort& services,
                          MainView* mainView);

// Story 39: the shell operation bodies (the listener forwards call these).
void patternShellSave (MainView* mainView, const ShellMirrors& mirrors,
                       gc::core::io::IFileAccessPort& fs,
                       gc::core::io::IPlatformServicesPort& services,
                       const SampleNameLookup& names, const gc::String& name);

void patternShellLoad (MainView* mainView, ShellMirrors& mirrors,
                       gc::core::engine::Engine* engine,
                       gc::core::io::IFileAccessPort& fs,
                       gc::core::io::IPlatformServicesPort& services,
                       const SampleNameLookup& names,
                       PresetApplyPending& pending, int selectedPadId, bool commandedNoteRepeat,
                       std::int64_t lastDocRevision, std::uint64_t lastRefusalStamp,
                       const gc::String& name);

[[nodiscard]] bool patternShellAlreadyMatches (MainView* mainView, const ShellMirrors& mirrors,
                                               gc::core::io::IFileAccessPort& fs,
                                               gc::core::io::IPlatformServicesPort& services,
                                               const gc::String& name);

[[nodiscard]] int patternShellStepCount (gc::core::io::IFileAccessPort& fs,
                                         gc::core::io::IPlatformServicesPort& services,
                                         const gc::String& name);

// Story 39.2: the shared export/import bodies. The platform picker supplies
// the chosen destination/source as a port + logical path; the store side is
// always the shell's app-scoped port.
void patternShellExportTo (MainView* mainView, gc::core::io::IFileAccessPort& storeFs,
                           gc::core::io::IPlatformServicesPort& services, const gc::String& name,
                           gc::core::io::IFileAccessPort& destFs, const gc::String& destLogicalPath,
                           bool atomicDestination = false);

void patternShellImportFrom (MainView* mainView, gc::core::io::IFileAccessPort& sourceFs,
                             const gc::String& sourceLogicalPath,
                             gc::core::io::IFileAccessPort& storeFs,
                             gc::core::io::IPlatformServicesPort& services);

// Story 39 (extraction headroom for the pattern-file forwards): the shared
// preset/notes bodies moved out of the shell twins.
void pushProgramsToViews (MainView* mainView, const ShellMirrors& mirrors,
                          const SampleNameLookup& names, int selectedPadId, bool commandedNoteRepeat);

void noteMoved (ShellMirrors& mirrors, gc::core::engine::Engine* engine,
                gc::core::io::IPlatformServicesPort& services, MainView* mainView,
                const SampleNameLookup& names, int selectedPadId, bool commandedNoteRepeat,
                int bank, int pad, int stepIndex, int note, int newNote);

void pushPresetKitReport (MainView* mainView, const ShellMirrors& mirrors, bool engineAvailable,
                          const SampleNameLookup& names);

void servicePresetResult (PresetApplyPending& pending, std::int64_t docRevision,
                          const gc::core::engine::Refusal& refusal, ShellMirrors& mirrors,
                          MainView* mainView, const SampleNameLookup& names, int selectedPadId,
                          bool commandedNoteRepeat, gc::core::io::IPlatformServicesPort& services);

//==============================================================================
// Section 27-I (story 48, D48-c): the shared remove-track confirmation body
// (blueprint 1.5). The wording is the wording the toolkit dialogs used; the
// card is the shared ui/ConfirmCard overlay owned by MainView. Both shells
// call these; nothing here holds state.
//==============================================================================
[[nodiscard]] const char* removeTrackConfirmKey();

// "Remove track <id>? No pads are routed to it." / "...Pads routed to it
// fall back to Master: bank <b> pad <p>, ...." - built from the shell's
// program mirror exactly as the dialogs built it.
[[nodiscard]] gc::String removeTrackPromptText (const ShellMirrors& mirrors, std::int64_t trackId);

// The one undoable command: the doc row from the shell's tracks mirror (or a
// default Track when the mirror does not carry it, as the shells did).
[[nodiscard]] std::unique_ptr<gc::core::undo::RemoveTrackCommand>
removeTrackCommandFor (const ShellMirrors& mirrors, std::int64_t trackId);

// Opens the shared confirmation card on the view for this track.
void requestRemoveTrackConfirm (MainView& mainView, const ShellMirrors& mirrors, std::int64_t trackId);

// The card's answer: a confirmation issues exactly ONE RemoveTrackCommand on
// the engine's doc-command channel; a cancel commits nothing.
void resolveRemoveTrackConfirm (gc::core::engine::Engine* engine, const ShellMirrors& mirrors,
                                std::int64_t trackId, bool confirmed);
} // namespace gc::ui::shell

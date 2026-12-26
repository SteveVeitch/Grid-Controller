#include "ui/ShellOrchestration.h"

#include <algorithm>
#include <filesystem>
#include <system_error>

#include "engine/Engine.h"
#include "engine/Transport.h"
#include "io/CaptureRecorder.h"
#include "io/IAudioCapturePort.h"
#include "project/AtomicFile.h"
#include "project/LibraryIndex.h"
#include "base/String.h"
#include "base/StringArray.h"
#include "base/Path.h"
#include "base/Math.h"

namespace gc::ui::shell
{
//==============================================================================
// Section 27-A: support helpers.
//==============================================================================

// Story 47: creating the patterns directory is the only filesystem touch left
// in ui/ (the old toolkit File call went with the GUI types). Path text is
// UTF-8; std::filesystem on Windows needs a char8_t path for that. A failed
// create is ignored (the store's own write reports the refusal).
void ensureDirectoryExists (const gc::String& path)
{
    std::error_code error;
    const std::u8string u8 (reinterpret_cast<const char8_t*> (path.toRawUTF8()),
                            static_cast<std::size_t> (path.getNumBytesAsUTF8()));
    std::filesystem::create_directories (std::filesystem::path (u8), error);
}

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

gc::String refusalTextFor (const gc::core::engine::Refusal& refusal)
{
    switch (refusal.code)
    {
        case gc::core::engine::RefusalCode::voiceBudgetExhausted:
            return gc::String::formatted ("voice budget: %d active of %d (pad at %d of %d) - hit refused",
                                            (int) refusal.numberA, (int) gc::core::kMaxVoices,
                                            (int) refusal.numberB, (int) gc::core::kMaxVoicesPerProgram);
        case gc::core::engine::RefusalCode::hydrationFailed:
            return gc::String ("hydration failed: ") + gc::String (refusal.detail);
        case gc::core::engine::RefusalCode::ingressQueueFull:
            return gc::String::formatted ("ingress ring full: %d dropped hits", (int) refusal.numberA);
        case gc::core::engine::RefusalCode::seqWindowOverflow:
            return gc::String::formatted ("sequencer window overflow: %d events against %d capacity - refused",
                                            (int) refusal.numberA, (int) refusal.numberB);
        case gc::core::engine::RefusalCode::recordRingFull:
            return gc::String::formatted ("record ring full: %d recorded hits dropped",
                                            (int) refusal.numberA);
        case gc::core::engine::RefusalCode::repeatWindowOverflow:
            return gc::String::formatted ("note-repeat window overflow: %d events against %d capacity - refused",
                                            (int) refusal.numberA, (int) refusal.numberB);
        case gc::core::engine::RefusalCode::commandRefused:
        {
            const gc::String detail (refusal.detail);
            return detail.isNotEmpty() ? gc::String ("refused: ") + detail
                                       : gc::String ("command refused");
        }
        case gc::core::engine::RefusalCode::performanceRefused:
            return gc::String::formatted ("playback-only (Bluetooth): performance hit refused - %d dropped this session",
                                            (int) refusal.numberA);
        case gc::core::engine::RefusalCode::recordPairTableFull:
            return gc::String::formatted ("record pairing table full: %d recorded press(es) unpaired (committed at natural length)",
                                            (int) refusal.numberA);
        case gc::core::engine::RefusalCode::none:
        default:
            return {};
    }
}

//==============================================================================
// Section 27-B: ShellMirrors and the mirror verdict services.
//==============================================================================

void resyncMirrorsFromFeed (ShellMirrors& mirrors, const gc::core::engine::PatternFeed& feed,
                            gc::core::project::ProjectController* controller,
                            gc::core::io::IPlatformServicesPort& services)
{
    mirrors.patternMirror.length = feed.length;
    mirrors.patternMirror.swing = feed.swing;
    mirrors.patternMirror.steps.assign (feed.steps, feed.steps + feed.stepCount);
    mirrors.countInBarsMirror = feed.countInBars;
    mirrors.quantiseStrengthMirror = feed.quantiseStrength;
    if (PadGrid::isTierVelocity (feed.captureVelocity))
        mirrors.captureTier = feed.captureVelocity;

    // Story 13: the TRACKS mirror re-seed (the tracks mirror feeds the
    // Out selector and the mixer commands' doc rows) - a gate-checked
    // read, the same discipline the program mirrors use.
    if (controller != nullptr && controller->isOpen() && controller->undo().gate().isQuiescent())
    {
        mirrors.tracksMirror = controller->doc().tracks;
        // Story 14: the CLIPS mirror rides the same gate-checked read.
        mirrors.clipsMirror = controller->doc().clips;
        // Story 16a (D6) / epic-1 retro A4 (F9): the BANK-NAME mirror rides
        // the same re-sync - an undone ImportPadKitCommand (or a project
        // reset) restores the doc's names, and the BankRow must follow.
        mirrors.bankNamesMirror = controller->doc().bankNames;
    }

    // Story 12: the PROGRAM digest re-seed - a digest change (kind + layer/
    // zone count + the first hash's key, per pad) flags that pad's full
    // mirror copy stale, and the gate-checked re-seed (retried every tick
    // until the gate allows the doc read) replaces the copy.
    for (int padId = 0; padId < gc::core::kPadCount; ++padId)
    {
        const auto& row = feed.programDigest[padId];
        auto& mirrored = mirrors.programDigestMirror[(std::size_t) padId];
        if (mirrored.kind == row.kind && mirrored.layerCount == row.layerCount
            && mirrored.zoneCount == row.zoneCount && mirrored.firstHashKey == row.firstHashKey
            && mirrored.programKey == row.programKey)
            continue;
        mirrored = row;
        mirrors.programMirrorStale[(std::size_t) padId] = true;
    }
    gc::ignoreUnused (reseedStaleProgramMirrors (mirrors, controller, services));
}

bool reseedStaleProgramMirrors (ShellMirrors& mirrors, gc::core::project::ProjectController* controller,
                                gc::core::io::IPlatformServicesPort& services)
{
    bool anyStale = false;
    for (int padId = 0; padId < gc::core::kPadCount; ++padId)
        if (mirrors.programMirrorStale[(std::size_t) padId])
        {
            anyStale = true;
            break;
        }
    if (! anyStale || controller == nullptr || ! controller->isOpen())
        return false;
    if (! controller->undo().gate().isQuiescent())
        return false;   // a command is mid-application: the next tick retries
    const auto& doc = controller->doc();
    bool changed = false;
    for (int padId = 0; padId < gc::core::kPadCount; ++padId)
    {
        if (! mirrors.programMirrorStale[(std::size_t) padId])
            continue;
        const int bank = padId / gc::core::kPadsPerBank;
        const int pad = padId % gc::core::kPadsPerBank;
        const gc::core::project::PadProgram* docProgram = nullptr;
        for (const auto& program : doc.pads)
            if (program.bank == bank && program.pad == pad)
            {
                docProgram = &program;
                break;
            }
        const gc::core::project::PadProgram emptyProgram {};
        const auto& resolved = docProgram != nullptr ? *docProgram : emptyProgram;
        // The digest and the doc can be one publish apart; only touch the
        // mirror when the doc's program ACTUALLY differs (an idempotent
        // re-seed - a feed/doc phase difference must not loop forever).
        if (! (mirrors.programs[(std::size_t) padId] == resolved))
        {
            mirrors.programs[(std::size_t) padId] = resolved;
            changed = true;
        }
        mirrors.programMirrorStale[(std::size_t) padId] = false;
    }
    if (changed)
        services.log (gc::core::io::LogSeverity::info,
                      "program mirrors re-seeded from the doc (the pattern feed's digest flagged the change; "
                      "undone program edits surface here)");
    return changed;
}

void serviceTempoMirror (ShellMirrors& mirrors, int feedMilliBpm, gc::core::io::IPlatformServicesPort& services)
{
    if (mirrors.tempoCommandsInFlight <= 0)
    {
        mirrors.tempoMirrorMilli = feedMilliBpm;
        return;
    }
    if (--mirrors.tempoCommandsInFlight > 0)
        return;
    if (mirrors.tempoMirrorMilli != feedMilliBpm)
    {
        services.log (gc::core::io::LogSeverity::warning,
                      gc::String::formatted (
                          "tempo mirror re-seeded from the feed (%d mBPM): the last tempo command was refused or superseded",
                          feedMilliBpm));
        mirrors.tempoMirrorMilli = feedMilliBpm;
    }
}

//==============================================================================
// Section 27-C: preset planning.
//==============================================================================

gc::core::seq::RoleMapping presetRoleMappingForBank (const ShellMirrors& mirrors, int bank,
                                                     const SampleNameLookup& names)
{
    std::array<gc::String, gc::core::kPadsPerBank> padNames {};
    std::array<bool, gc::core::kPadsPerBank> eligible {};
    for (int pad = 0; pad < gc::core::kPadsPerBank; ++pad)
    {
        const int padId = bank * gc::core::kPadsPerBank + pad;
        if (padId < 0 || padId >= (int) mirrors.programs.size())
            continue;
        const auto& program = mirrors.programs[(std::size_t) padId];
        if (program.kind != gc::core::kPadProgramKindDrum || program.layers.empty())
            continue;
        padNames[(std::size_t) pad] = names.sampleNameFor (program.layers.front().hashHex);
        eligible[(std::size_t) pad] = padNames[(std::size_t) pad].isNotEmpty();
    }
    return gc::core::seq::mapPresetRoles (padNames, eligible);
}

PresetPlan planPreset (const ShellMirrors& mirrors, int bank, int presetId, const SampleNameLookup& names)
{
    PresetPlan plan;
    plan.preset = gc::core::seq::stepPresetById (presetId);
    if (plan.preset == nullptr)
        return plan;

    const auto mapping = presetRoleMappingForBank (mirrors, bank, names);
    plan.build = gc::core::seq::buildPresetSteps (*plan.preset, bank, mapping);
    if (plan.build.steps.empty())
    {
        gc::String missing;
        for (std::size_t i = 0; i < plan.build.unmatched.size(); ++i)
            missing << (i > 0 ? ", " : "") << gc::core::seq::stepPresetRoleName (plan.build.unmatched[i]);
        plan.refusal = gc::String ("refused: bank ") + gc::String (bank)
                       + " has no recognisable role names - missing: " + missing;
        return plan;
    }

    plan.before.length = mirrors.patternMirror.length;
    plan.before.swing = mirrors.patternMirror.swing;
    plan.before.tempoMilliBpm = mirrors.tempoMirrorMilli;
    for (const auto& step : mirrors.patternMirror.steps)
        if (step.bank == bank)
            plan.before.bankSteps.push_back (step);

    plan.after.length = plan.preset->length;
    plan.after.swing = plan.preset->swing;
    plan.after.tempoMilliBpm = plan.preset->nativeMilliBpm;
    plan.after.bankSteps = plan.build.steps;

    std::sort (plan.before.bankSteps.begin(), plan.before.bankSteps.end(),
               gc::core::project::stepOrderLess);
    plan.identity = plan.before == plan.after;
    return plan;
}

//==============================================================================
// Section 27-D: the verdict watchers' decision halves.
//==============================================================================

PresetVerdict judgePresetVerdict (PresetApplyPending& pending, std::int64_t docRevision,
                                  const gc::core::engine::Refusal& refusal)
{
    if (! pending.active)
        return PresetVerdict::none;
    if (docRevision != pending.revision)
    {
        pending.active = false;
        return PresetVerdict::applied;
    }
    if (refusal.code == gc::core::engine::RefusalCode::commandRefused && refusal.stamp != pending.stamp)
    {
        pending.active = false;
        return PresetVerdict::refused;
    }
    if (++pending.ticks > 30)
    {
        pending.active = false;
        return PresetVerdict::timedOut;
    }
    return PresetVerdict::none;
}

ResetVerdict judgeResetVerdict (ResetVerdictPending& pending, const gc::core::engine::EngineTelemetryFrame& frame)
{
    if (! pending.active)
        return ResetVerdict::none;
    if (frame.resetGeneration != pending.generation)
    {
        pending.active = false;
        return ResetVerdict::applied;
    }
    const bool newerRefusal = frame.refusal.code == gc::core::engine::RefusalCode::commandRefused
                              && frame.refusal.stamp != pending.stamp;
    if (newerRefusal || ++pending.ticks > 30)
    {
        pending.active = false;
        return newerRefusal ? ResetVerdict::refused : ResetVerdict::timedOut;
    }
    return ResetVerdict::none;
}

//==============================================================================
// Section 27-E: the import feed gate and the reset card feed.
//==============================================================================

void ImportFeedGate::queue (const LibraryPane::ImportFeed& feed)
{
    const std::lock_guard<std::mutex> lock (mutex_);
    pending_ = feed;
    dirty_ = true;
}

void ImportFeedGate::mutate (const std::function<void (LibraryPane::ImportFeed&)>& fn)
{
    const std::lock_guard<std::mutex> lock (mutex_);
    fn (pending_);
    dirty_ = true;
}

bool ImportFeedGate::take (LibraryPane::ImportFeed& feed)
{
    const std::lock_guard<std::mutex> lock (mutex_);
    if (! dirty_)
        return false;
    feed = pending_;
    pending_ = {};
    dirty_ = false;
    return true;
}

void ImportFeedGate::clear()
{
    const std::lock_guard<std::mutex> lock (mutex_);
    pending_ = {};
    dirty_ = false;
}

LibraryPane::ImportFeed makeResetFeed (bool ok, const gc::String& reason,
                                       const gc::String& okTitle,
                                       const gc::String& refusedTitle)
{
    LibraryPane::ImportFeed feed;
    feed.phase = ok ? LibraryPane::ImportFeed::Phase::done
                    : LibraryPane::ImportFeed::Phase::error;
    feed.title = ok ? okTitle : refusedTitle;
    if (ok)
        feed.summaryLines.add ("Project reset - sample library kept");
    else
        feed.refusalLines.add ("reset refused: " + reason);
    return feed;
}

void pushImportFeedToPane (MainView* mainView, ImportFeedGate& gate, const LibraryPane::ImportFeed& feed)
{
    // A terminal feed (done/error) must not be overwritten by a stale
    // "importing" snapshot the 10 Hz tick may still hold: clear the pending
    // slot in the same step that shows the terminal state.
    gate.clear();
    if (mainView != nullptr)
        mainView->library().setImportFeed (feed);
}

void pushPendingImportFeed (MainView* mainView, ImportFeedGate& gate)
{
    LibraryPane::ImportFeed feed;
    if (gate.take (feed) && mainView != nullptr)
        mainView->library().setImportFeed (feed);
}

//==============================================================================
// Section 27-G: the project browser glue (story 35).
//==============================================================================

bool quiesceForProjectSwap (const ProjectSwapJobs& jobs, const gc::String& micCommitReason)
{
    bool micTakeWasOpen = false;
    if (jobs.exportBusy && jobs.cancelExport)
        jobs.cancelExport();
    if (jobs.importThreadAlive && jobs.cancelImport)
        jobs.cancelImport();
    if (jobs.micCapturing && jobs.commitMicCapture)
    {
        micTakeWasOpen = true;
        jobs.commitMicCapture (micCommitReason);
    }
    return micTakeWasOpen;
}

void refreshProjectList (const gc::core::project::ProjectController& controller, ProjectPane& pane)
{
    std::vector<gc::String> listed;
    gc::StringArray names;
    if (controller.listProjects (listed).ok)
        for (const auto& name : listed)
            names.add (name);
    pane.setProjects (names, controller.projectName());
}

ProjectLaunchResult projectLaunchOpen (gc::core::project::ProjectController& controller,
                                       gc::core::io::IPlatformServicesPort& services,
                                       const gc::String& legacyLogicalPath)
{
    ProjectLaunchResult result;
    auto fail = [&result] (const gc::String& reason)
    {
        result.ok = false;
        result.reason = reason;
        return result;
    };

    // 1. Migrate the pre-34 single project (idempotent). D34-h: a refused
    // migration continues on the LEGACY path - it never falls through to a
    // fresh empty project that would strand the user's work.
    if (auto migrated = controller.migrateLegacyProject (legacyLogicalPath); ! migrated.ok)
    {
        services.log (gc::core::io::LogSeverity::warning,
                      "legacy project migration refused: " + migrated.reason);
        if (auto opened = controller.openOrRestore (legacyLogicalPath); opened.ok)
        {
            result.ok = true;
            result.projectLogicalPath = legacyLogicalPath;
            services.log (gc::core::io::LogSeverity::warning,
                          "continuing on the legacy project path: '" + legacyLogicalPath + "'");
            return result;
        }
        else
        {
            return fail ("legacy project migration refused (" + migrated.reason
                         + ") and opening the legacy project also failed: " + opened.reason);
        }
    }

    std::vector<gc::String> existing;
    if (auto s = controller.listProjects (existing); ! s.ok)
        return fail ("could not list the projects: " + s.reason);

    // 2. The registry's active project.
    const gc::String activeName = controller.activeProjectName();
    if (activeName.isNotEmpty())
    {
        const auto path = gc::core::project::ProjectController::projectPathFor (services, activeName);
        if (auto opened = controller.openOrRestore (path); opened.ok)
        {
            result.ok = true;
            result.projectLogicalPath = path;
            return result;
        }
        else
        {
            services.log (gc::core::io::LogSeverity::warning,
                          "the active project '" + activeName + "' could not be opened (" + opened.reason
                              + "); trying the stored projects");
        }
    }

    // 3. Any stored project (a corrupt/missing active entry must never look
    // like data loss, and a non-empty store must never be replaced by a new
    // empty project on a damaged registry).
    gc::String lastReason = "no stored project could be opened";
    for (const auto& name : existing)
    {
        const auto path = gc::core::project::ProjectController::projectPathFor (services, name);
        if (auto opened = controller.openOrRestore (path); opened.ok)
        {
            controller.rememberProjectUsed (name);
            result.ok = true;
            result.projectLogicalPath = path;
            return result;
        }
        else
        {
            lastReason = "stored project '" + name + "' could not be opened: " + opened.reason;
            services.log (gc::core::io::LogSeverity::warning, lastReason);
        }
    }
    if (! existing.empty())
        return fail (lastReason);

    // 4. First run: create the default named project.
    const gc::String name = gc::core::project::ProjectController::nextDefaultProjectName (existing);
    if (auto created = controller.createNamed (name); ! created.ok)
        return fail ("could not create the default project '" + name + "': " + created.reason);
    result.ok = true;
    result.createdNewProject = true;
    result.projectLogicalPath = gc::core::project::ProjectController::projectPathFor (services, name);
    return result;
}

LibraryPane::ImportFeed makeProjectFeed (const gc::String& title, const gc::String& line)
{
    LibraryPane::ImportFeed feed;
    const bool refused = title == ProjectPane::projectRefusedCardTitle();
    feed.phase = refused ? LibraryPane::ImportFeed::Phase::error
                         : LibraryPane::ImportFeed::Phase::done;
    feed.title = title;
    if (refused)
        feed.refusalLines.add (line);
    else
        feed.summaryLines.add (line);
    return feed;
}

void showProjectPending (MainView* mainView, ImportFeedGate& gate, const gc::String& what)
{
    LibraryPane::ImportFeed feed;
    feed.phase = LibraryPane::ImportFeed::Phase::importing;
    feed.busyWhat = what;
    pushImportFeedToPane (mainView, gate, feed);
}

void showProjectResult (MainView* mainView, ImportFeedGate& gate, bool ok, const gc::String& line)
{
    pushImportFeedToPane (mainView, gate,
                          makeProjectFeed (ok ? ProjectPane::projectsCardTitle()
                                              : ProjectPane::projectRefusedCardTitle(),
                                           line));
}

gc::core::io::PortStatus requestProjectOpen (gc::core::project::ProjectController& controller,
                                             gc::core::engine::Engine& engine,
                                             gc::core::io::IPlatformServicesPort& services,
                                             ResetVerdictPending& pending,
                                             const gc::String& name,
                                             bool created,
                                             bool micTakeCommitted,
                                             std::uint32_t lastSeenResetGeneration,
                                             std::uint64_t lastRefusalStamp)
{
    if (pending.active)
        return gc::core::io::PortStatus::failure ("a project operation is already awaiting its verdict");
    {
        gc::core::engine::EngineTelemetryFrame frame;
        if (engine.readEngineTelemetry (frame))
        {
            pending.generation = frame.resetGeneration;
            pending.stamp = frame.refusal.stamp;
        }
        else
        {
            pending.generation = lastSeenResetGeneration;
            pending.stamp = lastRefusalStamp;
        }
        pending.ticks = 0;
        pending.micTakeCommitted = micTakeCommitted;
        pending.projectName = name;
        pending.projectCreated = created;
    }
    const auto path = gc::core::project::ProjectController::projectPathFor (services, name);
    if (auto status = engine.openProject (path); ! status.ok)
    {
        pending.projectName.clear();
        pending.projectCreated = false;
        return status;
    }
    pending.active = true;
    gc::ignoreUnused (controller);
    services.log (gc::core::io::LogSeverity::info,
                  gc::String (created ? "project create requested: '" : "project open requested: '") + name
                      + "' - awaiting the engine verdict");
    return gc::core::io::PortStatus::success();
}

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
                         const ProjectSwapJobs& jobs)
{
    if (controller == nullptr || engine == nullptr || fs == nullptr)
        return;
    if (pending.active)
    {
        services.log (gc::core::io::LogSeverity::warning,
                      "project create ignored: a project operation is already awaiting its verdict");
        return;
    }
    std::vector<gc::String> existing;
    if (auto status = controller->listProjects (existing); ! status.ok)
    {
        showProjectResult (mainView, gate, false, "create refused: " + status.reason);
        return;
    }
    const gc::String name = gc::core::project::ProjectController::nextDefaultProjectName (existing);
    {
        // The new file is written WITHOUT touching the registry: only the
        // engine's applied switch marks it active (a refused switch rolls the
        // empty project back instead of leaving it as the launch-active one).
        gc::core::project::ProjectController creator (*fs, services);
        if (auto status = creator.createNamed (name, false); ! status.ok)
        {
            showProjectResult (mainView, gate, false, status.reason);
            return;
        }
    }
    const bool micTakeWasOpen = quiesceForProjectSwap (jobs, "the project was changed - the take was committed to the library");
    if (auto status = requestProjectOpen (*controller, *engine, services, pending, name, true,
                                          micTakeWasOpen && ! captureCommitFailed,
                                          lastSeenResetGeneration, lastRefusalStamp);
        ! status.ok)
    {
        gc::ignoreUnused (controller->deleteProject (name));
        showProjectResult (mainView, gate, false, "project switch refused: " + status.reason);
        return;
    }
    showProjectPending (mainView, gate, "creating project");
}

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
                       const gc::String& name)
{
    if (controller == nullptr || engine == nullptr || name.isEmpty())
        return;
    if (pending.active)
    {
        services.log (gc::core::io::LogSeverity::warning,
                      "project open ignored: a project operation is already awaiting its verdict");
        return;
    }
    const bool micTakeWasOpen = quiesceForProjectSwap (jobs, "the project was changed - the take was committed to the library");
    if (auto status = requestProjectOpen (*controller, *engine, services, pending, name, false,
                                          micTakeWasOpen && ! captureCommitFailed,
                                          lastSeenResetGeneration, lastRefusalStamp);
        ! status.ok)
    {
        showProjectResult (mainView, gate, false, "project switch refused: " + status.reason);
        return;
    }
    showProjectPending (mainView, gate, "opening project");
}

void projectShellRename (gc::core::project::ProjectController* controller,
                         gc::core::io::IPlatformServicesPort& services,
                         MainView* mainView,
                         ImportFeedGate& gate,
                         const ResetVerdictPending& pending,
                         const gc::String& newName)
{
    if (controller == nullptr)
        return;
    if (pending.active)
    {
        showProjectResult (mainView, gate, false,
                           "rename refused: a project operation is still awaiting its verdict");
        return;
    }
    if (! controller->isOpen())
    {
        showProjectResult (mainView, gate, false, "rename refused: no project is open");
        return;
    }
    gc::String reason;
    if (! gc::core::project::ProjectController::isValidProjectName (newName, reason))
    {
        showProjectResult (mainView, gate, false, "rename refused: " + reason);
        return;
    }
    const gc::String oldName = controller->projectName();
    std::vector<gc::String> existing;
    if (auto status = controller->listProjects (existing); ! status.ok)
    {
        showProjectResult (mainView, gate, false, "rename refused: " + status.reason);
        return;
    }
    for (const auto& other : existing)
        if (other.equalsIgnoreCase (newName) && ! other.equalsIgnoreCase (oldName))
        {
            showProjectResult (mainView, gate, false,
                               "rename refused: the name '" + newName + "' is already used");
            return;
        }
    if (auto status = controller->renameOpenProject (newName); ! status.ok)
    {
        showProjectResult (mainView, gate, false, status.reason);
        return;
    }
    if (mainView != nullptr)
        refreshProjectList (*controller, mainView->projects());
    services.log (gc::core::io::LogSeverity::info, "project renamed to '" + newName + "'");
    showProjectResult (mainView, gate, true, "Renamed to " + newName);
}

void projectShellDuplicate (gc::core::project::ProjectController* controller,
                            gc::core::io::IPlatformServicesPort& services,
                            MainView* mainView,
                            ImportFeedGate& gate,
                            const ResetVerdictPending& pending)
{
    if (controller == nullptr)
        return;
    if (pending.active)
    {
        showProjectResult (mainView, gate, false,
                           "duplicate refused: a project operation is still awaiting its verdict");
        return;
    }
    if (! controller->isOpen())
    {
        showProjectResult (mainView, gate, false, "duplicate refused: no project is open");
        return;
    }
    std::vector<gc::String> existing;
    if (auto status = controller->listProjects (existing); ! status.ok)
    {
        showProjectResult (mainView, gate, false, "duplicate refused: " + status.reason);
        return;
    }
    const gc::String base = controller->projectName();
    gc::String copyName;
    for (int n = 2; n < 10000; ++n)
    {
        const gc::String suffix = "-" + gc::String (n);
        const int keep = gc::minOf (base.length(), 32 - suffix.length());
        const gc::String candidate = base.substring (0, keep) + suffix;
        bool taken = false;
        for (const auto& other : existing)
            if (other.equalsIgnoreCase (candidate))
            {
                taken = true;
                break;
            }
        if (! taken)
        {
            copyName = candidate;
            break;
        }
    }
    if (copyName.isEmpty())
    {
        showProjectResult (mainView, gate, false, "duplicate refused: no free copy name");
        return;
    }
    if (auto status = controller->duplicateOpenProject (copyName); ! status.ok)
    {
        showProjectResult (mainView, gate, false, status.reason);
        return;
    }
    if (mainView != nullptr)
        refreshProjectList (*controller, mainView->projects());
    services.log (gc::core::io::LogSeverity::info, "project duplicated as '" + copyName + "'");
    showProjectResult (mainView, gate, true, "Copied to " + copyName);
}

void projectShellDelete (gc::core::project::ProjectController* controller,
                         gc::core::io::IPlatformServicesPort& services,
                         MainView* mainView,
                         ImportFeedGate& gate,
                         const ResetVerdictPending& pending,
                         const gc::String& name)
{
    if (controller == nullptr || name.isEmpty())
        return;
    if (pending.active)
    {
        showProjectResult (mainView, gate, false,
                           "delete refused: a project operation is still awaiting its verdict");
        return;
    }
    if (controller->isOpen() && name.equalsIgnoreCase (controller->projectName()))
    {
        showProjectResult (mainView, gate, false,
                           "delete refused: '" + name + "' is open - open another project first");
        return;
    }
    if (auto status = controller->deleteProject (name); ! status.ok)
    {
        showProjectResult (mainView, gate, false, status.reason);
        return;
    }
    if (mainView != nullptr)
        refreshProjectList (*controller, mainView->projects());
    services.log (gc::core::io::LogSeverity::info, "project deleted: '" + name + "'");
    showProjectResult (mainView, gate, true, "Deleted " + name);
}

void applyResetVerdict (ResetVerdictPending& pending,
                        const gc::core::engine::EngineTelemetryFrame& frame,
                        bool& commandedRecordArm,
                        bool& commandedNoteRepeat,
                        MainView* mainView,
                        ImportFeedGate& gate,
                        gc::core::project::ProjectController* controller,
                        const std::function<void (bool, const gc::String&)>& showResetResult,
                        gc::core::io::IPlatformServicesPort& services)
{
    const auto verdict = judgeResetVerdict (pending, frame);
    if (verdict == ResetVerdict::none)
        return;
    const bool projectOpen = pending.projectName.isNotEmpty();
    const bool created = pending.projectCreated;
    const gc::String projectName = pending.projectName;
    if (verdict == ResetVerdict::applied)
    {
        if (projectOpen)
        {
            if (mainView != nullptr && controller != nullptr)
                refreshProjectList (*controller, mainView->projects());
            showProjectResult (mainView, gate, true, gc::String (created ? "Created " : "Opened ") + projectName);
            services.log (gc::core::io::LogSeverity::info,
                          gc::String (created ? "project created and opened: '" : "project open applied: '")
                              + projectName + "' (engine reset generation "
                              + gc::String ((int) frame.resetGeneration) + ")");
        }
        else
        {
            if (showResetResult)
                showResetResult (true, {});
            services.log (gc::core::io::LogSeverity::info,
                          "project reset applied (engine reset generation "
                              + gc::String ((int) frame.resetGeneration) + ")");
        }
        pending.projectName.clear();
        pending.projectCreated = false;
        return;
    }
    commandedRecordArm = frame.recordArmed;
    commandedNoteRepeat = frame.noteRepeatEnabled;
    const bool newerRefusal = verdict == ResetVerdict::refused;
    gc::String reason = newerRefusal ? refusalTextFor (frame.refusal)
                                       : gc::String ("no verdict from the engine within 3 s");
    if (newerRefusal && pending.micTakeCommitted)
        reason << " (the open mic take was committed to the sample library first)";
    if (projectOpen)
    {
        gc::String detail;
        if (newerRefusal)
        {
            detail = gc::String (frame.refusal.detail);
            if (detail.startsWith ("engine: project open refused: "))
                detail = detail.fromFirstOccurrenceOf ("engine: project open refused: ", false, false);
            if (detail.startsWith ("switch refused: "))
                detail = detail.fromFirstOccurrenceOf ("switch refused: ", false, false);
            if (detail.isEmpty())
                detail = reason;
            // A refused create is rolled back: the empty project file is
            // removed so it never becomes the next launch's active project.
            if (created && controller != nullptr)
            {
                if (auto removed = controller->deleteProject (projectName); ! removed.ok)
                    services.log (gc::core::io::LogSeverity::warning,
                                  "project create rollback refused for '" + projectName + "': " + removed.reason);
                else if (mainView != nullptr)
                    refreshProjectList (*controller, mainView->projects());
            }
        }
        else
            detail = "no verdict from the engine within 3 s";
        gc::String line = "project switch refused: " + detail;
        if (newerRefusal && pending.micTakeCommitted)
            line << " (the open mic take was committed to the sample library first)";
        showProjectResult (mainView, gate, false, line);
        services.log (gc::core::io::LogSeverity::warning,
                      newerRefusal ? "project open refused by the engine: " + detail
                                   : gc::String ("project open timed out (no reset generation, no refusal)"));
    }
    else
    {
        if (showResetResult)
            showResetResult (false, reason);
        services.log (gc::core::io::LogSeverity::warning,
                      newerRefusal ? "project reset refused by the engine: " + reason
                                   : gc::String ("project reset timed out (no reset generation, no refusal)"));
    }
    pending.projectName.clear();
    pending.projectCreated = false;
}

//==============================================================================
// Section 27-F: the pane feeds.
//==============================================================================

std::vector<PadGrid::ProgramInfo> gridProgramVector (const ShellMirrors& mirrors, const SampleNameLookup& names)
{
    std::vector<gc::ui::PadGrid::ProgramInfo> out;
    for (int padId = 0; padId < gc::core::kPadCount; ++padId)
    {
        const auto& program = mirrors.programs[(std::size_t) padId];
        if (program.layers.empty() && program.zones.empty())
            continue;
        gc::ui::PadGrid::ProgramInfo info;
        info.bank = program.bank;
        info.pad = program.pad;
        info.kind = program.kind;   // story 12: the NOTE segment's enable truth + the badge
        std::vector<int> chokes, mutes;
        if (program.kind == gc::core::kPadProgramKindMelodic)
        {
            // The melodic badge: the zone count + the chromatic base (the
            // lowest zone's keyLow - the mapping decision).
            info.zoneCount = (int) program.zones.size();
            info.keyBase = program.zones.front().keyLow;
            for (const auto& zone : program.zones)
                info.keyBase = gc::minOf (info.keyBase, zone.keyLow);
            info.name = names.sampleNameFor (program.zones.front().hashHex);
        }
        else
        {
            info.layerCount = (int) program.layers.size();
            info.name = names.sampleNameFor (program.layers.front().hashHex);
            for (const auto& layer : program.layers)
            {
                if (layer.chokeGroup > 0 && std::find (chokes.begin(), chokes.end(), layer.chokeGroup) == chokes.end())
                    chokes.push_back (layer.chokeGroup);
                if (layer.muteGroup > 0 && std::find (mutes.begin(), mutes.end(), layer.muteGroup) == mutes.end())
                    mutes.push_back (layer.muteGroup);
            }
        }
        info.chokeGroups = chokes;
        info.muteGroups = mutes;
        out.push_back (info);
    }
    return out;
}

ProgramEditor::PadSummary editorSummary (const ShellMirrors& mirrors, int selectedPadId, const SampleNameLookup& names)
{
    gc::ui::ProgramEditor::PadSummary summary;
    const int selected = selectedPadId;   // the tick-synced mirror (see the tick timer)
    if (selected < 0)
        return summary;
    const auto& program = mirrors.programs[(std::size_t) selected];
    summary.bank = program.bank;
    summary.pad = program.pad;
    summary.outputTrackId = program.outputTrackId;
    summary.kind = program.kind;   // story 12: the kind drives the card's branch
    // Story 13 (D5): the Out selector's feed - Master plus the doc's tracks
    // (the tracks mirror, doc order).
    for (const auto& track : mirrors.tracksMirror)
    {
        summary.trackIds.push_back (track.id);
        summary.trackNames.push_back (track.name);
    }
    summary.sharedValues[0] = program.sharedFilterType;
    summary.sharedValues[1] = program.sharedFilterCutoffStep;
    summary.sharedValues[2] = program.sharedFilterResonance;
    summary.sharedValues[3] = program.sharedEnvAttackMs;
    summary.sharedValues[4] = program.sharedEnvDecayMs;
    summary.sharedValues[5] = program.sharedEnvSustain;
    summary.sharedValues[6] = program.sharedEnvReleaseMs;
    for (const auto& layer : program.layers)
    {
        gc::ui::ProgramEditor::LayerSummary layerSummary;
        layerSummary.hashHex = layer.hashHex;
        layerSummary.name = names.sampleNameFor (layer.hashHex);
        layerSummary.values[gc::ui::ProgramEditor::level] = layer.level;
        layerSummary.values[gc::ui::ProgramEditor::pan] = layer.pan;
        layerSummary.values[gc::ui::ProgramEditor::tune] = layer.tune;
        layerSummary.values[gc::ui::ProgramEditor::filterType] = layer.filterType;
        layerSummary.values[gc::ui::ProgramEditor::cutoffStep] = layer.filterCutoffStep;
        layerSummary.values[gc::ui::ProgramEditor::resonance] = layer.filterResonance;
        layerSummary.values[gc::ui::ProgramEditor::attack] = layer.envAttackMs;
        layerSummary.values[gc::ui::ProgramEditor::decay] = layer.envDecayMs;
        layerSummary.values[gc::ui::ProgramEditor::sustain] = layer.envSustain;
        layerSummary.values[gc::ui::ProgramEditor::release] = layer.envReleaseMs;
        layerSummary.values[gc::ui::ProgramEditor::chokeGroup] = layer.chokeGroup;
        layerSummary.values[gc::ui::ProgramEditor::muteGroup] = layer.muteGroup;
        layerSummary.values[gc::ui::ProgramEditor::bandLow] = layer.bandLow;
        layerSummary.values[gc::ui::ProgramEditor::bandHigh] = layer.bandHigh;
        summary.layers.push_back (layerSummary);
    }
    // Story 12: the melodic zones (the zone rows' fields through the shared
    // param-id space).
    for (const auto& zone : program.zones)
    {
        gc::ui::ProgramEditor::LayerSummary zoneSummary;
        zoneSummary.hashHex = zone.hashHex;
        zoneSummary.name = names.sampleNameFor (zone.hashHex);
        zoneSummary.values[gc::ui::ProgramEditor::zoneKeyLow] = zone.keyLow;
        zoneSummary.values[gc::ui::ProgramEditor::zoneKeyHigh] = zone.keyHigh;
        zoneSummary.values[gc::ui::ProgramEditor::zoneBandLow] = zone.bandLow;
        zoneSummary.values[gc::ui::ProgramEditor::zoneBandHigh] = zone.bandHigh;
        zoneSummary.values[gc::ui::ProgramEditor::zoneTune] = zone.tune;
        zoneSummary.values[gc::ui::ProgramEditor::zoneLoopStart] = (int) zone.loopStart;
        zoneSummary.values[gc::ui::ProgramEditor::zoneLoopEnd] = (int) zone.loopEnd;
        summary.zones.push_back (zoneSummary);
    }
    return summary;
}

void pushPatternToViews (MainView* mainView, const ShellMirrors& mirrors, bool commandedNoteRepeat)
{
    if (mainView == nullptr)
        return;
    gc::ui::Sequencer::PatternSummary summary;
    summary.length = mirrors.patternMirror.length;
    summary.swing = mirrors.patternMirror.swing;
    summary.countInBars = mirrors.countInBarsMirror;
    summary.quantiseStrength = mirrors.quantiseStrengthMirror;
    summary.noteRepeatEnabled = commandedNoteRepeat;   // the engine's reflected state arrives on the transport feed
    summary.steps.reserve (mirrors.patternMirror.steps.size());
    for (const auto& step : mirrors.patternMirror.steps)
        summary.steps.push_back ({ step.bank, step.pad, step.step, step.on, step.velocity,
                                   step.probability, step.ratchet, step.length, step.note });
    mainView->stepsPane().setPattern (summary);
    std::uint32_t melodicRows = 0;
    for (int rowPad = 0; rowPad < gc::core::kPadsPerBank; ++rowPad)
    {
        const int padId = mainView->stepsPane().getBank() * gc::core::kPadsPerBank + rowPad;
        if (padId < 0 || padId >= (int) mirrors.programs.size())
            continue;
        const auto& program = mirrors.programs[(std::size_t) padId];
        if (program.kind == gc::core::kPadProgramKindMelodic && ! program.zones.empty())
            melodicRows |= (std::uint32_t { 1 } << (unsigned) rowPad);
    }
    mainView->stepsPane().setMelodicRowMask (melodicRows);

    // Story 12: the note editor's feeds - the selected row's melodic truth
    // and the instrument's chromatic base (the program mirror's feed).
    const int row = mainView->stepsPane().getSelectedRow();
    const int rowPadId = mainView->stepsPane().getBank() * gc::core::kPadsPerBank + row;
    const auto& rowProgram = mirrors.programs[(std::size_t) rowPadId];
    const bool rowIsMelodic = rowProgram.kind == gc::core::kPadProgramKindMelodic && ! rowProgram.zones.empty();
    int keyBase = 0;
    if (rowIsMelodic)
    {
        keyBase = gc::core::kMaxNote;
        for (const auto& zone : rowProgram.zones)
            keyBase = gc::minOf (keyBase, zone.keyLow);
    }
    mainView->stepsPane().setNoteEditorFeeds (rowIsMelodic, keyBase);
}

void pushLibraryFeeds (MainView* mainView,
                       const gc::core::project::ProjectController* controller,
                       const gc::core::project::LibraryIndex& index,
                       const gc::core::io::IAudioCapturePort& capturePort,
                       const gc::core::io::CaptureRecorder& recorder,
                       const gc::core::engine::Engine* engine,
                       bool captureCommitFailed,
                       const gc::String& captureOpenRefusal)
{
    if (mainView == nullptr)
        return;

    std::vector<gc::ui::LibraryPane::Row> rows;
    for (const auto& entry : index.entries())
    {
        gc::ui::LibraryPane::Row row;
        row.name = entry.name;
        row.hashHex = entry.hashHex;
        row.recorded = entry.origin == gc::String (gc::core::project::LibraryIndex::kOriginCapture);
        row.sampleRate = entry.meta.sampleRate;
        row.lengthSamples = entry.meta.lengthSamples;
        row.tags = entry.tags;
        rows.push_back (row);
    }
    mainView->library().setEntries (rows);

    // Story 15 (D9): the chooser's TRACK targets (the 8 doc tracks).
    if (controller != nullptr && controller->isOpen())
    {
        std::vector<std::int64_t> trackIds;
        gc::StringArray trackNames;
        for (const auto& track : controller->doc().tracks)
        {
            trackIds.push_back (track.id);
            trackNames.add (track.name);
        }
        mainView->library().setChooserTracks (trackIds, trackNames);
    }

    gc::ui::LibraryPane::CaptureFeed feed;
    feed.grantedRateHz = capturePort.currentInfo().sampleRate;
    feed.grantedChannels = capturePort.currentInfo().inputChannels;
    feed.modeReason = capturePort.currentInfo().modeReason;
    feed.capSeconds = gc::core::kMaxCaptureSeconds;
    feed.capturedFrames = recorder.capturedFrames();
    feed.droppedFrames = recorder.droppedFrames();
    feed.elapsedSeconds = recorder.sampleRate() > 0.0
                              ? (double) recorder.capturedFrames() / recorder.sampleRate()
                              : 0.0;

    gc::core::engine::EngineTelemetryFrame engineFrame;
    const bool hasEngine = engine != nullptr && engine->readEngineTelemetry (engineFrame);
    if (recorder.state() == gc::core::io::CaptureRecorder::State::capturing)
    {
        feed.phase = gc::ui::LibraryPane::CaptureFeed::Phase::capturing;
    }
    else if (captureCommitFailed)
    {
        feed.phase = gc::ui::LibraryPane::CaptureFeed::Phase::disabled;
        feed.commitRetryPending = true;   // the record tap goes through: the retry IS the gesture
        feed.disabledReason = "the commit failed - the take's PCM is kept; press REC to retry";
    }
    else if (captureOpenRefusal.isNotEmpty())
    {
        feed.phase = gc::ui::LibraryPane::CaptureFeed::Phase::disabled;
        feed.disabledReason = captureOpenRefusal;
    }
    else if (hasEngine && ! engineFrame.micCaptureAllowed)
    {
        feed.phase = gc::ui::LibraryPane::CaptureFeed::Phase::disabled;
        feed.disabledReason = engineFrame.playbackOnly
                                  ? gc::String ("Bluetooth output is active - mic recording disabled (playback only)")
                                  : gc::String ("the mic-capture gate is closed (engine generation ")
                                        + gc::String (engineFrame.micCaptureGateGeneration) + ")";
    }
    mainView->library().setCaptureFeed (feed);
}

void completeArrangeFeed (const gc::core::project::ProjectController* controller,
                          const gc::core::engine::EngineTelemetryFrame& engineFrame,
                          ArrangeTimeline::Feed& arrangeFeed,
                          const std::map<std::int64_t, std::array<float, 64>>& regionPeaks,
                          const std::map<std::int64_t, std::int64_t>& regionSourceTotals,
                          std::int64_t selectedSessionClipId,
                          std::int64_t selectedArrangeRegionId,
                          const gc::String& sessionHintText,
                          const ArrangeTimeline::Feed::ExportState& exportFeedState)
{
    if (controller == nullptr || ! controller->isOpen())
        return;
    const auto& doc = controller->doc();
    for (int t = 0; t < engineFrame.sessionFeed.trackCount; ++t)
    {
        const auto& row = engineFrame.sessionFeed.tracks[(std::size_t) t];
        for (int s = 0; s < gc::core::kMaxClipsPerTrack; ++s)
        {
            const auto& cell = row.slots[(std::size_t) s];
            if (cell.clipId == 0)
                continue;
            arrangeFeed.clipIds.push_back (cell.clipId);
            arrangeFeed.clipNames.add (gc::String::fromUTF8 (cell.name));
            arrangeFeed.clipLengths.push_back (cell.lengthBars);
            arrangeFeed.clipTracks.push_back (row.trackId);
        }
    }
    const std::int64_t barFrames = gc::core::engine::Transport::barLengthSamples (doc.sampleRate, doc.tempoMilliBpm);
    for (const auto& region : doc.regions)
    {
        arrangeFeed.regionRecords.push_back (region);
        std::array<float, 64> peaks {};
        if (auto it = regionPeaks.find (region.id); it != regionPeaks.end())
            peaks = it->second;
        arrangeFeed.regionPeaks.push_back (peaks);
        arrangeFeed.regionSourceTotals.push_back (
            regionSourceTotals.find (region.id) != regionSourceTotals.end()
                ? regionSourceTotals.at (region.id)
                : region.sourceOffsetFrames + region.sourceLengthFrames);
    }
    for (int t = 0; t < engineFrame.trackAudioFeed.trackCount; ++t)
        arrangeFeed.trackStreamStates.push_back (
            (int) engineFrame.trackAudioFeed.tracks[(std::size_t) t].state);
    // 2026-12-10 (CAP-11 honesty): the counted underruns ride the same rows,
    // so a dropout is visible on the lane, never silent.
    for (int t = 0; t < engineFrame.trackAudioFeed.trackCount; ++t)
        arrangeFeed.trackUnderruns.push_back (engineFrame.trackAudioFeed.tracks[(std::size_t) t].underruns);
    for (const auto& region : doc.regions)
    {
        int streamState = (int) gc::core::engine::StreamState::idle;
        for (int t = 0; t < engineFrame.trackAudioFeed.trackCount; ++t)
            if (engineFrame.trackAudioFeed.tracks[(std::size_t) t].trackId == region.trackId)
            {
                streamState = (int) engineFrame.trackAudioFeed.tracks[(std::size_t) t].state;
                break;
            }
        arrangeFeed.regionStreamStates.push_back (streamState);
    }
    arrangeFeed.barFrames = barFrames;
    arrangeFeed.selectedClipId = selectedSessionClipId;
    arrangeFeed.selectedRegionId = selectedArrangeRegionId;
    arrangeFeed.captureArmed = engineFrame.sessionFeed.captureArmed;
    arrangeFeed.captureActive = engineFrame.sessionFeed.captureActive;
    arrangeFeed.hint = sessionHintText;
    // Story 16: the Export card's shell-owned state rides the same feed.
    arrangeFeed.exportState = exportFeedState;
}

// Story 28.2 (Epic 1 retro A14): the chrome honesty cells' feed.
void fillStreamCells (MainView::TransportState& state, gc::core::io::OutputRoute route,
                      const gc::String& routeName, int bufferFrames, std::int64_t docRevision,
                      const gc::core::project::ProjectController* controller)
{
    state.outputRoute = (int) route;
    state.outputRouteName = routeName;
    state.bufferFrames = bufferFrames;
    state.saveState = controller != nullptr
                          ? (int) controller->saveState (docRevision)
                          : (int) gc::core::project::ProjectController::SaveState::closed;
}

// Story 29 (Epic 2 W1): the undo/redo depths feed and the play/redo forwards.
void fillHistoryCells (MainView::TransportState& state, const gc::core::engine::EngineTelemetryFrame& frame)
{
    state.undoDepth = (int) frame.undoDepth;
    state.redoDepth = (int) frame.redoDepth;
}

void playTransport (gc::core::engine::Engine& engine, gc::core::io::IPlatformServicesPort& services)
{
    if (auto status = engine.transportPlay(); ! status.ok)
        services.log (gc::core::io::LogSeverity::warning, "transport play refused: " + status.reason);
}

void redoLastDocCommand (gc::core::engine::Engine& engine, gc::core::io::IPlatformServicesPort& services)
{
    if (auto status = engine.redoLastDocCommand(); ! status.ok)
        services.log (gc::core::io::LogSeverity::warning, "redo refused: " + status.reason);
}

// Story 28.3 (Epic 1 retro A14): the pane refusal's three-second latch (the
// transport strip's message slot).
gc::String servicePaneRefusal (const Sequencer& stepsPane, int& refusalTicks, gc::String& refusalText)
{
    const gc::String now = stepsPane.noteMoveRefusal();
    if (now.isNotEmpty() && now != refusalText)
    {
        refusalText = now;
        refusalTicks = 30;
    }
    if (refusalTicks > 0 && --refusalTicks == 0)
        refusalText.clear();
    return refusalText;
}

// Story 28.2 (Epic 1 retro A14): the output route classification handler (the
// story-18 AD-12/AD-21 body, extracted verbatim from both shells and given the
// route/name memory the chrome needs).
void serviceOutputRoute (gc::core::io::IPlatformServicesPort& services,
                         gc::core::engine::Engine* engine,
                         ShellMirrors& mirrors,
                         const gc::core::io::OutputRouteChange& change)
{
    // Remember the last classified route and device name for the transport
    // strip's output cell (story 28.2).
    mirrors.lastOutputRoute = change.route;
    mirrors.lastOutputRouteName = change.deviceName;
    if (! change.changed)
        return;
    if (change.reason.isNotEmpty())
        services.log (gc::core::io::LogSeverity::info, change.reason);
    // Story 18 (AD-21): an UNKNOWN classification is not evidence of a
    // non-Bluetooth route - a failed query must never re-enable
    // performance/mic while Bluetooth may still be the output. Keep the
    // last KNOWN gate state (sticky); only a positive bluetooth/wired
    // classification moves it.
    if (change.route == gc::core::io::OutputRoute::unknown)
        return;
    if (engine != nullptr)
    {
        const bool playbackOnly = change.route == gc::core::io::OutputRoute::bluetooth;
        if (auto status = engine->setPlaybackOnly (playbackOnly); ! status.ok)
            services.log (gc::core::io::LogSeverity::error, "output mode command refused: " + status.reason);
    }
}

// Story 37 (D37-c): the shared peak-bucket builder (both shells feed the
// editor through it - one home, no twin loop).
namespace
{
template <typename GetPeak>
std::vector<SampleEditor::Peak> bucketPeaksImpl (int sourceCount, int count, GetPeak getPeak)
{
    std::vector<SampleEditor::Peak> out;
    if (count <= 0 || sourceCount <= 0)
        return out;
    out.assign ((std::size_t) count, SampleEditor::Peak {});
    if (sourceCount == count)
    {
        for (int i = 0; i < count; ++i)
            out[(std::size_t) i] = getPeak (i);
        return out;
    }
    for (int b = 0; b < count; ++b)
    {
        int s0 = (int) ((std::int64_t) sourceCount * b / count);
        int s1 = (int) ((std::int64_t) sourceCount * (b + 1) / count);
        s0 = gc::clamp (0, sourceCount - 1, s0);
        s1 = gc::minOf (sourceCount, gc::maxOf (s0 + 1, s1));
        float lo = 1.0f;
        float hi = -1.0f;
        for (int i = s0; i < s1; ++i)
        {
            const auto peak = getPeak (i);
            lo = gc::minOf (lo, peak.minV);
            hi = gc::maxOf (hi, peak.maxV);
        }
        if (lo > hi)
            lo = hi = 0.0f;
        out[(std::size_t) b] = { lo, hi };
    }
    return out;
}
} // namespace

std::vector<SampleEditor::Peak> bucketPeaks (const std::vector<SampleEditor::Peak>& peaks, int count)
{
    return bucketPeaksImpl ((int) peaks.size(), count,
                            [&peaks] (int i) { return peaks[(std::size_t) i]; });
}

std::vector<SampleEditor::Peak> bucketPeaks (const std::vector<gc::core::project::Importer::PeakBucket>& peaks, int count)
{
    return bucketPeaksImpl ((int) peaks.size(), count,
                            [&peaks] (int i)
                            {
                                const auto& bucket = peaks[(std::size_t) i];
                                return SampleEditor::Peak { bucket.minValue, bucket.maxValue };
                            });
}

//==============================================================================
// Section 27-H: pattern files (story 39, Epic 2 W5).
//==============================================================================
namespace
{
[[nodiscard]] Sequencer::PresetResult makePatternResult (Sequencer::PresetResult::Outcome outcome,
                                                         const gc::String& name, int bank,
                                                         const gc::String& reason, bool saving)
{
    Sequencer::PresetResult result;
    result.outcome = outcome;
    result.presetId = -1;
    result.bank = bank;
    result.patternName = name;
    result.reason = reason;
    result.saving = saving;
    return result;
}

void pushPatternResult (MainView* mainView, const Sequencer::PresetResult& result)
{
    if (mainView != nullptr)
        mainView->stepsPane().setPresetResult (result);
}

// A direct sequential write through the port (the SAF export adapter binds the
// one document the user chose and refuses rename; the store's own atomic write
// applies to the app-scoped files only).
[[nodiscard]] gc::core::io::PortStatus writeTextDirect (gc::core::io::IFileAccessPort& fs,
                                                        const gc::String& logicalPath,
                                                        const gc::String& text)
{
    const std::string bytes (text.toRawUTF8());
    gc::core::io::FileHandle handle = gc::core::io::kInvalidFileHandle;
    if (auto s = fs.open (logicalPath, gc::core::io::FileAccessMode::write, handle); ! s.ok)
        return gc::core::io::PortStatus::failure (s.reason);
    if (auto s = fs.write (handle, bytes.data(), bytes.size()); ! s.ok)
    {
        gc::ignoreUnused (fs.close (handle));
        return gc::core::io::PortStatus::failure (s.reason);
    }
    if (auto s = fs.flush (handle); ! s.ok)
    {
        gc::ignoreUnused (fs.close (handle));
        return gc::core::io::PortStatus::failure (s.reason);
    }
    if (auto s = fs.close (handle); ! s.ok)
        return gc::core::io::PortStatus::failure (s.reason);
    return gc::core::io::PortStatus::success();
}
} // namespace

gc::core::project::PatternFileData patternFileFromMirror (const ShellMirrors& mirrors, int bank,
                                                          const gc::String& name,
                                                          const SampleNameLookup& names)
{
    gc::core::project::PatternFileData data;
    data.name = name;
    data.length = mirrors.patternMirror.length;
    data.swing = mirrors.patternMirror.swing;
    for (const auto& step : mirrors.patternMirror.steps)
    {
        if (step.bank != bank)
            continue;
        gc::core::project::PatternFileStep out;
        out.pad = step.pad;
        out.step = step.step;
        out.note = step.note;
        out.velocity = step.velocity;
        out.offset = step.offset;
        out.probability = step.probability;
        out.ratchet = step.ratchet;
        out.length = step.length;
        out.on = step.on;
        data.steps.push_back (out);
    }

    // Pad roles: each pad's assigned sample name through the one role-name
    // rule (mapPresetRoles per pad so a duplicated role still names its pad).
    for (int pad = 0; pad < gc::core::kPadsPerBank; ++pad)
    {
        const int padId = bank * gc::core::kPadsPerBank + pad;
        if (padId < 0 || padId >= (int) mirrors.programs.size())
            continue;
        const auto& program = mirrors.programs[(std::size_t) padId];
        if (program.kind != gc::core::kPadProgramKindDrum || program.layers.empty())
            continue;
        const gc::String sampleName = names.sampleNameFor (program.layers.front().hashHex);
        if (sampleName.isEmpty())
            continue;
        std::array<gc::String, gc::core::kPadsPerBank> padNames {};
        std::array<bool, gc::core::kPadsPerBank> eligible {};
        padNames[(std::size_t) pad] = sampleName;
        eligible[(std::size_t) pad] = true;
        const auto mapping = gc::core::seq::mapPresetRoles (padNames, eligible);
        for (int r = 0; r < gc::core::seq::kStepPresetRoleCount; ++r)
            if (mapping.pad[(std::size_t) r] == pad)
            {
                data.padRoles[pad] = gc::core::seq::stepPresetRoleName ((gc::core::seq::StepPresetRole) r);
                break;
            }
    }
    return data;
}

bool planPatternFile (const ShellMirrors& mirrors, int bank, const gc::core::project::PatternFileData& file)
{
    if (mirrors.patternMirror.length != file.length || mirrors.patternMirror.swing != file.swing)
        return false;

    std::vector<gc::core::project::PatternStep> before;
    for (const auto& step : mirrors.patternMirror.steps)
        if (step.bank == bank)
            before.push_back (step);

    std::vector<gc::core::project::PatternStep> after;
    after.reserve (file.steps.size());
    for (const auto& step : file.steps)
        after.push_back (step.toPatternStep (bank));

    std::sort (before.begin(), before.end(), gc::core::project::stepOrderLess);
    std::sort (after.begin(), after.end(), gc::core::project::stepOrderLess);
    return before == after;
}

gc::String patternsDirectoryFor (const gc::core::io::IPlatformServicesPort& services)
{
    return gc::Path (services.appDataDirectory()).getChildFile ("patterns").getFullPathName();
}

gc::String patternFilePathFor (const gc::core::io::IPlatformServicesPort& services, const gc::String& name)
{
    return gc::Path (patternsDirectoryFor (services))
        .getChildFile (name + gc::core::kPatternFileSuffix)
        .getFullPathName();
}

gc::StringArray storedPatternNames (gc::core::io::IFileAccessPort& fs,
                                      const gc::core::io::IPlatformServicesPort& services)
{
    const gc::String directory = patternsDirectoryFor (services);
    gc::StringArray names;
    std::vector<gc::String> entries;
    if (fs.enumerate (directory, entries).ok)
    {
        const gc::String suffix (gc::core::kPatternFileSuffix);
        for (const auto& entry : entries)
        {
            if (! entry.endsWithIgnoreCase (suffix))
                continue;
            gc::core::io::EntryType type = gc::core::io::EntryType::none;
            const gc::String path = gc::Path (directory).getChildFile (entry).getFullPathName();
            if (! fs.entryType (path, type).ok || type != gc::core::io::EntryType::file)
                continue;
            const gc::String stem = entry.dropLastCharacters (suffix.length());
            gc::String nameReason;
            if (! Sequencer::isValidPatternName (stem, nameReason))
                continue;
            names.add (stem);
        }
    }
    names.sort (true);
    return names;
}

void refreshPatternFiles (gc::core::io::IFileAccessPort& fs,
                          gc::core::io::IPlatformServicesPort& services,
                          MainView* mainView)
{
    const gc::String directory = patternsDirectoryFor (services);
    ensureDirectoryExists (directory);
    const auto names = storedPatternNames (fs, services);
    if (mainView != nullptr)
        mainView->stepsPane().setPatternFiles (names);
}

void patternShellSave (MainView* mainView, const ShellMirrors& mirrors,
                       gc::core::io::IFileAccessPort& fs,
                       gc::core::io::IPlatformServicesPort& services,
                       const SampleNameLookup& names, const gc::String& name)
{
    const int bank = mainView != nullptr ? mainView->stepsPane().getBank() : 0;
    auto fail = [&] (const gc::String& reason)
    {
        const gc::String text = "pattern not saved: " + reason;
        services.log (gc::core::io::LogSeverity::warning, text);
        pushPatternResult (mainView, makePatternResult (Sequencer::PresetResult::Outcome::refused, name, bank,
                                                        text, true));
    };
    gc::String reason;
    if (! Sequencer::isValidPatternName (name, reason))
    {
        fail (reason);
        return;
    }
    ensureDirectoryExists (patternsDirectoryFor (services));
    auto data = patternFileFromMirror (mirrors, bank, name, names);
    data.name = name;
    if (auto status = gc::core::project::PatternFile::writePatternFile (
            fs, patternFilePathFor (services, name), data); ! status.ok)
    {
        fail (status.reason);
        return;
    }
    refreshPatternFiles (fs, services, mainView);
    auto result = makePatternResult (Sequencer::PresetResult::Outcome::saved, name, bank, {}, false);
    result.stepCount = (int) data.steps.size();
    pushPatternResult (mainView, result);
    services.log (gc::core::io::LogSeverity::info,
                  gc::String ("pattern saved: '") + name + "' on bank " + gc::String (bank) + " ("
                      + gc::String ((int) data.steps.size()) + " step(s))");
}

void patternShellLoad (MainView* mainView, ShellMirrors& mirrors,
                       gc::core::engine::Engine* engine,
                       gc::core::io::IFileAccessPort& fs,
                       gc::core::io::IPlatformServicesPort& services,
                       const SampleNameLookup& names,
                       PresetApplyPending& pending, int selectedPadId, bool commandedNoteRepeat,
                       std::int64_t lastDocRevision, std::uint64_t lastRefusalStamp,
                       const gc::String& name)
{
    const int bank = mainView != nullptr ? mainView->stepsPane().getBank() : 0;
    auto fail = [&] (const gc::String& reason)
    {
        const gc::String text = "pattern not loaded: " + reason;
        services.log (gc::core::io::LogSeverity::warning, text);
        pushPatternResult (mainView, makePatternResult (Sequencer::PresetResult::Outcome::refused, name, bank,
                                                        text, false));
    };
    if (engine == nullptr)
    {
        fail ("engine unavailable");
        return;
    }
    if (pending.active)
    {
        fail ("a preset or pattern is still being applied - try again when the status line settles");
        return;
    }
    gc::core::project::PatternFileData file;
    gc::String reason;
    if (auto status = gc::core::project::PatternFile::readPatternFile (
            fs, patternFilePathFor (services, name), file, reason); ! status.ok)
    {
        fail (reason);
        return;
    }
    if (planPatternFile (mirrors, bank, file))
    {
        auto result = makePatternResult (Sequencer::PresetResult::Outcome::unchanged, name, bank,
                                         gc::String ("bank ") + gc::String (bank)
                                             + " already matches this pattern - no change",
                                         false);
        result.stepCount = (int) file.steps.size();
        pushPatternResult (mainView, result);
        services.log (gc::core::io::LogSeverity::info,
                      gc::String ("pattern already matches bank ") + gc::String (bank)
                          + " - no command issued");
        return;
    }

    auto command = std::make_unique<gc::core::undo::ImportPatternCommand> (bank, file);
    if (auto status = engine->executeDocCommand (std::move (command)); ! status.ok)
    {
        fail (status.reason);
        return;
    }

    pending.active = true;
    pending.presetId = -1;
    pending.bank = bank;
    pending.revision = lastDocRevision;
    pending.stamp = lastRefusalStamp;
    pending.ticks = 0;
    pending.stepCount = (int) file.steps.size();
    pending.unmatched.clear();
    pending.beforePattern = mirrors.patternMirror;
    pending.beforeTempo = mirrors.tempoMirrorMilli;
    pending.patternName = name;

    // The optimistic mirror: the command's exact end-state, canonically ordered.
    mirrors.patternMirror.length = file.length;
    mirrors.patternMirror.swing = file.swing;
    std::vector<gc::core::project::PatternStep> merged;
    merged.reserve (mirrors.patternMirror.steps.size() + file.steps.size());
    for (const auto& step : mirrors.patternMirror.steps)
        if (step.bank != bank)
            merged.push_back (step);
    for (const auto& step : file.steps)
        merged.push_back (step.toPatternStep (bank));
    std::sort (merged.begin(), merged.end(), gc::core::project::stepOrderLess);
    mirrors.patternMirror.steps = std::move (merged);
    pushProgramsToViews (mainView, mirrors, names, selectedPadId, commandedNoteRepeat);
    services.log (gc::core::io::LogSeverity::info,
                  gc::String ("pattern loaded: '") + name + "' on bank " + gc::String (bank) + " ("
                      + gc::String ((int) file.steps.size()) + " step(s); ONE undoable command)");
}

bool patternShellAlreadyMatches (MainView* mainView, const ShellMirrors& mirrors,
                                 gc::core::io::IFileAccessPort& fs,
                                 gc::core::io::IPlatformServicesPort& services,
                                 const gc::String& name)
{
    if (mainView == nullptr)
        return false;
    gc::core::project::PatternFileData file;
    gc::String reason;
    if (! gc::core::project::PatternFile::readPatternFile (
             fs, patternFilePathFor (services, name), file, reason).ok)
        return false;
    return planPatternFile (mirrors, mainView->stepsPane().getBank(), file);
}

int patternShellStepCount (gc::core::io::IFileAccessPort& fs,
                           gc::core::io::IPlatformServicesPort& services,
                           const gc::String& name)
{
    gc::core::project::PatternFileData file;
    gc::String reason;
    if (! gc::core::project::PatternFile::readPatternFile (
             fs, patternFilePathFor (services, name), file, reason).ok)
        return -1;   // unreadable: the UI skips the bogus "0 step(s)" prompt
    return (int) file.steps.size();
}

void patternShellExportTo (MainView* mainView, gc::core::io::IFileAccessPort& storeFs,
                           gc::core::io::IPlatformServicesPort& services, const gc::String& name,
                           gc::core::io::IFileAccessPort& destFs, const gc::String& destLogicalPath,
                           bool atomicDestination)
{
    const int bank = mainView != nullptr ? mainView->stepsPane().getBank() : 0;
    auto fail = [&] (const gc::String& reason)
    {
        const gc::String text = "pattern not saved: " + reason;
        services.log (gc::core::io::LogSeverity::warning, text);
        pushPatternResult (mainView, makePatternResult (Sequencer::PresetResult::Outcome::refused, name, bank,
                                                        text, true));
    };
    gc::core::project::PatternFileData file;
    gc::String reason;
    if (auto status = gc::core::project::PatternFile::readPatternFile (
            storeFs, patternFilePathFor (services, name), file, reason); ! status.ok)
    {
        fail (reason);
        return;
    }
    const gc::String text = gc::core::project::PatternFile::serialisePatternFile (file);
    const auto writeStatus = atomicDestination
                                 ? gc::core::project::writeAtomically (destFs, destLogicalPath, text)
                                 : writeTextDirect (destFs, destLogicalPath, text);
    if (! writeStatus.ok)
    {
        fail (atomicDestination ? writeStatus.reason
                                : gc::String ("could not write '") + destLogicalPath + "': " + writeStatus.reason);
        return;
    }
    auto result = makePatternResult (Sequencer::PresetResult::Outcome::exported, name, bank,
                                     "copied to " + gc::Path (destLogicalPath).getFileName(), false);
    pushPatternResult (mainView, result);
    services.log (gc::core::io::LogSeverity::info,
                  "pattern exported: '" + name + "' -> '" + destLogicalPath + "'");
}

void patternShellImportFrom (MainView* mainView, gc::core::io::IFileAccessPort& sourceFs,
                             const gc::String& sourceLogicalPath,
                             gc::core::io::IFileAccessPort& storeFs,
                             gc::core::io::IPlatformServicesPort& services)
{
    const int bank = mainView != nullptr ? mainView->stepsPane().getBank() : 0;
    const gc::String sourceName = gc::Path (sourceLogicalPath).getFileNameWithoutExtension();
    auto fail = [&] (const gc::String& name, const gc::String& reason)
    {
        const gc::String text = "pattern not loaded: " + reason;
        services.log (gc::core::io::LogSeverity::warning, text);
        pushPatternResult (mainView, makePatternResult (Sequencer::PresetResult::Outcome::refused, name, bank,
                                                        text, false));
    };
    gc::core::project::PatternFileData file;
    gc::String reason;
    if (auto status = gc::core::project::PatternFile::readPatternFile (
            sourceFs, sourceLogicalPath, file, reason); ! status.ok)
    {
        fail (sourceName, reason);
        return;
    }
    if (! Sequencer::isValidPatternName (file.name, reason))
    {
        fail (file.name, "the pattern name '" + file.name + "' is not usable: " + reason);
        return;
    }
    ensureDirectoryExists (patternsDirectoryFor (services));
    // Story 39 QA: importing never destroys a stored pattern silently - a
    // stored name (ignoring case) refuses visibly instead of overwriting.
    {
        std::vector<gc::String> stored;
        bool exists = false;
        const gc::String wanted = file.name + gc::core::kPatternFileSuffix;
        if (storeFs.enumerate (patternsDirectoryFor (services), stored).ok)
            for (const auto& entry : stored)
                if (entry.equalsIgnoreCase (wanted))
                {
                    exists = true;
                    break;
                }
        if (exists)
        {
            fail (file.name, "a stored pattern named '" + file.name
                                 + "' already exists - rename it before importing");
            return;
        }
    }
    if (auto status = gc::core::project::PatternFile::writePatternFile (
            storeFs, patternFilePathFor (services, file.name), file); ! status.ok)
    {
        fail (file.name, status.reason);
        return;
    }
    refreshPatternFiles (storeFs, services, mainView);
    auto result = makePatternResult (Sequencer::PresetResult::Outcome::saved, file.name, bank, "imported",
                                     false);
    result.stepCount = (int) file.steps.size();
    pushPatternResult (mainView, result);
    services.log (gc::core::io::LogSeverity::info,
                  "pattern imported: '" + file.name + "' from '" + sourceLogicalPath + "'");
}

void pushProgramsToViews (MainView* mainView, const ShellMirrors& mirrors,
                          const SampleNameLookup& names, int selectedPadId, bool commandedNoteRepeat)
{
    if (mainView == nullptr)
        return;
    mainView->performGrid().setPrograms (gridProgramVector (mirrors, names));
    mainView->performGrid().setCaptureTier (mirrors.captureTier);
    mainView->performGrid().setBankNames (mirrors.bankNamesMirror);
    mainView->editor().setProgram (editorSummary (mirrors, selectedPadId, names));
    pushPatternToViews (mainView, mirrors, commandedNoteRepeat);
}

void noteMoved (ShellMirrors& mirrors, gc::core::engine::Engine* engine,
                gc::core::io::IPlatformServicesPort& services, MainView* mainView,
                const SampleNameLookup& names, int selectedPadId, bool commandedNoteRepeat,
                int bank, int pad, int stepIndex, int note, int newNote)
{
    const auto* current = findNoteRecord (mirrors.patternMirror, bank, pad, stepIndex, note);
    if (current == nullptr)
        return;
    if (findNoteRecord (mirrors.patternMirror, bank, pad, stepIndex, newNote) != nullptr)
    {
        services.log (gc::core::io::LogSeverity::warning,
                      gc::String ("note move refused: the key ") + gc::String (newNote)
                          + " already carries a record at step " + gc::String (stepIndex));
        return;
    }
    if (engine == nullptr)
        return;
    if (auto status = engine->executeDocCommand (
            std::make_unique<gc::core::undo::SetStepNoteCommand> (bank, pad, stepIndex, note, newNote));
        ! status.ok)
    {
        services.log (gc::core::io::LogSeverity::error, "note move refused: " + status.reason);
        return;
    }
    auto moved = *current;
    moved.note = newNote;
    eraseNoteRecord (mirrors.patternMirror, bank, pad, stepIndex, note);
    mirrors.patternMirror.steps.push_back (moved);
    pushProgramsToViews (mainView, mirrors, names, selectedPadId, commandedNoteRepeat);
    services.log (gc::core::io::LogSeverity::info,
                  gc::String ("note moved at ") + gc::String (bank) + "/" + gc::String (pad)
                      + " step " + gc::String (stepIndex) + ": " + gc::String (note) + " -> "
                      + gc::String (newNote) + " (SetStepNoteCommand on the engine thread; undoable, AD-10)");
}

void pushPresetKitReport (MainView* mainView, const ShellMirrors& mirrors, bool engineAvailable,
                          const SampleNameLookup& names)
{
    if (mainView == nullptr)
        return;
    Sequencer::PresetKitReport report;
    report.bank = mainView->stepsPane().getBank();
    report.available = engineAvailable;
    report.padForRole.fill (-1);
    if (report.available)
    {
        const auto mapping = presetRoleMappingForBank (mirrors, report.bank, names);
        report.padForRole = mapping.pad;
    }
    mainView->stepsPane().setPresetKitReport (report);
}

void servicePresetResult (PresetApplyPending& pending, std::int64_t docRevision,
                          const gc::core::engine::Refusal& refusal, ShellMirrors& mirrors,
                          MainView* mainView, const SampleNameLookup& names, int selectedPadId,
                          bool commandedNoteRepeat, gc::core::io::IPlatformServicesPort& services)
{
    const auto verdict = judgePresetVerdict (pending, docRevision, refusal);
    if (verdict == PresetVerdict::none)
        return;
    const bool isPattern = pending.patternName.isNotEmpty();
    auto makeResult = [&] (Sequencer::PresetResult::Outcome outcome, const gc::String& reason)
    {
        Sequencer::PresetResult result;
        result.outcome = outcome;
        result.presetId = pending.presetId;
        result.bank = pending.bank;
        result.reason = reason;
        result.patternName = pending.patternName;
        return result;
    };
    auto push = [&] (const Sequencer::PresetResult& result)
    {
        if (mainView != nullptr)
            mainView->stepsPane().setPresetResult (result);
    };
    if (verdict == PresetVerdict::applied)
    {
        auto result = makeResult (Sequencer::PresetResult::Outcome::applied, {});
        result.stepCount = pending.stepCount;
        result.unmatchedRoleIds = pending.unmatched;
        push (result);
        return;
    }
    mirrors.patternMirror = pending.beforePattern;
    if (! isPattern)
    {
        mirrors.tempoMirrorMilli = pending.beforeTempo;
        mirrors.tempoCommandsInFlight = 0;
    }
    pushProgramsToViews (mainView, mirrors, names, selectedPadId, commandedNoteRepeat);
    const gc::String prefix = isPattern ? gc::String ("pattern not loaded: ") : gc::String();
    if (verdict == PresetVerdict::refused)
    {
        const gc::String text = refusalTextFor (refusal);
        push (makeResult (Sequencer::PresetResult::Outcome::refused, prefix + text));
        services.log (gc::core::io::LogSeverity::warning,
                      isPattern ? prefix + text : gc::String ("preset refused by the engine: " + text));
        return;
    }
    const gc::String timeout = "no verdict from the engine within 3 s";
    push (makeResult (Sequencer::PresetResult::Outcome::refused, prefix + timeout));
    services.log (gc::core::io::LogSeverity::warning,
                  isPattern ? prefix + timeout
                            : gc::String ("preset apply timed out (no doc revision, no refusal)"));
}

//==============================================================================
// Section 27-I (story 48, D48-c): the shared remove-track confirmation body.
//==============================================================================

const char* removeTrackConfirmKey()
{
    return "remove-track";
}

gc::String removeTrackPromptText (const ShellMirrors& mirrors, std::int64_t trackId)
{
    gc::StringArray routed;
    for (int padId = 0; padId < gc::core::kPadCount; ++padId)
        if (mirrors.programs[(std::size_t) padId].outputTrackId == trackId
            && ! mirrors.programs[(std::size_t) padId].layers.empty())
            routed.add (gc::String ("bank ") + gc::String (padId / gc::core::kPadsPerBank)
                            + " pad " + gc::String (padId % gc::core::kPadsPerBank));
    gc::String text = "Remove track " + gc::String ((std::int64_t) trackId) + "? ";
    text << (routed.isEmpty() ? gc::String ("No pads are routed to it.")
                              : gc::String ("Pads routed to it fall back to Master: ")
                                    + routed.joinIntoString (", ") + ".");
    return text;
}

std::unique_ptr<gc::core::undo::RemoveTrackCommand>
removeTrackCommandFor (const ShellMirrors& mirrors, std::int64_t trackId)
{
    gc::core::project::Track track {};
    for (const auto& candidate : mirrors.tracksMirror)
        if (candidate.id == trackId)
        {
            track = candidate;
            break;
        }
    return std::make_unique<gc::core::undo::RemoveTrackCommand> (track);
}

void requestRemoveTrackConfirm (MainView& mainView, const ShellMirrors& mirrors, std::int64_t trackId)
{
    MainView::ConfirmRequest request;
    request.key = removeTrackConfirmKey();
    request.title = "Remove track";
    request.message = removeTrackPromptText (mirrors, trackId);
    request.confirmLabel = "Remove";
    request.cancelLabel = "Cancel";
    mainView.openConfirm (request);
}

void resolveRemoveTrackConfirm (gc::core::engine::Engine* engine, const ShellMirrors& mirrors,
                                std::int64_t trackId, bool confirmed)
{
    if (! confirmed || engine == nullptr)
        return;
    gc::ignoreUnused (engine->executeDocCommand (removeTrackCommandFor (mirrors, trackId)));
}

} // namespace gc::ui::shell

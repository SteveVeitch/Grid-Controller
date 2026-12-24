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
    juce::ignoreUnused (reseedStaleProgramMirrors (mirrors, controller, services));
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
                      juce::String::formatted (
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
    std::array<juce::String, gc::core::kPadsPerBank> padNames {};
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
        juce::String missing;
        for (std::size_t i = 0; i < plan.build.unmatched.size(); ++i)
            missing << (i > 0 ? ", " : "") << gc::core::seq::stepPresetRoleName (plan.build.unmatched[i]);
        plan.refusal = juce::String ("refused: bank ") + juce::String (bank)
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

LibraryPane::ImportFeed makeResetFeed (bool ok, const juce::String& reason,
                                       const juce::String& okTitle,
                                       const juce::String& refusedTitle)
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
} // namespace gc::ui::shell

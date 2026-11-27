// Story 6 — the pad grid and performance ingress on the Fold7 (the shared
// ui/ tree's window content, AD-1). The throwaway spike content (frame pacing,
// display snapshots, fold-reflow logging) retires from the launch path: the
// shared PadGrid is the window content and the pad hit is the audible check.
//
// What the launch legs still measure on the Fold7 (all lines under the
// "GridController" logcat tag): the story-4 import/consume round trip and the
// story-5 engine legs (unchanged contracts, signatures extended by story 6),
// plus the story-6 automated latency leg — auto-hits through the component's
// REAL touch entry point, 16th notes at 180 BPM for 60 s, every per-hit delta
// (RT boundary − capture stamp, the ONE input-latency model, AD-4) logged with
// the observe-once discipline (triage #8) and the ±5 ms CAP-4 envelope
// ENFORCED (triage #11: a visible FAIL verdict and the app quitting itself —
// an APK has no process exit code, so the logcat verdict line plus the
// self-termination is the fail-fast contract).
//
// The audio wiring mirrors shells/windows/main.cpp: services -> port -> engine
// open, then the session's timer (telemetry reads, ProjectController::tick() —
// the story-3 ledger settle — and the shell-owned device poll, AD-12). The
// engine and the audio port stay JUCEApplication-owned (AD-2: the engine
// outlives the Activity/Window, so configuration changes re-attach without
// touching the stream).
#include <juce_gui_basics/juce_gui_basics.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

#include "AudioPort.h"
#include "AppFsAdapter.h"
#include "PlatformServices.h"
#include "SafReadAdapter.h"

#include "Constants.h"
#include "io/AuditionSource.h"
#include "io/IAudioIoPort.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/InputLatency.h"
#include "project/AtomicFile.h"
#include "project/Container.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "engine/Engine.h"
#include "ui/PadGrid.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"

namespace gc::shell::android
{
using gc::core::io::AudioStreamConfig;
using gc::core::io::LogSeverity;
using gc::core::io::PortStatus;

namespace
{
//==============================================================================
// Story 4 consume smoke: the import path end to end on the device — a
// synthesized source read through the read-only SAF adapter (the picker lands
// with the first UI-shell story; a fromFile document exercises the identical
// contract), the core importer (blob + index), the asset add command, and a
// one-shot audition through the AAudio adapter. Everything logs under the
// GridController tag; a failure logs a visible reason but never crashes the
// spike UI.
//==============================================================================
gc::core::project::Track makeTrack (std::int64_t id, const char* name)
{
    gc::core::project::Track track;
    track.id = id;
    track.name = name;
    return track;
}

// A tiny well-formed WAV (48 kHz mono 16-bit ramp) — no audio files are
// committed to the repo, so the smoke synthesizes its own import source.
std::vector<char> makeWavBytes (int channels, int sampleRate, int numSamples)
{
    std::vector<char> bytes;
    const auto pushU32 = [&] (std::uint32_t v)
    {
        for (int shift : { 0, 8, 16, 24 })
            bytes.push_back ((char) ((v >> shift) & 0xFFu));
    };
    const auto pushU16 = [&] (std::uint16_t v)
    {
        bytes.push_back ((char) (v & 0xFFu));
        bytes.push_back ((char) ((v >> 8) & 0xFFu));
    };

    const std::uint32_t dataBytes = (std::uint32_t) numSamples * (std::uint32_t) channels * 2u;
    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (36u + dataBytes);
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E' });
    bytes.insert (bytes.end(), { 'f', 'm', 't', ' ' });
    pushU32 (16u);
    pushU16 (1u);                                                  // PCM
    pushU16 ((std::uint16_t) channels);
    pushU32 ((std::uint32_t) sampleRate);
    pushU32 ((std::uint32_t) ((double) sampleRate * (double) channels * 2.0));
    pushU16 ((std::uint16_t) (channels * 2));
    pushU16 (16u);
    bytes.insert (bytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (dataBytes);
    for (int i = 0; i < numSamples * channels; ++i)
        pushU16 ((std::uint16_t) ((i % 1000) * 6 - 3000));         // quiet, never silent

    return bytes;
}

void runProjectConsumeSmoke (gc::core::io::IPlatformServicesPort& services)
{
    gc::shell::android::AppFsAdapter fs;

    const juce::String appData = services.appDataDirectory();
    const juce::String projectPath = juce::File (appData).getChildFile ("story3-smoke.gcp").getFullPathName();
    const juce::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);

    services.log (LogSeverity::info, "story4 smoke: import and audition smoke at " + projectPath);

    // The blob store is shell-owned directory setup (the file port has no mkdir).
    if (! juce::File (storeDirectory).createDirectory().wasOk())
    {
        services.log (LogSeverity::error, "story4 smoke: could not create the library store directory");
        return;
    }

    // Rerunnable by design: the fixed path persists across installs, so the smoke
    // clears its own artifacts through the port first (visible refusals — never a
    // silent juce deletion path), then the create below starts from a clean slate.
    // The autosave name must match the controller's derivation exactly, so it is
    // asked of the controller (source-path hash mixed in).
    const juce::String autosavePath = gc::core::project::ProjectController::autosavePathFor (services, projectPath);
    const juce::StringArray artifacts { projectPath, projectPath + ".lock", autosavePath, autosavePath + ".tmp", projectPath + ".tmp" };
    for (const auto& artifact : artifacts)
    {
        if (auto s = fs.remove (artifact); ! s.ok)
        {
            bool exists = false;
            // Removing a non-existent artifact is fine; anything else is visible.
            if (fs.exists (artifact, exists).ok && exists)
            {
                services.log (LogSeverity::error, "story4 smoke: could not clear " + artifact + ": " + s.reason);
                return;
            }
        }
    }

    // Synthesize the import source, then import it through the read-only SAF
    // adapter (the store side stays app-scoped through AppFsAdapter) — the same
    // importer both shells use, AD-9.
    const auto wavBytes = makeWavBytes (1, (int) gc::core::kDefaultSampleRateHz, 24000); // 0.5 s
    const auto sampleFile = juce::File (appData).getChildFile ("smoke-sample.wav");
    if (! gc::core::project::writeAtomically (fs, sampleFile.getFullPathName(), wavBytes.data(), wavBytes.size()).ok)
    {
        services.log (LogSeverity::error, "story4 smoke: could not write the synthesized sample source");
        return;
    }

    gc::shell::android::SafReadAdapter safSource (juce::AndroidDocument::fromFile (sampleFile));
    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (safSource, fs, storeDirectory);
    gc::core::project::Importer::Result imported;
    if (auto s = importer.import (sampleFile.getFullPathName(), "smoke kick one-shot", index, imported); ! s.ok)
    {
        services.log (LogSeverity::error, "story4 smoke: the SAF import was refused: " + s.reason);
        return;
    }
    if (! index.setTags (imported.hashHex, juce::StringArray { "smoke" }).ok
        || index.search ("kick", "smoke").empty()
        || ! index.save (fs, gc::core::project::ProjectController::libraryIndexPathFor (services)).ok)
    {
        services.log (LogSeverity::error, "story4 smoke: index tag/search/save failed");
        return;
    }
    services.log (LogSeverity::info, "story4 smoke: imported through the SAF adapter as " + imported.hashHex
                                         + " (" + imported.meta.format + ", " + juce::String (imported.meta.sampleRate)
                                         + " Hz, " + juce::String (imported.meta.lengthSamples) + " samples); index saved");

    // Create + edit + save via commands, then reopen through a FRESH port
    // instance and compare.
    const gc::core::project::ProjectDoc expectedDoc = [&]
    {
        gc::core::project::ProjectDoc d;
        d.tempoMilliBpm = 132000;
        d.tracks.push_back (makeTrack (1, "Kick")); // the command adds a default track (level 100, pan 0)
        d.assets.push_back ({ imported.hashHex });
        return d;
    }();

    {
        gc::core::project::ProjectController controller (fs, services);
        if (! controller.create (projectPath).ok)
            return;
        if (! controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick"))).ok
            || ! controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (1, "Kick duplicate id"))).ok)
        {
            // The second push must be refused (duplicate id) — the refusal is the proof.
            services.log (LogSeverity::info, "story4 smoke: duplicate-id command refused as expected (visible reason)");
        }
        else
        {
            services.log (LogSeverity::error, "story4 smoke: a duplicate track id was accepted");
            return;
        }
        if (! controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok
            || ! controller.undo().push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { imported.hashHex })).ok)
            return;
        if (! controller.save().ok)
            return;
        services.log (LogSeverity::info, "story4 smoke: created and saved (asset added through its command)");
    }

    {
        gc::shell::android::AppFsAdapter freshFs;
        gc::core::project::ProjectController reopened (freshFs, services);
        if (! reopened.open (projectPath).ok)
            return;
        if (! (reopened.doc() == expectedDoc))
        {
            services.log (LogSeverity::error, "story4 smoke: the reopened container differs from the saved doc");
            return;
        }
        if (reopened.undo().depth() != 3 || ! reopened.undo().undo().ok || ! reopened.undo().redo().ok)
        {
            services.log (LogSeverity::error, "story4 smoke: the restored undo boundary does not work");
            return;
        }
        if (reopened.relinkReport().missingHashes.size() != 0)
        {
            services.log (LogSeverity::error, "story4 smoke: the imported asset did not relink");
            return;
        }
        services.log (LogSeverity::info, "story4 smoke: reopened through a fresh port - identical content, same undo boundary (asset op rebuilt), assets relinked by hash");
    }

    // Audition: the one-shot decoded off-RT into preallocated PCM, played to
    // completion through the shell's audio adapter, stopped via the atomic flag.
    {
        gc::shell::android::AaudioAudioPort auditionPort (services);
        gc::core::io::AuditionSource audition;
        if (auto s = audition.load (fs, importer.blobPathFor (imported.hashHex), gc::core::kDefaultSampleRateHz); ! s.ok)
        {
            services.log (LogSeverity::error, "story4 smoke: audition load refused: " + s.reason);
            return;
        }

        AudioStreamConfig auditionConfig;
        auditionConfig.sampleRate = gc::core::kDefaultSampleRateHz;
        auditionConfig.requestedBufferFrames = gc::core::kMaxBufferFrames;
        auditionConfig.outputChannels = 2;
        const auto opened = auditionPort.open (auditionConfig, audition);
        if (! opened.status.ok)
        {
            services.log (LogSeverity::error, "story4 smoke: could not open the audition stream: " + opened.status.reason);
            return;
        }

        const auto deadline = juce::Time::currentTimeMillis() + 10000;
        while (! audition.isFinished() && juce::Time::currentTimeMillis() < deadline)
            juce::Thread::sleep (20);
        auditionPort.close();

        if (! audition.isFinished())
        {
            services.log (LogSeverity::error, "story4 smoke: the audition did not complete in time");
            return;
        }
        services.log (LogSeverity::info, "story4 smoke: auditioned the imported sample through the AAudio adapter (audible by ear)");
    }

    // Autosave restore: the project file must be absent (crash before the first
    // explicit save), so it goes first; then edit, autosave, drop the controller
    // without any explicit save, and restore on a fresh controller.
    if (auto s = fs.remove (projectPath); ! s.ok)
    {
        services.log (LogSeverity::error, "story4 smoke: could not remove the saved project for the autosave leg: " + s.reason);
        return;
    }
    {
        gc::core::project::ProjectController dying (fs, services);
        if (! dying.create (projectPath).ok)
            return;
        if (! dying.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 140000)).ok)
            return;
        dying.requestAutosave();
        if (! dying.tick (1000).ok)
            return;
    }

    gc::shell::android::AppFsAdapter freshFs2;
    gc::core::project::ProjectController relaunched (freshFs2, services);
    if (! relaunched.openOrRestore (projectPath).ok)
        return;
    if (relaunched.doc().tempoMilliBpm != 140000 || relaunched.undo().depth() != 1)
    {
        services.log (LogSeverity::error, "story4 smoke: the autosave restore is not the last undo-consistent state");
        juce::ignoreUnused (relaunched.close());
        return;
    }
    services.log (LogSeverity::info, "story4 smoke: autosave restored as a complete, undo-consistent state");
    // Release the project lock: the engine leg below opens the same project.
    juce::ignoreUnused (relaunched.close());

    //============================================================================
    // Story 5 engine consume leg: the stream opens with the Engine as the audio
    // client; the imported sample is triggered through the note-ingress port
    // (audible), the metronome plays, the 64-voice budget refusal is logged from
    // telemetry, a tempo command lands mid-play through the engine's doc-command
    // channel, and stop/locate/play are exercised with the playhead read from
    // telemetry only (AD-4). Failures log a visible reason, never crash the UI.
    //============================================================================
    {
        gc::core::project::ProjectController engineController (fs, services);
        // The restore leg above deliberately left only the autosave (the crash
        // simulation removed the project file), so the engine opens with
        // openOrRestore: tempo 140000, no tracks, no assets — the engine leg adds
        // its own track and the imported asset through the doc-command channel.
        const auto openedProject = engineController.openOrRestore (projectPath);
        if (! openedProject.ok)
        {
            services.log (LogSeverity::error, "engine smoke: could not open the project for the engine: " + openedProject.reason);
            return;
        }

        gc::core::engine::Engine engine (engineController, fs, services);
        if (! engine.start().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the engine thread refused to start");
            return;
        }

        gc::core::project::Track kick = makeTrack (1, "Kick");
        if (! engine.executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
            || ! engine.executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
                   gc::core::project::AssetRef { imported.hashHex })).ok)
        {
            services.log (LogSeverity::error, "engine smoke: a doc command was refused");
            engine.stop();
            return;
        }
        // The engine's revision notice builds the strip and pre-hydrates the blob
        // at first use (AD-6).
        gc::shell::android::AaudioAudioPort audioPort (services);
        AudioStreamConfig engineConfig;
        engineConfig.sampleRate = gc::core::kDefaultSampleRateHz;
        engineConfig.requestedBufferFrames = gc::core::kMaxBufferFrames;
        engineConfig.outputChannels = 2;
        const auto opened = audioPort.open (engineConfig, engine);
        if (! opened.status.ok)
        {
            services.log (LogSeverity::error, "engine smoke: could not open the stream with the engine as client: " + opened.status.reason);
            engine.stop();
            return;
        }

        const auto printTelemetry = [&] (const juce::String& what)
        {
            gc::core::engine::RtTelemetryFrame rt;
            gc::core::engine::EngineTelemetryFrame engineFrame;
            const auto hasRt = engine.readRtTelemetry (rt);
            const auto hasEngine = engine.readEngineTelemetry (engineFrame);
            services.log (LogSeverity::info, juce::String ("engine smoke: ") + what
                + " playhead=" + juce::String ((juce::int64) (hasRt ? rt.playheadSamples : -1))
                + " samples, playing=" + (hasRt && rt.playing ? "yes" : "no")
                + ", voices=" + juce::String (hasRt ? rt.activeVoices : -1)
                + "/" + juce::String (hasRt ? rt.maxVoicesSeen : -1)
                + ", watermark=" + juce::String ((juce::uint64) (hasEngine ? engineFrame.lastAppliedSequence : 0))
                + ", pool bytes=" + juce::String ((juce::int64) (hasEngine ? engineFrame.poolBytesUsed : 0)));
        };

        if (! engine.setMetronome (true).ok || ! engine.transportPlay().ok
            || ! engine.triggerSample (imported.hashHex, 1, 90, -1, 0).ok)
        {
            services.log (LogSeverity::error, "engine smoke: a transport/metronome/trigger command was refused");
            audioPort.close();
            engine.stop();
            return;
        }
        juce::Thread::sleep (3000);
        printTelemetry ("playing with metronome + one-shot:");

        // The over-budget row: 64 voices busy, the next hit refused visibly.
        // (-1 / 0: the story-5 hash-level legs carry no pad identity and no
        // measured capture — only the story-6 pad leg measures deltas.)
        for (int i = 0; i < 70; ++i)
        {
            if (! engine.triggerSample (imported.hashHex, 1, 100, -1, 0).ok)
            {
                services.log (LogSeverity::error, "engine smoke: a trigger was refused by the ingress port");
                audioPort.close();
                engine.stop();
                return;
            }
        }
        juce::Thread::sleep (500);
        gc::core::engine::RtTelemetryFrame rt;
        if (engine.readRtTelemetry (rt) && rt.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted)
            services.log (LogSeverity::info, juce::String ("engine smoke: voice budget refusal visible (")
                                                + juce::String (rt.refusal.numberA) + " active voices; the 65th+ hit refused)");
        else
            services.log (LogSeverity::error, "engine smoke: the over-budget trigger was NOT refused visibly");
        juce::Thread::sleep (1500);
        printTelemetry ("under the full 64-voice budget:");

        // Tempo change mid-play through the doc-command channel.
        if (! engine.executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (140000, 96000)).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the mid-play tempo command was refused");
            audioPort.close();
            engine.stop();
            return;
        }
        juce::Thread::sleep (2000);
        printTelemetry ("after the mid-play tempo change (140 -> 96 BPM grid):");

        // Stop preserves position; locate re-anchors; play resumes.
        if (! engine.transportStop().ok)
        {
            services.log (LogSeverity::error, "engine smoke: stop was refused");
            audioPort.close();
            engine.stop();
            return;
        }
        juce::Thread::sleep (300);
        gc::core::engine::RtTelemetryFrame stopped;
        if (! engine.readRtTelemetry (stopped) || stopped.playing)
        {
            services.log (LogSeverity::error, "engine smoke: the transport did not stop");
            audioPort.close();
            engine.stop();
            return;
        }
        services.log (LogSeverity::info, juce::String ("engine smoke: stop preserved position (")
                                            + juce::String ((juce::int64) stopped.playheadSamples) + " samples)");
        if (! engine.transportLocate (48000).ok || ! engine.transportPlay().ok)
        {
            services.log (LogSeverity::error, "engine smoke: locate/play was refused");
            audioPort.close();
            engine.stop();
            return;
        }
        juce::Thread::sleep (1500);
        printTelemetry ("after locate(48000) + play:");
        if (! engine.transportStop().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the final stop was refused");
            audioPort.close();
            engine.stop();
            return;
        }

        audioPort.close();
        engine.stop();
        services.log (LogSeverity::info, "engine smoke: complete - engine client, ingress trigger, metronome, budget refusal, tempo mid-play, stop/locate/play all exercised");
    }
}

//==============================================================================
// Story 6: the pad grid session. The shared ui/ component tree (AD-1) becomes
// the window content; the engine and the audio port stay JUCEApplication-owned
// (AD-2: the engine outlives the Activity/Window, so configuration changes
// re-attach without touching the stream). The session's timer drives the
// telemetry reads (the flags render from their one homes, AD-24),
// ProjectController::tick() (the story-3 deferred-work ledger settle) and the
// shell-owned device poll (AD-12), and runs the automated latency leg.
//==============================================================================
class PadSession final : public gc::ui::PadGrid::Listener
{
public:
    explicit PadSession (AndroidPlatformServices& servicesIn)
        : services (servicesIn) {}

    ~PadSession() override
    {
        // Teardown order matters: the timers stop first (their callbacks touch
        // everything below), then the window, then the stream, then the engine
        // thread, then the controller.
        tickTimer.stopTimer();
        latencyLegTimer.stopTimer();
        mainWindow.reset();
        audioPort.close();
        engine.reset();
        if (controller != nullptr)
            juce::ignoreUnused (controller->close());
        controller.reset();
    }

    //==========================================================================
    // Setup: the library index (one entry ensured — the same synthesized
    // one-shot the smokes use, idempotent), the project (open-or-restore or
    // create), the engine + stream, the doc wiring through the engine's
    // doc-command channel, then the window hosting the shared grid. The doc
    // reads happen BEFORE the engine starts — once it runs, the engine thread
    // is the single doc mutator (AD-3).
    //==========================================================================
    bool setup()
    {
        const juce::String appData = services.appDataDirectory();
        const juce::String storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);
        if (! juce::File (storeDirectory).createDirectory().wasOk())
        {
            services.log (LogSeverity::error, "pad grid: could not create the library store directory");
            return false;
        }

        // The library index (AD-26): an EXISTING index must load — a corrupt
        // one refuses setup with a visible reason, because treating it as "no
        // index yet" would silently overwrite the owner's tags/names with the
        // fresh default import. A genuinely absent index keeps that path.
        const juce::String indexPath = gc::core::project::ProjectController::libraryIndexPathFor (services);
        bool indexExists = false;
        if (auto s = fs.exists (indexPath, indexExists); ! s.ok)
        {
            services.log (LogSeverity::error, "pad grid: could not check the library index: " + s.reason);
            return false;
        }
        if (indexExists)
        {
            if (auto loaded = index.load (fs, indexPath); ! loaded.ok)
            {
                services.log (LogSeverity::error, "pad grid: the library index exists but does not load - refusing to overwrite it: "
                                                      + loaded.reason);
                return false;
            }
        }
        else
            services.log (LogSeverity::info, "pad grid: no library index yet - a fresh one is created");
        if (index.size() == 0)
        {
            const auto wavBytes = makeWavBytes (1, (int) gc::core::kDefaultSampleRateHz, 24000);
            const auto sampleFile = juce::File (appData).getChildFile ("grid-ui-default.wav");
            if (! gc::core::project::writeAtomically (fs, sampleFile.getFullPathName(), wavBytes.data(), wavBytes.size()).ok)
            {
                services.log (LogSeverity::error, "pad grid: could not write the default sample source");
                return false;
            }
            gc::shell::android::SafReadAdapter safSource (juce::AndroidDocument::fromFile (sampleFile));
            gc::core::project::Importer importer (safSource, fs, storeDirectory);
            gc::core::project::Importer::Result imported;
            if (! importer.import (sampleFile.getFullPathName(), "grid default one-shot", index, imported).ok
                || ! index.save (fs, gc::core::project::ProjectController::libraryIndexPathFor (services)).ok)
            {
                services.log (LogSeverity::error, "pad grid: the default import was refused");
                return false;
            }
            services.log (LogSeverity::info, "pad grid: imported 'grid default one-shot' as " + imported.hashHex);
        }

        projectPath = juce::File (appData).getChildFile ("grid-ui.gcp").getFullPathName();
        bool projectExists = false;
        if (auto s = fs.exists (projectPath, projectExists); ! s.ok)
        {
            services.log (LogSeverity::error, "pad grid: could not check the project path: " + s.reason);
            return false;
        }
        controller = std::make_unique<gc::core::project::ProjectController> (fs, services);
        const auto openedProject = projectExists ? controller->openOrRestore (projectPath) : controller->create (projectPath);
        if (! openedProject.ok)
        {
            services.log (LogSeverity::error, "pad grid: could not open the project: " + openedProject.reason);
            return false;
        }

        seedAssignmentsFromDoc();
        bool assetInDoc = false;
        for (const auto& asset : controller->doc().assets)
            if (asset.hashHex.equalsIgnoreCase (index.entries().front().hashHex))
                assetInDoc = true;

        engine = std::make_unique<gc::core::engine::Engine> (*controller, fs, services);
        if (! engine->start().ok)
        {
            services.log (LogSeverity::error, "pad grid: the engine thread refused to start");
            return false;
        }

        AudioStreamConfig config;
        config.sampleRate = gc::core::kDefaultSampleRateHz;
        config.requestedBufferFrames = gc::core::kMaxBufferFrames;
        config.outputChannels = 2;
        const auto opened = audioPort.open (config, *engine);
        if (! opened.status.ok)
        {
            services.log (LogSeverity::error, "pad grid: could not open the stream with the engine as client: " + opened.status.reason);
            return false;
        }
        services.log (LogSeverity::info, "pad grid: stream open with the engine as client (" + opened.info.modeReason + ")");

        // Every mutation is a command through the engine channel (AD-10): the
        // default asset and the pad 0 assignment.
        const juce::String firstHash = index.entries().front().hashHex;
        if (! assetInDoc
            && ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
                    gc::core::project::AssetRef { firstHash })).ok)
        {
            services.log (LogSeverity::error, "pad grid: the asset add command was refused");
            return false;
        }
        if (assignedHashes[0].isEmpty())
        {
            if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadAssignmentCommand> (
                    0, 0, juce::String(), firstHash)).ok)
            {
                services.log (LogSeverity::error, "pad grid: the pad 0 assignment command was refused");
                return false;
            }
            // The store-back happens ONLY for a command this shell issued — a
            // restored project that already assigns pad 0 keeps its own hash,
            // or later assignments would carry the wrong pre-state and be
            // refused.
            assignedHashes[0] = firstHash;
        }

        // The window hosts the shared grid; the shell implements the listener.
        auto* grid = new gc::ui::PadGrid (*this);
        padGrid = grid;
        mainWindow.reset (new MainWindow (grid));
        padGrid->setAssignments (assignmentVector());
        padGrid->setLibraryEntries (libraryEntries());

        tickTimer.startTimerHz (10);
        latencyLegTimer.start();
        services.log (LogSeverity::info, "pad grid: up - tap pads in Play mode, assign in Assign mode, mute in Mute mode; "
                                          "the automated latency leg taps 16th notes at 180 BPM for 60 s and logs every measured delta");
        return true;
    }

private:
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (gc::ui::PadGrid* grid)
            : DocumentWindow (juce::String (JUCE_APPLICATION_NAME_STRING),
                              juce::Desktop::getInstance().getDefaultLookAndFeel()
                                                          .findColour (backgroundColourId),
                              allButtons)
        {
            setUsingNativeTitleBar (false);
            setContentOwned (grid, true);

           #if JUCE_IOS || JUCE_ANDROID
            setFullScreen (true);
           #else
            setResizable (true, true);
            centreWithSize (getWidth(), getHeight());
           #endif

            setVisible (true);
        }

        void closeButtonPressed() override
        {
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
        }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

    //==========================================================================
    // gc::ui::PadGrid::Listener — the touch-to-RT path (AD-23): every pad hit
    // enters through the one ingress port, stamped by the ONE input-latency
    // model (AD-4) from the adapter's (stream position, monotonic clock)
    // anchor pair. The UI never synthesises musical time.
    //==========================================================================
    void padGridPlayHit (int bank, int pad, juce::int64 eventWallMs) override
    {
        const int padId = bank * gc::core::kPadsPerBank + pad;
        const juce::String hash = assignedHashes[(std::size_t) padId];
        if (hash.isEmpty() || engine == nullptr)
            return;   // matrix row: an unassigned pad is silent by design — no ingress event

        const double touchMs = gc::core::io::eventMsToMonotonic (eventWallMs);
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort.renderedSamplePosition();
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto streamInfo = audioPort.currentInfo();
        const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
        const auto capture = gc::core::io::captureStreamPosition (anchor, touchMs, rateHz);

        if (auto status = engine->triggerSample (hash, gc::core::kNoTrackId, gc::core::kDefaultVelocity, padId, capture); ! status.ok)
            services.log (LogSeverity::warning, "pad hit refused: " + status.reason);
    }

    void padGridMuteSet (int padId, bool enable) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setPadMute (padId, enable); ! status.ok)
            services.log (LogSeverity::warning, "pad mute refused: " + status.reason);
        else
            services.log (LogSeverity::info, juce::String ("pad ") + juce::String (padId) + (enable ? " muted" : " unmuted")
                                                 + " (explicit target end-state command, AD-22)");
    }

    void padGridAssignChosen (int bank, int pad, const juce::String& hashHex) override
    {
        if (engine == nullptr)
            return;
        const int padId = bank * gc::core::kPadsPerBank + pad;
        const juce::String before = assignedHashes[(std::size_t) padId];
        auto command = std::make_unique<gc::core::undo::SetPadAssignmentCommand> (bank, pad, before, hashHex);
        if (auto status = engine->executeDocCommand (std::move (command)); ! status.ok)
        {
            services.log (LogSeverity::error, "assignment refused: " + status.reason);
            return;
        }
        assignedHashes[(std::size_t) padId] = hashHex;
        pushAssignmentsToGrid();
        services.log (LogSeverity::info, juce::String ("pad ") + juce::String (bank) + "/" + juce::String (pad)
                                             + " assigned (SetPadAssignmentCommand applied on the engine thread; undoable, AD-10)");
    }

    //==========================================================================
    // The rendered assignment copy: rebuilt from the doc (before the engine
    // starts) and from the commands the shell itself issues afterwards.
    //==========================================================================
    void seedAssignmentsFromDoc()
    {
        assignedHashes.fill ({});
        for (const auto& pad : controller->doc().pads)
        {
            if (pad.bank < 0 || pad.bank >= gc::core::kPadBanks || pad.pad < 0 || pad.pad >= gc::core::kPadsPerBank)
                continue;
            assignedHashes[(std::size_t) (pad.bank * gc::core::kPadsPerBank + pad.pad)] = pad.hashHex;
        }
    }

    void pushAssignmentsToGrid()
    {
        if (padGrid != nullptr)
            padGrid->setAssignments (assignmentVector());
    }

    [[nodiscard]] std::vector<gc::ui::PadGrid::Assignment> assignmentVector() const
    {
        std::vector<gc::ui::PadGrid::Assignment> out;
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
        {
            const auto& hash = assignedHashes[(std::size_t) padId];
            if (hash.isEmpty())
                continue;
            gc::ui::PadGrid::Assignment assignment;
            assignment.bank = padId / gc::core::kPadsPerBank;
            assignment.pad = padId % gc::core::kPadsPerBank;
            assignment.hashHex = hash;
            assignment.name = index.nameFor (hash);
            out.push_back (assignment);
        }
        return out;
    }

    [[nodiscard]] std::vector<gc::ui::AssignPane::Entry> libraryEntries() const
    {
        std::vector<gc::ui::AssignPane::Entry> out;
        for (const auto& entry : index.entries())
            out.push_back ({ entry.name, entry.hashHex });
        return out;
    }

    class TickTimer final : private juce::Timer
    {
    public:
        explicit TickTimer (PadSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::startTimerHz;
        using juce::Timer::stopTimer;

    private:
        void timerCallback() override
        {
            // The flags render from their one homes (AD-24).
            gc::core::engine::RtTelemetryFrame rt;
            if (session.engine != nullptr && session.engine->readRtTelemetry (rt) && session.padGrid != nullptr)
                session.padGrid->setPlayingMask (rt.padActiveMask);

            gc::core::engine::EngineTelemetryFrame engineFrame;
            if (session.engine != nullptr && session.engine->readEngineTelemetry (engineFrame) && session.padGrid != nullptr)
                session.padGrid->setMutedMask (engineFrame.padMuteMask);

            // The autosave interval finally runs in real time (story-3 ledger
            // settle); the gate defers serialization mid-command (AD-17).
            if (session.controller != nullptr)
                juce::ignoreUnused (session.controller->tick (juce::Time::currentTimeMillis() / 1000));

            // Shell-owned device-change detection (AD-12); pollDeviceChange()
            // is safe with no stream ("nothing to poll").
            const PortStatus poll = session.audioPort.pollDeviceChange();
            if (! poll.ok)
                session.services.log (LogSeverity::error, "device poll: " + poll.reason);
            else if (poll.reason.isNotEmpty() && poll.reason != lastPollReason)
            {
                session.services.log (LogSeverity::info, poll.reason);
                lastPollReason = poll.reason;
            }
        }

        PadSession& session;
        juce::String lastPollReason;
    };

    // The automated latency leg (AD-4): 16th notes at 180 BPM for 60 s through
    // the component's REAL touch entry point; every observed delta (RT boundary
    // − capture stamp) is logged to logcat and summarised — measured, never
    // assumed. The observe-once discipline (triage #8, per-hit exact): each
    // observation consumes ONE publish sequence (the RT frame's per-hit
    // counter), so a stale frame under an RT stall cannot re-count a delta;
    // the next hit issues only once the previous one was observed. A hit that
    // goes unobserved for the stall timeout ends the leg with a visible FAILED
    // reason. The ±5 ms CAP-4 envelope is ENFORCED (triage #11): any delta
    // beyond it logs a visible FAIL and the leg ends with a FAIL verdict; an
    // APK has no process exit code, so the logcat verdict plus the app quitting
    // itself (the run ends visibly on failure) is the fail-fast contract.
    class LatencyLegTimer final : private juce::Timer
    {
    public:
        explicit LatencyLegTimer (PadSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::stopTimer;

        void start()
        {
            // 5 s of settle (the launch legs finish first), then the 12 Hz hit
            // cadence = 16th notes at 180 BPM.
            startTimer (5000);
        }

    private:
        void timerCallback() override
        {
            if (! running)
            {
                running = true;
                startTimerHz (12);
                return;
            }

            const auto nowMs = juce::Time::currentTimeMillis();

            // Observe the pending hit's delta exactly once: the frame must be
            // a NEW publication (sequence not yet consumed) naming the leg's
            // pad.
            gc::core::engine::RtTelemetryFrame rt;
            if (pendingDeltas > 0 && session.engine != nullptr && session.engine->readRtTelemetry (rt)
                && rt.lastTriggerPadId == legPadId
                && rt.lastTriggerSequence != lastObservedSequence)
            {
                lastObservedSequence = rt.lastTriggerSequence;
                const double deltaMs = (double) rt.lastTriggerDeltaSamples * 1000.0 / (double) rateHz;
                if (deltaMs < minDeltaMs) minDeltaMs = deltaMs;
                if (deltaMs > maxDeltaMs) maxDeltaMs = deltaMs;
                deltaSumMs += deltaMs;
                ++deltasObserved;
                --pendingDeltas;
                session.services.log (LogSeverity::info, juce::String::formatted (
                                         "latency leg: hit %d delta = %+.2f ms (RT boundary - capture stamp, measured)",
                                         hitsIssued - pendingDeltas, deltaMs));

                if (deltaMs > kEnvelopeMs || deltaMs < -kEnvelopeMs)
                {
                    envelopeExceeded = true;
                    session.services.log (LogSeverity::error, juce::String::formatted (
                                              "latency leg: FAIL hit %d delta %+.2f ms exceeds the +-%.0f ms CAP-4 envelope",
                                              hitsIssued - pendingDeltas, deltaMs, kEnvelopeMs));
                }
            }
            else if (pendingDeltas > 0 && ! stalled && nowMs - pendingSinceMs > kStallTimeoutMs)
            {
                // A hit the RT never published inside the timeout: end the leg
                // visibly — never report a leg that lost hits.
                stalled = true;
                session.services.log (LogSeverity::error, juce::String::formatted (
                                          "latency leg: FAILED - hit %d went unobserved for over %d ms (RT stall); ending the leg",
                                          hitsIssued - pendingDeltas, kStallTimeoutMs));
            }

            if (startMs != 0 && (nowMs - startMs >= legDurationMs || envelopeExceeded || stalled))
            {
                // No sentinels in the summary: an all-held leg reports zeros.
                const double mean = deltasObserved > 0 ? deltaSumMs / (double) deltasObserved : 0.0;
                const double minPrinted = deltasObserved > 0 ? minDeltaMs : 0.0;
                const double maxPrinted = deltasObserved > 0 ? maxDeltaMs : 0.0;
                session.services.log ((envelopeExceeded || stalled) ? LogSeverity::error : LogSeverity::info,
                                      juce::String::formatted (
                                         "latency leg %s: %d hits issued, %d deltas observed, "
                                         "min %.2f ms / mean %.2f ms / max %.2f ms at the %d-frame grant "
                                         "(the measured numbers; envelope +-%.0f ms, CAP-4)",
                                         (envelopeExceeded || stalled) ? "FAILED" : "complete",
                                         hitsIssued, deltasObserved, minPrinted, mean, maxPrinted,
                                         rateBufferFrames, kEnvelopeMs));
                stopTimer();
                if (envelopeExceeded || stalled)
                {
                    // The fail-fast contract: the run ends visibly on failure.
                    juce::JUCEApplication::getInstance()->systemRequestedQuit();
                }
                return;
            }

            if (startMs == 0)
            {
                startMs = nowMs;
                if (session.audioPort.currentInfo().sampleRate > 0.0)
                    rateHz = (int) session.audioPort.currentInfo().sampleRate;
                rateBufferFrames = session.audioPort.currentInfo().bufferFrames;
            }

            // Observe-once (triage #8): issue only when the previous hit's
            // delta has been observed — and hold while the grid is not in
            // Play mode (a Mute/Assign mode tap would command mutes or pane
            // selections instead of hits).
            if (pendingDeltas == 0 && session.padGrid != nullptr
                && session.padGrid->getMode() == gc::ui::PadGrid::Mode::play)
            {
                // The component's real touch entry point — never a bypass.
                session.padGrid->touchDown (legPadId / gc::core::kPadsPerBank, legPadId % gc::core::kPadsPerBank, nowMs);
                ++hitsIssued;
                ++pendingDeltas;
                pendingSinceMs = nowMs;
            }
        }

        PadSession& session;
        static constexpr int legPadId = 0;                 // bank 0 / pad 0, auto-assigned at setup
        static constexpr int legDurationMs = 60000;        // the acceptance's 60 s
        static constexpr double kEnvelopeMs = 5.0;         // the CAP-4 touch-to-RT envelope (enforced, triage #11)
        static constexpr int kStallTimeoutMs = 2000;       // a hit unobserved this long ends the leg FAILED
        int rateHz = (int) gc::core::kDefaultSampleRateHz;
        int rateBufferFrames = 0;
        bool running = false;
        bool envelopeExceeded = false;
        bool stalled = false;
        juce::int64 startMs = 0;
        juce::int64 pendingSinceMs = 0;
        std::uint32_t lastObservedSequence = 0;
        int hitsIssued = 0;
        int pendingDeltas = 0;
        int deltasObserved = 0;
        double minDeltaMs = 1.0e9;
        double maxDeltaMs = 0.0;
        double deltaSumMs = 0.0;
    };

    AndroidPlatformServices& services;
    gc::shell::android::AppFsAdapter fs;
    gc::core::project::LibraryIndex index;
    std::unique_ptr<gc::core::project::ProjectController> controller;
    std::unique_ptr<gc::core::engine::Engine> engine;
    AaudioAudioPort audioPort { services };
    juce::String projectPath;
    std::array<juce::String, gc::core::kPadCount> assignedHashes {};

    gc::ui::PadGrid* padGrid = nullptr;   // owned by the window's content
    std::unique_ptr<MainWindow> mainWindow;
    TickTimer tickTimer { *this };
    LatencyLegTimer latencyLegTimer { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PadSession)
};
} // namespace

//==============================================================================
class SpikeApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override       { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override    { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override             { return true; }

    void initialise (const juce::String& commandLine) override
    {
        juce::ignoreUnused (commandLine);

        services.log (LogSeverity::info,
                      "grid-controller android shell - story 6 (pad grid and performance ingress)");
        services.log (LogSeverity::info,
                      juce::String ("app data directory: ") + services.appDataDirectory());

        // The launch smoke legs keep their logcat contract (story 4 consume +
        // story 5 engine, signatures extended by story 6).
        runProjectConsumeSmoke (services);

        // The pad grid session: the engine outlives the UI (AD-2) — owned here,
        // not by the Activity/Window, so configuration changes re-attach
        // without touching the stream. A setup failure is visible in logcat.
        padSession = std::make_unique<PadSession> (services);
        if (! padSession->setup())
        {
            services.log (LogSeverity::error, "pad grid setup failed - see the reasons above");
            padSession.reset();
            quit();
        }
    }

    void shutdown() override
    {
        padSession.reset();   // timers → window → stream → engine thread → controller
        services.log (LogSeverity::info, "pad grid session shut down");
    }

    void systemRequestedQuit() override
    {
        quit();
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        juce::ignoreUnused (commandLine);
    }

private:
    AndroidPlatformServices services;
    std::unique_ptr<PadSession> padSession;
};
} // namespace gc::shell::android

//==============================================================================
// This macro generates the createInstance hook JUCE's Android lifecycle
// machinery calls (juce_Messaging_android.cpp) when the activity resumes.
START_JUCE_APPLICATION (gc::shell::android::SpikeApplication)

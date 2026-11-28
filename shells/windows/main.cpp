// min/max macros from windows.h would break JUCE headers included later in this
// TU (e.g. FloatVectorOperationsBase::min/max) — keep them out from the start.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

// Story 1 Windows test bed: a JUCE console exe (the UI thread) that opens the
// default output device through the core's audio I/O port, plays the core's
// deterministic 440 Hz test tone for ten seconds, reports mode/rate/buffer,
// polls for device changes, and exits 0. All platform code lives here and
// in the adapters, never inside core/ (AD-1).
//
// Story 6 adds the `--ui` mode (additive — no args keeps the console smokes and
// the exit-0 contract): the same exe hosts the shared PadGrid (ui/, AD-1),
// wires touch → ingress through the one input-latency model (AD-4), and drives
// the engine + ProjectController::tick() from a timer.

#include <juce_core/juce_core.h>

#include <objbase.h>
#include <timeapi.h>

#include <chrono>
#include <iostream>
#include <thread>
#include <vector>

#include "Constants.h"
#include "engine/Engine.h"
#include "io/AuditionSource.h"
#include "io/CaptureRecorder.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/InputLatency.h"
#include "io/TestToneSource.h"
#include "PlainFsAdapter.h"
#include "project/AtomicFile.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "ui/MainView.h"
#include "ui/PadGrid.h"
#include "ui/ProgramEditor.h"
#include "ui/Sequencer.h"
#include "undo/DocCommands.h"
#include "WasapiAudioPort.h"
#include "WasapiCapturePort.h"

namespace
{
class ConsolePlatformServices final : public gc::core::io::IPlatformServicesPort
{
public:
    void log (gc::core::io::LogSeverity severity, const juce::String& message) override
    {
        const char* tag = "INFO ";
        if (severity == gc::core::io::LogSeverity::warning) tag = "WARN ";
        if (severity == gc::core::io::LogSeverity::error)   tag = "ERROR";
        std::cout << "[" << tag << "] " << message << std::endl;
    }

    [[nodiscard]] juce::String appDataDirectory() const override
    {
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("GridController")
                   .getFullPathName();
    }
};

using gc::core::io::LogSeverity;

gc::core::project::Track makeTrack (std::int64_t id, const char* name)
{
    gc::core::project::Track track;
    track.id = id;
    track.name = name;
    return track;
}

// Story 4: a tiny well-formed WAV (48 kHz mono 16-bit, a quiet ramp) — no audio
// files are committed to the repo, so the smoke synthesizes its own source.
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

// Story 3: the project substrate end to end on the test bed —
// create -> edit via commands -> undo/redo -> save -> reopen (fresh port and
// controller instances) -> autosave restore after a simulated process death.
// Story 4 grows the front of it: a real import -> index search -> asset command
// undo/redo -> save/reopen relink -> audition through the audio adapter.
// Returns false when any step fails; every refusal logs a visible reason.
bool runProjectSubstrateSmoke (gc::core::io::IPlatformServicesPort& services)
{
    gc::shell::windows::PlainFsAdapter fs;

    // The smoke lives in the temp dir; index and blob store live in the
    // app-scoped directory exactly as the controller places them in real use.
    // Directory setup is shell-owned (the file port has no mkdir — AD-11).
    if (! juce::File (services.appDataDirectory()).createDirectory().wasOk()
        || ! juce::File (gc::core::project::ProjectController::libraryStoreDirectoryFor (services)).createDirectory().wasOk())
    {
        services.log (LogSeverity::error, "smoke: could not create the app-scoped data directories");
        return false;
    }

    const auto smokeDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("GridControllerStory3Smoke");
    smokeDir.deleteRecursively();
    if (! smokeDir.createDirectory().wasOk())
    {
        services.log (LogSeverity::error, "smoke: could not create the smoke directory");
        return false;
    }
    const juce::String projectPath = smokeDir.getChildFile ("grid-controller-smoke.gcp").getFullPathName();

    //==========================================================================
    // Story 4: import -> search -> asset command -> save/reopen -> audition.
    //==========================================================================

    // Two different logical paths carrying the same bytes: the second import
    // must land on the same blob and the same entry (idempotent, AD-9).
    const auto wavBytes = makeWavBytes (1, (int) gc::core::kDefaultSampleRateHz, 24000); // 0.5 s
    const auto sampleA = smokeDir.getChildFile ("sample-a.wav");
    const auto sampleB = smokeDir.getChildFile ("renamed-copy.wav");
    if (! gc::core::project::writeAtomically (fs, sampleA.getFullPathName(), wavBytes.data(), wavBytes.size()).ok
        || ! gc::core::project::writeAtomically (fs, sampleB.getFullPathName(), wavBytes.data(), wavBytes.size()).ok)
    {
        services.log (LogSeverity::error, "smoke: could not write the synthesized sample sources");
        return false;
    }

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::core::project::ProjectController::libraryStoreDirectoryFor (services));
    gc::core::project::Importer::Result imported;
    if (! importer.import (sampleA.getFullPathName(), "smoke kick one-shot", index, imported).ok)
    {
        services.log (LogSeverity::error, "smoke: the import was refused");
        return false;
    }
    services.log (LogSeverity::info, "smoke: imported '" + sampleA.getFileName() + "' as " + imported.hashHex
                                         + " (" + imported.meta.format + ", " + juce::String (imported.meta.sampleRate)
                                         + " Hz, " + juce::String (imported.meta.channels) + " ch, "
                                         + juce::String (imported.meta.lengthSamples) + " samples)");

    gc::core::project::Importer::Result reImported;
    if (! importer.import (sampleB.getFullPathName(), "smoke kick renamed", index, reImported).ok
        || reImported.hashHex != imported.hashHex || ! reImported.alreadyInStore || ! reImported.alreadyInIndex)
    {
        services.log (LogSeverity::error, "smoke: the re-import through another path was not idempotent");
        return false;
    }
    services.log (LogSeverity::info, "smoke: re-import through another logical path reused the blob and entry (idempotent)");

    if (! index.setTags (imported.hashHex, juce::StringArray { "smoke", "one-shot" }).ok
        || index.search ("kick", "").size() != 1
        || index.search ("", "smoke").size() != 1
        || ! index.save (fs, gc::core::project::ProjectController::libraryIndexPathFor (services)).ok)
    {
        services.log (LogSeverity::error, "smoke: index tags/search/save failed");
        return false;
    }
    services.log (LogSeverity::info, "smoke: index search resolves by name substring and tag; index saved");

    // 1. create + edit via commands (every mutation through the core stack).
    gc::core::project::Track kick = makeTrack (1, "Kick");

    gc::core::project::ProjectController controller (fs, services);
    if (! controller.create (projectPath).ok)
        return false;
    if (! controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
        || ! controller.undo().push (std::make_unique<gc::core::undo::AddAssetCommand> (gc::core::project::AssetRef { imported.hashHex })).ok
        || ! controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok
        || ! controller.undo().push (std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 100, 0, 85, -20)).ok)
    {
        services.log (LogSeverity::error, "smoke: a command was refused");
        return false;
    }

    // 2. undo/redo over the stack — including the asset command's inverse diff.
    if (! controller.undo().undo().ok || ! controller.undo().redo().ok || ! controller.undo().undo().ok)
    {
        services.log (LogSeverity::error, "smoke: undo/redo was refused");
        return false;
    }
    if (! controller.undo().redo().ok) // back to the 4-command state
    {
        services.log (LogSeverity::error, "smoke: redo was refused");
        return false;
    }
    services.log (LogSeverity::info, "smoke: edited via commands (asset add included), undo/redo restored the boundary");

    // 3. explicit save (post-command state).
    if (! controller.save().ok)
        return false;
    const auto savedDoc = controller.doc();
    const auto savedUndoDepth = controller.undo().depth();
    if (! controller.close().ok)
        return false;

    // 4. reopen through a FRESH port instance and a fresh controller: content
    //    identical, undo history restored to the same boundary (the asset op
    //    rebuilt), assets relinked by hash through the saved index.
    {
        gc::shell::windows::PlainFsAdapter freshFs;
        gc::core::project::ProjectController reopened (freshFs, services);
        if (! reopened.open (projectPath).ok)
            return false;
        if (! (reopened.doc() == savedDoc))
        {
            services.log (LogSeverity::error, "smoke: the reopened container differs from the saved doc");
            return false;
        }
        if (reopened.undo().depth() != savedUndoDepth)
        {
            services.log (LogSeverity::error, "smoke: the reopened undo boundary differs");
            return false;
        }
        // The restored asset op is live: undo removes the asset, redo restores it.
        if (! reopened.undo().undo().ok || reopened.doc().assets.size() != 1 || ! reopened.undo().redo().ok)
        {
            services.log (LogSeverity::error, "smoke: the restored asset command does not undo/redo");
            return false;
        }
        if (reopened.relinkReport().missingHashes.size() != 0)
        {
            services.log (LogSeverity::error, "smoke: the imported asset did not relink");
            return false;
        }
        services.log (LogSeverity::info, "smoke: reopened through a fresh port - identical content, same undo boundary (asset op rebuilt), relink report clean");
    }

    // 5. audition through the shell's audio adapter: preallocated PCM, plays to
    //    completion, stops cleanly (the one-shot completes via the atomic flag).
    {
        gc::shell::windows::WasapiAudioPort auditionPort (services);
        gc::core::io::AuditionSource audition;
        const auto blobPath = importer.blobPathFor (imported.hashHex);
        auto loaded = audition.load (fs, blobPath, gc::core::kDefaultSampleRateHz);
        if (! loaded.ok)
        {
            services.log (LogSeverity::error, "smoke: audition load refused: " + loaded.reason);
            return false;
        }

        gc::core::io::AudioStreamConfig auditionConfig;
        auditionConfig.sampleRate = gc::core::kDefaultSampleRateHz;
        auditionConfig.requestedBufferFrames = gc::core::kMaxBufferFrames;
        auditionConfig.outputChannels = 2;
        const auto opened = auditionPort.open (auditionConfig, audition);
        if (! opened.status.ok)
        {
            services.log (LogSeverity::error, "smoke: could not open the audition stream: " + opened.status.reason);
            return false;
        }

        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds { 10 };
        while (! audition.isFinished() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for (std::chrono::milliseconds { 20 });
        auditionPort.close();

        if (! audition.isFinished())
        {
            services.log (LogSeverity::error, "smoke: the audition did not complete in time");
            return false;
        }
        services.log (LogSeverity::info, "smoke: auditioned the imported sample through the audio adapter (audible by ear)");
    }

    //==========================================================================
    // Story 3: process-death restore (unchanged).
    //==========================================================================

    // 6. process-death restore: edit, autosave, then "die" before any explicit
    //    save; the relaunched controller restores the last autosave.
    const juce::String restorePath = smokeDir.getChildFile ("grid-controller-smoke-restore.gcp").getFullPathName();
    {
        gc::core::project::ProjectController dying (fs, services);
        if (! dying.create (restorePath).ok)
            return false;
        if (! dying.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (makeTrack (7, "Crash"))).ok)
            return false;
        dying.requestAutosave();
        if (! dying.tick (1000).ok)
            return false;
        // No close(), no save: the controller dies holding the autosave only.
        services.log (LogSeverity::info, "smoke: simulated process death after the autosave (no explicit save ever ran)");
    }

    {
        gc::shell::windows::PlainFsAdapter freshFs;
        gc::core::project::ProjectController relaunched (freshFs, services);
        if (! relaunched.openOrRestore (restorePath).ok)
            return false;
        if (relaunched.doc().tracks.size() != 1 || relaunched.doc().tracks[0].name != "Crash")
        {
            services.log (LogSeverity::error, "smoke: the autosave restore is not the last state");
            return false;
        }
        if (! relaunched.undo().undo().ok || relaunched.doc().tracks.size() != 0 || ! relaunched.undo().redo().ok)
        {
            services.log (LogSeverity::error, "smoke: undo does not work after the restore");
            return false;
        }
        services.log (LogSeverity::info, "smoke: autosave restored as a complete, undo-consistent state");
    }

    smokeDir.deleteRecursively();
    return true;
}
// Bounded poll for the engine-thread's doc-revision watermark: the engine
// thread applies a command and publishes the telemetry on its own schedule,
// so a single fixed sleep races it under machine load. Polls every 50 ms up
// to 5 s (the same deadline style as the phase polls below).
static bool waitForDocRevision (gc::core::engine::Engine& engine,
                                std::int64_t expectedRevision,
                                gc::core::engine::EngineTelemetryFrame& outFrame)
{
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        if (engine.readEngineTelemetry (outFrame) && outFrame.docRevision == expectedRevision)
            return true;
        std::this_thread::sleep_for (std::chrono::milliseconds { 50 });
    }
    return false;
}

// Story 5: the engine smoke leg — the stream opens with the Engine as the audio
// client; an imported sample is triggered through the note-ingress port
// (audible), the transport plays with the metronome under a full-voice budget
// (the over-budget refusal is printed from telemetry), a tempo command lands
// mid-play through the engine's doc-command channel, and stop/locate/play are
// exercised with the playhead read from telemetry only (AD-4). Returns false
// when a leg fails; every refusal logs a visible reason.
bool runEngineSmoke (gc::core::io::IPlatformServicesPort& services)
{
    gc::shell::windows::PlainFsAdapter fs;

    const auto smokeDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("GridControllerStory5EngineSmoke");
    smokeDir.deleteRecursively();
    if (! smokeDir.createDirectory().wasOk()
        || ! juce::File (gc::core::project::ProjectController::libraryStoreDirectoryFor (services)).createDirectory().wasOk())
    {
        services.log (LogSeverity::error, "engine smoke: could not create the smoke directories");
        return false;
    }

    // Import the same synthesized sample the substrate smoke uses (no audio files
    // are committed to the repo).
    const auto wavBytes = makeWavBytes (1, (int) gc::core::kDefaultSampleRateHz, 24000); // 0.5 s
    const auto sampleFile = smokeDir.getChildFile ("engine-sample.wav");
    if (! gc::core::project::writeAtomically (fs, sampleFile.getFullPathName(), wavBytes.data(), wavBytes.size()).ok)
    {
        services.log (LogSeverity::error, "engine smoke: could not write the synthesized sample source");
        return false;
    }

    gc::core::project::LibraryIndex index;
    gc::core::project::Importer importer (fs, fs, gc::core::project::ProjectController::libraryStoreDirectoryFor (services));
    gc::core::project::Importer::Result imported;
    if (! importer.import (sampleFile.getFullPathName(), "engine smoke one-shot", index, imported).ok)
    {
        services.log (LogSeverity::error, "engine smoke: the import was refused");
        return false;
    }

    const auto projectPath = smokeDir.getChildFile ("engine-smoke.gcp").getFullPathName();
    gc::core::project::ProjectController controller (fs, services);
    if (! controller.create (projectPath).ok)
        return false;

    // Story 8: the smoke's capture-tier mirror seeds from the doc BEFORE the
    // engine thread runs (the one safe full-doc read, AD-24) — every pad leg
    // below triggers at the mirror tier, never a hardcoded velocity.
    const int captureTier = controller.doc().captureVelocity;

    // The engine lives on the HEAP: the snapshot's triple buffer carries the
    // sequencer's resolved-event window (story 9), and a stack local of that
    // size does not belong on the smoke's 1 MB thread stack (the deterministic
    // scenario made the same change — the render is unchanged).
    auto engine = std::make_unique<gc::core::engine::Engine> (controller, fs, services);
    if (! engine->start().ok)
    {
        services.log (LogSeverity::error, "engine smoke: the engine thread refused to start");
        return false;
    }

    // Doc state through the engine's command channel: the engine thread is the
    // single doc mutator while it runs.
    gc::core::project::Track kick;
    kick.id = 1;
    kick.name = "Kick";
    if (! engine->executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
        || ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
               gc::core::project::AssetRef { imported.hashHex })).ok)
    {
        services.log (LogSeverity::error, "engine smoke: a doc command was refused");
        engine->stop();
        return false;
    }

    gc::shell::windows::WasapiAudioPort audioPort (services);
    gc::core::io::AudioStreamConfig config;
    config.sampleRate = gc::core::kDefaultSampleRateHz;
    config.requestedBufferFrames = gc::core::kMaxBufferFrames;
    config.outputChannels = 2;
    const auto opened = audioPort.open (config, *engine);
    if (! opened.status.ok)
    {
        services.log (LogSeverity::error, "engine smoke: could not open the stream with the engine as client: " + opened.status.reason);
        engine->stop();
        return false;
    }
    services.log (LogSeverity::info, "engine smoke: stream open with the engine as client ("
                                         + opened.info.modeReason + ")");

    const auto printTelemetry = [&] (const juce::String& what)
    {
        gc::core::engine::RtTelemetryFrame rt;
        gc::core::engine::EngineTelemetryFrame engineFrame;
        const auto hasRt = engine->readRtTelemetry (rt);
        const auto hasEngine = engine->readEngineTelemetry (engineFrame);
        services.log (LogSeverity::info, juce::String ("engine smoke: ") + what
            + " playhead=" + juce::String ((juce::int64) (hasRt ? rt.playheadSamples : -1))
            + " samples, playing=" + (hasRt && rt.playing ? "yes" : "no")
            + ", voices=" + juce::String (hasRt ? rt.activeVoices : -1)
            + "/" + juce::String (hasRt ? rt.maxVoicesSeen : -1)
            + ", watermark=" + juce::String ((juce::uint64) (hasEngine ? engineFrame.lastAppliedSequence : 0))
            + ", pool bytes=" + juce::String ((juce::int64) (hasEngine ? engineFrame.poolBytesUsed : 0)));
    };

    const auto sleepMs = [&] (int milliseconds)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds { milliseconds });
    };

    if (! engine->setMetronome (true).ok || ! engine->transportPlay().ok
        || ! engine->triggerSample (imported.hashHex, 1, 90, -1, 0).ok)
    {
        services.log (LogSeverity::error, "engine smoke: a transport/metronome/trigger command was refused");
        audioPort.close();
        engine->stop();
        return false;
    }
    sleepMs (3000);
    printTelemetry ("playing with metronome + one-shot:");

    // The over-budget row: the first one-shot still rings (0.5 s), so 63 more
    // triggers fill the budget and the rest are refused with a visible reason.
    // (-1 / 0: the story-5 hash-level legs carry no pad identity and no
    // measured capture — only the story-6 pad leg measures deltas.)
    for (int i = 0; i < 70; ++i)
    {
        if (! engine->triggerSample (imported.hashHex, 1, 100, -1, 0).ok)
        {
            services.log (LogSeverity::error, "engine smoke: a trigger was refused by the ingress port");
            audioPort.close();
            engine->stop();
            return false;
        }
    }
    sleepMs (500);
    gc::core::engine::RtTelemetryFrame rt;
    if (engine->readRtTelemetry (rt) && rt.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted)
        services.log (LogSeverity::info, juce::String ("engine smoke: voice budget refusal visible (")
                                            + juce::String (rt.refusal.numberA) + " active voices; the 65th+ hit refused, all others unaffected)");
    else
        services.log (LogSeverity::error, "engine smoke: the over-budget trigger was NOT refused visibly");
    sleepMs (1500);
    printTelemetry ("under the full 64-voice budget:");

    // Tempo change mid-play through the doc-command channel: audible at a buffer
    // boundary, the beat grid re-derives without drift.
    if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 96000)).ok)
    {
        services.log (LogSeverity::error, "engine smoke: the mid-play tempo command was refused");
        audioPort.close();
        engine->stop();
        return false;
    }
    sleepMs (2000);
    printTelemetry ("after the mid-play tempo change (120 -> 96 BPM grid):");

    // Stop preserves position; locate re-anchors; play resumes.
    if (! engine->transportStop().ok)
    {
        services.log (LogSeverity::error, "engine smoke: stop was refused");
        audioPort.close();
        engine->stop();
        return false;
    }
    sleepMs (300);
    gc::core::engine::RtTelemetryFrame stopped;
    if (! engine->readRtTelemetry (stopped) || stopped.playing)
    {
        services.log (LogSeverity::error, "engine smoke: the transport did not stop");
        audioPort.close();
        engine->stop();
        return false;
    }
    const auto positionAtStop = stopped.playheadSamples;
    services.log (LogSeverity::info, juce::String ("engine smoke: stop preserved position (")
                                        + juce::String ((juce::int64) positionAtStop) + " samples)");
    sleepMs (400);
    if (! engine->readRtTelemetry (stopped) || stopped.playheadSamples != positionAtStop)
    {
        services.log (LogSeverity::error, "engine smoke: the playhead moved while stopped");
        audioPort.close();
        engine->stop();
        return false;
    }
    if (! engine->transportLocate (48000).ok || ! engine->transportPlay().ok)
    {
        services.log (LogSeverity::error, "engine smoke: locate/play was refused");
        audioPort.close();
        engine->stop();
        return false;
    }
    sleepMs (1500);
    printTelemetry ("after locate(48000) + play:");
    if (! engine->transportStop().ok)
    {
        services.log (LogSeverity::error, "engine smoke: the final stop was refused");
        audioPort.close();
        engine->stop();
        return false;
    }

    //==========================================================================
    // Story 6: the pad-ingress leg (additive — the default path keeps every
    // story-5 leg). The pad is assigned through the engine's doc-command
    // channel (AD-10), hit through the one note-ingress port (AD-23) with a
    // capture stamp converted by the ONE input-latency model (AD-4), and the
    // playing/muted flags are read from their one homes (AD-24). Pad hits pass
    // the no-track sentinel and render to the master strip (story 7 owns
    // routing).
    //==========================================================================
    {
        // 1. Assign bank 0 / pad 0 to the imported sample through the doc
        //    channel (a one-layer program with the documented defaults — the
        //    story-7 command). The engine thread is the single doc mutator
        //    while it runs.
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                0, 0,
                gc::core::undo::SetPadProgramCommand::Slot {},
                gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, imported.hashHex) })).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the pad assignment command was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        sleepMs (300);   // the engine loop notices the revision and publishes

        // 2. The shell's anchor pair (stream position, monotonic ms counter),
        //    read back-to-back, then the model — the capture stamp.
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort.renderedSamplePosition();
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto streamInfo = audioPort.currentInfo();
        const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
        const auto capture = gc::core::io::captureStreamPosition (anchor, anchor.anchorMs, rateHz);

        if (! engine->triggerSample (imported.hashHex, gc::core::kNoTrackId, captureTier, 0, capture).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the pad hit was refused by the ingress port");
            audioPort.close();
            engine->stop();
            return false;
        }
        sleepMs (300);
        gc::core::engine::RtTelemetryFrame padRt;
        if (! engine->readRtTelemetry (padRt))
        {
            services.log (LogSeverity::error, "engine smoke: no RT telemetry for the pad leg");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (padRt.padActiveMask.test (0))
        {
            const double deltaMs = (double) padRt.lastTriggerDeltaSamples * 1000.0 / (double) rateHz;
            services.log (LogSeverity::info, juce::String::formatted (
                             "engine smoke: pad 0 plays (RT mask); measured capture-to-RT delta %.2f ms at the %d-frame grant",
                             deltaMs, streamInfo.bufferFrames));
        }
        else
        {
            services.log (LogSeverity::error, "engine smoke: the pad hit did not reach a voice (playing mask clear)");
            audioPort.close();
            engine->stop();
            return false;
        }

        // 3. Mute carries an explicit target end-state (AD-22): new triggers
        //    are blocked AND the pad's active voice cuts at the next boundary.
        if (! engine->setPadMute (0, true).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the pad mute command was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        sleepMs (300);
        if (! engine->readRtTelemetry (padRt) || padRt.padActiveMask.test (0) || padRt.activeVoices != 0)
        {
            services.log (LogSeverity::error, "engine smoke: the muted pad's voice did not cut at the next buffer");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: mute cut the pad's active voice at the next buffer (RT decision)");

        // 4. A hit on the muted pad is dropped BY DESIGN — no voice, no refusal
        //    stamp; the mute flag itself is the visible reason.
        if (! engine->triggerSample (imported.hashHex, gc::core::kNoTrackId, captureTier, 0, capture).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the muted-pad hit was refused by the ingress port");
            audioPort.close();
            engine->stop();
            return false;
        }
        sleepMs (300);
        if (! engine->readRtTelemetry (padRt) || padRt.activeVoices != 0)
        {
            services.log (LogSeverity::error, "engine smoke: a hit on a muted pad started a voice");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the muted pad's hit dropped by design (no refusal stamp; the mute flag is the visible reason)");

        // 5. Unmute restores triggering.
        if (! engine->setPadMute (0, false).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the pad unmute command was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        sleepMs (300);
        if (! engine->triggerSample (imported.hashHex, gc::core::kNoTrackId, captureTier, 0, capture).ok
            || (sleepMs (300), ! engine->readRtTelemetry (padRt)) || ! padRt.padActiveMask.test (0))
        {
            services.log (LogSeverity::error, "engine smoke: the unmuted pad did not trigger again");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: pad ingress, model-captured capture stamp, mute cut/drop and unmute all exercised");
    }

    //==========================================================================
    // Story 9: the sequencer leg (additive). A step is authored through the
    // doc channel, the transport plays from 0, and the sequenced hit must
    // surface in the RT playing mask — sequenced hits ride the ONE enforcement
    // point, so a muted pad blocks them exactly like live hits (AD-18).
    //==========================================================================
    {
        gc::core::engine::RtTelemetryFrame padRt;
        // 1. Program bank 0 / pad 1 (pad 0 is already programmed) and author a
        //    step at slot 0 — ONE undoable SetPadProgramCommand + ONE
        //    SetStepCommand through the engine's doc channel (AD-10).
        gc::core::project::PatternStep step;
        step.bank = 0;
        step.pad = 1;
        step.step = 0;
        step.on = 1;
        step.velocity = captureTier;   // the capture tier's velocity is the authored default (velocity-model.md §1)
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                0, 1,
                gc::core::undo::SetPadProgramCommand::Slot {},
                gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 1, imported.hashHex) })).ok
            || ! engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
                   0, 1, 0,
                   gc::core::undo::SetStepCommand::Slot {},
                   gc::core::undo::SetStepCommand::Slot { true, step })).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the sequencer leg's doc commands were refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        sleepMs (300);   // the engine loop notices the revision and re-scopes the feed

        // 2. Play from 0: the step's hit fires at the pass start (sixteenth 0).
        if (! engine->transportLocate (0).ok || ! engine->transportPlay().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the sequencer leg's locate/play was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        bool sequencedHit = false;
        for (int i = 0; i < 40 && ! sequencedHit; ++i)
        {
            sleepMs (50);
            if (engine->readRtTelemetry (padRt))
                sequencedHit = padRt.padActiveMask.test (1);
        }
        if (! sequencedHit)
        {
            services.log (LogSeverity::error, "engine smoke: the sequenced step never reached a voice (playing mask clear)");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the sequenced step fired through the ONE enforcement point (pad 1 in the RT playing mask)");

        // 3. Mute blocks a sequenced hit exactly like a live one (AD-18): the
        //    voice cuts at the next boundary and the NEXT pass's hit (2.5 s at
        //    96 BPM, length 16) never starts a voice.
        if (! engine->setPadMute (1, true).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the sequencer leg's pad mute was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        sleepMs (3400);   // past the next pass boundary (16 sixteenths = 2.5 s at 96 BPM)
        if (! engine->readRtTelemetry (padRt) || padRt.padActiveMask.test (1))
        {
            services.log (LogSeverity::error, "engine smoke: a sequenced hit started a voice on a muted pad");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the muted pad's sequenced hits blocked by design (the mute flag is the visible reason)");
        if (! engine->transportStop().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the sequencer leg's stop was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
    }

    //==========================================================================
    // Story 10: the record leg (additive, beside the sequencer leg). Arm + a
    // count-in take: the pre-roll clicks sound from the engine while the
    // playhead holds; the transport starts at the locate point and capture
    // opens at the scheduled boundary; pad hits record into the take; stop
    // commits the take as ONE undoable command; quantise lands on-grid and
    // undo restores the pre-quantise offsets exactly (CAP-9's success
    // signal). The doc is the engine thread's while it runs — the in-flight
    // assertions read telemetry only, and the committed pattern is read after
    // engine->stop() (the doc's revision watermark proves each step in
    // flight).
    //==========================================================================
    {
        // 1. Program bank 0 / pad 2 with the imported sample, locate to 0.
        //    The program command itself bumps the doc revision, so the
        //    baseline settles AFTER it: capture the pre-program revision,
        //    wait for it to move exactly one step (no fixed sleep — the same
        //    bounded-poll discipline the leg's later waits use).
        gc::core::engine::EngineTelemetryFrame engineFrame;
        if (! engine->readEngineTelemetry (engineFrame))
        {
            services.log (LogSeverity::error, "engine smoke: no engine telemetry for the record leg");
            audioPort.close();
            engine->stop();
            return false;
        }
        const std::int64_t revisionBeforeProgram = engineFrame.docRevision;
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                0, 2,
                gc::core::undo::SetPadProgramCommand::Slot {},
                gc::core::undo::SetPadProgramCommand::Slot { true,
                                                             gc::core::project::migrateLegacyPadProgram (0, 2, imported.hashHex) })).ok
            || ! waitForDocRevision (*engine, revisionBeforeProgram + 1, engineFrame))
        {
            services.log (LogSeverity::error, "engine smoke: the record leg's pad program command was refused (or never landed)");
            audioPort.close();
            engine->stop();
            return false;
        }
        const std::int64_t revisionBeforeTake = engineFrame.docRevision;

        // 2. Arm + play: the count-in (the fresh project's 1-bar default) runs,
        //    then the transport starts at the locate point and capture opens.
        if (! engine->setRecordArm (true).ok || ! engine->transportLocate (0).ok || ! engine->transportPlay().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the record leg's arm/locate/play was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        bool sawCountIn = false;
        for (int i = 0; i < 60 && ! sawCountIn; ++i)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds { 50 });
            gc::core::engine::RtTelemetryFrame legRt;
            if (engine->readRtTelemetry (legRt) && legRt.capturePhase == gc::core::engine::CapturePhase::countIn)
                sawCountIn = true;
        }
        if (! sawCountIn)
        {
            services.log (LogSeverity::error, "engine smoke: the record leg never entered the count-in phase");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the count-in phase is live (pre-roll clicks sound from the engine; the playhead holds)");

        // 3. The boundary passes: capture opens and the transport starts.
        bool sawCapture = false;
        for (int i = 0; i < 60 && ! sawCapture; ++i)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds { 50 });
            gc::core::engine::RtTelemetryFrame legRt;
            if (engine->readRtTelemetry (legRt) && legRt.capturePhase == gc::core::engine::CapturePhase::capturing
                && legRt.playing)
                sawCapture = true;
        }
        if (! sawCapture)
        {
            services.log (LogSeverity::error, "engine smoke: the record leg never entered the capture phase");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: capture opened at the scheduled boundary (the transport and the capture started together)");

        // 4. Two hits while capturing (the real capture-stamp model).
        for (int hit = 0; hit < 2; ++hit)
        {
            gc::core::io::InputLatencyAnchor anchor;
            anchor.streamPosition = audioPort.renderedSamplePosition();
            anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
            const auto streamInfo = audioPort.currentInfo();
            const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
            const auto capture = gc::core::io::captureStreamPosition (anchor, anchor.anchorMs, rateHz);
            if (! engine->triggerSample (imported.hashHex, gc::core::kNoTrackId, captureTier, 2, capture).ok)
            {
                services.log (LogSeverity::error, "engine smoke: the record leg's captured hit was refused by the ingress port");
                audioPort.close();
                engine->stop();
                return false;
            }
            std::this_thread::sleep_for (std::chrono::milliseconds { 400 });
        }

        // 5. Stop: the take commits as ONE undoable command (the revision moves).
        if (! engine->transportStop().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the record leg's stop was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (! waitForDocRevision (*engine, revisionBeforeTake + 1, engineFrame))
        {
            services.log (LogSeverity::error, juce::String ("engine smoke: the take commit did not move the doc revision (before ")
                                                 + juce::String ((juce::int64) revisionBeforeTake) + ", after "
                                                 + juce::String ((juce::int64) engineFrame.docRevision) + ")");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the take committed as ONE undoable command (revision watermark moved exactly once)");

        // 6. Quantise-now (the default strength 100): every offset lands on
        //    grid (the revision moves once more).
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the record leg's quantise command was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (! waitForDocRevision (*engine, revisionBeforeTake + 2, engineFrame))
        {
            services.log (LogSeverity::error, "engine smoke: the quantise did not move the doc revision exactly once");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: quantise applied (every record's offset moved to its slot's grid line in one command)");

        // 7. Undo: the exact pre-quantise offsets restore (the revision moves back).
        if (! engine->undoLastDocCommand().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the record leg's undo op was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (! waitForDocRevision (*engine, revisionBeforeTake + 1, engineFrame))
        {
            services.log (LogSeverity::error, "engine smoke: the undo did not restore the pre-quantise revision");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: undo restored the pre-quantise offsets exactly (the revision watermark moved back; the mirror re-syncs from the feed)");

        // The pattern mirror re-synced: the engine's feed carries the committed
        // step (pad 2) — the leg's proof that the undo surface and the record
        // commit agree through the feed.
        bool pad2Recorded = false;
        for (int i = 0; i < engineFrame.patternFeed.stepCount; ++i)
            if (engineFrame.patternFeed.steps[i].bank == 0 && engineFrame.patternFeed.steps[i].pad == 2)
                pad2Recorded = true;
        if (! pad2Recorded)
        {
            services.log (LogSeverity::error, "engine smoke: the committed take's record is missing from the pattern feed");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the committed take's record visible in the pattern feed (the mirror re-sync source)");
    }

    //==========================================================================
    // Story 10: the note-repeat leg (beside the record leg). A held pad with
    // note repeat on while playing fires on the 16th grid through the ONE
    // enforcement point; releasing the pad stops the firings. The pad's
    // authored step fires once per pass beside the repeats, so the leg counts
    // DISTINCT firing observations: ~9 per 1.5 s while held (the 16th grid at
    // 96 BPM) against ≤ 1 per second released (the authored step alone).
    //==========================================================================
    {
        // 1. Disarm the record leg's arm (its stop left it armed — a play
        //    press while armed schedules a count-in and owns the transport
        //    start), unmute pad 1 (the sequencer leg muted it), note repeat
        //    on + hold pad 1.
        if (! engine->setRecordArm (false).ok || ! engine->setPadMute (1, false).ok
            || ! engine->setNoteRepeat (true).ok || ! engine->setPadHeld (1, true, captureTier).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the note-repeat leg's commands were refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (! engine->transportLocate (0).ok || ! engine->transportPlay().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the note-repeat leg's locate/play was refused");
            audioPort.close();
            engine->stop();
            return false;
        }

        // 2. While held: the repeats fire on the 16th grid (the distinct
        //    pad-1 publications, counted across the polls).
        const auto countPad1Firings = [&] (int polls, std::uint32_t& sequenceInOut)
        {
            int distinct = 0;
            for (int i = 0; i < polls; ++i)
            {
                std::this_thread::sleep_for (std::chrono::milliseconds { 50 });
                gc::core::engine::RtTelemetryFrame legRt;
                if (engine->readRtTelemetry (legRt) && legRt.lastTriggerPadId == 1
                    && legRt.lastTriggerSequence != sequenceInOut)
                {
                    sequenceInOut = legRt.lastTriggerSequence;
                    ++distinct;
                }
            }
            return distinct;
        };
        std::uint32_t sequence = 0;
        const int heldFirings = countPad1Firings (30, sequence);   // 1.5 s held
        if (heldFirings < 4)
        {
            services.log (LogSeverity::error, juce::String ("engine smoke: the held pad's repeats never fired (")
                                                + juce::String (heldFirings) + " distinct firings observed)");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the held pad's repeats fire on the 16th grid through the ONE enforcement point");

        // 3. The RELEASE: the repeats stop (the authored step's once-per-pass
        //    hit is the only pad-1 publication left).
        if (! engine->setPadHeld (1, false, captureTier).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the note-repeat leg's release was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds { 300 });   // the in-flight command lands
        const int releasedFirings = countPad1Firings (20, sequence);   // 1 s released
        if (releasedFirings > 1)
        {
            services.log (LogSeverity::error, juce::String ("engine smoke: the released pad's repeats kept firing (")
                                                + juce::String (releasedFirings) + " distinct firings observed)");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the release stopped the repeat firings");

        // 4. Note repeat off + stop (a clean slate for the shell's teardown).
        if (! engine->setNoteRepeat (false).ok || ! engine->transportStop().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the note-repeat leg's teardown was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
    }

    //==========================================================================
    // Story 11: the synthetic capture + gate leg (beside the note-repeat leg).
    // No microphone is required here: the capture commit, the mints and the
    // gate ride the CORE with synthetic PCM — the exact import path a real
    // take takes (the AD-9 canonical hash, the idempotent re-commit, the
    // AD-19 mints, the AD-21/22 gate + the AD-18 audition stop).
    //==========================================================================
    {
        gc::core::project::Importer captureImporter (fs, fs, gc::core::project::ProjectController::libraryStoreDirectoryFor (services));

        // 1. The synthetic take: 240000 frames (5 s) of 48 kHz mono float —
        //    long enough that the audition-stop check below can only be
        //    explained by the cut, never by the one-shot ending naturally.
        constexpr std::int64_t takeFrames = 240000;
        std::vector<float> takePcm ((std::size_t) takeFrames, 0.0f);
        for (std::int64_t i = 0; i < takeFrames; ++i)
            takePcm[(std::size_t) i] = (float) (i % 480) / 480.0f * 0.5f;   // a quiet ramp, never silent
        const float* takePlanar[1] = { takePcm.data() };

        gc::core::project::Importer::Result captured;
        if (! captureImporter.importCapturedAudio (takePlanar, takeFrames, 1, (int) gc::core::kDefaultSampleRateHz,
                                                   "Take 1", index, captured).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the synthetic capture commit was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the synthetic capture committed (hash "
                                             + captured.hashHex.substring (0, 12) + "..., origin capture)");

        // 2. The idempotent re-commit: byte-identical PCM, the SAME hash, one
        //    entry (the index carries the earlier import leg's entry too — the
        //    capture adds exactly ONE more).
        const std::size_t entriesBeforeRecapture = index.size();
        gc::core::project::Importer::Result recaptured;
        if (! captureImporter.importCapturedAudio (takePlanar, takeFrames, 1, (int) gc::core::kDefaultSampleRateHz,
                                                   "Take 2", index, recaptured).ok
            || recaptured.hashHex != captured.hashHex || ! recaptured.alreadyInStore || ! recaptured.alreadyInIndex
            || index.size() != entriesBeforeRecapture)
        {
            services.log (LogSeverity::error, "engine smoke: the re-commit was not idempotent (AD-9)");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the identical re-commit landed on the same hash and one entry (AD-9)");

        // 3. The trim mint: the range honored sample-exact; the source intact.
        gc::core::project::Importer::Result trimmed;
        if (! captureImporter.trimMint (captured.hashHex, 960, 4800, "Take 1 (trimmed)", index, trimmed).ok
            || trimmed.meta.lengthSamples != 3840 || ! index.lookup (captured.hashHex))
        {
            services.log (LogSeverity::error, "engine smoke: the trim mint failed (or the source did not survive it)");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the trim minted a new entry (3840 frames sample-exact; the source blob intact)");

        // 4. The normalise mint: the peak at the fixed −1 dBFS target.
        gc::core::project::Importer::Result normalised;
        if (! captureImporter.normaliseMint (trimmed.hashHex, "Take 1 (trimmed) (normalised)", index, normalised).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the normalise mint was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        std::vector<gc::core::project::Importer::PeakBucket> mintedPeaks;
        if (! captureImporter.readPeaks (normalised.hashHex, 1, mintedPeaks).ok || mintedPeaks.empty()
            || std::abs (mintedPeaks[0].maxValue - gc::core::kNormaliseTargetLinear) > 1.0e-4f)
        {
            services.log (LogSeverity::error, "engine smoke: the normalise mint's peak is not at the −1 dBFS target");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the normalise mint's peak sits at the fixed -1 dBFS target");

        // 5. The silence refusal: normalising a silent take refuses naming the reason.
        std::vector<float> silentPcm ((std::size_t) takeFrames, 0.0f);
        const float* silentPlanar[1] = { silentPcm.data() };
        gc::core::project::Importer::Result silent;
        if (! captureImporter.importCapturedAudio (silentPlanar, takeFrames, 1, (int) gc::core::kDefaultSampleRateHz,
                                                   "Take silent", index, silent).ok
            || captureImporter.normaliseMint (silent.hashHex, "Take silent (normalised)", index, silent).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the silent take's normalise was not refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the silent take's normalise was refused naming the reason");

        // 6. The gate (AD-21/AD-22): close → the telemetry publishes the flag
        //    + generation; a re-apply of the same target is idempotent (no
        //    generation bump); open → generation 2.
        const auto waitForGate = [&] (bool allowed, std::uint32_t generation, gc::core::engine::EngineTelemetryFrame& frame)
        {
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                if (engine->readEngineTelemetry (frame) && frame.micCaptureAllowed == allowed
                    && frame.micCaptureGateGeneration >= generation)
                    return true;
                std::this_thread::sleep_for (std::chrono::milliseconds { 50 });
            }
            return false;
        };
        gc::core::engine::EngineTelemetryFrame gateFrame;
        if (! engine->setMicCaptureAllowed (false).ok || ! waitForGate (false, 1, gateFrame))
        {
            services.log (LogSeverity::error, "engine smoke: the gate close never reached the telemetry");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the gate closed (flag false, generation "
                                             + juce::String (gateFrame.micCaptureGateGeneration) + " published)");
        if (! engine->setMicCaptureAllowed (false).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the idempotent gate re-apply was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds { 300 });
        if (! engine->readEngineTelemetry (gateFrame) || gateFrame.micCaptureGateGeneration != 1)
        {
            services.log (LogSeverity::error, "engine smoke: the gate re-apply bumped the generation (not idempotent)");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (! engine->setMicCaptureAllowed (true).ok || ! waitForGate (true, 2, gateFrame))
        {
            services.log (LogSeverity::error, "engine smoke: the gate open never reached the telemetry");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the gate reopened (generation "
                                             + juce::String (gateFrame.micCaptureGateGeneration)
                                             + "; the default stays allowed, story 18 drives it for real)");

        // 7. The audition stop (AD-18): the hash-level trigger rings, the
        //    stopHashVoices request cuts it at the next buffer.
        if (! engine->triggerSample (captured.hashHex, gc::core::kNoTrackId, gc::core::kAuditionVelocity, -1, 0).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the audition trigger was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds { 100 });
        if (! engine->stopHashVoices (captured.hashHex).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the audition stop was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds { 300 });
        gc::core::engine::RtTelemetryFrame auditionRt;
        if (! engine->readRtTelemetry (auditionRt) || auditionRt.activeVoices != 0)
        {
            services.log (LogSeverity::error, "engine smoke: the audition stop never cut the voice");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the audition stop cut the hash's voices at the next buffer (AD-18)");
    }

    audioPort.close();
    engine->stop();
    smokeDir.deleteRecursively();
    services.log (LogSeverity::info, "engine smoke: complete - engine client, ingress trigger, metronome, budget refusal, tempo mid-play, stop/locate/play, pad ingress, the sequenced step, the count-in record/quantise/undo leg, note repeat, and the story-11 synthetic capture/mints/gate/audition-stop legs all exercised");
    return true;
}
//==============================================================================
// Story 6: the --ui mode (additive — no args keeps the console smokes and the
// exit-0 contract). One console-subsystem exe: --ui runs a JUCE message loop +
// DocumentWindow hosting the shared PadGrid (AD-1), a Timer driving the UI
// reads, ProjectController::tick() (the story-3 ledger settle) and the device
// poll, plus the automated latency leg (auto-hits through the component's real
// touch entry point: 16th notes at 180 BPM, per-hit deltas printed — measured,
// never assumed, AD-4).
//==============================================================================
class UiSession final : public gc::ui::PadGrid::Listener
                        , public gc::ui::ProgramEditor::Listener
                        , public gc::ui::Sequencer::Listener
                        , public gc::ui::MainView::Listener
{
public:
    explicit UiSession (ConsolePlatformServices& servicesIn)
        : services (servicesIn) {}

    ~UiSession() override
    {
        // Teardown order matters: the timers stop first (their callbacks touch
        // everything below), then an open take finalises through the ONE
        // commit (while the views are still alive — never a silent discard),
        // then the window, then the streams, then the engine thread, then the
        // controller.
        tickTimer.stopTimer();
        latencyLegTimer.stopTimer();
        if (recorder.state() == gc::core::io::CaptureRecorder::State::capturing)
            commitMicCapture ("the app quit with a capture open");
        window.reset();
        capturePort.close();   // story 11: the capture pump joins before anything below tears down
        if (audioPort != nullptr)
            audioPort->close();
        audioPort.reset();
        engine.reset();
        if (controller != nullptr)
            juce::ignoreUnused (controller->close());
        controller.reset();
    }

    //==========================================================================
    bool setup()
    {
        // Directory setup is shell-owned (the file port has no mkdir — AD-11).
        if (! juce::File (services.appDataDirectory()).createDirectory().wasOk()
            || ! juce::File (gc::core::project::ProjectController::libraryStoreDirectoryFor (services)).createDirectory().wasOk())
        {
            services.log (LogSeverity::error, "ui: could not create the app-scoped data directories");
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
            services.log (LogSeverity::error, "ui: could not check the library index: " + s.reason);
            return false;
        }
        if (indexExists)
        {
            if (auto loaded = index.load (fs, indexPath); ! loaded.ok)
            {
                services.log (LogSeverity::error, "ui: the library index exists but does not load - refusing to overwrite it: "
                                                      + loaded.reason);
                return false;
            }
        }
        else
            services.log (LogSeverity::info, "ui: no library index yet - a fresh one is created");
        if (index.size() == 0)
        {
            const auto smokeDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                      .getChildFile ("GridControllerStory6Ui");
            smokeDir.createDirectory();
            const auto wavBytes = makeWavBytes (1, (int) gc::core::kDefaultSampleRateHz, 24000);
            const auto sampleFile = smokeDir.getChildFile ("ui-default.wav");
            if (! gc::core::project::writeAtomically (fs, sampleFile.getFullPathName(), wavBytes.data(), wavBytes.size()).ok)
            {
                services.log (LogSeverity::error, "ui: could not write the default sample source");
                return false;
            }
            gc::core::project::Importer importer (fs, fs, gc::core::project::ProjectController::libraryStoreDirectoryFor (services));
            gc::core::project::Importer::Result imported;
            if (! importer.import (sampleFile.getFullPathName(), "ui default one-shot", index, imported).ok
                || ! index.save (fs, gc::core::project::ProjectController::libraryIndexPathFor (services)).ok)
            {
                services.log (LogSeverity::error, "ui: the default import was refused");
                return false;
            }
            services.log (LogSeverity::info, "ui: imported 'ui default one-shot' as " + imported.hashHex);
            smokeDir.deleteRecursively();
        }

        // The project: open-or-restore, or create when neither file exists.
        projectPath = juce::File (services.appDataDirectory()).getChildFile ("ui-grid.gcp").getFullPathName();
        bool projectExists = false;
        if (auto s = fs.exists (projectPath, projectExists); ! s.ok)
        {
            services.log (LogSeverity::error, "ui: could not check the project path: " + s.reason);
            return false;
        }
        controller = std::make_unique<gc::core::project::ProjectController> (fs, services);
        const auto opened = projectExists ? controller->openOrRestore (projectPath) : controller->create (projectPath);
        if (! opened.ok)
        {
            services.log (LogSeverity::error, "ui: could not open the project: " + opened.reason);
            return false;
        }

        // Seed the rendered program copies from the doc BEFORE the engine
        // starts (story 7): once the engine thread runs it is the single doc
        // mutator (AD-3), so this is the one safe full-doc read for the UI.
        seedProgramsFromDoc();

        bool assetInDoc = false;
        for (const auto& asset : controller->doc().assets)
            if (asset.hashHex.equalsIgnoreCase (index.entries().front().hashHex))
                assetInDoc = true;

        engine = std::make_unique<gc::core::engine::Engine> (*controller, fs, services);
        if (! engine->start().ok)
        {
            services.log (LogSeverity::error, "ui: the engine thread refused to start");
            return false;
        }

        audioPort = std::make_unique<gc::shell::windows::WasapiAudioPort> (services);
        gc::core::io::AudioStreamConfig config;
        config.sampleRate = gc::core::kDefaultSampleRateHz;
        config.requestedBufferFrames = gc::core::kMaxBufferFrames;
        config.outputChannels = 2;
        const auto openedStream = audioPort->open (config, *engine);
        if (! openedStream.status.ok)
        {
            services.log (LogSeverity::error, "ui: could not open the stream with the engine as client: " + openedStream.status.reason);
            return false;
        }
        services.log (LogSeverity::info, "ui: stream open with the engine as client (" + openedStream.info.modeReason + ")");

        // Mirror the smoke's wiring: the doc carries the default sample as an
        // asset, and pad 0 of bank 0 carries a one-layer program of it (both
        // through the engine's doc-command channel — every mutation is a
        // command, AD-10).
        const juce::String firstHash = index.entries().front().hashHex;
        if (! assetInDoc
            && ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
                    gc::core::project::AssetRef { firstHash })).ok)
        {
            services.log (LogSeverity::error, "ui: the asset add command was refused");
            return false;
        }
        if (programs[0].layers.empty())
        {
            if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                    0, 0,
                    gc::core::undo::SetPadProgramCommand::Slot {},
                    gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, firstHash) })).ok)
            {
                services.log (LogSeverity::error, "ui: the pad 0 program command was refused");
                return false;
            }
            // The command landed: the shell's rendered copy updates from what
            // it just commanded (the doc itself is engine-thread-owned while
            // running). The store-back happens ONLY for a command this shell
            // issued — a restored project that already programs pad 0 keeps
            // its own program, or later edits would carry the wrong pre-state
            // and be refused.
            programs[0] = gc::core::project::migrateLegacyPadProgram (0, 0, firstHash);
        }
        pushProgramsToViews();

        // The window hosts the shared MainView shell (AD-1); the session
        // implements every listener.
        window = std::make_unique<MainWindow> (*this);
        if (mainView == nullptr)
        {
            services.log (LogSeverity::error, "ui: the main view content was not created");
            return false;
        }
        auto& grid = mainView->performGrid();
        auto& editor = mainView->editor();
        grid.setPrograms (gridProgramVector());
        grid.setCaptureTier (captureTier);   // story 8: the TierRow's active segment starts on the doc-mirror tier
        grid.setLibraryEntries (libraryEntries());
        editor.setLibraryEntries (libraryEntries());
        pushPatternToViews();   // story 9: the Steps pane's pattern mirror (seeded pre-start)

        // Story 11: the Library pane's feeds, and the take auto-name's seed —
        // a restored index's "Take N" entries continue their numbering.
        for (const auto& entry : index.entries())
            if (entry.name.startsWith ("Take "))
                takeCounter_ = juce::jmax (takeCounter_,
                                           entry.name.fromFirstOccurrenceOf ("Take ", false, false).getIntValue() + 1);
        pushLibraryFeeds();

        // The shell's UI finally runs the timer that drives
        // ProjectController::tick() (the story-3 deferred-work ledger settle)
        // alongside the telemetry reads and the device poll (AD-12).
        tickTimer.startTimerHz (10);
        latencyLegTimer.start();
        services.log (LogSeverity::info, "ui: seven-tab shell up - tap pads in Perform, pick the capture tier in the strip "
                                          "below the banks (Soft 50 / Medium 90 / Hard 120), edit programs in Program "
                                          "(drag the layer cells, drag the band edges, cycle the choke/mute cells); "
                                          "program the pattern in Steps (tap a cell, drag its lane bar, set swing/length, "
                                          "arm record and drag the count-in/quantise cells in the row below) "
                                          "and play it against the click; the transport strip's record/Q/undo arm a "
                                          "count-in take, open the quantise drawer and undo the last doc command; "
                                          "the automated latency leg taps 16th notes at "
                                          "180 BPM for 60 s and prints every measured delta");
        return true;
    }

    void runMessageLoop()
    {
        juce::MessageManager::getInstance()->runDispatchLoop();
    }

private:
    //==========================================================================
    // gc::ui::PadGrid::Listener — the touch-to-RT path (AD-23): every pad hit
    // enters through the one ingress port, stamped by the ONE input-latency
    // model (AD-4). The UI never synthesises musical time. The shell's
    // layer-count guard is defence in depth (the component owns the rule).
    //==========================================================================
    void padGridPlayHit (int bank, int pad, juce::int64 eventWallMs) override
    {
        const int padId = bank * gc::core::kPadsPerBank + pad;
        selectedPadId = padId;   // the last-touched pad drives the editor feed
        pushProgramsToViews();
        if (programs[(std::size_t) padId].layers.empty() || engine == nullptr)
            return;   // matrix row: an unassigned pad is silent by design — no ingress event

        const double touchMs = gc::core::io::eventMsToMonotonic (eventWallMs);
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort != nullptr ? audioPort->renderedSamplePosition() : 0;
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto streamInfo = audioPort != nullptr ? audioPort->currentInfo() : gc::core::io::AudioStreamInfo {};
        const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
        const auto capture = gc::core::io::captureStreamPosition (anchor, touchMs, rateHz);

        // The live hits carry the doc-mirror capture tier (story 8: the tier
        // is PROJECT state, seeded before the engine started and updated only
        // from accepted SetCaptureTierCommands — AD-24).
        if (auto status = engine->triggerSample (programs[(std::size_t) padId].layers.front().hashHex,
                                                 gc::core::kNoTrackId, captureTier, padId, capture); ! status.ok)
            services.log (LogSeverity::warning, "pad hit refused: " + status.reason);
        // The band strip's marker: the UI knows the velocity it just sent.
        if (mainView != nullptr)
            mainView->editor().setMarkerVelocity (captureTier);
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
        // The story-6 assign gesture, translated to the program model: the pad
        // becomes a ONE-LAYER program of the chosen sample (one undoable
        // command; the ProgramEditor is where layers are added, removed and
        // edited — and any destroyed layering comes back with undo).
        const int padId = bank * gc::core::kPadsPerBank + pad;
        auto after = gc::core::project::migrateLegacyPadProgram (bank, pad, hashHex);
        commitProgram (padId, after);
        services.log (LogSeverity::info, juce::String ("pad ") + juce::String (bank) + "/" + juce::String (pad)
                                             + " assigned (SetPadProgramCommand applied on the engine thread; undoable, AD-10)");
    }

    void padGridTierChosen (int velocity) override
    {
        if (engine == nullptr)
            return;
        // Story 8 (AD-10/AD-24): the tier selection is ONE undoable
        // SetCaptureTierCommand from the mirror's tier to the chosen one — the
        // commitProgram pattern: apply on the engine thread, store back ONLY
        // on success, feed the views. A refusal surfaces in the log and (from
        // the engine's telemetry) the transport readout.
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetCaptureTierCommand> (captureTier, velocity)); ! status.ok)
        {
            services.log (LogSeverity::error, "capture tier command refused: " + status.reason);
            return;
        }
        captureTier = velocity;
        services.log (LogSeverity::info, juce::String ("capture tier set to ") + juce::String (velocity)
                                             + " (SetCaptureTierCommand applied on the engine thread; undoable, AD-10)");
        pushProgramsToViews();
    }

    // Story 10 (note repeat): the pad's hold state rides the touch pair — the
    // held pad re-fires at its swung 16th line while note repeat is on, and
    // the repeats record exactly on-grid when the capture is open. The
    // refire velocity is the tier value at hold time (the doc mirror's tier —
    // the same value the hit carries).
    void padGridPadHeld (int padId, bool held) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setPadHeld (padId, held, captureTier); ! status.ok)
            services.log (LogSeverity::warning, juce::String ("pad held refused: ") + status.reason);
    }

    //==========================================================================
    // gc::ui::ProgramEditor::Listener — every gesture routes through the
    // preview/commit command path (AD-10): non-undoable previews during the
    // gesture, ONE undoable SetPadProgramCommand per gesture.
    //==========================================================================
    void programEditorParamPreview (int layer, int paramId, int value) override
    {
        if (engine == nullptr || selectedPadId < 0)
            return;
        if (auto status = engine->setPadProgramPreview (selectedPadId, layer, paramId, value); ! status.ok)
            services.log (LogSeverity::warning, "program preview refused: " + status.reason);
    }

    void programEditorParamCommit (int layer, int paramId, int value) override
    {
        if (selectedPadId < 0)
            return;
        auto& padId = selectedPadId;
        if ((std::size_t) padId >= programs.size() || layer >= (int) programs[(std::size_t) padId].layers.size())
            return;
        auto after = programs[(std::size_t) padId];
        auto& layerRecord = after.layers[(std::size_t) layer];
        switch (paramId)
        {
            case 0:  layerRecord.level = value; break;
            case 1:  layerRecord.pan = value; break;
            case 2:  layerRecord.tune = value; break;
            case 3:  layerRecord.filterType = value; break;
            case 4:  layerRecord.filterCutoffStep = value; break;
            case 5:  layerRecord.filterResonance = value; break;
            case 6:  layerRecord.envAttackMs = value; break;
            case 7:  layerRecord.envDecayMs = value; break;
            case 8:  layerRecord.envSustain = value; break;
            case 9:  layerRecord.envReleaseMs = value; break;
            case 10: layerRecord.chokeGroup = value; break;
            case 11: layerRecord.muteGroup = value; break;
            case 12: layerRecord.bandLow = value; break;
            case 13: layerRecord.bandHigh = value; break;
            default: return;
        }
        commitProgram (padId, after);
    }

    void programEditorPreviewCancelled() override
    {
        if (engine == nullptr || selectedPadId < 0)
            return;
        if (auto status = engine->clearPadProgramPreview (selectedPadId); ! status.ok)
            services.log (LogSeverity::warning, "preview clear refused: " + status.reason);
    }

    void programEditorBandCommit (int layer, int low, int high) override
    {
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        if (layer >= (int) programs[(std::size_t) padId].layers.size())
            return;
        auto after = programs[(std::size_t) padId];
        after.layers[(std::size_t) layer].bandLow = low;
        after.layers[(std::size_t) layer].bandHigh = high;
        commitProgram (padId, after);
    }

    void programEditorAudition (int layer, int velocity) override
    {
        if (engine == nullptr || selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        const auto& program = programs[(std::size_t) padId];
        if (layer >= (int) program.layers.size())
            return;
        // ONE ingress hit at the band midpoint through the one ingress port;
        // no doc mutation. The carried hash is the layer's (the hydration
        // identity for the pending-hit path).
        const auto streamInfo = audioPort != nullptr ? audioPort->currentInfo() : gc::core::io::AudioStreamInfo {};
        const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort != nullptr ? audioPort->renderedSamplePosition() : 0;
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto capture = gc::core::io::captureStreamPosition (anchor, anchor.anchorMs, rateHz);
        if (auto status = engine->triggerSample (program.layers[(std::size_t) layer].hashHex, gc::core::kNoTrackId,
                                                 velocity, padId, capture); ! status.ok)
        {
            services.log (LogSeverity::warning, "band audition refused: " + status.reason);
            return;
        }
        if (mainView != nullptr)
            mainView->editor().setMarkerVelocity (velocity);
    }

    void programEditorAddLayerChosen (const juce::String& hashHex) override
    {
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        auto after = programs[(std::size_t) padId].layers.empty()
                         ? gc::core::project::PadProgram{}
                         : programs[(std::size_t) padId];
        after.bank = padId / gc::core::kPadsPerBank;
        after.pad = padId % gc::core::kPadsPerBank;
        if ((int) after.layers.size() >= gc::core::kMaxLayersPerPad)
            return;   // the editor never offered the add row past four
        gc::core::project::PadLayer layer;
        layer.hashHex = hashHex;   // the documented defaults (band 1-127, level 1000, pan 0, tune 0, filter off, 0/0/100/10)
        after.layers.push_back (layer);
        commitProgram (padId, after);
    }

    void programEditorRemoveLayer (int layer) override
    {
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        auto after = programs[(std::size_t) padId];
        if (layer >= (int) after.layers.size())
            return;
        after.layers.erase (after.layers.begin() + layer);
        commitProgram (padId, after);   // the last layer leaves the pad unassigned — the same command
    }

    void programEditorMuteGroupSet (int group, bool active) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setMuteGroup (group, active); ! status.ok)
            services.log (LogSeverity::warning, "mute group refused: " + status.reason);
        else
            services.log (LogSeverity::info, juce::String ("mute group ") + juce::String (group)
                                                 + (active ? " enabled" : " disabled")
                                                 + " (engine state, explicit target end-state, AD-22/AD-24)");
    }

    //==========================================================================
    // gc::ui::Sequencer::Listener (story 9) — every gesture is ONE undoable
    // command through the engine's doc channel (AD-10/AD-22), with the mirror
    // storing back ONLY on success (the commitProgram discipline).
    //==========================================================================
    void sequencerCellTapped (int bank, int pad, int stepIndex) override
    {
        if (engine == nullptr)
            return;
        // An empty slot's first tap programs the step: velocity = the current
        // capture tier, probability 100 %, ratchet 1, gate 100 % (the I/O
        // matrix's defaults — the component owns selection; the shell owns the
        // command). The success log lives in commitStep's success path, so a
        // refused command never logs an apply that did not happen.
        if (findStep (patternMirror, bank, pad, stepIndex) != nullptr)
            return;
        gc::core::project::PatternStep step;
        step.bank = bank;
        step.pad = pad;
        step.step = stepIndex;
        step.on = 1;
        step.velocity = captureTier;
        commitStep (bank, pad, stepIndex, step,
                    juce::String ("step programmed at ") + juce::String (bank) + "/"
                        + juce::String (pad) + " step " + juce::String (stepIndex)
                        + " (SetStepCommand applied on the engine thread; undoable, AD-10)");
    }

    void sequencerLaneCommitted (int bank, int pad, int stepIndex, int velocity) override
    {
        const auto* current = findStep (patternMirror, bank, pad, stepIndex);
        if (current == nullptr)
            return;   // an empty slot's lane stub does not drag (the component's rule)
        auto after = *current;
        after.velocity = velocity;
        commitStep (bank, pad, stepIndex, after);
    }

    void sequencerStepEdited (int bank, int pad, int stepIndex, int field, int value) override
    {
        const auto* current = findStep (patternMirror, bank, pad, stepIndex);
        if (current == nullptr)
            return;
        auto after = *current;
        switch (field)
        {
            case (int) gc::ui::Sequencer::StepField::velocity:     after.velocity = value; break;
            case (int) gc::ui::Sequencer::StepField::probability:  after.probability = value; break;
            case (int) gc::ui::Sequencer::StepField::ratchet:      after.ratchet = value; break;
            case (int) gc::ui::Sequencer::StepField::gate:         after.gate = value; break;
            case (int) gc::ui::Sequencer::StepField::on:           after.on = value != 0 ? 1 : 0; break;
            default: return;
        }
        commitStep (bank, pad, stepIndex, after);
    }

    void sequencerLengthSet (int length) override
    {
        if (engine == nullptr)
            return;
        // ONE undoable command from the mirror's length (explicit target
        // end-state, AD-22); store back ONLY on success.
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetPatternLengthCommand> (patternMirror.length, length)); ! status.ok)
        {
            services.log (LogSeverity::error, "pattern length command refused: " + status.reason);
            return;
        }
        patternMirror.length = length;
        pushProgramsToViews();
    }

    void sequencerSwingSet (int swing) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetSwingCommand> (patternMirror.swing, swing)); ! status.ok)
        {
            services.log (LogSeverity::error, "swing command refused: " + status.reason);
            return;
        }
        patternMirror.swing = swing;
        pushProgramsToViews();
    }

    //==========================================================================
    // gc::ui::Sequencer::Listener — story 10's record row (dual edit surfaces,
    // owner option C): the SAME commands the transport Q drawer issues — the
    // doc value is the one home, the mirror stores back only on success.
    //==========================================================================
    void sequencerCountInSet (int bars) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetCountInBarsCommand> (countInBarsMirror, bars)); ! status.ok)
        {
            services.log (LogSeverity::error, "count-in command refused: " + status.reason);
            return;
        }
        countInBarsMirror = bars;
        pushProgramsToViews();
    }

    void sequencerQuantiseStrengthSet (int strength) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (quantiseStrengthMirror, strength)); ! status.ok)
        {
            services.log (LogSeverity::error, "quantise strength command refused: " + status.reason);
            return;
        }
        quantiseStrengthMirror = strength;
        pushProgramsToViews();
    }

    void sequencerNoteRepeatSet (bool enabled) override
    {
        if (engine == nullptr)
            return;
        // The store-back happens ONLY on an accepted command (the
        // commitProgram discipline) — the overlay never flips on a refusal.
        if (auto status = engine->setNoteRepeat (enabled); ! status.ok)
            services.log (LogSeverity::warning, "note repeat refused: " + status.reason);
        else
        {
            commandedNoteRepeat = enabled;
            services.log (LogSeverity::info, juce::String ("note repeat ") + (enabled ? "enabled" : "disabled")
                                                 + " (engine state, explicit target end-state, AD-22)");
        }
    }

    void sequencerQuantiseNow() override
    {
        if (engine == nullptr)
            return;
        // The owner gesture quantises the WHOLE pattern from its current
        // offsets with the doc's CURRENT strength (the command reads the doc
        // at apply); undo restores the pre-quantise offsets exactly. An
        // identity (nothing would move) is refused visibly in telemetry.
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()); ! status.ok)
            services.log (LogSeverity::error, "quantise command refused: " + status.reason);
        else
            services.log (LogSeverity::info, "quantise applied (QuantiseCommand on the engine thread; undoable, AD-10)");
    }

    // One undoable SetStepCommand from the mirror's before to the candidate
    // after; on success the mirror stores what it commanded (and the optional
    // success line logs — never on a refusal).
    void commitStep (int bank, int pad, int stepIndex, const gc::core::project::PatternStep& after,
                     const juce::String& successLog = {})
    {
        if (engine == nullptr)
            return;
        gc::core::undo::SetStepCommand::Slot beforeSlot;
        if (const auto* current = findStep (patternMirror, bank, pad, stepIndex); current != nullptr)
        {
            beforeSlot.present = true;
            beforeSlot.step = *current;
        }
        gc::core::undo::SetStepCommand::Slot afterSlot;
        afterSlot.present = true;
        afterSlot.step = after;
        auto command = std::make_unique<gc::core::undo::SetStepCommand> (bank, pad, stepIndex, beforeSlot, afterSlot);
        if (auto status = engine->executeDocCommand (std::move (command)); ! status.ok)
        {
            services.log (LogSeverity::error, "step command refused: " + status.reason);
            return;
        }
        eraseStep (patternMirror, bank, pad, stepIndex);
        patternMirror.steps.push_back (after);
        pushProgramsToViews();
        if (successLog.isNotEmpty())
            services.log (LogSeverity::info, successLog);
    }

    //==========================================================================
    // gc::ui::MainView::Listener — the transport strip's buttons and the Q
    // drawer's gestures (story 10).
    //==========================================================================
    void mainViewPlayPressed() override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->transportPlay(); ! status.ok)
            services.log (LogSeverity::warning, "transport play refused: " + status.reason);
    }

    void mainViewStopPressed() override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->transportStop(); ! status.ok)
            services.log (LogSeverity::warning, "transport stop refused: " + status.reason);
    }

    void mainViewMetronomeSet (bool enabled) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setMetronome (enabled); ! status.ok)
            services.log (LogSeverity::warning, "metronome refused: " + status.reason);
    }

    void mainViewRecordSet (bool armed) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setRecordArm (armed); ! status.ok)
        {
            services.log (LogSeverity::warning, "record arm refused: " + status.reason);
            return;
        }
        commandedRecordArm = armed;
        services.log (LogSeverity::info, juce::String ("record ") + (armed ? "armed" : "disarmed")
                                             + " (engine state, explicit target end-state, AD-22; the take commits on stop/disarm)");
    }

    void mainViewUndoPressed() override
    {
        if (engine == nullptr)
            return;
        // The undo op applies ON the engine thread (the single doc mutator);
        // an empty history refuses visibly (telemetry). The pattern mirror
        // re-syncs from the snapshot/telemetry feed on the revision change —
        // the undo moves the doc outside this shell's commands.
        if (auto status = engine->undoLastDocCommand(); ! status.ok)
            services.log (LogSeverity::warning, "undo refused: " + status.reason);
    }

    void mainViewCountInSet (int bars) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetCountInBarsCommand> (countInBarsMirror, bars)); ! status.ok)
        {
            services.log (LogSeverity::error, "count-in command refused: " + status.reason);
            return;
        }
        countInBarsMirror = bars;
        pushProgramsToViews();
    }

    void mainViewQuantiseStrengthSet (int strength) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetQuantiseStrengthCommand> (quantiseStrengthMirror, strength)); ! status.ok)
        {
            services.log (LogSeverity::error, "quantise strength command refused: " + status.reason);
            return;
        }
        quantiseStrengthMirror = strength;
        pushProgramsToViews();
    }

    void mainViewNoteRepeatSet (bool enabled) override
    {
        if (engine == nullptr)
            return;
        // The store-back happens ONLY on an accepted command (the
        // commitProgram discipline) — the overlay never flips on a refusal.
        if (auto status = engine->setNoteRepeat (enabled); ! status.ok)
            services.log (LogSeverity::warning, "note repeat refused: " + status.reason);
        else
        {
            commandedNoteRepeat = enabled;
            services.log (LogSeverity::info, juce::String ("note repeat ") + (enabled ? "enabled" : "disabled")
                                                 + " (engine state, explicit target end-state, AD-22)");
        }
    }

    void mainViewQuantiseNow() override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()); ! status.ok)
            services.log (LogSeverity::error, "quantise command refused: " + status.reason);
        else
            services.log (LogSeverity::info, "quantise applied (QuantiseCommand on the engine thread; undoable, AD-10)");
    }

    //==========================================================================
    // gc::ui::MainView::Listener — story 11: the Library pane's capture/
    // editor/audition callbacks. The capture card reads the RECORDER (never
    // the engine); the mints route through the ONE importer; the assign
    // gesture is the padGridAssignChosen template (ONE undoable program
    // command); the audition is the hash-level ingress (AD-23) and the
    // stopHashVoices stop (AD-18).
    //==========================================================================
    void libraryRecordSet (bool recording) override
    {
        if (recording)
            startMicCapture();
        else
            commitMicCapture ("stop pressed");
    }

    void libraryRowOpened (const juce::String& hashHex) override
    {
        if (mainView == nullptr)
            return;
        // The editor's feed: the peaks are the shell's read (off-RT, the
        // guarded decode + bucketed min/max — the Importer's read path).
        std::vector<gc::core::project::Importer::PeakBucket> peaks;
        if (auto status = captureImporter().readPeaks (hashHex, 256, peaks); ! status.ok)
        {
            services.log (LogSeverity::error, "the editor could not read the entry's waveform: " + status.reason);
            return;
        }
        gc::ui::SampleEditor::EntryFeed feed;
        feed.open = true;
        feed.hashHex = hashHex;
        feed.name = index.nameFor (hashHex);
        if (const auto* row = findLibraryRow (hashHex); row != nullptr)
        {
            feed.sampleRate = row->meta.sampleRate;
            feed.channels = row->meta.channels;
            feed.lengthSamples = row->meta.lengthSamples;
        }
        feed.peaks.reserve (peaks.size());
        for (const auto& bucket : peaks)
            feed.peaks.push_back ({ bucket.minValue, bucket.maxValue });
        mainView->library().setEditorEntry (feed);
    }

    void libraryTrimRequested (const juce::String& hashHex, std::int64_t inFrame, std::int64_t outFrame) override
    {
        // ONE mint: a NEW hash, a NEW blob, a NEW index row — never an in-place
        // edit (AD-19); the name "<parent> (trimmed)".
        gc::core::project::Importer::Result minted;
        if (auto status = captureImporter().trimMint (hashHex, inFrame, outFrame,
                                                      index.nameFor (hashHex) + " (trimmed)", index, minted); ! status.ok)
        {
            services.log (LogSeverity::error, "trim refused: " + status.reason);
            return;
        }
        services.log (LogSeverity::info, juce::String ("trim minted a new entry: ") + minted.hashHex
                                             + " (" + juce::String ((juce::int64) minted.meta.lengthSamples)
                                             + " frames; the source blob is intact)");
        persistIndex();
        libraryRowOpened (minted.hashHex);   // the editor re-points at the mint
    }

    void libraryNormaliseRequested (const juce::String& hashHex) override
    {
        // ONE mint to the fixed −1 dBFS target (the core's pinned constant).
        gc::core::project::Importer::Result minted;
        if (auto status = captureImporter().normaliseMint (hashHex, index.nameFor (hashHex) + " (normalised)",
                                                           index, minted); ! status.ok)
        {
            services.log (LogSeverity::error, "normalise refused: " + status.reason);
            return;
        }
        services.log (LogSeverity::info, juce::String ("normalise minted a new entry: ") + minted.hashHex
                                             + " (the take scaled to the fixed -1 dBFS peak; the source blob is intact)");
        persistIndex();
        libraryRowOpened (minted.hashHex);   // the editor re-points at the mint
    }

    void libraryAssignChosen (const juce::String& hashHex, int bank, int pad) override
    {
        // The padGridAssignChosen template: ONE undoable SetPadProgramCommand
        // (migrateLegacyPadProgram + commitProgram), one layer.
        padGridAssignChosen (bank, pad, hashHex);
    }

    void libraryAuditionSet (const juce::String& hashHex, bool play) override
    {
        if (engine == nullptr)
            return;
        if (play)
        {
            // The hash-level ingress (AD-23): the real playback path, works
            // while the transport plays; no pad identity, no measured delta.
            // The velocity is the pinned audition constant (the capture tier
            // is the performance-hit convention, not an audition gain).
            gc::core::io::InputLatencyAnchor anchor;
            anchor.streamPosition = audioPort != nullptr ? audioPort->renderedSamplePosition() : 0;
            anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
            const auto streamInfo = audioPort != nullptr ? audioPort->currentInfo() : gc::core::io::AudioStreamInfo {};
            const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
            const auto capture = gc::core::io::captureStreamPosition (anchor, anchor.anchorMs, rateHz);
            if (auto status = engine->triggerSample (hashHex, gc::core::kNoTrackId, gc::core::kAuditionVelocity, -1, capture); ! status.ok)
            {
                services.log (LogSeverity::warning, "audition refused: " + status.reason);
                return;
            }
        }
        else
        {
            // AD-18's sanctioned non-RT termination: the RT cuts the hash's
            // voices at its next buffer; nothing playing is a silent no-op.
            if (auto status = engine->stopHashVoices (hashHex); ! status.ok)
            {
                services.log (LogSeverity::warning, "audition stop refused: " + status.reason);
                return;
            }
        }
        services.log (LogSeverity::info, juce::String ("audition ") + (play ? "trigger" : "stop")
                                             + " for " + hashHex.substring (0, 12) + "...");
    }

    //==========================================================================
    // Story 11 (CAP-3): the mic-capture flow — the shell owns the capture
    // device through the core's capture port (AD-1); the recorder is the ONE
    // accumulator (the ring on the RT callback, the drain on this tick — no
    // new thread roles, AD-3); the commit routes through the ONE importer
    // (AD-9). Every finalise path (user stop, the cap, a gate close, an
    // interruption) shares ONE commit (AD-21/AD-25: keep + commit truncated,
    // stated with the numbers, never silent).
    //==========================================================================
    [[nodiscard]] gc::core::project::Importer& captureImporter()
    {
        if (captureImporter_ == nullptr)
            captureImporter_ = std::make_unique<gc::core::project::Importer> (
                fs, fs, gc::core::project::ProjectController::libraryStoreDirectoryFor (services));
        return *captureImporter_;
    }

    [[nodiscard]] const gc::core::project::LibraryIndex::Entry* findLibraryRow (const juce::String& hashHex) const
    {
        for (const auto& entry : index.entries())
            if (entry.hashHex == hashHex)
                return &entry;
        return nullptr;
    }

    void persistIndex()
    {
        if (auto status = index.save (fs, gc::core::project::ProjectController::libraryIndexPathFor (services)); ! status.ok)
            services.log (LogSeverity::error, "the library index could not be saved: " + status.reason);
    }

    void startMicCapture()
    {
        if (engine == nullptr)
            return;

        // A failed commit's partial PCM is kept for a retry (the I/O matrix
        // row) — the record press retries the commit first.
        if (captureCommitFailed_)
        {
            captureCommitFailed_ = false;
            commitMicCapture ("the commit retry");
            return;
        }

        if (recorder.state() == gc::core::io::CaptureRecorder::State::capturing)
            return;   // already capturing (the pane's overlay guards; defence in depth)

        // The gate refusal (AD-21/AD-22): the ENGINE's flag is the gate truth —
        // a closed gate refuses naming it, no stream opens.
        gc::core::engine::EngineTelemetryFrame engineFrame;
        if (engine->readEngineTelemetry (engineFrame) && ! engineFrame.micCaptureAllowed)
        {
            captureOpenRefusal_ = juce::String ("the mic-capture gate is closed (engine generation ")
                                      + juce::String (engineFrame.micCaptureGateGeneration)
                                      + " - capture is disabled, refusing to open";
            services.log (LogSeverity::warning, "mic capture refused: " + captureOpenRefusal_);
            pushLibraryFeeds();
            return;
        }

        gc::core::io::AudioCaptureConfig captureConfig;
        captureConfig.sampleRate = gc::core::kDefaultSampleRateHz;
        captureConfig.requestedBufferFrames = gc::core::kMaxBufferFrames;
        captureConfig.inputChannels = 1;   // the mic convention: mono takes (the grant is reported honestly)

        // The recorder starts at the REQUESTED shape (the RT callback may
        // deliver from the first pump window); a different grant restarts it
        // at the granted shape honestly (the warm-up window is named, never
        // silently mixed in at a wrong rate).
        if (auto started = recorder.startCapture (captureConfig.sampleRate, captureConfig.inputChannels); ! started.ok)
        {
            captureOpenRefusal_ = started.reason;
            services.log (LogSeverity::error, "mic capture refused (recorder stage): " + started.reason);
            pushLibraryFeeds();
            return;
        }

        const auto opened = capturePort.open (captureConfig, recorder);
        if (! opened.status.ok)
        {
            // The permission/open refusal names its stage — the card shows it.
            captureOpenRefusal_ = opened.status.reason;
            recorder.reset();
            services.log (LogSeverity::error, "mic capture refused: " + opened.status.reason);
            pushLibraryFeeds();
            return;
        }
        captureOpenRefusal_ = juce::String();

        if ((int) opened.info.sampleRate != (int) captureConfig.sampleRate
            || opened.info.inputChannels != captureConfig.inputChannels)
        {
            // The grant moved the shape: close FIRST (the just-opened stream's
            // RT callback may be inside processInput — closing joins it before
            // the ring is freed), then restart the recorder and reopen at the
            // granted shape.
            capturePort.close();
            recorder.reset();
            if (auto restarted = recorder.startCapture (opened.info.sampleRate, opened.info.inputChannels); ! restarted.ok)
            {
                captureOpenRefusal_ = restarted.reason;
                services.log (LogSeverity::error, "mic capture refused (granted-shape stage): " + restarted.reason);
                pushLibraryFeeds();
                return;
            }
            gc::core::io::AudioCaptureConfig grantedConfig;
            grantedConfig.sampleRate = opened.info.sampleRate;
            grantedConfig.requestedBufferFrames = gc::core::kMaxBufferFrames;
            grantedConfig.inputChannels = opened.info.inputChannels;
            const auto reopened = capturePort.open (grantedConfig, recorder);
            if (! reopened.status.ok
                || (int) reopened.info.sampleRate != (int) opened.info.sampleRate
                || reopened.info.inputChannels != opened.info.inputChannels)
            {
                capturePort.close();
                recorder.reset();
                captureOpenRefusal_ = reopened.status.ok
                                          ? juce::String ("the granted shape did not survive the reopen (")
                                                + juce::String ((int) reopened.info.sampleRate) + " Hz, "
                                                + juce::String (reopened.info.inputChannels) + " ch)"
                                          : reopened.status.reason;
                services.log (LogSeverity::error, "mic capture refused (granted-shape reopen stage): " + captureOpenRefusal_);
                pushLibraryFeeds();
                return;
            }
            services.log (LogSeverity::info, "the capture restarted at the granted shape (the pre-grant warm-up, at most "
                                             "one pump window, is not part of the take)");
        }

        services.log (LogSeverity::info, "mic capture opened (" + opened.info.modeReason + ") - recording blind "
                                         "(no live monitoring; review by audition)");
        pushLibraryFeeds();
    }

    // THE one commit (user stop / the cap / a gate close / an interruption
    // share it): close the stream, stop the recorder, drain the tail, commit
    // through the ONE importer (the canonical WAV hash BEFORE any edit, the
    // atomic blob, the index row with origin "capture"), persist, state it.
    void commitMicCapture (const juce::String& why)
    {
        capturePort.close();
        recorder.stopCapture();
        recorder.drain();   // the tail the last tick had not pulled

        if (recorder.capturedFrames() <= 0)
        {
            services.log (LogSeverity::warning, "mic capture abandoned: no frames were captured ("
                                                    + why + ") - nothing is stored");
            recorder.reset();
            pushLibraryFeeds();
            return;
        }

        std::vector<const float*> planar ((std::size_t) recorder.channels(), nullptr);
        for (int ch = 0; ch < recorder.channels(); ++ch)
            planar[(std::size_t) ch] = recorder.channelData (ch);

        const juce::String name = juce::String ("Take ") + juce::String (++takeCounter_);
        gc::core::project::Importer::Result committed;
        if (auto status = captureImporter().importCapturedAudio (planar.data(), recorder.capturedFrames(),
                                                                 recorder.channels(), (int) recorder.sampleRate(),
                                                                 name, index, committed); ! status.ok)
        {
            // The blob-store/index failure names its stage and the partial PCM
            // is KEPT so the commit can be retried — nothing partial persists.
            captureCommitFailed_ = true;
            services.log (LogSeverity::error, "the capture commit was refused: " + status.reason
                                                  + " - the take's PCM is kept; press REC to retry the commit");
            pushLibraryFeeds();
            return;
        }

        services.log (LogSeverity::info, juce::String ("the take committed as '") + name + "' ("
                                             + committed.hashHex.substring (0, 12) + "..., origin capture): "
                                             + juce::String ((juce::int64) recorder.capturedFrames()) + " frames @ "
                                             + juce::String ((int) recorder.sampleRate()) + " Hz, "
                                             + juce::String (recorder.channels()) + " ch, dropped "
                                             + juce::String ((juce::int64) recorder.droppedFrames())
                                             + " frames (" + why + ")");
        recorder.reset();
        persistIndex();
        pushLibraryFeeds();
    }

    // The capture card's feed (the recorder's state; the gate's refusal names
    // itself — the engine telemetry is the gate's observation channel).
    void pushLibraryFeeds()
    {
        if (mainView == nullptr)
            return;

        std::vector<gc::ui::LibraryPane::Row> rows;
        for (const auto& entry : index.entries())
        {
            gc::ui::LibraryPane::Row row;
            row.name = entry.name;
            row.hashHex = entry.hashHex;
            row.recorded = entry.origin == juce::String (gc::core::project::LibraryIndex::kOriginCapture);
            row.sampleRate = entry.meta.sampleRate;
            row.lengthSamples = entry.meta.lengthSamples;
            row.tags = entry.tags;
            rows.push_back (row);
        }
        mainView->library().setEntries (rows);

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
        else if (captureCommitFailed_)
        {
            feed.phase = gc::ui::LibraryPane::CaptureFeed::Phase::disabled;
            feed.commitRetryPending = true;   // the record tap goes through: the retry IS the gesture
            feed.disabledReason = "the commit failed - the take's PCM is kept; press REC to retry";
        }
        else if (captureOpenRefusal_.isNotEmpty())
        {
            feed.phase = gc::ui::LibraryPane::CaptureFeed::Phase::disabled;
            feed.disabledReason = captureOpenRefusal_;
        }
        else if (hasEngine && ! engineFrame.micCaptureAllowed)
        {
            feed.phase = gc::ui::LibraryPane::CaptureFeed::Phase::disabled;
            feed.disabledReason = juce::String ("the mic-capture gate is closed (engine generation ")
                                      + juce::String (engineFrame.micCaptureGateGeneration) + ")";
        }
        mainView->library().setCaptureFeed (feed);
    }

    // The capture flow's tick (the drain rides the shell's existing 10 Hz UI
    // tick — no new thread roles, AD-3): the drain, the feeds, and the
    // finalise paths (the cap, a gate close, an adapter failure) — each
    // finalises through the ONE commit, stated visibly.
    void tickCapture()
    {
        if (mainView == nullptr)
            return;

        if (recorder.state() == gc::core::io::CaptureRecorder::State::capturing)
        {
            recorder.drain();

            // The take cap (stated with the numbers, never a silent truncation).
            if (recorder.capReached())
            {
                commitMicCapture (juce::String ("the 5-minute take cap was reached at ")
                                      + juce::String ((juce::int64) recorder.capturedFrames()) + " frames");
            }
            else
            {
                // A gate close observed while capturing finalises the take
                // (stop + commit truncated, stated — AD-21; the engine is the
                // gate's truth, the shell only executes the finalise).
                gc::core::engine::EngineTelemetryFrame engineFrame;
                if (engine != nullptr && engine->readEngineTelemetry (engineFrame) && ! engineFrame.micCaptureAllowed)
                {
                    commitMicCapture (juce::String ("the mic-capture gate closed (engine generation ")
                                          + juce::String (engineFrame.micCaptureGateGeneration)
                                          + ") - the take was committed truncated");
                }
                else
                {
                    // Shell-owned device-change/stream-error detection (AD-12):
                    // a flagged poll finalises with the reason (AD-25's posture
                    // — no half-open capture stream survives). A poll-reported
                    // REOPEN finalises too, before the reopened stream's frames
                    // can meaningfully join the store (the commit's close-first
                    // discipline bounds the splice window to frames already in
                    // the ring at close time — at most one pump window).
                    const auto poll = capturePort.pollDeviceChange();
                    if (! poll.ok)
                        commitMicCapture ("the capture stream failed: " + poll.reason);
                    else if (poll.reason.contains ("reopened capture stream"))
                        commitMicCapture ("the capture device changed - the take was committed truncated");
                }
            }
        }

        pushLibraryFeeds();
    }

    //==========================================================================
    // The rendered program mirror: rebuilt from the doc (before the engine
    // starts) and from the commands the shell itself issues afterwards.
    //==========================================================================
    void seedProgramsFromDoc()
    {
        for (auto& program : programs)
            program = gc::core::project::PadProgram {};
        for (const auto& pad : controller->doc().pads)
        {
            if (pad.bank < 0 || pad.bank >= gc::core::kPadBanks || pad.pad < 0 || pad.pad >= gc::core::kPadsPerBank)
                continue;
            programs[(std::size_t) (pad.bank * gc::core::kPadsPerBank + pad.pad)] = pad;
        }
        // Story 8 (AD-24): the capture tier's doc mirror seeds in the SAME
        // pre-start read — once the engine thread runs it is the single doc
        // mutator, so this is the tier's one safe full-doc source.
        captureTier = controller->doc().captureVelocity;
        // Story 9 (AD-24): the pattern's doc mirror seeds in the SAME read —
        // steps/lane/pattern length/swing are PROJECT state (container v5).
        patternMirror = controller->doc().pattern;
        // Story 10 (AD-24): the record surfaces' doc mirrors seed in the SAME
        // read (count-in bars + quantise strength are PROJECT state).
        countInBarsMirror = controller->doc().countInBars;
        quantiseStrengthMirror = controller->doc().quantiseStrength;
    }

    // One undoable SetPadProgramCommand from the mirror's before to the
    // candidate after; on success the mirror stores what it commanded.
    void commitProgram (int padId, const gc::core::project::PadProgram& after)
    {
        if (engine == nullptr)
            return;
        const auto& before = programs[(std::size_t) padId];
        gc::core::undo::SetPadProgramCommand::Slot beforeSlot;
        if (! before.layers.empty())
        {
            beforeSlot.present = true;
            beforeSlot.program = before;
        }
        gc::core::undo::SetPadProgramCommand::Slot afterSlot;
        if (! after.layers.empty())
        {
            afterSlot.present = true;
            afterSlot.program = after;
        }
        const int bank = padId / gc::core::kPadsPerBank;
        const int pad = padId % gc::core::kPadsPerBank;
        auto command = std::make_unique<gc::core::undo::SetPadProgramCommand> (bank, pad, beforeSlot, afterSlot);
        if (auto status = engine->executeDocCommand (std::move (command)); ! status.ok)
        {
            services.log (LogSeverity::error, "program command refused: " + status.reason);
            return;
        }
        programs[(std::size_t) padId] = after;
        pushProgramsToViews();
    }

    void pushProgramsToViews()
    {
        if (mainView == nullptr)
            return;
        mainView->performGrid().setPrograms (gridProgramVector());
        mainView->performGrid().setCaptureTier (captureTier);   // story 8: the tier feed rides the same push
        mainView->editor().setProgram (editorSummary());
        pushPatternToViews();   // story 9: the Steps pane's pattern mirror rides the same push
    }

    // Story 9 (AD-24): the Steps pane's pattern feed — the doc mirror (the
    // seeded pre-start copy updated by the shell's own accepted commands and
    // re-synced from the engine's feed on a doc-revision change). Story 10:
    // the record row's display values ride the same push.
    void pushPatternToViews()
    {
        if (mainView == nullptr)
            return;
        gc::ui::Sequencer::PatternSummary summary;
        summary.length = patternMirror.length;
        summary.swing = patternMirror.swing;
        summary.countInBars = countInBarsMirror;
        summary.quantiseStrength = quantiseStrengthMirror;
        summary.noteRepeatEnabled = commandedNoteRepeat;   // the engine's reflected state arrives on the transport feed
        summary.steps.reserve (patternMirror.steps.size());
        for (const auto& step : patternMirror.steps)
            summary.steps.push_back ({ step.bank, step.pad, step.step, step.on, step.velocity,
                                       step.probability, step.ratchet, step.gate });
        mainView->stepsPane().setPattern (summary);
    }

    [[nodiscard]] std::vector<gc::ui::PadGrid::ProgramInfo> gridProgramVector() const
    {
        std::vector<gc::ui::PadGrid::ProgramInfo> out;
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
        {
            const auto& program = programs[(std::size_t) padId];
            if (program.layers.empty())
                continue;
            gc::ui::PadGrid::ProgramInfo info;
            info.bank = program.bank;
            info.pad = program.pad;
            info.layerCount = (int) program.layers.size();
            info.name = index.nameFor (program.layers.front().hashHex);
            std::vector<int> chokes, mutes;
            for (const auto& layer : program.layers)
            {
                if (layer.chokeGroup > 0 && std::find (chokes.begin(), chokes.end(), layer.chokeGroup) == chokes.end())
                    chokes.push_back (layer.chokeGroup);
                if (layer.muteGroup > 0 && std::find (mutes.begin(), mutes.end(), layer.muteGroup) == mutes.end())
                    mutes.push_back (layer.muteGroup);
            }
            info.chokeGroups = chokes;
            info.muteGroups = mutes;
            out.push_back (info);
        }
        return out;
    }

    // The selected pad's editor summary (the empty summary drives the editor's
    // "no pad selected" state). The selection's ONE home is the pad grid (the
    // last-touched pad, every mode) — the shell reads it here, never a second
    // owner.
    [[nodiscard]] gc::ui::ProgramEditor::PadSummary editorSummary() const
    {
        gc::ui::ProgramEditor::PadSummary summary;
        const int selected = selectedPadId;   // the tick-synced mirror (see the tick timer)
        if (selected < 0)
            return summary;
        const auto& program = programs[(std::size_t) selected];
        summary.bank = program.bank;
        summary.pad = program.pad;
        summary.outputTrackId = program.outputTrackId;
        for (const auto& layer : program.layers)
        {
            gc::ui::ProgramEditor::LayerSummary layerSummary;
            layerSummary.hashHex = layer.hashHex;
            layerSummary.name = index.nameFor (layer.hashHex);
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
        return summary;
    }

    [[nodiscard]] std::vector<gc::ui::AssignPane::Entry> libraryEntries() const
    {
        std::vector<gc::ui::AssignPane::Entry> out;
        for (const auto& entry : index.entries())
            out.push_back ({ entry.name, entry.hashHex });
        return out;
    }

    class MainWindow final : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (UiSession& session)
            : DocumentWindow ("Grid Controller",
                              juce::Desktop::getInstance().getDefaultLookAndFeel()
                                                          .findColour (backgroundColourId),
                              allButtons)
        {
            setUsingNativeTitleBar (true);
            auto* view = new gc::ui::MainView (session, session, session, session);
            session.mainView = view;
            setContentOwned (view, true);   // the window owns the view (destroyed with it)
            setResizable (true, true);
            centreWithSize (1180, 900);
            setVisible (true);
        }

        void closeButtonPressed() override
        {
            juce::MessageManager::getInstance()->stopDispatchLoop();
        }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

    class TickTimer final : private juce::Timer
    {
    public:
        explicit TickTimer (UiSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::startTimerHz;
        using juce::Timer::stopTimer;

    private:
        void timerCallback() override
        {
            // Telemetry first: the flags render from their one homes (AD-24).
            gc::core::engine::RtTelemetryFrame rt;
            gc::core::engine::EngineTelemetryFrame engineFrame;
            const bool hasRt = session.engine != nullptr && session.engine->readRtTelemetry (rt);
            const bool hasEngine = session.engine != nullptr && session.engine->readEngineTelemetry (engineFrame);
            if (session.mainView != nullptr)
            {
                if (hasRt)
                    session.mainView->performGrid().setPlayingMask (rt.padActiveMask);
                if (hasEngine)
                    session.mainView->performGrid().setMutedMask (engineFrame.padMuteMask);

                // The selection's one home is the grid; the shell's editor feed
                // mirrors it every tick (an Assign/Mute-mode tap moves the
                // editor's feed exactly when the grid's highlight moves).
                if (session.mainView != nullptr)
                    session.selectedPadId = session.mainView->performGrid().getSelectedPadId();

                // The transport strip's feed - everything from telemetry (AD-4).
                gc::ui::MainView::TransportState state;
                if (hasRt)
                {
                    state.playheadSamples = rt.playheadSamples;
                    state.playing = rt.playing;
                    state.activeVoices = rt.activeVoices;
                    state.maxVoices = gc::core::kMaxVoices;
                    state.rateHz = session.currentRateHz();   // the strip's one device-rate source
                    state.hasTouchDelta = rt.lastTriggerPadId >= 0;
                    state.lastTouchDeltaMs = (double) rt.lastTriggerDeltaSamples * 1000.0
                                                 / (double) session.currentRateHz();
                    if (rt.refusal.code != gc::core::engine::RefusalCode::none)
                        state.refusalText = session.refusalTextFor (rt.refusal);
                    // Story 10 (AD-4/AD-24): the record/count-in phase readout
                    // and the count-in beat — RT telemetry.
                    state.capturePhase = (int) rt.capturePhase;
                    state.countInBeat = rt.countInBeat;
                }
                if (hasEngine)
                {
                    state.tempoBpm = (double) engineFrame.tempoMilliBpm / 1000.0;
                    state.metronome = engineFrame.metronomeEnabled;   // the engine's reflected target state
                    // Story 10 (AD-22/AD-24): the engine's reflected record
                    // arm / note repeat (the taps derive from the shell's
                    // commanded overlays), and the record surfaces' doc
                    // values ride the pattern feed.
                    state.recordArmed = engineFrame.recordArmed;
                    state.noteRepeat = engineFrame.noteRepeatEnabled;
                    state.countInBars = engineFrame.patternFeed.countInBars;
                    state.quantiseStrength = engineFrame.patternFeed.quantiseStrength;
                }
                session.mainView->setTransportState (state);

                // Story 10 (AD-24): the mirror re-sync — on a doc-revision
                // change the shells' pattern/count-in/strength/tier mirrors
                // re-sync from the engine's pattern feed (the undo op moves
                // the doc outside this shell's commands; this is the story-6
                // ledger's prescribed settle path, without a UI-thread doc
                // read).
                if (hasEngine && engineFrame.docRevision != session.lastSeenDocRevision)
                {
                    session.lastSeenDocRevision = engineFrame.docRevision;
                    session.resyncMirrorsFromFeed (engineFrame.patternFeed);
                }

                // The editor's engine-state feed: the ACTIVITY chips (AD-24).
                if (hasEngine)
                    session.mainView->editor().setMuteGroupActivity (engineFrame.muteGroupMask);

                // Story 9 (AD-4): the Steps pane's playhead column tracks
                // telemetry only — the shell materialises the core's own grid
                // mapping inputs from the frames; the UI never runs a
                // competing musical clock.
                if (hasRt && hasEngine)
                    session.mainView->stepsPane().setPlayhead (rt.playheadSamples, session.currentRateHz(),
                                                               engineFrame.tempoMilliBpm, rt.playing);
            }

            // The autosave interval finally runs in real time (story-3 ledger
            // settle); the gate defers serialization mid-command (AD-17).
            if (session.controller != nullptr)
                juce::ignoreUnused (session.controller->tick (juce::Time::currentTimeMillis() / 1000));

            // Shell-owned device-change detection (AD-12).
            if (session.audioPort != nullptr)
            {
                const auto poll = session.audioPort->pollDeviceChange();
                if (! poll.ok)
                    session.services.log (LogSeverity::error, "device poll: " + poll.reason);
                else if (poll.reason.isNotEmpty() && poll.reason != lastPollReason)
                {
                    session.services.log (LogSeverity::info, poll.reason);
                    lastPollReason = poll.reason;
                }
            }

            // Story 11: the capture flow's tick — the drain, the card feed and
            // the finalise paths (the cap, a gate close, an adapter failure)
            // ride the shell's existing 10 Hz tick (no new thread roles, AD-3).
            session.tickCapture();
        }

        UiSession& session;
        juce::String lastPollReason;
    };

    // The automated latency leg (AD-4): 16th notes at 180 BPM for 60 s through
    // the component's REAL touch entry point; every observed delta (RT boundary
    // − capture stamp) is printed and summarised — measured, never assumed.
    // The observe-once discipline (triage #8, per-hit exact): each observation
    // consumes ONE publish sequence (the RT frame's per-hit counter), so a
    // stale frame under an RT stall cannot re-count a delta; the next hit
    // issues only once the previous one was observed. A hit that goes
    // unobserved for the stall timeout ends the leg with a visible FAILED
    // reason (never a silent "N hits, 0 deltas"). The Windows leg PRINTS the
    // deltas against the open buffer-grant decision (no ±5 ms enforcement
    // here — the 3840-frame grant's cost lives in the output chain and stays
    // on the owner's open decision; the AD-13 warnings carry the numbers).
    class LatencyLegTimer final : private juce::Timer
    {
    public:
        explicit LatencyLegTimer (UiSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::stopTimer;

        void start()
        {
            // 5 s of settle (the owner sees the grid come up), then the 12 Hz
            // hit cadence = 16th notes at 180 BPM.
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

            if (startMs != 0 && (nowMs - startMs >= legDurationMs || stalled))
            {
                // No sentinels in the summary: an all-held leg reports zeros.
                const double mean = deltasObserved > 0 ? deltaSumMs / (double) deltasObserved : 0.0;
                const double minPrinted = deltasObserved > 0 ? minDeltaMs : 0.0;
                const double maxPrinted = deltasObserved > 0 ? maxDeltaMs : 0.0;
                session.services.log (stalled ? LogSeverity::error : LogSeverity::info, juce::String::formatted (
                                         "latency leg %s: %d hits issued, %d deltas observed, "
                                         "min %.2f ms / mean %.2f ms / max %.2f ms at the %d-frame grant "
                                         "(the measured numbers for the owner's buffer-grant decision)",
                                         stalled ? "FAILED" : "complete",
                                         hitsIssued, deltasObserved, minPrinted, mean, maxPrinted, rateBufferFrames));
                stopTimer();
                return;
            }

            if (startMs == 0)
            {
                startMs = nowMs;
                // The measured delta's scale: the granted rate and buffer.
                if (session.audioPort != nullptr)
                {
                    const auto info = session.audioPort->currentInfo();
                    if (info.sampleRate > 0.0)
                        rateHz = (int) info.sampleRate;
                    rateBufferFrames = info.bufferFrames;
                }
            }

            // Observe-once (triage #8): issue only when the previous hit's
            // delta has been observed — and hold while the grid is not in
            // Play mode (a Mute/Assign mode tap would command mutes or pane
            // selections instead of hits).
            if (pendingDeltas == 0 && session.mainView != nullptr
                && session.mainView->performGrid().getMode() == gc::ui::PadGrid::Mode::play)
            {
                // The component's real touch entry point — never a bypass.
                session.mainView->performGrid().touchDown (legPadId / gc::core::kPadsPerBank, legPadId % gc::core::kPadsPerBank, nowMs);
                ++hitsIssued;
                ++pendingDeltas;
                pendingSinceMs = nowMs;
            }
        }

        UiSession& session;
        static constexpr int legPadId = 0;                 // bank 0 / pad 0, auto-assigned at setup
        static constexpr int legDurationMs = 60000;        // the acceptance's 60 s
        static constexpr int kStallTimeoutMs = 2000;       // a hit unobserved this long ends the leg FAILED
        int rateHz = (int) gc::core::kDefaultSampleRateHz;
        int rateBufferFrames = 0;
        bool running = false;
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

    //==========================================================================
    // Helpers the timers and listeners share.
    //==========================================================================
    // Story 9: the pattern mirror's slot lookup/clear (at most one record per
    // (bank, pad, step) — the doc invariant the ONE validator and the commands
    // maintain; the mirror obeys the same shape).
    static const gc::core::project::PatternStep* findStep (const gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex)
    {
        for (const auto& step : pattern.steps)
            if (step.bank == bank && step.pad == pad && step.step == stepIndex)
                return &step;
        return nullptr;
    }

    static void eraseStep (gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex)
    {
        for (auto it = pattern.steps.begin(); it != pattern.steps.end(); ++it)
            if (it->bank == bank && it->pad == pad && it->step == stepIndex)
            {
                pattern.steps.erase (it);
                return;
            }
    }

    [[nodiscard]] int currentRateHz() const
    {
        if (audioPort == nullptr)
            return (int) gc::core::kDefaultSampleRateHz;
        const auto info = audioPort->currentInfo();
        return info.sampleRate > 0.0 ? (int) info.sampleRate : (int) gc::core::kDefaultSampleRateHz;
    }

    // Story 10 (AD-24): the mirror re-sync — the engine's pattern feed is the
    // exchanged copy the shells re-sync from on a doc-revision change (the
    // undo button moves the doc outside this shell's commands). The mirrors
    // are replaced wholesale: length/swing/steps (offsets included), the
    // count-in and strength mirrors, and the capture tier.
    void resyncMirrorsFromFeed (const gc::core::engine::PatternFeed& feed)
    {
        patternMirror.length = feed.length;
        patternMirror.swing = feed.swing;
        patternMirror.steps.assign (feed.steps, feed.steps + feed.stepCount);
        countInBarsMirror = feed.countInBars;
        quantiseStrengthMirror = feed.quantiseStrength;
        if (gc::ui::PadGrid::isTierVelocity (feed.captureVelocity))
            captureTier = feed.captureVelocity;
        pushProgramsToViews();
    }

    // The refusal readout the transport strip shows (the UI materialises the
    // string from telemetry — never on RT). The code names the budget; the
    // numbers carry the 64/32 story-7 pair for the voice budget, and the
    // story-9 pair (attempted/capacity) for the sequencer window.
    [[nodiscard]] juce::String refusalTextFor (const gc::core::engine::Refusal& refusal) const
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
                return juce::String ("refused: ") + juce::String (refusal.detail);
            case gc::core::engine::RefusalCode::none:
            default:
                return {};
        }
    }

    ConsolePlatformServices& services;
    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::LibraryIndex index;
    std::unique_ptr<gc::core::project::ProjectController> controller;
    std::unique_ptr<gc::core::engine::Engine> engine;
    std::unique_ptr<gc::shell::windows::WasapiAudioPort> audioPort;
    juce::String projectPath;

    // Story 11 (AD-24): the mic-capture flow's homes — the capture DEVICE is
    // shell-owned (the port below), the recorder (stream, ring, PCM store) is
    // capture-port/recorder state (never persisted, never engine state), the
    // open-refusal/retry flags are UI-transient card state, and the auto-name
    // counter counts this shell's commits.
    gc::shell::windows::WasapiCapturePort capturePort { services };
    gc::core::io::CaptureRecorder recorder;
    std::unique_ptr<gc::core::project::Importer> captureImporter_;
    juce::String captureOpenRefusal_;
    bool captureCommitFailed_ = false;
    int takeCounter_ = 1;

    // The rendered program mirror (story 7): seeded from the doc before the
    // engine starts, then updated from the commands this shell issues. An
    // empty layers list = the pad is unassigned.
    std::array<gc::core::project::PadProgram, gc::core::kPadCount> programs {};
    // Story 9 (AD-24): the pattern's doc mirror — PROJECT state, seeded before
    // engine.start() and updated ONLY from the step/length/swing commands this
    // shell issued (the story-7 mirror pattern) plus the story-10 feed
    // re-sync. No engine-side component reads it.
    gc::core::project::Pattern patternMirror {};
    // Story 8 (AD-24): the capture tier's doc mirror — PROJECT state, seeded
    // before engine.start() and updated ONLY from accepted SetCaptureTier
    // commands (the story-7 mirror pattern). No engine-side component reads it.
    int captureTier = gc::core::kDefaultCaptureVelocity;
    // Story 10 (AD-24): the record surfaces' doc mirrors — PROJECT state,
    // seeded pre-start, updated from accepted commands and re-synced from the
    // engine's pattern feed on a doc-revision change (the undo surface).
    int countInBarsMirror = gc::core::kDefaultCountInBars;
    int quantiseStrengthMirror = gc::core::kDefaultQuantiseStrength;
    bool commandedRecordArm = false;    // the record button's commanded overlay (loopback-1)
    bool commandedNoteRepeat = false;   // the note-repeat toggle's commanded overlay (loopback-1)
    std::int64_t lastSeenDocRevision = -1;   // the mirror re-sync's trigger watermark
    int selectedPadId = 0;   // UI-transient: the editor's feed (pad 0 by default)

    gc::ui::MainView* mainView = nullptr;   // owned by the window's content
    std::unique_ptr<MainWindow> window;
    TickTimer tickTimer { *this };
    LatencyLegTimer latencyLegTimer { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSession)
};
} // namespace

int main (int argc, char* argv[])
{
    CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    timeBeginPeriod (1); // stabilise the RT pump's wait granularity (winmm)

    int exitCode = 0;
    bool uiMode = false;
    for (int i = 1; i < argc; ++i)
        if (juce::String::fromUTF8 (argv[i]) == "--ui")
            uiMode = true;

    if (uiMode)
    {
        // Story 6: --ui is additive. The message loop runs inside a scoped GUI
        // initialiser; the window's close button stops the loop and the
        // session tears down in order (timers → window → stream → engine).
        juce::ScopedJuceInitialiser_GUI guiInitialiser;
        ConsolePlatformServices services;
        services.log (gc::core::io::LogSeverity::info,
                      "grid-controller windows test bed - story 10 (--ui: the seven-tab shell, the sequencer Steps pane, "
                      "record/Q/undo; no args keeps the console smokes and the exit-0 contract)");

        UiSession session (services);
        if (session.setup())
            session.runMessageLoop();
        else
            exitCode = 1;
        // session's destructor stops the timer/window/stream/engine in order.
    }
    else
    {
        ConsolePlatformServices services;
        services.log (gc::core::io::LogSeverity::info,
                      "grid-controller windows test bed - story 10 (engine core, sequencer, pad ingress, drum programs, "
                      "real-time record and quantise; pass --ui for the seven-tab window)");

        // Story 3 substrate smoke first: create -> edit -> undo/redo -> save ->
        // reopen -> autosave restore. Any refusal prints a visible reason and
        // fails the run.
        if (! runProjectSubstrateSmoke (services))
        {
            services.log (gc::core::io::LogSeverity::error, "project substrate smoke failed");
            exitCode = 1;
        }

        // Story 5 engine smoke (+ the story-6 pad-ingress leg): the engine as
        // the audio client (voices, mixer, transport, note ingress, pads).
        if (! runEngineSmoke (services))
        {
            services.log (gc::core::io::LogSeverity::error, "engine smoke failed");
            exitCode = 1;
        }

        // Story 1 proof, unchanged: the deterministic tone through the audio port.
        gc::shell::windows::WasapiAudioPort audioPort (services);
        gc::core::io::TestToneSource tone;
        tone.prepare (gc::core::kDefaultSampleRateHz, gc::core::kTestToneAmplitude);

        gc::core::io::AudioStreamConfig config;
        config.sampleRate = gc::core::kDefaultSampleRateHz;
        config.requestedBufferFrames = gc::core::kMaxBufferFrames;
        config.outputChannels = 2;

        const auto opened = audioPort.open (config, tone);
        if (! opened.status.ok)
        {
            services.log (gc::core::io::LogSeverity::error, "could not open any audio stream: " + opened.status.reason);
            exitCode = 1;
        }
        else
        {
            // UI thread: hold the stream for ten seconds while polling for device
            // changes (shell-owned detection per AD-12; the tone phase and sample
            // counter continue across any reopen).
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds { 10 };
            juce::String lastPollReason;
            while (std::chrono::steady_clock::now() < deadline)
            {
                std::this_thread::sleep_for (std::chrono::milliseconds { 100 });
                const auto poll = audioPort.pollDeviceChange();
                if (! poll.ok)
                    services.log (gc::core::io::LogSeverity::error, "device poll: " + poll.reason);
                else if (poll.reason.isNotEmpty() && poll.reason != lastPollReason)
                {
                    // Surface poll-status changes once; unchanged polls stay quiet.
                    services.log (gc::core::io::LogSeverity::info, poll.reason);
                    lastPollReason = poll.reason;
                }
            }

            audioPort.close();
            services.log (gc::core::io::LogSeverity::info,
                          "ten seconds elapsed - tone finished after "
                              + juce::String ((std::int64_t) audioPort.renderedSamplePosition())
                              + " rendered samples, exiting 0");
        }
    }

    timeEndPeriod (1);
    CoUninitialize();
    return exitCode;
}

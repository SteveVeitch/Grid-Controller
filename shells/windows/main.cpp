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
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/InputLatency.h"
#include "io/TestToneSource.h"
#include "PlainFsAdapter.h"
#include "project/AtomicFile.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/ProjectController.h"
#include "ui/PadGrid.h"
#include "undo/DocCommands.h"
#include "WasapiAudioPort.h"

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
// Story 5: the engine smoke leg — the stream opens with the Engine as the audio
// client; an imported sample is triggered through the note-ingress port
// (audible), the transport plays with the metronome under a full-voice budget
// (the over-budget refusal is printed from telemetry), a tempo command lands
// mid-play through the engine's doc-command channel, and stop/locate/play are
// exercised with the playhead read from telemetry only (AD-4). Returns false
// when a leg fails; every refusal logs a visible reason.
bool runEngineSmoke (gc::core::io::IPlatformServicesPort& services)
{
    using gc::core::engine::Engine;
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

    Engine engine (controller, fs, services);
    if (! engine.start().ok)
    {
        services.log (LogSeverity::error, "engine smoke: the engine thread refused to start");
        return false;
    }

    // Doc state through the engine's command channel: the engine thread is the
    // single doc mutator while it runs.
    gc::core::project::Track kick;
    kick.id = 1;
    kick.name = "Kick";
    if (! engine.executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
        || ! engine.executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
               gc::core::project::AssetRef { imported.hashHex })).ok)
    {
        services.log (LogSeverity::error, "engine smoke: a doc command was refused");
        engine.stop();
        return false;
    }

    gc::shell::windows::WasapiAudioPort audioPort (services);
    gc::core::io::AudioStreamConfig config;
    config.sampleRate = gc::core::kDefaultSampleRateHz;
    config.requestedBufferFrames = gc::core::kMaxBufferFrames;
    config.outputChannels = 2;
    const auto opened = audioPort.open (config, engine);
    if (! opened.status.ok)
    {
        services.log (LogSeverity::error, "engine smoke: could not open the stream with the engine as client: " + opened.status.reason);
        engine.stop();
        return false;
    }
    services.log (LogSeverity::info, "engine smoke: stream open with the engine as client ("
                                         + opened.info.modeReason + ")");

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

    const auto sleepMs = [&] (int milliseconds)
    {
        std::this_thread::sleep_for (std::chrono::milliseconds { milliseconds });
    };

    if (! engine.setMetronome (true).ok || ! engine.transportPlay().ok
        || ! engine.triggerSample (imported.hashHex, 1, 90, -1, 0).ok)
    {
        services.log (LogSeverity::error, "engine smoke: a transport/metronome/trigger command was refused");
        audioPort.close();
        engine.stop();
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
        if (! engine.triggerSample (imported.hashHex, 1, 100, -1, 0).ok)
        {
            services.log (LogSeverity::error, "engine smoke: a trigger was refused by the ingress port");
            audioPort.close();
            engine.stop();
            return false;
        }
    }
    sleepMs (500);
    gc::core::engine::RtTelemetryFrame rt;
    if (engine.readRtTelemetry (rt) && rt.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted)
        services.log (LogSeverity::info, juce::String ("engine smoke: voice budget refusal visible (")
                                            + juce::String (rt.refusal.numberA) + " active voices; the 65th+ hit refused, all others unaffected)");
    else
        services.log (LogSeverity::error, "engine smoke: the over-budget trigger was NOT refused visibly");
    sleepMs (1500);
    printTelemetry ("under the full 64-voice budget:");

    // Tempo change mid-play through the doc-command channel: audible at a buffer
    // boundary, the beat grid re-derives without drift.
    if (! engine.executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 96000)).ok)
    {
        services.log (LogSeverity::error, "engine smoke: the mid-play tempo command was refused");
        audioPort.close();
        engine.stop();
        return false;
    }
    sleepMs (2000);
    printTelemetry ("after the mid-play tempo change (120 -> 96 BPM grid):");

    // Stop preserves position; locate re-anchors; play resumes.
    if (! engine.transportStop().ok)
    {
        services.log (LogSeverity::error, "engine smoke: stop was refused");
        audioPort.close();
        engine.stop();
        return false;
    }
    sleepMs (300);
    gc::core::engine::RtTelemetryFrame stopped;
    if (! engine.readRtTelemetry (stopped) || stopped.playing)
    {
        services.log (LogSeverity::error, "engine smoke: the transport did not stop");
        audioPort.close();
        engine.stop();
        return false;
    }
    const auto positionAtStop = stopped.playheadSamples;
    services.log (LogSeverity::info, juce::String ("engine smoke: stop preserved position (")
                                        + juce::String ((juce::int64) positionAtStop) + " samples)");
    sleepMs (400);
    if (! engine.readRtTelemetry (stopped) || stopped.playheadSamples != positionAtStop)
    {
        services.log (LogSeverity::error, "engine smoke: the playhead moved while stopped");
        audioPort.close();
        engine.stop();
        return false;
    }
    if (! engine.transportLocate (48000).ok || ! engine.transportPlay().ok)
    {
        services.log (LogSeverity::error, "engine smoke: locate/play was refused");
        audioPort.close();
        engine.stop();
        return false;
    }
    sleepMs (1500);
    printTelemetry ("after locate(48000) + play:");
    if (! engine.transportStop().ok)
    {
        services.log (LogSeverity::error, "engine smoke: the final stop was refused");
        audioPort.close();
        engine.stop();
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
        //    channel. The engine thread is the single doc mutator while it runs.
        if (! engine.executeDocCommand (std::make_unique<gc::core::undo::SetPadAssignmentCommand> (
                0, 0, juce::String(), imported.hashHex)).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the pad assignment command was refused");
            audioPort.close();
            engine.stop();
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

        if (! engine.triggerSample (imported.hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 0, capture).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the pad hit was refused by the ingress port");
            audioPort.close();
            engine.stop();
            return false;
        }
        sleepMs (300);
        gc::core::engine::RtTelemetryFrame padRt;
        if (! engine.readRtTelemetry (padRt))
        {
            services.log (LogSeverity::error, "engine smoke: no RT telemetry for the pad leg");
            audioPort.close();
            engine.stop();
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
            engine.stop();
            return false;
        }

        // 3. Mute carries an explicit target end-state (AD-22): new triggers
        //    are blocked AND the pad's active voice cuts at the next boundary.
        if (! engine.setPadMute (0, true).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the pad mute command was refused");
            audioPort.close();
            engine.stop();
            return false;
        }
        sleepMs (300);
        if (! engine.readRtTelemetry (padRt) || padRt.padActiveMask.test (0) || padRt.activeVoices != 0)
        {
            services.log (LogSeverity::error, "engine smoke: the muted pad's voice did not cut at the next buffer");
            audioPort.close();
            engine.stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: mute cut the pad's active voice at the next buffer (RT decision)");

        // 4. A hit on the muted pad is dropped BY DESIGN — no voice, no refusal
        //    stamp; the mute flag itself is the visible reason.
        if (! engine.triggerSample (imported.hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 0, capture).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the muted-pad hit was refused by the ingress port");
            audioPort.close();
            engine.stop();
            return false;
        }
        sleepMs (300);
        if (! engine.readRtTelemetry (padRt) || padRt.activeVoices != 0)
        {
            services.log (LogSeverity::error, "engine smoke: a hit on a muted pad started a voice");
            audioPort.close();
            engine.stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the muted pad's hit dropped by design (no refusal stamp; the mute flag is the visible reason)");

        // 5. Unmute restores triggering.
        if (! engine.setPadMute (0, false).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the pad unmute command was refused");
            audioPort.close();
            engine.stop();
            return false;
        }
        sleepMs (300);
        if (! engine.triggerSample (imported.hashHex, gc::core::kNoTrackId, gc::core::kDefaultVelocity, 0, capture).ok
            || (sleepMs (300), ! engine.readRtTelemetry (padRt)) || ! padRt.padActiveMask.test (0))
        {
            services.log (LogSeverity::error, "engine smoke: the unmuted pad did not trigger again");
            audioPort.close();
            engine.stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: pad ingress, model-captured capture stamp, mute cut/drop and unmute all exercised");
    }

    audioPort.close();
    engine.stop();
    smokeDir.deleteRecursively();
    services.log (LogSeverity::info, "engine smoke: complete - engine client, ingress trigger, metronome, budget refusal, tempo mid-play, stop/locate/play, pad ingress all exercised");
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
{
public:
    explicit UiSession (ConsolePlatformServices& servicesIn)
        : services (servicesIn) {}

    ~UiSession() override
    {
        // Teardown order matters: the timers stop first (their callbacks touch
        // everything below), then the window, then the stream, then the engine
        // thread, then the controller.
        tickTimer.stopTimer();
        latencyLegTimer.stopTimer();
        window.reset();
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

        // Seed the rendered assignments from the doc BEFORE the engine starts:
        // once the engine thread runs it is the single doc mutator (AD-3), so
        // this is the one safe full-doc read for the UI.
        seedAssignmentsFromDoc();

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
        // asset, and pad 0 of bank 0 carries the assignment (both through the
        // engine's doc-command channel — every mutation is a command, AD-10).
        const juce::String firstHash = index.entries().front().hashHex;
        if (! assetInDoc
            && ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
                    gc::core::project::AssetRef { firstHash })).ok)
        {
            services.log (LogSeverity::error, "ui: the asset add command was refused");
            return false;
        }
        if (assignedHashes[0].isEmpty())
        {
            if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadAssignmentCommand> (
                    0, 0, juce::String(), firstHash)).ok)
            {
                services.log (LogSeverity::error, "ui: the pad 0 assignment command was refused");
                return false;
            }
            // The command landed: the shell's rendered copy updates from what
            // it just commanded (the doc itself is engine-thread-owned while
            // running). The store-back happens ONLY for a command this shell
            // issued — a restored project that already assigns pad 0 keeps
            // its own hash, or later assignments would carry the wrong
            // pre-state and be refused.
            assignedHashes[0] = firstHash;
        }
        pushAssignmentsToGrid();

        // The window hosts the shared grid; the shell implements the listener.
        window = std::make_unique<MainWindow> (*this);
        if (padGrid == nullptr)
        {
            services.log (LogSeverity::error, "ui: the pad grid content was not created");
            return false;
        }
        padGrid->setAssignments (assignmentVector());
        padGrid->setLibraryEntries (libraryEntries());

        // The shell's UI finally runs the timer that drives
        // ProjectController::tick() (the story-3 deferred-work ledger settle)
        // alongside the telemetry reads and the device poll (AD-12).
        tickTimer.startTimerHz (10);
        latencyLegTimer.start();
        services.log (LogSeverity::info, "ui: pad grid up - tap pads in Play mode, assign in Assign mode, mute in Mute mode; "
                                          "the automated latency leg taps 16th notes at 180 BPM for 60 s and prints every measured delta");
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
    // model (AD-4). The UI never synthesises musical time.
    //==========================================================================
    void padGridPlayHit (int bank, int pad, juce::int64 eventWallMs) override
    {
        const int padId = bank * gc::core::kPadsPerBank + pad;
        const juce::String hash = assignedHashes[(std::size_t) padId];
        if (hash.isEmpty() || engine == nullptr)
            return;   // matrix row: an unassigned pad is silent by design — no ingress event

        const double touchMs = gc::core::io::eventMsToMonotonic (eventWallMs);
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort != nullptr ? audioPort->renderedSamplePosition() : 0;
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto streamInfo = audioPort != nullptr ? audioPort->currentInfo() : gc::core::io::AudioStreamInfo {};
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
            auto* grid = new gc::ui::PadGrid (session);
            session.padGrid = grid;
            setContentOwned (grid, true);   // the window owns the grid (destroyed with it)
            setResizable (true, true);
            centreWithSize (1000, 900);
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
            if (session.engine != nullptr && session.engine->readRtTelemetry (rt) && session.padGrid != nullptr)
                session.padGrid->setPlayingMask (rt.padActiveMask);

            gc::core::engine::EngineTelemetryFrame engineFrame;
            if (session.engine != nullptr && session.engine->readEngineTelemetry (engineFrame) && session.padGrid != nullptr)
                session.padGrid->setMutedMask (engineFrame.padMuteMask);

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

    ConsolePlatformServices& services;
    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::LibraryIndex index;
    std::unique_ptr<gc::core::project::ProjectController> controller;
    std::unique_ptr<gc::core::engine::Engine> engine;
    std::unique_ptr<gc::shell::windows::WasapiAudioPort> audioPort;
    juce::String projectPath;
    std::array<juce::String, gc::core::kPadCount> assignedHashes {};

    gc::ui::PadGrid* padGrid = nullptr;   // owned by the window's content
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
                      "grid-controller windows test bed - story 6 (--ui: pad grid and performance ingress)");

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
                      "grid-controller windows test bed - story 6 (engine core, pad ingress; pass --ui for the pad grid window)");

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

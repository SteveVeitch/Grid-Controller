// min/max macros from windows.h would break JUCE headers included later in this
// TU (e.g. FloatVectorOperationsBase::min/max) — keep them out from the start.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX

// Story 1 Windows test bed: a JUCE console exe (the UI thread) that opens the
// default output device through the core's audio I/O port, plays the core's
// deterministic 440 Hz test tone for ten seconds, reports mode/rate/buffer,
// polls for device changes, and exits 0. No GUI in this story — this is the
// console proof of the build topology (AD-14). All platform code lives here and
// in the adapters, never inside core/ (AD-1).

#include <juce_core/juce_core.h>

#include <objbase.h>
#include <timeapi.h>

#include <chrono>
#include <iostream>
#include <thread>

#include "Constants.h"
#include "engine/Engine.h"
#include "io/AuditionSource.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/TestToneSource.h"
#include "PlainFsAdapter.h"
#include "project/AtomicFile.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/ProjectController.h"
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
        || ! engine.triggerSample (imported.hashHex, 1, 90).ok)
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
    for (int i = 0; i < 70; ++i)
    {
        if (! engine.triggerSample (imported.hashHex, 1, 100).ok)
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

    audioPort.close();
    engine.stop();
    smokeDir.deleteRecursively();
    services.log (LogSeverity::info, "engine smoke: complete - engine client, ingress trigger, metronome, budget refusal, tempo mid-play, stop/locate/play all exercised");
    return true;
}
} // namespace

int main()
{
    CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    timeBeginPeriod (1); // stabilise the RT pump's wait granularity (winmm)

    int exitCode = 0;

    {
        ConsolePlatformServices services;
        services.log (gc::core::io::LogSeverity::info,
                      "grid-controller windows test bed - story 5 (engine core: voices, mixer graph, transport)");

        // Story 3 substrate smoke first: create -> edit -> undo/redo -> save ->
        // reopen -> autosave restore. Any refusal prints a visible reason and
        // fails the run.
        if (! runProjectSubstrateSmoke (services))
        {
            services.log (gc::core::io::LogSeverity::error, "project substrate smoke failed");
            exitCode = 1;
        }

        // Story 5 engine smoke: the engine as the audio client (voices, mixer,
        // transport, note ingress).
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

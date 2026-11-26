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
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/TestToneSource.h"
#include "PlainFsAdapter.h"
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

// Story 3: the project substrate end to end on the test bed —
// create -> edit via commands -> undo/redo -> save -> reopen (fresh port and
// controller instances) -> autosave restore after a simulated process death.
// Returns false when any step fails; every refusal logs a visible reason.
bool runProjectSubstrateSmoke (gc::core::io::IPlatformServicesPort& services)
{
    gc::shell::windows::PlainFsAdapter fs;

    // The smoke lives in the temp dir; index and autosave live in the app-scoped
    // directory exactly as the controller places them in real use. Directory
    // setup is shell-owned (the file port has no mkdir — AD-11 keeps it minimal).
    if (! juce::File (services.appDataDirectory()).createDirectory().wasOk())
    {
        services.log (LogSeverity::error, "smoke: could not create the app-scoped data directory");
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

    // A fixture index entry (hashes are opaque hex until story 4's import pipeline).
    const juce::String fixtureHash = juce::String::toHexString (0xC0FFEE).paddedLeft ('0', 8)
                                   + juce::String::repeatedString ("a", 32);
    {
        gc::core::project::LibraryIndex index;
        if (! index.registerHash (fixtureHash, "smoke fixture one-shot").ok
            || ! index.save (fs, juce::File (services.appDataDirectory()).getChildFile ("library-index.json").getFullPathName()).ok)
        {
            services.log (LogSeverity::error, "smoke: could not register the fixture library index entry");
            return false;
        }
    }

    // 1. create + edit via commands (every mutation through the core stack).
    gc::core::project::Track kick = makeTrack (1, "Kick");

    gc::core::project::ProjectController controller (fs, services);
    if (! controller.create (projectPath).ok)
        return false;
    if (! controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
        || ! controller.undo().push (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok
        || ! controller.undo().push (std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 100, 0, 85, -20)).ok)
    {
        services.log (LogSeverity::error, "smoke: a command was refused");
        return false;
    }

    // 2. undo/redo over the stack.
    if (! controller.undo().undo().ok || ! controller.undo().redo().ok || ! controller.undo().undo().ok)
    {
        services.log (LogSeverity::error, "smoke: undo/redo was refused");
        return false;
    }
    if (! controller.undo().redo().ok) // back to the 3-command state
    {
        services.log (LogSeverity::error, "smoke: redo was refused");
        return false;
    }
    services.log (LogSeverity::info, "smoke: edited via commands, undo/redo restored the boundary");

    // 3. explicit save (post-command state).
    if (! controller.save().ok)
        return false;
    const auto savedDoc = controller.doc();
    const auto savedUndoDepth = controller.undo().depth();
    if (! controller.close().ok)
        return false;

    // 4. reopen through a FRESH port instance and a fresh controller: content
    //    identical, undo history restored to the same boundary, assets relinked.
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
        if (reopened.relinkReport().missingHashes.size() != 0)
        {
            services.log (LogSeverity::error, "smoke: the fixture asset did not relink");
            return false;
        }
        services.log (LogSeverity::info, "smoke: reopened through a fresh port - identical content, same undo boundary, relink report clean");
    }

    // 5. process-death restore: edit, autosave, then "die" before any explicit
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
} // namespace

int main()
{
    CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    timeBeginPeriod (1); // stabilise the RT pump's wait granularity (winmm)

    int exitCode = 0;

    {
        ConsolePlatformServices services;
        services.log (gc::core::io::LogSeverity::info,
                      "grid-controller windows test bed - story 3 (project container, undo and autosave)");

        // Story 3 substrate smoke first: create -> edit -> undo/redo -> save ->
        // reopen -> autosave restore. Any refusal prints a visible reason and
        // fails the run.
        if (! runProjectSubstrateSmoke (services))
        {
            services.log (gc::core::io::LogSeverity::error, "project substrate smoke failed");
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

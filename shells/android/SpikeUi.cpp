// Story 2 — the on-device JUCE UI spike (throwaway measurement code; NOT the
// start of the shared ui/ tree — that starts with the first UI story, gated on
// this spike's outcome, spine Deferred).
//
// What it measures on the Fold7 (all lines under the "GridController" logcat tag):
//
//  * Frame pacing: a continuously repainting component; per-frame paint deltas
//    are accumulated over fixed windows and logged as Hz + mean/min/max delta
//    plus the count of long frames (AD-3 thread inventory: paint runs on the
//    Android UI thread, the poll timer runs on the JUCE message thread).
//  * What JUCE 9.0.6 delivers: Display::verticalFrequencyHz (the refresh rate
//    JUCE exposes — the Android side may or may not fill it), user/logical/
//    physical bounds, scale, and the edge-to-edge insets (safeAreaInsets,
//    keyboardInsets) that targetSdk 37 enforces. Logged only on change.
//  * Fold reflow: JUCE resize callbacks (component resized) while the activity
//    survives the fold — the manifest's configChanges keeps it alive (AD-2).
//    The Java MainActivity logs the activity lifecycle (recreation detection),
//    Display.getRefreshRate(), onConfigurationChanged and the Android insets.
//
// The audio wiring mirrors shells/windows/main.cpp: services -> port -> tone
// prepare -> open, then a poll loop; close + summary log on shutdown.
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
#include "io/TestToneSource.h"
#include "project/AtomicFile.h"
#include "project/Container.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "engine/Engine.h"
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
            || ! engine.triggerSample (imported.hashHex, 1, 90).ok)
        {
            services.log (LogSeverity::error, "engine smoke: a transport/metronome/trigger command was refused");
            audioPort.close();
            engine.stop();
            return;
        }
        juce::Thread::sleep (3000);
        printTelemetry ("playing with metronome + one-shot:");

        // The over-budget row: 64 voices busy, the next hit refused visibly.
        for (int i = 0; i < 70; ++i)
        {
            if (! engine.triggerSample (imported.hashHex, 1, 100).ok)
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
// The throwaway spike component. setOpaque + a 240 Hz repaint request: the
// compositor paces the actual paints, so the measured deltas ARE the display
// cadence (and its stability).
//==============================================================================
class SpikeComponent final : public juce::Component
{
public:
    explicit SpikeComponent (gc::core::io::IPlatformServicesPort& servicesIn)
        : services (servicesIn), repaintTimer (*this, 240)
    {
        setOpaque (true);
    }

    void paint (juce::Graphics& g) override
    {
        recordFrame();

        // A moving bar so a human sees the display is alive; drawing stays trivial.
        const auto frame = (float) (juce::Time::getHighResolutionTicks() % 1000000000);
        const auto phase = 0.5f + 0.5f * std::sin (frame * 0.0000001f);
        g.fillAll (juce::Colour (0xff101418));
        g.setColour (juce::Colour (0xff2e8b57));
        g.fillRect (juce::Rectangle<float> (phase * (float) getWidth() - 40.0f,
                                            (float) getHeight() * 0.55f, 80.0f,
                                            (float) getHeight() * 0.15f));
        g.setColour (juce::Colours::white);
        g.setFont (24.0f);
        g.drawText ("Grid Controller - Android JUCE UI spike (story 2)", getLocalBounds(),
                    juce::Justification::centredTop);
    }

    void resized() override
    {
        // Fold/unfold mid-run: the manifest's configChanges keeps the activity
        // alive, so every reflow surfaces here as a JUCE resize callback.
        if (lastLoggedWidth != getWidth() || lastLoggedHeight != getHeight())
        {
            lastLoggedWidth = getWidth();
            lastLoggedHeight = getHeight();
            services.log (LogSeverity::info,
                          juce::String::formatted ("spike fold-reflow: component resized to %d x %d logical px",
                                                   lastLoggedWidth, lastLoggedHeight));
        }
    }

private:
    class RepaintRequestTimer final : private juce::Timer
    {
    public:
        RepaintRequestTimer (juce::Component& ownerIn, int hz)
            : owner (ownerIn)
        {
            startTimerHz (hz);
        }

        ~RepaintRequestTimer() override { stopTimer(); }

    private:
        void timerCallback() override
        {
            // JUCE message thread: request a repaint; the compositor decides
            // when the paint actually happens (display-rate pacing).
            owner.repaint();
        }

        juce::Component& owner;
    };

    void recordFrame()
    {
        const auto now = juce::Time::getHighResolutionTicks();

        if (lastPaintTicks == 0)
        {
            lastPaintTicks = now;
            windowStartTicks = now;
            return;
        }

        const double deltaMs = juce::Time::highResolutionTicksToSeconds (now - lastPaintTicks) * 1000.0;
        lastPaintTicks = now;

        if (frameCount < (int) frameDeltas.size())
            frameDeltas[(size_t) frameCount] = deltaMs;
        ++frameCount;
        deltaSumMs += deltaMs;

        if (frameCount == (int) frameDeltas.size())
            logFrameWindow (now);
    }

    void logFrameWindow (juce::int64 nowTicks)
    {
        const double meanDeltaMs = deltaSumMs / (double) frameCount;
        double minDeltaMs = 1.0e9;
        double maxDeltaMs = 0.0;
        int longFrames = 0;

        for (const double delta : frameDeltas)
        {
            minDeltaMs = juce::jmin (minDeltaMs, delta);
            maxDeltaMs = juce::jmax (maxDeltaMs, delta);

            if (delta > meanDeltaMs * 1.5)
                ++longFrames;
        }

        const double windowMs = juce::Time::highResolutionTicksToSeconds (nowTicks - windowStartTicks) * 1000.0;

        services.log (LogSeverity::info,
                      juce::String::formatted ("spike frame pacing: %d frames in %.0f ms = %.1f Hz"
                                               " (mean %.2f ms, min %.2f ms, max %.2f ms;"
                                               " %d frames > 1.5x mean)",
                                               frameCount, windowMs, frameCount * 1000.0 / windowMs,
                                               meanDeltaMs, minDeltaMs, maxDeltaMs, longFrames));

        frameCount = 0;
        deltaSumMs = 0.0;
        windowStartTicks = nowTicks;
    }

    gc::core::io::IPlatformServicesPort& services;
    RepaintRequestTimer repaintTimer;

    juce::int64 lastPaintTicks = 0;
    juce::int64 windowStartTicks = 0;
    int frameCount = 0;
    double deltaSumMs = 0.0;
    std::array<double, 240> frameDeltas {};   // preallocated ring of one statistics window

    int lastLoggedWidth = -1;
    int lastLoggedHeight = -1;
};

//==============================================================================
// Drives the poll loop on the JUCE message thread (the shell-owned,
// polling-based device-change detection, AD-12) and logs what JUCE delivers for
// the display (refresh rate, bounds, insets) — only on change.
//==============================================================================
class SpikePollLoop final : private juce::Timer
{
public:
    SpikePollLoop (gc::core::io::IPlatformServicesPort& servicesIn, AaudioAudioPort& audioPortIn)
        : services (servicesIn), audioPort (audioPortIn)
    {
        startTimer (100); // the windows shell's poll cadence
    }

    ~SpikePollLoop() override { stopTimer(); }

    void timerCallback() override
    {
        const PortStatus poll = audioPort.pollDeviceChange();
        if (! poll.ok)
        {
            services.log (LogSeverity::error, "device poll: " + poll.reason);
        }
        else if (poll.reason.isNotEmpty() && poll.reason != lastPollReason)
        {
            // Surface poll-status changes once; unchanged polls stay quiet.
            services.log (LogSeverity::info, poll.reason);
            lastPollReason = poll.reason;
        }

        logDisplaySnapshotIfChanged();
    }

private:
    static juce::String describeInsets (const juce::BorderSize<int>& insets)
    {
        return juce::String::formatted ("L=%d T=%d R=%d B=%d",
                                        insets.getLeft(), insets.getTop(),
                                        insets.getRight(), insets.getBottom());
    }

    void logDisplaySnapshotIfChanged()
    {
        const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        if (display == nullptr)
            return;

        const juce::String verticalHz = display->verticalFrequencyHz.has_value()
            ? juce::String (*display->verticalFrequencyHz, 1)
            : juce::String ("<null>");

        const juce::String snapshot = juce::String::formatted (
            "spike juce display: verticalFrequencyHz=%s scale=%.2f dpi=%.1f"
            " userBounds=%s logicalBounds=%s physicalBounds=%s"
            " safeAreaInsets(%s) keyboardInsets(%s)",
            verticalHz.toRawUTF8(), display->scale, display->dpi,
            display->userBounds.toString().toRawUTF8(),
            display->logicalBounds.toString().toRawUTF8(),
            display->physicalBounds.toString().toRawUTF8(),
            describeInsets (display->safeAreaInsets).toRawUTF8(),
            describeInsets (display->keyboardInsets).toRawUTF8());

        if (snapshot != lastSnapshot)
        {
            services.log (LogSeverity::info, snapshot);
            lastSnapshot = snapshot;
        }
    }

    gc::core::io::IPlatformServicesPort& services;
    AaudioAudioPort& audioPort;
    juce::String lastPollReason;
    juce::String lastSnapshot;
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
                      "grid-controller android shell - story 2 (bring-up and on-device JUCE UI spike)");
        services.log (LogSeverity::info,
                      juce::String ("app data directory: ") + services.appDataDirectory());

        // Story 3 consume smoke: the fixed-path open/autosave round trip through
        // the app-scoped FS adapter (cross-platform reopen on the device).
        runProjectConsumeSmoke (services);

        // The engine outlives the UI (AD-2): the port is owned here, not by the
        // Activity/Window, so configuration changes re-attach without touching
        // the stream.
        tone.prepare (gc::core::kDefaultSampleRateHz, gc::core::kTestToneAmplitude);

        mainWindow.reset (new MainWindow (services));

        gc::core::io::AudioStreamConfig config;
        config.sampleRate = gc::core::kDefaultSampleRateHz;
        config.requestedBufferFrames = gc::core::kMaxBufferFrames;
        config.outputChannels = 2;

        const auto opened = audioPort.open (config, tone);
        if (! opened.status.ok)
        {
            services.log (LogSeverity::error, "could not open any audio stream: " + opened.status.reason);
        }

        // The poll loop runs regardless of the open outcome: it is the shell's
        // device-change detection (AD-12) and it keeps the spike diagnostics
        // (display/inset snapshots) alive even while no stream is open
        // (pollDeviceChange() is safe with no stream: "nothing to poll").
        pollLoop.reset (new SpikePollLoop (services, audioPort));
    }

    void shutdown() override
    {
        pollLoop.reset();

        audioPort.close();
        services.log (LogSeverity::info,
                      juce::String ("spike shut down after ")
                          + juce::String ((std::int64_t) audioPort.renderedSamplePosition())
                          + " rendered samples");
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
    class MainWindow final : public juce::DocumentWindow
    {
    public:
        explicit MainWindow (gc::core::io::IPlatformServicesPort& servicesIn)
            : DocumentWindow (juce::String (JUCE_APPLICATION_NAME_STRING),
                              juce::Desktop::getInstance().getDefaultLookAndFeel()
                                                          .findColour (backgroundColourId),
                              allButtons)
        {
            setUsingNativeTitleBar (false);
            setContentOwned (new SpikeComponent (servicesIn), true);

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
            getInstance()->systemRequestedQuit();
        }

    private:
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
    };

    AndroidPlatformServices services;
    AaudioAudioPort audioPort { services };
    gc::core::io::TestToneSource tone;
    std::unique_ptr<MainWindow> mainWindow;
    std::unique_ptr<SpikePollLoop> pollLoop;
};
} // namespace gc::shell::android

//==============================================================================
// This macro generates the createInstance hook JUCE's Android lifecycle
// machinery calls (juce_Messaging_android.cpp) when the activity resumes.
START_JUCE_APPLICATION (gc::shell::android::SpikeApplication)

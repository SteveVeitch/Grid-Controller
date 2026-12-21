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

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <string>

#include <juce_core/juce_core.h>

#include <objbase.h>
#include <timeapi.h>

#include <chrono>
#include <iostream>
#include <map>
#include <set>
#include <thread>
#include <utility>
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
#include "engine/Transport.h"
#include "export/MixdownExporter.h"
#include "project/AtomicFile.h"
#include "project/Importer.h"
#include "project/LibraryIndex.h"
#include "project/PackImporter.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "ui/MainView.h"
#include "ui/PadGrid.h"
#include "ui/ProgramEditor.h"
#include "ui/Sequencer.h"
#include "undo/DocCommands.h"
#include "WasapiAudioPort.h"
#include "WasapiCapturePort.h"
#include "WasapiOutputRouteSource.h"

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
        if (appDataOverride.isNotEmpty())
            return appDataOverride;
        return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("GridController")
                   .getFullPathName();
    }

    // The console smokes must never write the owner's app-scoped data (the
    // library index and blob store): the story-4 substrate smoke saves its
    // one-entry scratch index, which used to overwrite the UI shell's real
    // index on every plain launch (the Windows twin of the Android
    // story-4 smoke wipe fixed 2026-12-10). The smoke branch points the
    // services at a temp data directory instead; --ui keeps the real one.
    void setAppDataDirectoryOverride (juce::String directory) { appDataOverride = std::move (directory); }

private:
    juce::String appDataOverride;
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
    // services' app-data directory exactly as the controller places them in
    // real use — which for a console smoke is the private temp data directory
    // the caller installs (never the UI shell's real one; see the services'
    // override). Directory setup is shell-owned (the file port has no mkdir — AD-11).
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
        || ! controller.undo().push (std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 1000, 0, 85, -20)).ok)
        // Story 13: the level pre-state is kDefaultLevel (the doc's level home
        // moved from the literal 100; the committed level 85 renders the same
        // /1000 formula).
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
// Story 16a: the kit-pack ingress smoke — a synthesized pack tree (the F9
// layout: Expansion.xml + Cache.json + TagsCache.json + two .xpm programs +
// WAVs + a [Previews] folder + a pattern file), analysed loose and zipped as
// an .xpa, committed as ONE ImportPadKitCommand (undo/redo/record round
// trip), the re-import's idempotence, a mid-pack abort with no partial project
// state, and the v10-to-v11 bank-name migration. Returns false when any leg
// fails; every refusal logs a visible reason.
//==============================================================================
// Story 16 (CAP-13/AD-16): the export smoke — the shell's OWN path (the real
// PlainFsAdapter, an absolute destination): a one-bar arrangement exported as
// 24-bit/48 kHz (the header and the exact frame count), a 16-bit stems export
// into a chosen folder, the cancel gesture removing the partial file, and the
// named refusals. The cross-platform null test is the pinned export golden in
// tests/EngineScenario.h (gc_core_tests here, engine_tests on the Fold7).
//==============================================================================
bool runExportSmoke (gc::core::io::IPlatformServicesPort& services)
{
    using namespace gc::core::project;
    using namespace gc::core::undo;
    gc::shell::windows::PlainFsAdapter fs;

    if (! juce::File (ProjectController::libraryStoreDirectoryFor (services)).createDirectory().wasOk())
    {
        services.log (gc::core::io::LogSeverity::error, "export smoke: could not create the store directory");
        return false;
    }

    const auto smokeDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("GridControllerStory16ExportSmoke");
    smokeDir.deleteRecursively();
    if (! smokeDir.createDirectory().wasOk())
    {
        services.log (gc::core::io::LogSeverity::error, "export smoke: could not create the smoke directory");
        return false;
    }

    const auto wavBytes = makeWavBytes (1, (int) gc::core::kDefaultSampleRateHz, 24000);
    const auto sampleFile = smokeDir.getChildFile ("export-source.wav");
    if (! writeAtomically (fs, sampleFile.getFullPathName(), wavBytes.data(), wavBytes.size()).ok)
    {
        services.log (gc::core::io::LogSeverity::error, "export smoke: could not write the synthesized source");
        return false;
    }

    LibraryIndex index;
    Importer importer (fs, fs, ProjectController::libraryStoreDirectoryFor (services));
    Importer::Result imported;
    if (auto status = importer.import (sampleFile.getFullPathName(), "export smoke one-shot", index, imported); ! status.ok)
    {
        services.log (gc::core::io::LogSeverity::error, "export smoke: the import failed: " + status.reason);
        return false;
    }

    ProjectController controller (fs, services);
    if (! controller.create (smokeDir.getChildFile ("export-project.gcp").getFullPathName()).ok)
    {
        services.log (gc::core::io::LogSeverity::error, "export smoke: the project refused to create");
        return false;
    }

    const auto push = [&] (std::unique_ptr<UndoCommand> command) -> bool
    {
        const auto status = controller.undo().push (std::move (command));
        if (! status.ok)
            services.log (gc::core::io::LogSeverity::error, "export smoke: a doc command refused: " + status.reason);
        return status.ok;
    };

    Track kick;
    kick.id = 1;
    kick.name = "Kick";
    PadProgram program;
    program.bank = 0;
    program.pad = 0;
    program.outputTrackId = 1;
    PadLayer layer;
    layer.hashHex = imported.hashHex;
    program.layers.push_back (layer);
    PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 0;
    step.on = 1;
    step.velocity = 120;

    bool ok = push (std::make_unique<AddTrackCommand> (kick))
              && push (std::make_unique<AddAssetCommand> (AssetRef { imported.hashHex }))
              && push (std::make_unique<SetPadProgramCommand> (0, 0, SetPadProgramCommand::Slot {},
                                                               SetPadProgramCommand::Slot { true, program }))
              && push (std::make_unique<SetStepCommand> (0, 0, 0, SetStepCommand::Slot {},
                                                         SetStepCommand::Slot { true, step }))
              && push (std::make_unique<AddClipCommand> (1, "Clip 1"));
    if (! ok || controller.doc().clips.empty())
    {
        services.log (gc::core::io::LogSeverity::error, "export smoke: could not build the arrangement");
        return false;
    }
    SetSpanCommand::SpanSlot span;
    span.present = true;
    span.span.clipId = controller.doc().clips.back().id;
    span.span.startBar = 0;
    span.span.endBar = 1;
    if (! push (std::make_unique<SetSpanCommand> (SetSpanCommand::SpanSlot {}, span)))
        return false;

    const auto runToEnd = [&] (gc::core::mixdown::MixdownExporter& exporter) {
        gc::core::mixdown::ExportProgress progress;
        for (int guard = 0; guard < 100000; ++guard)
            if (exporter.renderChunk (gc::core::kExportChunkFrames, progress))
                return exporter.result().ok;
        return false;
    };

    // ---- the mix (24-bit, 48 kHz) ----
    const auto mixPath = smokeDir.getChildFile ("mix.wav").getFullPathName();
    gc::core::mixdown::ExportRequest mixRequest;
    {
        gc::core::mixdown::MixdownExporter exporter (controller, fs, services);
        if (! exporter.begin (mixRequest, mixPath, {}).ok || ! runToEnd (exporter))
        {
            services.log (gc::core::io::LogSeverity::error, "export smoke: the mix export failed: " + exporter.result().reason);
            return false;
        }
    }
    const auto mixBytesSize = juce::File (mixPath).getSize();
    const int totalBars = 1 + (int) gc::core::kExportTailBars;
    const std::int64_t expectedFrames = (std::int64_t) totalBars
                                        * gc::core::engine::Transport::barLengthSamples ((int) gc::core::kDefaultSampleRateHz,
                                                                                         120000);
    if ((std::int64_t) mixBytesSize != 44 + expectedFrames * 6)
    {
        services.log (gc::core::io::LogSeverity::error,
                      "export smoke: the mix file is " + juce::String ((juce::int64) mixBytesSize) + " bytes, expected "
                          + juce::String ((juce::int64) (44 + expectedFrames * 6)));
        return false;
    }
    services.log (gc::core::io::LogSeverity::info,
                  "export smoke: the mix is 24-bit/48 kHz, " + juce::String ((juce::int64) expectedFrames)
                      + " frames (bar 0 to the arrangement's end + " + juce::String ((int) gc::core::kExportTailBars)
                      + "-bar tail)");

    // ---- the stems (16-bit, 44.1 kHz) into the chosen folder ----
    const auto stemsDir = smokeDir.getChildFile ("stems");
    if (! stemsDir.createDirectory().wasOk())
    {
        services.log (gc::core::io::LogSeverity::error, "export smoke: could not create the stems folder");
        return false;
    }
    gc::core::mixdown::ExportRequest stemRequest;
    stemRequest.stems = true;
    stemRequest.bitDepth = gc::core::kExportBitDepth16;
    stemRequest.sampleRateHz = gc::core::kExportRate44100;
    {
        gc::core::mixdown::MixdownExporter exporter (controller, fs, services);
        if (! exporter.begin (stemRequest, {}, stemsDir.getFullPathName()).ok || ! runToEnd (exporter))
        {
            services.log (gc::core::io::LogSeverity::error, "export smoke: the stems export failed: " + exporter.result().reason);
            return false;
        }
        if (exporter.filesWritten() != 1)
        {
            services.log (gc::core::io::LogSeverity::error, "export smoke: expected one stem file, got "
                                                               + juce::String (exporter.filesWritten()));
            return false;
        }
    }
    services.log (gc::core::io::LogSeverity::info, "export smoke: the stems landed (one track, 16-bit/44.1 kHz)");

    // ---- cancel removes the partial file ----
    const auto cancelPath = smokeDir.getChildFile ("cancel.wav").getFullPathName();
    {
        gc::core::mixdown::MixdownExporter exporter (controller, fs, services);
        if (! exporter.begin (mixRequest, cancelPath, {}).ok)
            return false;
        gc::core::mixdown::ExportProgress progress;
        juce::ignoreUnused (exporter.renderChunk (gc::core::kExportChunkFrames, progress));
        exporter.cancel();
        if (juce::File (cancelPath).existsAsFile())
        {
            services.log (gc::core::io::LogSeverity::error, "export smoke: cancel left the partial file behind");
            return false;
        }
    }
    services.log (gc::core::io::LogSeverity::info, "export smoke: cancel removed the partial output");

    // ---- the named refusals ----
    ProjectController empty (fs, services);
    if (! empty.create (smokeDir.getChildFile ("empty-project.gcp").getFullPathName()).ok)
        return false;
    {
        gc::core::mixdown::MixdownExporter exporter (empty, fs, services);
        const auto status = exporter.begin (mixRequest, smokeDir.getChildFile ("nothing.wav").getFullPathName(), {});
        if (status.ok || ! status.reason.contains ("nothing arranged"))
        {
            services.log (gc::core::io::LogSeverity::error, "export smoke: the empty arrangement was not refused");
            return false;
        }
    }
    {
        gc::core::mixdown::MixdownExporter exporter (controller, fs, services);
        gc::core::mixdown::ExportRequest bad;
        bad.bitDepth = 32;
        const auto status = exporter.begin (bad, smokeDir.getChildFile ("bad.wav").getFullPathName(), {});
        if (status.ok || ! status.reason.contains ("16 or 24"))
        {
            services.log (gc::core::io::LogSeverity::error, "export smoke: the bad format was not refused");
            return false;
        }
    }
    services.log (gc::core::io::LogSeverity::info, "export smoke: the refusals name their reasons");

    services.log (gc::core::io::LogSeverity::info, "export smoke: all legs green");
    return true;
}

bool runPackSmoke (gc::core::io::IPlatformServicesPort& services){
    using namespace gc::core;
    using namespace gc::core::project;
    using namespace gc::core::undo;
    gc::shell::windows::PlainFsAdapter fs;

    if (! juce::File (gc::core::project::ProjectController::libraryStoreDirectoryFor (services)).createDirectory().wasOk())
    {
        services.log (LogSeverity::error, "pack smoke: could not create the store directory");
        return false;
    }

    const auto smokeDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                              .getChildFile ("GridControllerStory16aPackSmoke");
    smokeDir.deleteRecursively();
    if (! smokeDir.createDirectory().wasOk())
    {
        services.log (LogSeverity::error, "pack smoke: could not create the smoke directory");
        return false;
    }

    // ---- the synthesized pack tree ----
    const auto packDir = smokeDir.getChildFile ("pack");
    const auto previewsDir = packDir.getChildFile ("[Previews]");
    if (! packDir.createDirectory().wasOk() || ! previewsDir.createDirectory().wasOk())
    {
        services.log (LogSeverity::error, "pack smoke: could not create the pack tree");
        return false;
    }

    const juce::StringArray wavNames { "Kick One.WAV", "Snare One.WAV", "Hat One.WAV",
                                       "Clap One.WAV", "Tom One.WAV" };
    // Five DISTINCT one-shots (a shared byte-image would hash to one blob and
    // the per-sample assertions would degenerate).
    std::vector<std::vector<char>> wavBytes;
    for (int length : { 4800, 5400, 6000, 6600, 7200 })
        wavBytes.push_back (makeWavBytes (1, (int) kDefaultSampleRateHz, (int) length));
    for (std::size_t w = 0; w < wavNames.size(); ++w)
        if (! writeAtomically (fs, packDir.getChildFile (wavNames[(int) w]).getFullPathName(), wavBytes[w].data(), (int) wavBytes[w].size()).ok)
        {
            services.log (LogSeverity::error, "pack smoke: could not write the pack's samples");
            return false;
        }
    if (! writeAtomically (fs, previewsDir.getChildFile ("Preview One.WAV").getFullPathName(),
                           wavBytes[0].data(), wavBytes[0].size()).ok)
    {
        services.log (LogSeverity::error, "pack smoke: could not write the preview");
        return false;
    }
    if (! writeAtomically (fs, packDir.getChildFile ("Alpha Kit.mpcpattern").getFullPathName(),
                           "pattern").ok)
    {
        services.log (LogSeverity::error, "pack smoke: could not write the pattern file");
        return false;
    }

    if (! writeAtomically (fs, packDir.getChildFile ("Expansion.xml").getFullPathName(),
                           "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                           "<expansion version=\"2.0.0.0\"><identifier>com.smoke.pack</identifier>"
                           "<title>Smoke Pack</title><type>drum</type></expansion>").ok)
    {
        services.log (LogSeverity::error, "pack smoke: could not write Expansion.xml");
        return false;
    }
    if (! writeAtomically (fs, packDir.getChildFile ("Cache.json").getFullPathName(),
                           "{ \"value0\": { \"version\": 2, \"programs\": [ \"Alpha Kit.xpm\", \"Beta Kit.xpm\" ], "
                           "\"samples\": [ \"Kick One.WAV\", \"Snare One.WAV\", \"Hat One.WAV\", "
                           "\"Clap One.WAV\", \"Tom One.WAV\" ] } }").ok)
    {
        services.log (LogSeverity::error, "pack smoke: could not write Cache.json");
        return false;
    }
    if (! writeAtomically (fs, packDir.getChildFile ("TagsCache.json").getFullPathName(),
                           "{ \"value0\": { \"items\": ["
                           "{ \"type\": 0, \"name\": \"Kick One\", \"fileName\": \"Kick One.WAV\","
                           "  \"tags\": { \"value0\": [], \"value1\": [], \"value2\": [],"
                           "             \"value3\": [\"Drum\"], \"value4\": [\"Smoke\"], \"value5\": [] } },"
                           "{ \"type\": 0, \"name\": \"Snare One\", \"fileName\": \"Snare One.WAV\","
                           "  \"tags\": { \"value0\": [], \"value1\": [], \"value2\": [],"
                           "             \"value3\": [\"Drum\"], \"value4\": [\"Smoke\"], \"value5\": [\"Snr\"] } }"
                           "] } }").ok)
    {
        services.log (LogSeverity::error, "pack smoke: could not write TagsCache.json");
        return false;
    }

    // Kit Alpha: instruments 1..3 on bank 0 (pads 0..2, two layers on pad 0),
    // TuneFine + SimultTarget + an out-of-range MuteGroup — the stated counts.
    if (! writeAtomically (fs, packDir.getChildFile ("Alpha Kit.xpm").getFullPathName(),
                           "<?xml version=\"1.0\"?>\n"
                           "<MPCVObject>\n  <Program type=\"Drum\">\n    <ProgramName>Alpha Kit</ProgramName>\n"
                           "    <Instrument number=\"1\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>\n"
                           "      <Layers>\n"
                           "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
                           "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                           "<SampleStart>0</SampleStart><SampleEnd>0</SampleEnd><LoopStart>0</LoopStart><LoopEnd>0</LoopEnd>"
                           "<SampleName>Kick One</SampleName></Layer>\n"
                           "        <Layer number=\"2\"><Active>True</Active><Volume>0.800000</Volume><Pan>0.400000</Pan>"
                           "<TuneCoarse>2</TuneCoarse><TuneFine>12</TuneFine><VelStart>64</VelStart><VelEnd>127</VelEnd>"
                           "<SampleStart>0</SampleStart><SampleEnd>0</SampleEnd><LoopStart>0</LoopStart><LoopEnd>0</LoopEnd>"
                           "<SampleName>Snare One</SampleName></Layer>\n"
                           "      </Layers>\n"
                           "    </Instrument>\n"
                           "    <Instrument number=\"2\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>"
                           "<SimultTarget1>5</SimultTarget1>\n"
                           "      <Layers>\n"
                           "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
                           "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                           "<SampleName>Snare One</SampleName></Layer>\n"
                           "      </Layers>\n"
                           "    </Instrument>\n"
                           "    <Instrument number=\"3\">\n      <MuteGroup>9</MuteGroup><Polyphony>1</Polyphony>\n"
                           "      <Layers>\n"
                           "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
                           "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                           "<SampleName>Hat One</SampleName></Layer>\n"
                           "      </Layers>\n"
                           "    </Instrument>\n"
                           "  </Program>\n</MPCVObject>").ok)
    {
        services.log (LogSeverity::error, "pack smoke: could not write the Alpha program");
        return false;
    }

    // Kit Beta: a >32-char ProgramName (the truncation is stated) and its ONLY
    // populated instrument on slot 17 — the >16 spill onto a consecutive bank.
    if (! writeAtomically (fs, packDir.getChildFile ("Beta Kit.xpm").getFullPathName(),
                           "<?xml version=\"1.0\"?>\n"
                           "<MPCVObject>\n  <Program type=\"Drum\">\n"
                           "    <ProgramName>Beta Kit With A Deliberately Overlong Program Name</ProgramName>\n"
                           "    <Instrument number=\"17\">\n      <MuteGroup>0</MuteGroup><Polyphony>1</Polyphony>\n"
                           "      <Layers>\n"
                           "        <Layer number=\"1\"><Active>True</Active><Volume>1.000000</Volume><Pan>0.500000</Pan>"
                           "<TuneCoarse>0</TuneCoarse><TuneFine>0</TuneFine><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                           "<SampleName>Tom One</SampleName></Layer>\n"
                           "      </Layers>\n"
                           "    </Instrument>\n"
                           "  </Program>\n</MPCVObject>").ok)
    {
        services.log (LogSeverity::error, "pack smoke: could not write the Beta program");
        return false;
    }

    // ---- the loose-folder analysis ----
    LibraryIndex index;
    Importer importer (fs, fs, ProjectController::libraryStoreDirectoryFor (services));
    PackImporter pack (fs, importer);

    PackImporter::Analysis analysis;
    juce::String reason;
    if (! pack.analyze (packDir.getFullPathName(), analysis, reason).ok)
    {
        services.log (LogSeverity::error, "pack smoke: the loose analysis was refused: " + reason);
        return false;
    }
    if (analysis.packTitle != "Smoke Pack"
        || analysis.kits.size() != 2
        || analysis.kits[0].programName != "Alpha Kit" || analysis.kits[0].banksNeeded != 1
        || analysis.kits[0].pads.size() != 3
        || analysis.kits[0].pads[0].layers.size() != 2
        || analysis.kits[0].pads[1].pad != 1
        || analysis.kits[1].programName != "Beta Kit With A Deliberately Overlong Program Name"
        || analysis.kits[1].banksNeeded != 2
        || analysis.wavFiles.size() != 5)
    {
        services.log (LogSeverity::error, "pack smoke: the loose analysis does not match the pack");
        return false;
    }
    if (analysis.wavFiles.contains ("Preview One.WAV"))
    {
        services.log (LogSeverity::error, "pack smoke: [Previews] was enumerated (never imported, D2)");
        return false;
    }
    if (! analysis.recognizedPatterns.contains ("Alpha Kit.mpcpattern"))
    {
        services.log (LogSeverity::error, "pack smoke: the .mpcpattern file was not recognized (F4)");
        return false;
    }
    bool hasTuneFine = false, hasSimult = false, hasMuteClamp = false;
    for (const auto& kind : analysis.kits[0].unsupported)
    {
        if (kind.kind.startsWith ("TuneFine") && kind.count == 1) hasTuneFine = true;
        if (kind.kind.startsWith ("Simultaneous") && kind.count == 1) hasSimult = true;
        if (kind.kind.startsWith ("MuteGroup") && kind.count == 1) hasMuteClamp = true;
    }
    if (! hasTuneFine || ! hasSimult || ! hasMuteClamp)
    {
        services.log (LogSeverity::error, "pack smoke: the unsupported-field counts are missing (D4: never silent)");
        return false;
    }
    if (analysis.kits[0].pads[0].layers[0].level != 1000
        || analysis.kits[0].pads[0].layers[1].level != 800
        || analysis.kits[0].pads[0].layers[1].tune != 2
        || analysis.kits[0].pads[0].layers[1].bandLow != 64
        || analysis.kits[0].pads[2].layers[0].chokeGroup != 8)
    {
        services.log (LogSeverity::error, "pack smoke: the D4 field mapping is wrong");
        return false;
    }
    services.log (LogSeverity::info, "pack smoke: the loose analysis matches the pack (2 kits, 5 samples, [Previews] skipped, "
                                     "pattern recognized, unsupported fields counted, D4 mapping verified)");

    // ---- the commit + the ONE composite command (a fresh doc) ----
    ProjectDoc doc;
    UndoStack stack (doc);
    std::array<juce::String, kPadBanks> namesBefore {};
    const auto targetBanks = PackImporter::freeBanksLowestFirst (doc);
    if (targetBanks.size() != kPadBanks || targetBanks.front() != 0)
    {
        services.log (LogSeverity::error, "pack smoke: the free-bank targeting is wrong on a fresh doc");
        return false;
    }

    PackImporter::Commit commit;
    if (! pack.commit (analysis, { targetBanks[0], targetBanks[1] }, index, commit, reason).ok)
    {
        services.log (LogSeverity::error, "pack smoke: the commit was refused: " + reason);
        return false;
    }
    if (commit.kitsImported != 2 || commit.banksTargeted != 3 || commit.wavsImported != 5
        || commit.programs.size() != 4 || commit.nameTruncations != 1)
    {
        services.log (LogSeverity::error, juce::String ("pack smoke: the commit summary does not match (kits=") + juce::String (commit.kitsImported) + " banks=" + juce::String (commit.banksTargeted) + " wavs=" + juce::String (commit.wavsImported) + " reused=" + juce::String (commit.wavsReused) + " slots=" + juce::String ((int) commit.programs.size()) + " trunc=" + juce::String (commit.nameTruncations) + ")");
        return false;
    }
    // The index: 5 entries, each named from the .xpm SampleName, tagged with
    // the pack title + the TagsCache tags (D3/D7).
    if (index.size() != 5)
    {
        services.log (LogSeverity::error, "pack smoke: the index does not hold one entry per sample");
        return false;
    }
    if (index.nameFor (commit.programs[0].layers[0].hashHex) != "Kick One")
    {
        services.log (LogSeverity::error, "pack smoke: the sample display name did not come from the .xpm SampleName");
        return false;
    }
    const auto kickEntryTags = [&] { for (const auto& e : index.entries()) if (e.hashHex == commit.programs[0].layers[0].hashHex) return e.tags; return juce::StringArray(); }();
    if (! kickEntryTags.contains ("Smoke Pack") || ! kickEntryTags.contains ("Drum") || ! kickEntryTags.contains ("Smoke"))
    {
        services.log (LogSeverity::error, "pack smoke: the pack title + TagsCache tags did not land (D7)");
        return false;
    }

    // ONE composite command: auto-adds the assets, replaces the slots, sets
    // the bank names (D6).
    std::vector<ImportPadKitCommand::Slot> slots;
    for (const auto& program : commit.programs)
    {
        ImportPadKitCommand::Slot slot;
        slot.bank = program.bank;
        slot.pad = program.pad;
        slot.afterPresent = true;
        slot.after = program;
        slots.push_back (slot);
    }
    std::array<juce::String, kPadBanks> namesAfter {};
    for (std::size_t i = 0; i < commit.banksNamed.size() && i < commit.bankNames.size(); ++i)
        namesAfter[(std::size_t) commit.banksNamed[i]] = commit.bankNames[i];
    if (namesAfter[0] != "Alpha Kit"
        || namesAfter[1] != juce::String ("Beta Kit With A Deliberately Overlong Program Name").substring (0, 32))
    {
        services.log (LogSeverity::error, "pack smoke: the bank display names do not match the kits (the truncation stated)");
        return false;
    }

    const ProjectDoc preImportDoc = doc;
    if (! stack.push (std::make_unique<ImportPadKitCommand> (commit.assets, slots, namesBefore, namesAfter)).ok)
    {
        services.log (LogSeverity::error, "pack smoke: the composite import command was refused");
        return false;
    }
    if ((int) doc.pads.size() != 4 || doc.bankNames[0] != "Alpha Kit" || (int) doc.assets.size() != 5)
    {
        services.log (LogSeverity::error, "pack smoke: the composite command did not land the pack");
        return false;
    }
    services.log (LogSeverity::info, "pack smoke: the pack landed as ONE undoable command (4 slots, 3 named banks, 5 assets)");

    // Undo restores the exact pre-import state in one step; redo re-applies.
    if (auto u = stack.undo(); ! u.ok)
    {
        services.log (LogSeverity::error, "pack smoke: the one-step undo was refused: " + u.reason);
        return false;
    }
    if (! (doc == preImportDoc))
    {
        juce::String dump;
        for (int b = 0; b < gc::core::kPadBanks; ++b)
            dump << juce::String ("[") << b << ":" << (int) doc.bankNames[(std::size_t) b].length() << "]";
        services.log (LogSeverity::error, juce::String ("pack smoke: the undo restored a different doc (pads=") + juce::String ((int) doc.pads.size()) + juce::String (" assets=") + juce::String ((int) doc.assets.size()) + juce::String (" names=") + dump + juce::String (")"));
        return false;
    }
    if (! stack.redo().ok || (int) doc.pads.size() != 4 || doc.bankNames[0] != "Alpha Kit")
    {
        services.log (LogSeverity::error, "pack smoke: the redo did not re-apply the pack");
        return false;
    }
    // The second undo removes exactly the assets the forward added.
    if (auto u2 = stack.undo(); ! u2.ok)
    {
        services.log (LogSeverity::error, "pack smoke: the second undo was refused: " + u2.reason);
        return false;
    }
    if (! (doc == preImportDoc) || ! doc.assets.empty())
    {
        services.log (LogSeverity::error, "pack smoke: the undo did not remove the pack's added assets");
        return false;
    }
    if (! stack.redo().ok)
    {
        services.log (LogSeverity::error, "pack smoke: the redo after the asset check was refused");
        return false;
    }
    services.log (LogSeverity::info, "pack smoke: undo/redo restore the exact pre/post state in one step (assets included)");

    // ---- the re-import's idempotence (same pack, same hashes, no dupes) ----
    PackImporter::Commit recommit;
    if (! pack.commit (analysis, { targetBanks[0], targetBanks[1] }, index, recommit, reason).ok
        || recommit.wavsReused != 5 || recommit.wavsImported != 0
        || index.size() != 5)
    {
        services.log (LogSeverity::error, "pack smoke: the re-import was not idempotent (one blob + one entry per sample)");
        return false;
    }
    // A re-applied import whose slots already hold the pack is an identity —
    // refused, never a no-op undo entry.
    if (stack.push (std::make_unique<ImportPadKitCommand> (recommit.assets, slots, namesAfter, namesAfter)).ok)
    {
        services.log (LogSeverity::error, "pack smoke: an identity re-import was not refused (a no-op is not a command)");
        return false;
    }
    services.log (LogSeverity::info, "pack smoke: the re-import reused every blob and entry; the identity re-apply is refused");

    // ---- the .xpa zip leg (the same pack, the port-backed zip path) ----
    {
        const auto xpaFile = smokeDir.getChildFile ("Smoke Pack.xpa");
        {
            juce::FileOutputStream out (xpaFile);
            if (! out.openedOk())
            {
                services.log (LogSeverity::error, "pack smoke: could not open the .xpa for writing");
                return false;
            }
            out.setPosition (0);
            out.truncate();
            juce::ZipFile::Builder builder;
            builder.addFile (packDir.getChildFile ("Expansion.xml"), 0, "Expansion.xml");
            builder.addFile (packDir.getChildFile ("Cache.json"), 0, "Cache.json");
            builder.addFile (packDir.getChildFile ("TagsCache.json"), 0, "TagsCache.json");
            builder.addFile (packDir.getChildFile ("Alpha Kit.xpm"), 0, "Alpha Kit.xpm");
            builder.addFile (packDir.getChildFile ("Beta Kit.xpm"), 0, "Beta Kit.xpm");
            builder.addFile (packDir.getChildFile ("Alpha Kit.mpcpattern"), 0, "Alpha Kit.mpcpattern");
            for (const auto& name : wavNames)
                builder.addFile (packDir.getChildFile (name), 0, name);
            
            double progress = 0.0;
            out.flush();
            if (! builder.writeToStream (out, &progress))
            {
                services.log (LogSeverity::error, "pack smoke: the .xpa could not be written");
                return false;
            }
        }

        PackImporter::Analysis xpaAnalysis;
        if (! pack.analyze (xpaFile.getFullPathName(), xpaAnalysis, reason).ok)
        {
            services.log (LogSeverity::error, "pack smoke: the .xpa analysis was refused: " + reason);
            return false;
        }
        if (! xpaAnalysis.fromArchive || xpaAnalysis.packTitle != "Smoke Pack"
            || xpaAnalysis.kits.size() != 2 || xpaAnalysis.wavFiles.size() != 5
            || ! xpaAnalysis.recognizedPatterns.contains ("Alpha Kit.mpcpattern"))
        {
            services.log (LogSeverity::error, "pack smoke: the .xpa analysis does not match the loose layout");
            return false;
        }
        PackImporter::Commit xpaCommit;
        if (! pack.commit (xpaAnalysis, { targetBanks[2], targetBanks[3] }, index, xpaCommit, reason).ok
            || xpaCommit.kitsImported != 2 || xpaCommit.wavsReused != 5 || xpaCommit.wavsImported != 0)
        {
            services.log (LogSeverity::error, "pack smoke: the .xpa commit was refused or not idempotent");
            return false;
        }
        services.log (LogSeverity::info, "pack smoke: the .xpa zip pack landed identically (same blobs, same entries - D2/D3)");
    }

    // ---- the mid-pack abort (a malformed sample refuses, the command never
    // lands, the earlier entries stay) ----
    {
        const auto brokenPack = smokeDir.getChildFile ("broken-pack");
        brokenPack.deleteRecursively();
        if (! brokenPack.createDirectory().wasOk())
        {
            services.log (LogSeverity::error, "pack smoke: could not create the broken pack tree");
            return false;
        }
        const char* files[] = { "Expansion.xml", "Cache.json", "Alpha Kit.xpm" };
        for (const auto* name : files)
            packDir.getChildFile (name).copyFileTo (brokenPack.getChildFile (name));
        // The broken pack's own cache lists ONLY the Alpha program (the copy
        // exercise never depends on the inventory).
        juce::ignoreUnused (writeAtomically (fs, brokenPack.getChildFile ("Cache.json").getFullPathName(),
                                             juce::String ("{ \"value0\": { \"version\": 2, \"programs\": [ \"Alpha Kit.xpm\" ], "
                                                           "\"samples\": [ \"Kick One.WAV\", \"Snare One.WAV\" ] } }")));
        if (! writeAtomically (fs, brokenPack.getChildFile ("Kick One.WAV").getFullPathName(),
                               wavBytes[0].data(), wavBytes[0].size()).ok
            || ! writeAtomically (fs, brokenPack.getChildFile ("Snare One.WAV").getFullPathName(),
                                  "not a wav", 9).ok)
        {
            services.log (LogSeverity::error, "pack smoke: could not write the broken pack's samples");
            return false;
        }
        LibraryIndex brokenIndex;
        PackImporter::Analysis brokenAnalysis;
        if (! pack.analyze (brokenPack.getFullPathName(), brokenAnalysis, reason).ok)
        {
            services.log (LogSeverity::error, "pack smoke: the broken-pack analysis was refused: " + reason);
            return false;
        }
        const ProjectDoc beforeAbort = doc;
        PackImporter::Commit aborted;
        if (pack.commit (brokenAnalysis, { 0 }, brokenIndex, aborted, reason).ok || aborted.refusals.empty())
        {
            services.log (LogSeverity::error, "pack smoke: the mid-pack refusal was not reported");
            return false;
        }
        if (! (doc == beforeAbort))
        {
            services.log (LogSeverity::error, "pack smoke: the abort left partial project state (no partial state ever)");
            return false;
        }
        if (brokenIndex.size() != 1)
        {
            services.log (LogSeverity::error, "pack smoke: the abort did not keep the earlier imports (the hash-keyed idempotence)");
            return false;
        }
        if (! reason.contains ("wav-import"))
        {
            services.log (LogSeverity::error, "pack smoke: the abort summary does not name the file and stage");
            return false;
        }
        services.log (LogSeverity::info, "pack smoke: the mid-pack abort reported the refusal at the wav-import stage; "
                                              "the command never landed; the earlier entry stayed");
    }

    // ---- the container's v11 codec + the v10 migration ----
    {
        const auto v11Path = smokeDir.getChildFile ("bank-names.gcp").getFullPathName();
        if (! Container::save (fs, v11Path, doc, nullptr).ok)
        {
            services.log (LogSeverity::error, "pack smoke: the v11 save was refused");
            return false;
        }
        ProjectDoc reloaded;
        juce::String loadReason;
        if (! Container::load (fs, v11Path, reloaded, nullptr, loadReason).ok
            || ! (reloaded == doc))
        {
            services.log (LogSeverity::error, "pack smoke: the v11 container did not round-trip the bank names: " + loadReason);
            return false;
        }
        if (reloaded.bankNames[0] != "Alpha Kit")
        {
            services.log (LogSeverity::error, "pack smoke: the reloaded bank name does not match");
            return false;
        }

        // The v10 migration: strip the bank_names key, stamp format_version 10.
        juce::String fileText;
        {
            io::FileHandle handle = io::kInvalidFileHandle;
            std::vector<char> bytes;
            std::size_t got = 0;
            char chunk[8192];
            if (fs.open (v11Path, io::FileAccessMode::read, handle).ok)
            {
                for (;;)
                {
                    if (! fs.read (handle, chunk, sizeof (chunk), got).ok || got == 0)
                        break;
                    bytes.insert (bytes.end(), chunk, chunk + got);
                }
                juce::ignoreUnused (fs.close (handle));
            }
            fileText = juce::String::fromUTF8 (bytes.data(), (int) bytes.size());
        }
        const auto parsed = juce::JSON::parse (fileText);
        auto* object = parsed.getDynamicObject();
        if (object == nullptr)
        {
            services.log (LogSeverity::error, "pack smoke: the saved container did not parse for the v10 migration");
            return false;
        }
        object->setProperty ("format_version", 10);
        object->removeProperty ("bank_names");
        const auto v10Text = juce::JSON::toString (parsed, true);
        if (! writeAtomically (fs, v11Path, v10Text.toRawUTF8(), v10Text.getNumBytesAsUTF8()).ok)
        {
            services.log (LogSeverity::error, "pack smoke: the v10 file could not be written");
            return false;
        }
        ProjectDoc v10Loaded;
        if (! Container::load (fs, v11Path, v10Loaded, nullptr, loadReason).ok)
        {
            services.log (LogSeverity::error, "pack smoke: the v10 migration load was refused: " + loadReason);
            return false;
        }
        bool anyName = false;
        for (const auto& name : v10Loaded.bankNames)
            if (name.isNotEmpty())
                anyName = true;
        // The migrated doc is the post-import doc with EMPTY names (the
        // v10 reading) — content-identical apart from the names, so the next
        // save stamps 11 with the same everything else.
        ProjectDoc expectedV10 = doc;
        expectedV10.formatVersion = 10;
        for (auto& name : expectedV10.bankNames)
            name = juce::String();
        if (anyName || v10Loaded.formatVersion != 10 || ! (v10Loaded == expectedV10))
        {
            services.log (LogSeverity::error, "pack smoke: the v10 migration did not read empty names / the doc is not content-identical");
            return false;
        }
        services.log (LogSeverity::info, "pack smoke: a v10 file migrates to empty bank names (content identical); the next save stamps 11");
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
        || ! juce::File (gc::core::project::ProjectController::libraryStoreDirectoryFor (services)).createDirectory().wasOk()
        // Story 15: the stream cache directory — the shell owns directory
        // creation (the file port has no mkdir, the blob-store precedent).
        || ! juce::File (gc::core::project::ProjectController::libraryStoreDirectoryFor (services))
                 .getChildFile (gc::core::project::Importer::kStreamCacheDirName)
                 .createDirectory().wasOk())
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
            services.log (LogSeverity::error, "engine smoke: the normalise mint's peak is not at the -1 dBFS target");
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

        // 6b. Story 18 (AD-12/AD-21): the playback-only mode — one engine flag
        //     that closes the mic gate, disarms record, refuses performance
        //     ingress visibly and restores on clear (playback untouched).
        const auto waitForPlaybackOnly = [&] (bool expected, std::uint32_t generation) -> bool
        {
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                gc::core::engine::EngineTelemetryFrame frame;
                if (engine->readEngineTelemetry (frame) && frame.playbackOnly == expected
                    && frame.playbackOnlyGeneration >= generation)
                    return true;
                std::this_thread::sleep_for (std::chrono::milliseconds { 50 });
            }
            return false;
        };
        if (! engine->setPlaybackOnly (true).ok || ! waitForPlaybackOnly (true, 1))
        {
            services.log (LogSeverity::error, "engine smoke: the playback-only mode never reached the telemetry");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (! engine->readEngineTelemetry (gateFrame) || gateFrame.micCaptureAllowed)
        {
            services.log (LogSeverity::error, "engine smoke: the playback-only mode did not close the mic gate");
            audioPort.close();
            engine->stop();
            return false;
        }
        juce::ignoreUnused (engine->setRecordArm (true));
        std::this_thread::sleep_for (std::chrono::milliseconds { 200 });
        if (! engine->readEngineTelemetry (gateFrame) || gateFrame.recordArmed)
        {
            services.log (LogSeverity::error, "engine smoke: record arm was not refused under playback-only");
            audioPort.close();
            engine->stop();
            return false;
        }
        juce::ignoreUnused (engine->triggerSample (imported.hashHex, gc::core::kNoTrackId, 90, 1, 0));
        bool refused = false;
        for (int attempt = 0; attempt < 60 && ! refused; ++attempt)
        {
            gc::core::engine::RtTelemetryFrame hitFrame;
            if (engine->readRtTelemetry (hitFrame)
                && hitFrame.refusal.code == gc::core::engine::RefusalCode::performanceRefused)
                refused = true;
            else
                std::this_thread::sleep_for (std::chrono::milliseconds { 50 });
        }
        if (! refused)
        {
            services.log (LogSeverity::error, "engine smoke: a performance hit was not refused under playback-only");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (! engine->setPlaybackOnly (false).ok || ! waitForPlaybackOnly (false, 2)
            || ! engine->readEngineTelemetry (gateFrame) || ! gateFrame.micCaptureAllowed)
        {
            services.log (LogSeverity::error, "engine smoke: the playback-only mode did not restore cleanly");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: playback-only mode gated performance + mic, refused a pad hit with the count, "
                                             "and restored on clear (playback never restarted)");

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

    //==========================================================================
    // Story 12: the melodic leg (beside the story-11 legs). A synthetic
    // TWO-ZONE instrument via commands (the kind + zones through the ONE
    // SetPadProgramCommand), note triggers through the note-qualified
    // ingress, the zone select (key containment), the loop's sustain (the
    // held note outlives the one-shot's data), the 33rd note's refusal with
    // the numbers, and the digest re-seed leg (the undone program command
    // moves the feed's digest back). The pitch leg's exact-period evidence
    // lives in the deterministic EngineTests legs; here the leg proves the
    // plumbing live through telemetry.
    //==========================================================================
    {
        // 1. The two-zone melodic program on pad 3 (the sample is already a
        //    doc asset — the assignment⇔asset invariant covers zones).
        gc::core::project::PadProgram melodic;
        melodic.bank = 0;
        melodic.pad = 3;
        melodic.kind = gc::core::kPadProgramKindMelodic;
        gc::core::project::InstrumentZone lowZone;
        lowZone.hashHex = imported.hashHex;
        lowZone.keyLow = 48;    // C3 — the instrument's base key (the mapping's root)
        lowZone.keyHigh = 59;
        lowZone.bandLow = 1;
        lowZone.bandHigh = 127;
        gc::core::project::InstrumentZone highZone = lowZone;
        highZone.keyLow = 60;   // C4 — the second zone (a boundary at 59|60)
        highZone.keyHigh = 71;
        // The loop: stored-rate positions (the import is 48 kHz = the project
        // rate here, so the conversion is 1:1); loopStart 0.1 s, loopEnd 0.4 s.
        highZone.loopStart = 4800;
        highZone.loopEnd = 19200;
        melodic.zones.push_back (lowZone);
        melodic.zones.push_back (highZone);

        gc::core::engine::EngineTelemetryFrame melodicFrame;
        if (! engine->readEngineTelemetry (melodicFrame))
        {
            services.log (LogSeverity::error, "engine smoke: no engine telemetry for the melodic leg");
            audioPort.close();
            engine->stop();
            return false;
        }
        const auto melodicProgramStatus = engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                0, 3,
                gc::core::undo::SetPadProgramCommand::Slot {},
                gc::core::undo::SetPadProgramCommand::Slot { true, melodic }));
        if (! melodicProgramStatus.ok)
        {
            services.log (LogSeverity::error, juce::String ("engine smoke: the melodic leg's program command was refused: ")
                                                 + melodicProgramStatus.reason);
            audioPort.close();
            engine->stop();
            return false;
        }
        // The digest wait (the leg's real subject — the revision's absolute
        // value also moves with the redo side's clear, so the digest is the
        // honest watermark): pad 3's row reads kind melodic + 2 zones.
        const auto waitForDigest = [&] (int expectKind, int expectZones, gc::core::engine::EngineTelemetryFrame& frame)
        {
            for (int attempt = 0; attempt < 100; ++attempt)
            {
                if (engine->readEngineTelemetry (frame)
                    && frame.patternFeed.programDigest[3].kind == expectKind
                    && frame.patternFeed.programDigest[3].zoneCount == expectZones)
                    return true;
                std::this_thread::sleep_for (std::chrono::milliseconds { 50 });
            }
            return false;
        };
        if (! waitForDigest (gc::core::kPadProgramKindMelodic, 2, melodicFrame))
        {
            services.log (LogSeverity::error, "engine smoke: the melodic leg's program digest never reached the feed");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the two-zone melodic program landed (kind melodic, zones 1..2, the shared filter/env card)");

        // 2. The digest feed: pad 3's row reads kind melodic + 2 zones + the
        //    first zone's hash key (the mirrors' re-seed trigger).
        const auto& pad3Digest = melodicFrame.patternFeed.programDigest[3];
        if (pad3Digest.kind != gc::core::kPadProgramKindMelodic || pad3Digest.zoneCount != 2
            || pad3Digest.layerCount != 0 || pad3Digest.firstHashKey == 0)
        {
            services.log (LogSeverity::error, juce::String ("engine smoke: the digest feed's pad-3 row is wrong (kind ")
                                             + juce::String (pad3Digest.kind) + ", zones "
                                             + juce::String (pad3Digest.zoneCount) + ")");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the pattern feed's program digest carries pad 3 (melodic, 2 zones, the first hash's key)");

        // 3. A note hit on the LOOPED zone (note 62 inside 60..71): the voice
        //    starts and SUSTAINS past the one-shot's data end (the loop is
        //    the sustain — 1.2 s hold vs the 0.5 s sample).
        if (! engine->triggerPadNote (3, 62, captureTier, 0).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the melodic leg's note trigger was refused by the ingress port");
            audioPort.close();
            engine->stop();
            return false;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds { 1200 });
        gc::core::engine::RtTelemetryFrame melodicRt;
        if (! engine->readRtTelemetry (melodicRt) || melodicRt.activeVoices < 1
            || ! melodicRt.padActiveMask.test (3))
        {
            services.log (LogSeverity::error, "engine smoke: the held note's loop did not sustain the voice (the one-shot's data ended it)");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the held note loops (the voice sustains past the data's end; the INSTRUMENT pad lights in the playing mask)");

        // 4. The note-off: the shared amp envelope releases; the voice ends.
        if (! engine->releasePadNote (3, 62).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the note release was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        std::this_thread::sleep_for (std::chrono::milliseconds { 400 });
        if (engine->readRtTelemetry (melodicRt) && melodicRt.activeVoices != 0)
        {
            services.log (LogSeverity::error, "engine smoke: the note release never ended the voice");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the note release ended the voice (the shared amp envelope released it)");

        // 5. The 32-polyphony refusal: 32 distinct notes (one voice per
        //    sounding note) then the 33rd IMMEDIATELY — the whole batch rides
        //    the ingress ring while all 32 voices are active (the no-loop
        //    zone's one-shots live 0.5 s; the drain is buffer-fast). The 33rd
        //    refuses with the numbers; the other 32 are unaffected.
        for (int note = 48; note < 80; ++note)
            juce::ignoreUnused (engine->triggerPadNote (3, note, captureTier, 0));
        juce::ignoreUnused (engine->triggerPadNote (3, 100, captureTier, 0));   // the 33rd
        std::this_thread::sleep_for (std::chrono::milliseconds { 300 });
        if (! engine->readRtTelemetry (melodicRt)
            || melodicRt.refusal.code != gc::core::engine::RefusalCode::voiceBudgetExhausted
            || melodicRt.refusal.numberB != gc::core::kMaxVoicesPerProgram
            || melodicRt.activeVoices < 20)
        {
            services.log (LogSeverity::error, juce::String ("engine smoke: the 33rd note did not refuse with the numbers (voices ")
                                             + juce::String (engine->readRtTelemetry (melodicRt) ? melodicRt.activeVoices : -1)
                                             + ", refusal code "
                                             + juce::String ((int) melodicRt.refusal.code)
                                             + ", pad numberB "
                                             + juce::String ((int) melodicRt.refusal.numberB) + ")");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, juce::String ("engine smoke: the 33rd note refused with the numbers (the pad's refusal frame names ")
                                             + juce::String ((int) melodicRt.refusal.numberB)
                                             + " voices at the 32-per-program ceiling; the looping notes sustain)");

        // 6. The teardown: release every held note (the voices end), undo the
        //    melodic program (the digest row returns to the empty drum state
        //    — the re-seed trigger the shells observe).
        for (int note = 48; note < 101; ++note)
            juce::ignoreUnused (engine->releasePadNote (3, note));
        if (! engine->undoLastDocCommand().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the melodic leg's undo op was refused");
            audioPort.close();
            engine->stop();
            return false;
        }
        if (! waitForDigest (gc::core::kPadProgramKindDrum, 0, melodicFrame))
        {
            services.log (LogSeverity::error, "engine smoke: the undone program's digest did not revert (the re-seed trigger never fired)");
            audioPort.close();
            engine->stop();
            return false;
        }
        services.log (LogSeverity::info, "engine smoke: the undone melodic program's digest reverted (the shells' mirror re-seed trigger - the story-10 ledger item settles)");
    }

    //==========================================================================
    // Story 14: the clips and arrangement capture leg (CAP-10) — the capture
    // snapshot (the routed pad + its authored step frozen into "Clip 1"), the
    // launch/stop at the bar boundary (queued → playing → the base rows), the
    // armed capture's commit (ONE undoable command, bar-aligned spans) and
    // the undo's exact restore.
    //==========================================================================
    {
        gc::core::engine::EngineTelemetryFrame frame;
        const auto fail14 = [&] (const char* what)
        {
            services.log (LogSeverity::error, juce::String ("engine smoke: ") + what);
            audioPort.close();
            engine->stop();
            return false;
        };
        const auto waitUntil14 = [&] (auto&& predicate, int timeoutMs = 4500)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds { timeoutMs };
            for (;;)
            {
                if (predicate())
                    return true;
                if (std::chrono::steady_clock::now() > deadline)
                    return false;
                sleepMs (100);
            }
        };

        // Route pad 0/0 (the smoke's one-layer program) to the Kick track and
        // author one step at slot 0 — the capture snapshots the routed pads'
        // current rows (D1/D9).
        auto masterProgram = gc::core::project::migrateLegacyPadProgram (0, 0, imported.hashHex);
        auto routedProgram = masterProgram;
        routedProgram.outputTrackId = 1;
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                0, 0,
                gc::core::undo::SetPadProgramCommand::Slot { true, masterProgram },
                gc::core::undo::SetPadProgramCommand::Slot { true, routedProgram })).ok)
            return fail14 ("the story-14 leg's routing command was refused");
        gc::core::project::PatternStep authored;
        authored.bank = 0;
        authored.pad = 0;
        authored.step = 0;
        authored.on = 1;
        authored.velocity = 100;
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
                0, 0, 0,
                gc::core::undo::SetStepCommand::Slot {},
                gc::core::undo::SetStepCommand::Slot { true, authored })).ok)
            return fail14 ("the story-14 leg's step command was refused");

        // The capture: ONE AddClipCommand (the auto-name "Clip 1", the max+1
        // id allocator). The session feed shows the clip in the track's row
        // (the engine thread applies asynchronously — the wait is the feed's
        // acknowledgement, never a fixed sleep).
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::AddClipCommand> ((std::int64_t) 1, juce::String ("Clip 1"))).ok)
            return fail14 ("the story-14 leg's clip capture was refused");
        std::int64_t clipId = 0;
        const auto clipAppeared = [&] (gc::core::engine::EngineTelemetryFrame& f)
        {
            return engine->readEngineTelemetry (f) && f.sessionFeed.trackCount > 0
                       && f.sessionFeed.tracks[0].slots[0].clipId != 0
                       && juce::String::fromUTF8 (f.sessionFeed.tracks[0].slots[0].name) == "Clip 1"
                       && f.sessionFeed.tracks[0].slots[0].lengthBars == 1;
        };
        if (! waitUntil14 ([&] { return clipAppeared (frame); }))
            return fail14 ("the story-14 leg's captured clip did not appear in the session feed");
        clipId = frame.sessionFeed.tracks[0].slots[0].clipId;
        services.log (LogSeverity::info, juce::String ("engine smoke: the capture froze 'Clip 1' (id ")
                                             + juce::String ((juce::int64) clipId) + ", the routed pad + its authored step)");

        // Play from the top; the launch queues and applies at the next bar
        // boundary (the playing outline; the queued outline showed the wait).
        if (! engine->transportLocate (0).ok || ! engine->transportPlay().ok)
            return fail14 ("the story-14 leg's play was refused");
        if (! engine->setClipState (1, clipId).ok)
            return fail14 ("the story-14 leg's launch was refused");
        const auto slotPlaying = [&] (gc::core::engine::EngineTelemetryFrame& f)
        {
            return engine->readEngineTelemetry (f) && f.sessionFeed.trackCount > 0
                       && f.sessionFeed.tracks[0].activeClipId == clipId
                       && f.sessionFeed.tracks[0].slots[0].state == 2;
        };
        if (! waitUntil14 ([&] { return slotPlaying (frame); }))
            return fail14 ("the launch never reached the playing outline at a bar boundary");
        services.log (LogSeverity::info, "engine smoke: the launch applied at the bar boundary (the slot reads playing)");

        // The stop: queued → back to the base rows (D9).
        if (! engine->setClipState (1, 0).ok)
            return fail14 ("the story-14 leg's stop was refused");
        const auto slotStopped = [&] (gc::core::engine::EngineTelemetryFrame& f)
        {
            return engine->readEngineTelemetry (f) && f.sessionFeed.trackCount > 0
                       && f.sessionFeed.tracks[0].activeClipId == 0
                       && f.sessionFeed.tracks[0].slots[0].state == 0;
        };
        if (! waitUntil14 ([&] { return slotStopped (frame); }))
            return fail14 ("the stop never reverted the track to its base rows");
        services.log (LogSeverity::info, "engine smoke: the stop reverted the track to its base rows at the boundary");

        // The armed capture: arm, launch, stop, disarm — the take commits as
        // ONE undoable command with the bar-aligned span.
        if (! engine->setCaptureArm (true).ok)
            return fail14 ("the story-14 leg's capture arm was refused");
        if (! engine->setClipState (1, clipId).ok)
            return fail14 ("the story-14 leg's captured launch was refused");
        sleepMs (4600);   // 2+ bars at 120 BPM: the launch lands and spans bars
        if (! engine->setClipState (1, 0).ok)
            return fail14 ("the story-14 leg's captured stop was refused");
        sleepMs (2400);
        if (! engine->setCaptureArm (false).ok)
            return fail14 ("the story-14 leg's disarm was refused");
        const auto spanLanded = [&] (gc::core::engine::EngineTelemetryFrame& f)
        {
            return engine->readEngineTelemetry (f) && f.arrangeFeed.spanCount == 1
                       && f.arrangeFeed.spans[0].clipId == clipId
                       && f.arrangeFeed.spans[0].endBar > f.arrangeFeed.spans[0].startBar;
        };
        if (! waitUntil14 ([&] { return spanLanded (frame); }))
            return fail14 ("the armed capture's commit did not land one bar-aligned span");
        services.log (LogSeverity::info, juce::String ("engine smoke: the take committed ONE undoable command (bars ")
                                             + juce::String (frame.arrangeFeed.spans[0].startBar) + ".."
                                             + juce::String (frame.arrangeFeed.spans[0].endBar) + ")");

        // The undo: the spans return exactly (the undo surface).
        if (! engine->undoLastDocCommand().ok)
            return fail14 ("the story-14 leg's undo was refused");
        const auto spansGone = [&] (gc::core::engine::EngineTelemetryFrame& f)
        {
            return engine->readEngineTelemetry (f) && f.arrangeFeed.spanCount == 0;
        };
        if (! waitUntil14 ([&] { return spansGone (frame); }, 2000))
            return fail14 ("the undone arrangement's spans did not return to zero");
        services.log (LogSeverity::info, "engine smoke: the undone take's spans are gone (the exact restore)");
        if (! engine->transportStop().ok)
            return fail14 ("the story-14 leg's stop was refused");
    }

    //==========================================================================
    // Story 15 (CAP-11): the audio-track leg — the ONE importer mints the
    // canonical stream cache, the assign flow places a region at the
    // playhead's bar (ONE AddRegionCommand, D9), the stream state goes ready
    // while the transport plays inside it, the trim lands as ONE
    // SetRegionCommand, the move by one bar re-derives its start sample from
    // the bar grid (identical before and after the save/reload), and the
    // region loop toggles. The bar-grid math is the ONE helper's, so the
    // alignment clause holds by construction — the smoke asserts it with the
    // numbers.
    //==========================================================================
    {
        const auto fail15 = [&] (const char* what)
        {
            services.log (LogSeverity::error, juce::String ("engine smoke: ") + what);
            audioPort.close();
            engine->stop();
            return false;
        };
        const auto waitUntil15 = [&] (auto&& predicate, int timeoutMs = 4500)
        {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds { timeoutMs };
            for (;;)
            {
                if (predicate())
                    return true;
                if (std::chrono::steady_clock::now() > deadline)
                    return false;
                sleepMs (100);
            }
        };

        // The mint (the shells' prewarm path): the cache lands under
        // <store>/stream/<hash>-<rate>.pcm, byte length = frames × 8.
        juce::String cachePath;
        std::int64_t cacheFrames = 0;
        juce::String mintReason;
        const int projectRate = controller.doc().sampleRate;
        if (! importer.mintStreamCache (imported.hashHex, projectRate, cachePath, cacheFrames, mintReason).ok)
            return fail15 ("the story-15 leg's stream cache mint failed");
        if (cacheFrames <= 0)
            return fail15 ("the story-15 leg's stream cache mint produced no frames");
        services.log (LogSeverity::info, juce::String ("engine smoke: the stream cache minted (")
                                           + juce::String ((juce::int64) cacheFrames) + " frames at "
                                           + juce::String (projectRate) + " Hz)");

        // The assign: ONE AddRegionCommand at the playhead's bar (0 — the
        // transport is stopped and unmoved), lengthBars = the source duration
        // rounded UP to whole bars.
        const auto& smokeDoc = controller.doc();
        const std::int64_t projectFrames = gc::core::undo::regionSourceFramesAtProjectRate (
            cacheFrames, projectRate, projectRate);
        const int assignBars = gc::core::undo::regionLengthBarsForSource (projectFrames, projectRate, smokeDoc.tempoMilliBpm);
        gc::core::project::AudioRegion assign;
        assign.trackId = 1;
        assign.name = gc::core::undo::nextRegionAutoName (smokeDoc);
        assign.hashHex = imported.hashHex;
        assign.startBar = 0;
        assign.lengthBars = assignBars;
        assign.sourceLengthFrames = projectFrames;
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::AddRegionCommand> (assign)).ok)
            return fail15 ("the story-15 leg's assign was refused");
        const auto regionLanded = [&] (gc::core::engine::EngineTelemetryFrame& f)
        {
            return engine->readEngineTelemetry (f) && f.arrangeFeed.regionCount == 1
                       && f.arrangeFeed.regions[0].trackId == 1
                       && f.arrangeFeed.regions[0].startBar == 0;
        };
        gc::core::engine::EngineTelemetryFrame frame;
        if (! waitUntil15 ([&] { return regionLanded (frame); }))
            return fail15 ("the assigned region never reached the arrange feed");
        services.log (LogSeverity::info, juce::String ("engine smoke: the assign landed (Region 1, bar 0, ")
                                             + juce::String (assignBars) + " bar(s))");

        // Play from the region's start: the stream state goes ready (the RT
        // copies the ring; the D12 honest state). The story-14 leg's playback
        // moved the playhead; the locate re-anchors it INSIDE the region.
        if (! engine->transportLocate (0).ok)
            return fail15 ("the story-15 leg's locate was refused");
        if (! engine->transportPlay().ok)
            return fail15 ("the story-15 leg's play was refused");
        const auto streamReady = [&] (gc::core::engine::EngineTelemetryFrame& f)
        {
            return engine->readEngineTelemetry (f) && f.trackAudioFeed.trackCount > 0
                       && f.trackAudioFeed.tracks[0].state == gc::core::engine::StreamState::ready;
        };
        if (! waitUntil15 ([&] { return streamReady (frame); }))
            return fail15 ("the stream state never reached ready during playback");
        services.log (LogSeverity::info, "engine smoke: the track's stream state is ready (the ring streams the cache)");

        // The trim: ONE SetRegionCommand (+1000 source frames, the length
        // shortened to stay inside the minted cache).
        std::int64_t regionId = 0;
        for (const auto& region : controller.doc().regions)
            if (region.trackId == 1)
                regionId = region.id;
        if (regionId == 0)
            return fail15 ("the assigned region vanished from the doc");
        gc::core::project::AudioRegion trimBefore, trimAfter;
        for (const auto& region : controller.doc().regions)
            if (region.id == regionId)
            {
                trimBefore = region;
                trimAfter = region;
            }
        trimAfter.sourceOffsetFrames = 1000;
        trimAfter.sourceLengthFrames = std::max<std::int64_t> (1, trimAfter.sourceLengthFrames - 1000);
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (trimBefore, trimAfter)).ok)
            return fail15 ("the story-15 leg's trim was refused");
        services.log (LogSeverity::info, "engine smoke: the trim landed as ONE SetRegionCommand (+1000 source frames)");

        // The move by one bar + the save/reload alignment: the start sample
        // re-derives from the bar grid, identical before and after the reload.
        const int tempo = controller.doc().tempoMilliBpm;
        const std::int64_t startBefore = gc::core::engine::Transport::barStartSamples (trimAfter.startBar, projectRate, tempo);
        auto movedAfter = trimAfter;
        movedAfter.startBar = trimAfter.startBar + 1;
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (trimAfter, movedAfter)).ok)
            return fail15 ("the story-15 leg's move was refused");
        const std::int64_t startAfter = gc::core::engine::Transport::barStartSamples (movedAfter.startBar, projectRate, tempo);
        if (startAfter - startBefore != gc::core::engine::Transport::barLengthSamples (projectRate, tempo))
            return fail15 ("the moved region's start sample is not exactly one bar later");
        auto loopOn = movedAfter;
        loopOn.loop = 1;
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (movedAfter, loopOn)).ok)
            return fail15 ("the story-15 leg's loop toggle was refused");
        // The doc mutations apply on the engine thread — wait for the loop
        // toggle to land before saving (the feed's acknowledgement discipline).
        const auto loopLanded = [&] ()
        {
            for (const auto& region : controller.doc().regions)
                if (region.id == regionId)
                    return region == loopOn;
            return false;
        };
        if (! waitUntil15 (loopLanded))
            return fail15 ("the story-15 leg's loop toggle never landed in the doc");

        // The save/reload: the region's fields persist and the bar grid
        // re-derives the SAME start sample on the fresh doc.
        const auto savedPath = smokeDir.getChildFile ("engine-smoke-story15.gcp").getFullPathName();
        if (! gc::core::project::Container::save (fs, savedPath, controller.doc(), nullptr).ok)
            return fail15 ("the story-15 leg's save was refused");
        gc::core::project::ProjectDoc reloaded;
        juce::String reloadReason;
        if (! gc::core::project::Container::load (fs, savedPath, reloaded, nullptr, reloadReason).ok)
            return fail15 ("the story-15 leg's reload was refused");
        bool regionRestored = false;
        std::int64_t reloadedStart = -1;
        for (const auto& region : reloaded.regions)
            if (region.id == regionId)
            {
                regionRestored = region == loopOn;
                reloadedStart = gc::core::engine::Transport::barStartSamples (region.startBar, projectRate, tempo);
            }
        if (! regionRestored || reloadedStart != startAfter)
            return fail15 ("the reloaded region's bar-grid start sample diverged from the pre-save derivation");
        services.log (LogSeverity::info, juce::String ("engine smoke: the move-by-one-bar stays sample-aligned across the save/reload (start ")
                                             + juce::String ((juce::int64) reloadedStart) + " samples)");

        if (! engine->transportStop().ok)
            return fail15 ("the story-15 leg's stop was refused");
    }

    audioPort.close();
    engine->stop();
    smokeDir.deleteRecursively();
    services.log (LogSeverity::info, "engine smoke: complete - engine client, ingress trigger, metronome, budget refusal, tempo mid-play, stop/locate/play, pad ingress, the sequenced step, the count-in record/quantise/undo leg, note repeat, the story-11 synthetic capture/mints/gate/audition-stop legs, the story-12 melodic leg (two-zone instrument, the loop's sustain, the 33rd note's refusal, the digest re-seed), the story-14 clips leg (the capture snapshot, launch/stop at the bar boundary, the armed capture's one-command commit, the undo) and the story-15 audio-track leg (the cache mint, the assign, the bar-grid start, the trim/move/loop, the save/reload alignment) all exercised");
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
                        , public gc::ui::Mixer::Listener
                        , public gc::ui::SessionGrid::Listener
                        , public gc::ui::ArrangeTimeline::Listener
{
public:
    explicit UiSession (ConsolePlatformServices& servicesIn, bool latencyLegIn = false)
        : services (servicesIn), latencyLegEnabled (latencyLegIn) {}

    ~UiSession() override
    {
        // Teardown order matters: the timers stop first (their callbacks touch
        // everything below), then an open take finalises through the ONE
        // commit (while the views are still alive — never a silent discard),
        // then the window, then the streams, then the engine thread, then the
        // controller.
        tickTimer.stopTimer();
        latencyLegTimer.stopTimer();
        exportTimer_.stopTimer();   // story 16: the export chunk driver stops first
        exporter_.reset();
        // Story 16a: the import thread joins first (its callAsync closures
        // touch everything below).
        importAbort_.store (true);
        joinImportThread();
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
        // Story 15 (D3): the stream cache directory — the shell owns directory
        // creation (the blob-store precedent); a missing stream dir would
        // refuse every mint naming it.
        if (! juce::File (gc::core::project::ProjectController::libraryStoreDirectoryFor (services))
                  .getChildFile (gc::core::project::Importer::kStreamCacheDirName)
                  .createDirectory().wasOk())
        {
            services.log (LogSeverity::error, "ui: could not create the stream cache directory");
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
        // Story-19 hands-check (2026-12-11): a TRUE first run is an empty
        // library + a newly created project (the pad-0 seed below is gated on
        // it - seeding on every launch resurrected a removed assignment and
        // put an arbitrary sample on B0-0 of new projects).
        const bool indexWasEmpty = index.size() == 0;
        if (indexWasEmpty)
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
        // A lone autosave is a real project state (the normal case after a
        // clean quit that only autosaved): openOrRestore prefers it. Only a
        // first run with neither file creates a new project.
        bool autosaveExists = false;
        if (auto s = fs.exists (gc::core::project::ProjectController::autosavePathFor (services, projectPath),
                                autosaveExists);
            ! s.ok)
        {
            services.log (LogSeverity::error, "ui: could not check the autosave path: " + s.reason);
            return false;
        }
        controller = std::make_unique<gc::core::project::ProjectController> (fs, services);
        const bool createdNewProject = ! (projectExists || autosaveExists);
        const auto opened = createdNewProject ? controller->create (projectPath)
                                              : controller->openOrRestore (projectPath);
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
        if (createdNewProject && indexWasEmpty)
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
        // Story 18 (AD-12/AD-21): the output-route classifier (the visible
        // playback-only warning's shell side; the engine owns the gate).
        outputRoute = std::make_unique<gc::shell::windows::WasapiOutputRouteSource> (services);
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
        // command, AD-10) — but ONLY on a true first run (an empty library and
        // a newly created project). Otherwise a restored/existing project
        // keeps exactly its pads, and a new project with a populated library
        // starts empty so a kit import can take bank 0.
        if (createdNewProject && indexWasEmpty)
        {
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

        // Story 15 (D12): the prewarm — the caches mint for every region asset
        // at project open (visible progress; a failed mint names the asset and
        // the stage), and the peaks cache seeds beside it.
        prewarmRegionCaches();

        // The shell's UI finally runs the timer that drives
        // ProjectController::tick() (the story-3 deferred-work ledger settle)
        // alongside the telemetry reads and the device poll (AD-12).
        tickTimer.startTimerHz (10);
        // The automated latency leg is OPT-IN (--latency-leg): it taps 16th
        // notes at 180 BPM for 60 s from the app's own touch entry point, which
        // is exactly what the buffer-grant measurement wants and exactly what
        // an ordinary launch must not do. Manual hands-checks pass the flag.
        if (latencyLegEnabled)
            latencyLegTimer.start();
        services.log (LogSeverity::info, "ui: seven-tab shell up - tap pads in Perform, pick the capture tier in the strip "
                                          "below the banks (Soft 50 / Medium 90 / Hard 120), edit programs in Program "
                                          "(drag the layer cells, drag the band edges, cycle the choke/mute cells); "
                                          "program the pattern in Steps (tap a cell, drag its lane bar, set swing/length, "
                                          "arm record and drag the count-in/quantise cells in the row below) "
                                          "and play it against the click; capture and launch clips in Session "
                                          "(hold an empty slot to capture, tap a filled slot to launch at the bar "
                                          "boundary, arm the capture chip to record the arrangement) and place/move/"
                                          "resize the spans in Arrange (the play toggle replays them); the transport "
                                          "strip's record/Q/undo arm a count-in take, open the quantise drawer and "
                                          "undo the last doc command; pass --latency-leg alongside --ui for the automated "
                                          "latency measurement (16th notes at 180 BPM for 60 s, every measured delta printed; "
                                          "off by default so an ordinary launch is silent)");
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
        // Friendly pre-check: choosing the sample already on the pad builds an
        // identical program, which the doc would refuse as an identity command.
        // Report it as a notice instead (no command, no red refusal, no entry).
        if (padId >= 0 && padId < (int) programs.size() && programs[(std::size_t) padId] == after)
        {
            const auto sampleName = index.nameFor (hashHex);
            assignNoticeText = juce::String ("Already assigned to B") + juce::String (bank) + "-"
                               + juce::String (pad) + (sampleName.isNotEmpty() ? " (" + sampleName + ")" : "");
            assignNoticeTicks = 30;
            services.log (LogSeverity::info, juce::String ("assign no-op: '") + sampleName
                                                 + "' is already on B" + juce::String (bank) + "-"
                                                 + juce::String (pad));
            return;
        }
        assignNoticeText.clear();
        assignNoticeTicks = 0;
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
    // Story 21: the release's latency-model stamp, computed exactly as the hit
    // paths do (the ONE input-latency model, so a hold measures in the same
    // transport samples its press was stamped in).
    [[nodiscard]] std::int64_t captureStampForEvent (juce::int64 eventWallMs) const
    {
        const double touchMs = gc::core::io::eventMsToMonotonic (eventWallMs);
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort != nullptr ? audioPort->renderedSamplePosition() : 0;
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        return gc::core::io::captureStreamPosition (anchor, touchMs, currentRateHz());
    }

    void padGridPadHeld (int padId, bool held, juce::int64 eventWallMs) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setPadHeld (padId, held, captureTier); ! status.ok)
            services.log (LogSeverity::warning, juce::String ("pad held refused: ") + status.reason);
        // Story 21: the drum release is a RECORD-ONLY note-off (the sentinel
        // cuts no voice) that closes the recorded press so the take measures
        // the hold.
        if (! held)
        {
            if (auto status = engine->releasePadNote (padId, gc::core::kNoteUnset,
                                                      captureStampForEvent (eventWallMs)); ! status.ok)
                services.log (LogSeverity::warning, juce::String ("pad release refused: ") + status.reason);
        }
    }

    //==========================================================================
    // gc::ui::PadGrid::Listener — story 12's note-qualified paths. The
    // touched pad is the KEY surface; the INSTRUMENT pad (the melodic
    // program's pad) owns the voice's mute/mask/recording identity
    // (AD-18/AD-23). The hit enters through the ONE note-qualified ingress
    // with the ONE input-latency model's stamp (AD-4); the hold pair carries
    // the note (the repeat's pitch identity + the release half's note-off).
    //==========================================================================
    void padGridNoteHit (int instrumentPadId, int note, juce::int64 eventWallMs) override
    {
        if (engine == nullptr)
            return;
        const double touchMs = gc::core::io::eventMsToMonotonic (eventWallMs);
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort != nullptr ? audioPort->renderedSamplePosition() : 0;
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto capture = gc::core::io::captureStreamPosition (anchor, touchMs, currentRateHz());
        if (auto status = engine->triggerPadNote (instrumentPadId, note, captureTier, capture); ! status.ok)
            services.log (LogSeverity::warning, "note hit refused: " + status.reason);
        else if (mainView != nullptr)
            mainView->editor().setMarkerVelocity (captureTier);
    }

    void padGridNoteHeld (int instrumentPadId, int note, bool held, juce::int64 eventWallMs) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setPadHeld (instrumentPadId, held, captureTier, note); ! status.ok)
            services.log (LogSeverity::warning, juce::String ("note held refused: ") + status.reason);
        // The release half is the note-off: the loop's sustain ends and the
        // shared amp envelope releases (the ONE ingress channel, AD-23).
        // Story 21: the stamped release also closes the recorded press.
        if (! held)
        {
            if (auto status = engine->releasePadNote (instrumentPadId, note,
                                                      captureStampForEvent (eventWallMs)); ! status.ok)
                services.log (LogSeverity::warning, juce::String ("note release refused: ") + status.reason);
        }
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
        // Story 12: the melodic card's fields (the shared card and the zone
        // rows) route to the melodic commit (the param id space is shared —
        // 14..27 are the melodic ids).
        if (paramId >= 14 && paramId <= 27)
        {
            programEditorParamCommitMelodic (layer, paramId, value);
            return;
        }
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
                                                 velocity, padId, capture,
                                                 gc::core::engine::IngressSource::audition); ! status.ok)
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
    // gc::ui::ProgramEditor::Listener — story 12's melodic card. Every gesture
    // is ONE SetPadProgramCommand over the whole melodic program (the zone
    // rows' fields ride the shared param-id space; the shared card's fields
    // carry layer -1 and touch the program level).
    //==========================================================================
    void programEditorParamCommitMelodic (int zone, int paramId, int value)
    {
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        auto after = programs[(std::size_t) padId];
        if (zone >= (int) after.zones.size())
            return;
        switch (paramId)
        {
            // The shared card (the program level — zone -1 keys it).
            case 14: after.sharedFilterType = value; break;
            case 15: after.sharedFilterCutoffStep = value; break;
            case 16: after.sharedFilterResonance = value; break;
            case 17: after.sharedEnvAttackMs = value; break;
            case 18: after.sharedEnvDecayMs = value; break;
            case 19: after.sharedEnvSustain = value; break;
            case 20: after.sharedEnvReleaseMs = value; break;
            // The zone rows.
            case 21: after.zones[(std::size_t) zone].keyLow = value; break;
            case 22: after.zones[(std::size_t) zone].keyHigh = value; break;
            case 23: after.zones[(std::size_t) zone].bandLow = value; break;
            case 24: after.zones[(std::size_t) zone].bandHigh = value; break;
            case 25: after.zones[(std::size_t) zone].tune = value; break;
            case 26: after.zones[(std::size_t) zone].loopStart = value; break;
            case 27: after.zones[(std::size_t) zone].loopEnd = value; break;
            default: return;
        }
        commitProgram (padId, after);
    }

    void programEditorAddZoneChosen (const juce::String& hashHex) override
    {
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        auto after = programs[(std::size_t) padId];
        if ((int) after.zones.size() >= gc::core::kMaxInstrumentZones)
            return;   // the editor never offered the add row past eight
        gc::core::project::InstrumentZone zone;
        zone.hashHex = hashHex;   // the documented defaults (the full key range 0..127, band 1-127, tune 0, no loop)
        // A new zone stacks ABOVE the last one's key range (the chromatic
        // mapping stays derivable; the owner narrows the ranges by the edges).
        if (! after.zones.empty())
            zone.keyLow = (after.zones.back().keyHigh < gc::core::kMaxNote) ? after.zones.back().keyHigh : gc::core::kMinNote;
        zone.keyHigh = gc::core::kMaxNote;
        after.kind = gc::core::kPadProgramKindMelodic;
        after.zones.push_back (zone);
        // The kind transition clears a drum payload (the exclusivity is the
        // loader's rule — a mixed record is refused, so the conversion drops
        // the layers; the undo restores them exactly).
        after.layers.clear();
        commitProgram (padId, after);
        services.log (LogSeverity::info, juce::String ("zone added (SetPadProgramCommand on the engine thread; undoable, AD-10)"));
    }

    void programEditorRemoveZone (int zone) override
    {
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        auto after = programs[(std::size_t) padId];
        if (zone >= (int) after.zones.size())
            return;
        after.zones.erase (after.zones.begin() + zone);
        if (after.zones.empty())
            after.kind = gc::core::kPadProgramKindDrum;   // the last zone leaves the pad unassigned — the same command
        commitProgram (padId, after);
    }

    void programEditorKeyRangeCommit (int zone, int low, int high) override
    {
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        auto after = programs[(std::size_t) padId];
        if (zone >= (int) after.zones.size())
            return;
        after.zones[(std::size_t) zone].keyLow = low;
        after.zones[(std::size_t) zone].keyHigh = high;
        commitProgram (padId, after);
    }

    void programEditorKeyAudition (int zone, int note) override
    {
        // The audition targets the SELECTED pad (the instrument); the zone
        // row's middle key is the pitch (the zone that sounds is the
        // containment decision on the RT side).
        juce::ignoreUnused (zone);
        if (engine == nullptr || selectedPadId < 0)
            return;
        // ONE note-qualified ingress hit at the zone's middle key (no doc
        // mutation) — the audition through the ONE port.
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort != nullptr ? audioPort->renderedSamplePosition() : 0;
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto capture = gc::core::io::captureStreamPosition (anchor, anchor.anchorMs, currentRateHz());
        if (auto status = engine->triggerPadNote (selectedPadId, note, gc::core::kAuditionVelocity, capture,
                                                 gc::core::engine::IngressSource::audition); ! status.ok)
            services.log (LogSeverity::warning, "key audition refused: " + status.reason);
    }

    void programEditorLoopCommit (int zone, int loopStart, int loopEnd) override
    {
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        auto after = programs[(std::size_t) padId];
        if (zone >= (int) after.zones.size())
            return;
        after.zones[(std::size_t) zone].loopStart = loopStart;
        after.zones[(std::size_t) zone].loopEnd = loopEnd;   // 0 = no loop (the one-shot read)
        commitProgram (padId, after);
    }

    // Story 13 (D5): the program card's Out selector — the SAME
    // SetPadProgramCommand the Mixer strip's routing row commits (the two
    // surfaces, one command; the commitProgram discipline stores back only on
    // success).
    void programEditorKindToggle() override
    {
        if (selectedPadId < 0 || engine == nullptr)
            return;
        auto after = programs[(std::size_t) selectedPadId];
        if (after.kind == gc::core::kPadProgramKindMelodic)
        {
            if (after.zones.empty())
                return;
            gc::core::project::PadLayer layer;
            layer.hashHex = after.zones.front().hashHex;
            layer.tune = after.zones.front().tune;
            after.kind = gc::core::kPadProgramKindDrum;
            after.layers = { layer };
            after.zones.clear();
        }
        else
        {
            if (after.layers.empty())
                return;
            gc::core::project::InstrumentZone zone;
            zone.hashHex = after.layers.front().hashHex;
            zone.tune = after.layers.front().tune;
            after.kind = gc::core::kPadProgramKindMelodic;
            after.zones = { zone };
            after.layers.clear();
        }
        commitProgram (selectedPadId, after);
        services.log (LogSeverity::info, "pad kind converted (ONE SetPadProgramCommand; the payload collapsed to the first "
                                           + juce::String (after.kind == gc::core::kPadProgramKindMelodic ? "layer -> a full-range zone"
                                                                                                         : "zone -> one layer")
                                           + ", undoable)");
    }

    void programEditorOutputCommit (std::int64_t trackId) override
    {
        if (selectedPadId < 0 || engine == nullptr)
            return;
        const int padId = selectedPadId;
        auto after = programs[(std::size_t) padId];
        if (after.outputTrackId == trackId)
            return;   // unchanged gesture commits nothing (AD-10)
        after.outputTrackId = trackId;
        commitProgram (padId, after);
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

    void sequencerStepEdited (int bank, int pad, int stepIndex, int field, int value, int note) override
    {
        // Story 12: a note-qualified edit (a melodic row's selected record)
        // moves that record through the note-qualified commit (the slot's
        // drum record is never touched); the sentinel moves the slot's drum
        // record.
        const auto* current = note == gc::core::kNoteUnset
                                  ? findStep (patternMirror, bank, pad, stepIndex)
                                  : findNoteRecord (patternMirror, bank, pad, stepIndex, note);
        if (current == nullptr)
            return;
        auto after = *current;
        switch (field)
        {
            case (int) gc::ui::Sequencer::StepField::velocity:     after.velocity = value; break;
            case (int) gc::ui::Sequencer::StepField::probability:  after.probability = value; break;
            case (int) gc::ui::Sequencer::StepField::ratchet:      after.ratchet = value; break;
            case (int) gc::ui::Sequencer::StepField::length:       after.length = value; break;
            case (int) gc::ui::Sequencer::StepField::on:           after.on = value != 0 ? 1 : 0; break;
            default: return;
        }
        if (note == gc::core::kNoteUnset)
            commitStep (bank, pad, stepIndex, after);
        else
            commitNoteStep (bank, pad, stepIndex, note, after);
    }

    void sequencerStepDeleted (int bank, int pad, int stepIndex, int note) override
    {
        // The DEL cell: delete exactly the record the editor showed (the drum
        // sentinel or the melodic row's selected note), one note-qualified
        // SetStepCommand to an ABSENT slot — undo restores every field.
        removeStepRecord (bank, pad, stepIndex, note);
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

    //==========================================================================
    // gc::ui::Sequencer::Listener — story 12's note lane (CAP-5): the selected
    // note record's velocity through ONE note-qualified SetStepCommand per
    // gesture (the same commitNoteStep path; the unchanged-commits-nothing
    // rule rides the component's own gate). A note MOVE changes the record's
    // identity, so it is ONE SetStepNoteCommand (epic-1 retro A1 / F11: a
    // SetStepCommand whose after carries a different note is refused).
    //==========================================================================
    void sequencerNoteLaneCommitted (int bank, int pad, int stepIndex, int note, int velocity) override
    {
        const auto* current = findNoteRecord (patternMirror, bank, pad, stepIndex, note);
        if (current == nullptr)
            return;   // the record vanished from the mirror (the feed lags): nothing to edit
        auto after = *current;
        after.velocity = velocity;
        commitNoteStep (bank, pad, stepIndex, note, after);
    }

    void sequencerNoteMoved (int bank, int pad, int stepIndex, int note, int newNote) override
    {
        const auto* current = findNoteRecord (patternMirror, bank, pad, stepIndex, note);
        if (current == nullptr)
            return;
        if (findNoteRecord (patternMirror, bank, pad, stepIndex, newNote) != nullptr)
        {
            // The target key is occupied: the visible refusal (a second
            // note-keyed record on one key is not a command - the story's
            // collision rule covers velocity overwrites, not note moves).
            services.log (LogSeverity::warning, juce::String ("note move refused: the key ")
                             + juce::String (newNote) + " already carries a record at step "
                             + juce::String (stepIndex));
            return;
        }
        if (engine == nullptr)
            return;
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetStepNoteCommand> (bank, pad, stepIndex, note, newNote)); ! status.ok)
        {
            services.log (LogSeverity::error, "note move refused: " + status.reason);
            return;
        }
        auto moved = *current;   // the mirror stores what the doc now holds
        moved.note = newNote;
        eraseNoteRecord (patternMirror, bank, pad, stepIndex, note);
        patternMirror.steps.push_back (moved);
        pushProgramsToViews();
        services.log (LogSeverity::info, juce::String ("note moved at ") + juce::String (bank) + "/"
                          + juce::String (pad) + " step " + juce::String (stepIndex) + ": "
                          + juce::String (note) + " -> " + juce::String (newNote)
                          + " (SetStepNoteCommand on the engine thread; undoable, AD-10)");
    }

    // Story 20 (CAP-16): the preset chooser's ONE apply gesture. Resolve the
    // selected bank's roles from the assigned SAMPLE names, build the concrete
    // steps, and issue ONE ApplyStepPresetCommand (length + swing + tempo +
    // the bank's drum records). The mirror is optimistic; the tick's verdict
    // watcher confirms or restores it.
    void sequencerPresetChosen (int bank, int presetId) override
    {
        pushPresetKitReport();
        if (engine == nullptr)
        {
            pushPresetResult (makePresetResult (gc::ui::Sequencer::PresetResult::Outcome::refused, presetId, bank,
                                                "engine unavailable"));
            return;
        }
        const auto* preset = gc::core::seq::stepPresetById (presetId);
        if (preset == nullptr)
        {
            pushPresetResult (makePresetResult (gc::ui::Sequencer::PresetResult::Outcome::refused, presetId, bank,
                                                "unknown preset id"));
            return;
        }

        const auto plan = planPreset (bank, presetId);
        if (plan.refusal.isNotEmpty())
        {
            services.log (LogSeverity::warning, plan.refusal);
            pushPresetResult (makePresetResult (gc::ui::Sequencer::PresetResult::Outcome::refused, presetId, bank,
                                                plan.refusal));
            return;
        }
        const auto& build = plan.build;
        const auto& before = plan.before;
        const auto& after = plan.after;

        // Friendly pre-check: a preset that already equals the bank's state is
        // reported as "already matches" (no command, no history entry).
        if (plan.identity)
        {
            auto result = makePresetResult (gc::ui::Sequencer::PresetResult::Outcome::unchanged,
                                            presetId, bank,
                                            juce::String ("bank ") + juce::String (bank)
                                                + " already matches this preset - no change");
            result.stepCount = (int) after.bankSteps.size();
            for (const auto role : build.unmatched)
                result.unmatchedRoleIds.push_back ((int) role);
            pushPresetResult (result);
            services.log (LogSeverity::info, juce::String ("preset already matches bank ")
                                                 + juce::String (bank) + " - no command issued");
            return;
        }

        auto command = std::make_unique<gc::core::undo::ApplyStepPresetCommand> (bank, before, after);
        if (auto status = engine->executeDocCommand (std::move (command)); ! status.ok)
        {
            services.log (LogSeverity::error, "preset refused: " + status.reason);
            pushPresetResult (makePresetResult (gc::ui::Sequencer::PresetResult::Outcome::refused, presetId, bank,
                                                "refused: " + status.reason));
            return;
        }

        presetPending.active = true;
        presetPending.presetId = presetId;
        presetPending.bank = bank;
        presetPending.revision = lastEngineDocRevision;
        presetPending.stamp = lastRefusalStamp;
        presetPending.ticks = 0;
        presetPending.stepCount = (int) after.bankSteps.size();
        presetPending.unmatched.clear();
        for (const auto role : build.unmatched)
            presetPending.unmatched.push_back ((int) role);
        presetPending.beforePattern = patternMirror;
        presetPending.beforeTempo = tempoMirrorMilli;

        // The optimistic mirror: the command's exact end-state, canonically ordered.
        patternMirror.length = after.length;
        patternMirror.swing = after.swing;
        std::vector<gc::core::project::PatternStep> merged;
        merged.reserve (patternMirror.steps.size() + after.bankSteps.size());
        for (const auto& step : patternMirror.steps)
            if (step.bank != bank)
                merged.push_back (step);
        for (const auto& step : after.bankSteps)
            merged.push_back (step);
        std::sort (merged.begin(), merged.end(), [] (const gc::core::project::PatternStep& a,
                                                    const gc::core::project::PatternStep& b)
        {
            if (a.step != b.step) return a.step < b.step;
            if (a.bank != b.bank) return a.bank < b.bank;
            if (a.pad != b.pad) return a.pad < b.pad;
            return a.note < b.note;
        });
        patternMirror.steps = std::move (merged);
        tempoMirrorMilli = after.tempoMilliBpm;
        tempoCommandsInFlight = 2;   // the story-18a optimistic window (the preset sets the tempo)
        pushProgramsToViews();
        services.log (LogSeverity::info, juce::String ("preset applied: ") + preset->label + " on bank "
                                             + juce::String (bank) + " (" + juce::String ((int) after.bankSteps.size())
                                             + " step(s), " + juce::String (preset->nativeMilliBpm / 1000)
                                             + " BPM; ONE undoable command)");
    }

    // Story 20: the selected bank's role mapping from the assigned sample names
    // (drum programs only; a melodic program's zones are not drum roles).
    [[nodiscard]] gc::core::seq::RoleMapping presetRoleMappingForBank (int bank) const
    {
        std::array<juce::String, gc::core::kPadsPerBank> names {};
        std::array<bool, gc::core::kPadsPerBank> eligible {};
        for (int pad = 0; pad < gc::core::kPadsPerBank; ++pad)
        {
            const int padId = bank * gc::core::kPadsPerBank + pad;
            if (padId < 0 || padId >= (int) programs.size())
                continue;
            const auto& program = programs[(std::size_t) padId];
            if (program.kind != gc::core::kPadProgramKindDrum || program.layers.empty())
                continue;
            names[(std::size_t) pad] = index.nameFor (program.layers.front().hashHex);
            eligible[(std::size_t) pad] = names[(std::size_t) pad].isNotEmpty();
        }
        return gc::core::seq::mapPresetRoles (names, eligible);
    }

    // Story 20: the ONE preset plan — the identity test (the UI's confirm gate)
    // and the apply path both use it, so a no-op never prompts and never
    // issues a command. The plan is derived from the authoritative mirror.
    struct PresetPlan
    {
        const gc::core::seq::StepPreset* preset = nullptr;
        gc::core::seq::PresetStepBuild build {};
        gc::core::undo::ApplyStepPresetCommand::State before, after;
        bool identity = false;
        juce::String refusal;   // non-empty: the bank has no matched role
    };

    [[nodiscard]] PresetPlan planPreset (int bank, int presetId) const
    {
        PresetPlan plan;
        plan.preset = gc::core::seq::stepPresetById (presetId);
        if (plan.preset == nullptr)
            return plan;

        const auto mapping = presetRoleMappingForBank (bank);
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

        plan.before.length = patternMirror.length;
        plan.before.swing = patternMirror.swing;
        plan.before.tempoMilliBpm = tempoMirrorMilli;
        for (const auto& step : patternMirror.steps)
            if (step.bank == bank)
                plan.before.bankSteps.push_back (step);

        plan.after.length = plan.preset->length;
        plan.after.swing = plan.preset->swing;
        plan.after.tempoMilliBpm = plan.preset->nativeMilliBpm;
        plan.after.bankSteps = plan.build.steps;

        std::sort (plan.before.bankSteps.begin(), plan.before.bankSteps.end(),
                   [] (const gc::core::project::PatternStep& a, const gc::core::project::PatternStep& b)
        {
            if (a.step != b.step) return a.step < b.step;
            if (a.bank != b.bank) return a.bank < b.bank;
            if (a.pad != b.pad) return a.pad < b.pad;
            return a.note < b.note;
        });
        plan.identity = plan.before == plan.after;
        return plan;
    }

    // Story 20: the UI's confirm gate — the same identity test the apply path
    // runs, so the OVERWRITE prompt is never shown for a no-op.
    bool sequencerPresetAlreadyMatches (int bank, int presetId) override
    {
        if (engine == nullptr)
            return false;
        const auto plan = planPreset (bank, presetId);
        return plan.preset != nullptr && plan.refusal.isEmpty() && plan.identity;
    }

    void pushPresetKitReport()
    {
        if (mainView == nullptr)
            return;
        gc::ui::Sequencer::PresetKitReport report;
        report.bank = mainView->stepsPane().getBank();
        report.available = engine != nullptr;
        report.padForRole.fill (-1);
        if (report.available)
        {
            const auto mapping = presetRoleMappingForBank (report.bank);
            report.padForRole = mapping.pad;
        }
        mainView->stepsPane().setPresetKitReport (report);
    }

    [[nodiscard]] gc::ui::Sequencer::PresetResult makePresetResult (gc::ui::Sequencer::PresetResult::Outcome outcome,
                                                                     int presetId, int bank, const juce::String& reason = {})
    {
        gc::ui::Sequencer::PresetResult result;
        result.outcome = outcome;
        result.presetId = presetId;
        result.bank = bank;
        result.reason = reason;
        return result;
    }

    void pushPresetResult (const gc::ui::Sequencer::PresetResult& result)
    {
        if (mainView != nullptr)
            mainView->stepsPane().setPresetResult (result);
    }

    // Story 22 / epic-1 retro A3 (F2): the reset verdict watcher. The enqueue is
    // not the verdict: the engine frame's resetGeneration move is the applied
    // signal; a newer engine-side commandRefused refusal is the refusal; 30
    // ticks (3 s) with neither is a timeout. Both are read from ONE engine frame.
    void serviceResetVerdict (const gc::core::engine::EngineTelemetryFrame& frame)
    {
        if (! resetPending.active)
            return;
        if (frame.resetGeneration != resetPending.generation)
        {
            showResetResult (true, {});
            services.log (LogSeverity::info, "project reset applied (engine reset generation "
                                                  + juce::String (frame.resetGeneration) + ")");
            resetPending.active = false;
            return;
        }
        const bool newerRefusal = frame.refusal.code == gc::core::engine::RefusalCode::commandRefused
                                  && frame.refusal.stamp != resetPending.stamp;
        if (newerRefusal || ++resetPending.ticks > 30)
        {
            // The engine left its state untouched: put the shell's commanded
            // overlays back in step (the loopback-1 toggles read them).
            commandedRecordArm = frame.recordArmed;
            commandedNoteRepeat = frame.noteRepeatEnabled;
            juce::String reason = newerRefusal ? refusalTextFor (frame.refusal)
                                               : juce::String ("no verdict from the engine within 3 s");
            if (newerRefusal && resetPending.micTakeCommitted)
                reason << " (the open mic take was committed to the sample library first)";
            showResetResult (false, reason);
            services.log (LogSeverity::warning,
                          newerRefusal ? "project reset refused by the engine: " + reason
                                       : "project reset timed out (no reset generation, no refusal)");
            resetPending.active = false;
        }
    }

    // Story 20: the tick verdict. The enqueue is not the verdict: a doc-revision
    // move is the applied signal; a new commandRefused refusal (or a 3 s timeout)
    // restores the mirror and reports the reason. This keeps the optimistic
    // mirror honest without a UI-thread doc read.
    void servicePresetVerdict (std::int64_t docRevision, const gc::core::engine::Refusal& refusal)
    {
        if (! presetPending.active)
            return;
        if (docRevision != presetPending.revision)
        {
            auto result = makePresetResult (gc::ui::Sequencer::PresetResult::Outcome::applied,
                                            presetPending.presetId, presetPending.bank);
            result.stepCount = presetPending.stepCount;
            result.unmatchedRoleIds = presetPending.unmatched;
            pushPresetResult (result);
            presetPending.active = false;
            return;
        }
        if (refusal.code == gc::core::engine::RefusalCode::commandRefused && refusal.stamp != presetPending.stamp)
        {
            patternMirror = presetPending.beforePattern;
            tempoMirrorMilli = presetPending.beforeTempo;
            tempoCommandsInFlight = 0;
            pushProgramsToViews();
            pushPresetResult (makePresetResult (gc::ui::Sequencer::PresetResult::Outcome::refused,
                                                presetPending.presetId, presetPending.bank,
                                                refusalTextFor (refusal)));
            services.log (LogSeverity::warning, "preset refused by the engine: " + refusalTextFor (refusal));
            presetPending.active = false;
            return;
        }
        if (++presetPending.ticks > 30)
        {
            patternMirror = presetPending.beforePattern;
            tempoMirrorMilli = presetPending.beforeTempo;
            tempoCommandsInFlight = 0;
            pushProgramsToViews();
            pushPresetResult (makePresetResult (gc::ui::Sequencer::PresetResult::Outcome::refused,
                                                presetPending.presetId, presetPending.bank,
                                                "no verdict from the engine within 3 s"));
            services.log (LogSeverity::warning, "preset apply timed out (no doc revision, no refusal)");
            presetPending.active = false;
        }
    }

    // One undoable SetStepCommand from the mirror's before to the candidate
    // after; on success the mirror stores what it commanded (and the optional
    // success line logs — never on a refusal). Story 12: the NOTE-QUALIFIED
    // twin (commitNoteStep) moves one note-keyed record.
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

    // Story 12: the note-qualified twin — ONE undoable SetStepCommand from
    // the record identity's before to the candidate after (the mirror's
    // note-keyed lookup; the identity rule keeps an unchanged re-drag from
    // pushing a no-op entry).
    void commitNoteStep (int bank, int pad, int stepIndex, int note, const gc::core::project::PatternStep& after,
                         const juce::String& successLog = {})
    {
        if (engine == nullptr)
            return;
        gc::core::undo::SetStepCommand::Slot beforeSlot;
        if (const auto* current = findNoteRecord (patternMirror, bank, pad, stepIndex, note); current != nullptr)
        {
            beforeSlot.present = true;
            beforeSlot.step = *current;
        }
        gc::core::undo::SetStepCommand::Slot afterSlot;
        afterSlot.present = true;
        afterSlot.step = after;
        auto command = std::make_unique<gc::core::undo::SetStepCommand> (bank, pad, stepIndex, note, beforeSlot, afterSlot);
        if (auto status = engine->executeDocCommand (std::move (command)); ! status.ok)
        {
            services.log (LogSeverity::error, "step command refused: " + status.reason);
            return;
        }
        eraseNoteRecord (patternMirror, bank, pad, stepIndex, note);
        patternMirror.steps.push_back (after);
        pushProgramsToViews();
        if (successLog.isNotEmpty())
            services.log (LogSeverity::info, successLog);
    }

    // The step record's true delete (the step editor's DEL): ONE undoable
    // SetStepCommand whose after slot is ABSENT (the command's own delete
    // shape — there is no RemoveStep command; a leaf record is removed by a
    // Set with an absent target, the SetPadProgramCommand/empty-span idiom).
    // The mirror forgets the record only on success.
    void removeStepRecord (int bank, int pad, int stepIndex, int note)
    {
        if (engine == nullptr)
            return;
        gc::core::undo::SetStepCommand::Slot beforeSlot;
        const gc::core::project::PatternStep* current = note == gc::core::kNoteUnset
                                                            ? findStep (patternMirror, bank, pad, stepIndex)
                                                            : findNoteRecord (patternMirror, bank, pad, stepIndex, note);
        if (current == nullptr)
        {
            // The mirror lags (or the record is gone): a stale-mirror DEL must
            // not be invisible.
            services.log (LogSeverity::warning,
                          juce::String ("step delete: no record in the mirror at ") + juce::String (bank) + "/"
                              + juce::String (pad) + " step " + juce::String (stepIndex) + " note " + juce::String (note));
            return;
        }
        beforeSlot.present = true;
        beforeSlot.step = *current;

        gc::core::undo::SetStepCommand::Slot afterSlot;   // absent
        auto command = std::make_unique<gc::core::undo::SetStepCommand> (bank, pad, stepIndex, note, beforeSlot, afterSlot);
        if (auto status = engine->executeDocCommand (std::move (command)); ! status.ok)
        {
            services.log (LogSeverity::error, "step delete refused: " + status.reason);
            return;
        }
        if (note == gc::core::kNoteUnset)
            eraseNoteRecord (patternMirror, bank, pad, stepIndex, gc::core::kNoteUnset);
        else
            eraseNoteRecord (patternMirror, bank, pad, stepIndex, note);
        pushProgramsToViews();
        services.log (LogSeverity::info,
                      juce::String ("step deleted at ") + juce::String (bank) + "/" + juce::String (pad)
                          + " step " + juce::String (stepIndex) + " note " + juce::String (note)
                          + " (SetStepCommand to an absent slot on the engine thread; undoable, AD-10)");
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

    // 2026-12-10: the rewind gestures. Stop preserves the position (AD-4), so
    // the strip's second Stop and the Arrange bar ruler both land here; the
    // bar converts on the engine's own integer grid (Transport::barStartSamples,
    // never bar * barLength - the two differ at odd tempos).
    void mainViewLocateRequested (int bar) override
    {
        if (engine == nullptr)
            return;
        const juce::int64 frames = gc::core::engine::Transport::barStartSamples (
            juce::jlimit (0, gc::core::kMaxArrangementBars - 1, bar), 48000, tempoMirrorMilli);
        if (auto status = engine->transportLocate (frames); ! status.ok)
            services.log (LogSeverity::warning, "transport locate refused: " + status.reason);
        else
            services.log (LogSeverity::info, juce::String ("locate: bar ") + juce::String (bar)
                                                 + " (one transport locate on the engine's bar grid, AD-4)");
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

    // The tempo drawer (2026-12-05): ONE undoable SetTempoCommand per tap, the
    // target derived from the doc mirror through the core's ONE nudge rule
    // (at a bound the move is inert — the view already refuses to send one).
    void mainViewTempoNudged (int deltaMilliBpm) override
    {
        if (engine == nullptr)
            return;
        const int target = gc::core::nudgedTempoMilliBpm (tempoMirrorMilli, deltaMilliBpm);
        if (target == tempoMirrorMilli)
            return;   // at the control's bound: nothing to command
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetTempoCommand> (tempoMirrorMilli, target)); ! status.ok)
        {
            services.log (LogSeverity::error, "tempo command refused: " + status.reason);
            return;
        }
        tempoMirrorMilli = target;
        // The enqueue success is NOT the engine verdict (pushCommand is
        // enqueue-only): keep the optimistic base for the next two UI ticks so
        // rapid taps chain in order, then serviceTempoMirror adopts the feed's
        // truth if the engine refused the command (the mirror can never stick).
        tempoCommandsInFlight = 2;
        services.log (LogSeverity::info, juce::String::formatted (
                          "tempo %.1f BPM (one undoable SetTempoCommand on the engine thread, AD-10)",
                          (double) target / 1000.0));
    }

    // The tempo mirror's verdict service (2026-12-05): with no tempo command
    // outstanding the feed is the truth; for the two ticks after an enqueue the
    // optimistic base is kept so rapid taps chain in order, then a still-
    // differing feed value is adopted (an engine-side refusal, or a doc change
    // this shell did not issue) so the mirror never sticks.
    void serviceTempoMirror (int feedMilliBpm)
    {
        if (tempoCommandsInFlight <= 0)
        {
            tempoMirrorMilli = feedMilliBpm;
            return;
        }
        if (--tempoCommandsInFlight > 0)
            return;
        if (tempoMirrorMilli != feedMilliBpm)
        {
            services.log (LogSeverity::warning,
                          juce::String::formatted (
                              "tempo mirror re-seeded from the feed (%d mBPM): the last tempo command was refused or superseded",
                              feedMilliBpm));
            tempoMirrorMilli = feedMilliBpm;
        }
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
    // Story 16a (D1/D5/D7/D8/D9): the import control, the tag editor and the
    // removal gesture — the shell owns the platform picker, the index
    // persistence and the ONE commands. The pack flow runs as the story's
    // Implementation Notes sanction when the message loop cannot be pumped:
    // a BACKGROUND THREAD with a GUARDED FEED — the thread owns its own FS
    // adapters (no shared port state), does the analyze/commit work off the
    // UI thread (AD-3/AD-27: all work off the RT thread), posts progress
    // through the mutex-guarded feed the 10 Hz tick applies (the busy state's
    // mono numbers are the observable contract), and hands the final result
    // back to the message thread, where the ONE ImportPadKitCommand
    // assembles against the doc mirror and applies on the engine thread.
    // A mid-pack refusal aborts on the thread: nothing lands in the project
    // (the scratch-index discipline below), the error feed names the file
    // and the stage.
    //==========================================================================
    void libraryImportRequested() override
    {
        if (importThreadAlive_.load() || engine == nullptr)
            return;
        packChooser_ = std::make_unique<juce::FileChooser> ("Import samples or a kit pack",
                                                            juce::File::getSpecialLocation (juce::File::userHomeDirectory),
                                                            "*.wav;*.aif;*.aiff;*.mp3;*.xpa", true);
        const int flags = juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectDirectories
                              | juce::FileBrowserComponent::canSelectMultipleItems;
        packChooser_->launchAsync (flags, [this] (const juce::FileChooser& chooser)
        {
            juce::StringArray picks;
            for (const auto& url : chooser.getURLResults())
                if (url.isLocalFile())
                    picks.add (url.getLocalFile().getFullPathName());
            if (picks.isEmpty())
                return;
            beginImport (picks);
        });
    }

    void libraryImportConfirmed() override
    {
        // The explicit proceed (D5): the confirmation named every affected
        // bank and pad; the commit phase starts now.
        if (! importThreadAlive_.load() || pendingPackTargets_.empty())
            return;
        startPackCommitPhase (pendingPackAnalysis_, pendingPackTargets_);
    }

    void libraryImportCancelled() override
    {
        pendingPackAnalysis_ = {};
        pendingPackTargets_.clear();
        endImportThread();
        pushImportFeedToPane (gc::ui::LibraryPane::ImportFeed {});
    }

    void libraryTagsSet (const juce::String& hashHex, const juce::StringArray& tags) override
    {
        // D7: the ONE LibraryIndex::setTags; the shell persists the index.
        if (index.lookup (hashHex))
        {
            if (! index.setTags (hashHex, tags).ok)
                services.log (LogSeverity::error, "the tag edit was refused (unknown hash)");
            persistIndex();
        }
        pushLibraryFeeds();
    }

    void libraryRemoveRequested (const juce::String& hashHex) override
    {
        // D9: the removal gesture — the cascade's names travel with the
        // confirmation; an unreferenced entry removes directly (the
        // RemoveAssetCommand clears nothing else).
        juce::StringArray cascade;
        const auto mirror = docProgramsForMirrors();
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
        {
            const auto& padProgram = mirror[(std::size_t) padId];
            const auto padLabel = juce::String ("pad ") + juce::String (padId / gc::core::kPadsPerBank)
                                      + "/" + juce::String (padId % gc::core::kPadsPerBank);
            for (const auto& layer : padProgram.layers)
                if (layer.hashHex == hashHex)
                    cascade.add (padLabel + " ('" + index.nameFor (layer.hashHex) + "')");
            // Story 12's melodic zones are cleared by the same command — name
            // them too (the confirmation must not undercount the cascade).
            for (const auto& zone : padProgram.zones)
                if (zone.hashHex == hashHex)
                    cascade.add (padLabel + " (zone '" + index.nameFor (zone.hashHex) + "')");
        }
        int regionCount = 0;
        if (controller != nullptr && controller->isOpen())
            for (const auto& region : controller->doc().regions)
                if (region.hashHex == hashHex)
                    ++regionCount;
        if (cascade.isEmpty() && regionCount == 0)
        {
            removeAsset (hashHex);
            return;
        }
        juce::String text = "this clears " + juce::String (cascade.size()) + " pad assignment(s)";
        if (! cascade.isEmpty())
            text += " (" + cascade.joinIntoString (", ") + ")";
        if (regionCount > 0)
            text << " and " << regionCount << " region(s)";
        text << ".";
        if (mainView != nullptr)
            mainView->library().setRemovalConfirmation (hashHex, text);
    }

    void libraryRemoveConfirmed (const juce::String& hashHex) override
    {
        removeAsset (hashHex);
    }

    void libraryRemoveCancelled() override
    {
        // Nothing commits (the confirmation's cancellation is the explicit
        // target state's no-op side).
    }

    //==========================================================================
    // Story 22 (owner request 2026-12-15): RESET PROJECT - start from scratch.
    // The shell stops its own doc-reading jobs first (export, pack import, an
    // open mic take lands in the KEPT library), clears its commanded overlays,
    // then issues ONE engine command. The engine thread clears its own state,
    // replaces the doc (history cleared, saved immediately) and bumps the
    // generation the tick re-seeds every mirror from.
    //==========================================================================
    void libraryResetConfirmed() override
    {
        if (engine == nullptr || controller == nullptr || ! controller->isOpen())
        {
            showResetResult (false, "no project is open");
            return;
        }
        if (controller->isReadOnly())
        {
            showResetResult (false, "the project is open read-only (another instance holds the lock)");
            return;
        }
        if (resetPending.active)
        {
            services.log (LogSeverity::warning, "project reset ignored: a reset is already awaiting its verdict");
            return;
        }

        // 1. Shell-side jobs that read the doc: export cancels, a pack import
        //    aborts/joins, an open mic capture commits into the kept library.
        bool micTakeWasOpen = false;
        if (exportBusy_)
            arrangeExportCancelled();
        if (importThreadAlive_.load())
            libraryImportCancelled();
        if (recorder.state() == gc::core::io::CaptureRecorder::State::capturing)
        {
            micTakeWasOpen = true;
            commitMicCapture ("the project was reset - the take was committed to the library");
        }

        // 2. The shell's commanded overlays/mirrors: the reset clears them, and
        //    the tick re-seeds the rest from the engine's feeds (sound is the
        //    authority; a lying overlay would be worse than none).
        presetPending.active = false;
        commandedRecordArm = false;
        commandedNoteRepeat = false;
        tempoCommandsInFlight = 0;
        selectedSessionClipId = 0;
        selectedArrangeRegionId = 0;
        sessionHintText.clear();
        peaksFeedPad = -1;
        peaksFeedZone = -1;
        peaksFeedHash.clear();

        // 3. Sample the verdict watermarks BEFORE the command is queued, so the
        //    reset's own generation move or refusal is always newer than them.
        {
            gc::core::engine::EngineTelemetryFrame frame;
            if (engine->readEngineTelemetry (frame))
            {
                resetPending.generation = frame.resetGeneration;
                resetPending.stamp = frame.refusal.stamp;
            }
            else
            {
                resetPending.generation = lastSeenResetGeneration;
                resetPending.stamp = lastRefusalStamp;
            }
            resetPending.ticks = 0;
            resetPending.micTakeCommitted = micTakeWasOpen && ! captureCommitFailed_;
        }
        // 4. ONE engine command (the engine thread is the single doc mutator).
        if (auto status = engine->resetProject(); ! status.ok)
        {
            services.log (LogSeverity::error, "project reset refused: " + status.reason);
            showResetResult (false, status.reason);
            return;
        }
        resetPending.active = true;
        services.log (LogSeverity::info, "project reset requested (the library is kept) - awaiting the engine verdict");
        showResetPending();
    }

    // Story 22 / retro A3: the reset cards ride the Library pane's import card
    // through the ONE feed path (a terminal feed clears the queued snapshot,
    // so a stale busy card can never cover the verdict).
    [[nodiscard]] static gc::ui::LibraryPane::ImportFeed makeResetFeed (bool ok, const juce::String& reason)
    {
        gc::ui::LibraryPane::ImportFeed feed;
        feed.phase = ok ? gc::ui::LibraryPane::ImportFeed::Phase::done
                        : gc::ui::LibraryPane::ImportFeed::Phase::error;
        feed.title = ok ? "PROJECT RESET:" : "RESET REFUSED:";
        if (ok)
            feed.summaryLines.add ("Project reset - sample library kept");
        else
            feed.refusalLines.add ("reset refused: " + reason);
        return feed;
    }

    void showResetResult (bool ok, const juce::String& reason)
    {
        pushImportFeedToPane (makeResetFeed (ok, reason));
    }

    void showResetPending()
    {
        gc::ui::LibraryPane::ImportFeed feed;
        feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
        feed.busyWhat = "resetting project";
        pushImportFeedToPane (feed);
    }

    //==========================================================================
    // Story 16a: the import thread's flow (phase 1 analyze → message-thread
    // targeting → phase 2 commit → message-thread command application).
    //==========================================================================
    void beginImport (const juce::StringArray& picks)
    {
        bool expected = false;
        if (! importThreadAlive_.compare_exchange_strong (expected, true))
            return;
        importAbort_.store (false);
        {
            const std::lock_guard<std::mutex> lock (importFeedMutex_);
            gc::ui::LibraryPane::ImportFeed feed;
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::analyzing;
            feed.busyWhat = "analyzing pack";
            pendingImportFeed_ = feed;
            importFeedDirty_ = true;
        }
        startImportThread ([this, picks = juce::StringArray (picks)]
        {
            importThreadRun (picks);
        });
    }

    // The thread's entry: analysis (phase 1) or the loose import. The thread
    // owns its FS adapters (no shared port state, AD-11) and the scratch
    // index; the real index merges on the message thread.
    void importThreadRun (const juce::StringArray& picks)
    {
        auto threadFs = std::make_unique<gc::shell::windows::PlainFsAdapter>();
        auto threadStoreFs = std::make_unique<gc::shell::windows::PlainFsAdapter>();
        gc::core::project::Importer importer (*threadFs, *threadStoreFs,
                                              gc::core::project::ProjectController::libraryStoreDirectoryFor (services));

        juce::StringArray audioPicks;
        juce::String packPick;
        for (const auto& pick : picks)
        {
            gc::core::io::EntryType type = gc::core::io::EntryType::none;
            if (threadFs->entryType (pick, type).ok && type == gc::core::io::EntryType::directory)
                packPick = pick;
            else if (pick.toLowerCase().endsWith (".xpa"))
                packPick = pick;
            else
                audioPicks.add (pick);
        }

        if (packPick.isEmpty())
        {
            runLooseImportThread (*threadFs, importer, audioPicks);
            return;
        }

        // A mixed pack+loose selection: the pack pick wins; the loose picks
        // are stated in the summary (never silently dropped).
        ignoredLoosePicks_ = audioPicks.size();

        gc::core::project::PackImporter pack (*threadFs, importer);
        gc::core::project::PackImporter::Analysis analysis;
        juce::String reason;
        if (! pack.analyze (packPick, analysis, reason).ok)
        {
            gc::ui::LibraryPane::ImportFeed feed;
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
            feed.refusalLines.add (reason);
            // The refusal lands on the message thread like every other result
            // (the join + the state reset are its own — a worker-side return
            // used to leave the thread joinable, and the next import click
            // then destroyed it joinable: std::terminate).
            juce::MessageManager::callAsync ([this, feed] ()
            {
                joinImportThread();
                pushImportFeedToPane (feed);
                endImportFlow();
            });
            return;
        }
        // The targeting (D5) is the message thread's (the doc is its own);
        // hand the analysis over and end this thread.
        juce::MessageManager::callAsync ([this, analysis = analysis] ()
        {
            onPackAnalyzed (analysis);
        });
    }

    void onPackAnalyzed (const gc::core::project::PackImporter::Analysis& analysis)
    {
        // Join phase 1 before starting anything else (the thread has ended).
        joinImportThread();

        if (engine == nullptr || controller == nullptr || ! controller->isOpen()
            || ! controller->undo().gate().isQuiescent())
        {
            gc::ui::LibraryPane::ImportFeed feed;
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
            feed.refusalLines.add ("the project is not ready for import (no engine, or a command is mid-application)");
            pushImportFeedToPane (feed);
            endImportFlow();
            return;
        }
        pendingPackAnalysis_ = analysis;   // the summary's recognized patterns + the confirm path
        const auto& doc = controller->doc();
        const auto freeBanks = gc::core::project::PackImporter::freeBanksLowestFirst (doc);
        int banksNeeded = 0;
        for (const auto& kit : analysis.kits)
            banksNeeded += kit.banksNeeded;

        if (banksNeeded <= (int) freeBanks.size())
        {
            // The default targeting (D5): free banks lowest first, in pack
            // order — no confirmation needed.
            std::vector<int> targets (freeBanks.begin(), freeBanks.begin() + banksNeeded);
            startPackCommitPhase (analysis, targets);
            return;
        }
        if (banksNeeded > gc::core::kPadBanks)
        {
            gc::ui::LibraryPane::ImportFeed feed;
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
            feed.refusalLines.add (juce::String ("the pack needs ") + juce::String (banksNeeded)
                                       + " banks, but the pad grid holds only "
                                       + juce::String (gc::core::kPadBanks));
            pushImportFeedToPane (feed);
            endImportFlow();
            return;
        }

        // The ONE confirmation naming every bank and pad that would be
        // overwritten (with the current pad's sample names); the targets
        // extend past the free banks into the occupied ones (lowest first).
        std::vector<int> targets = freeBanks;
        for (int bank = 0; bank < gc::core::kPadBanks && (int) targets.size() < banksNeeded; ++bank)
            if (std::find (freeBanks.begin(), freeBanks.end(), bank) == freeBanks.end())
                targets.push_back (bank);

        pendingPackTargets_ = targets;
        packTitle_ = analysis.packTitle;
        packSampleTags_ = analysis.sampleTags;

        const auto preview = commitProgramsForTargets (analysis, targets);
        juce::String text;
        for (const auto& program : preview)
        {
            const auto* current = findProgramInMirror (docProgramsForMirrors(), program.bank, program.pad);
            if (current == nullptr)
                continue;   // only pads that currently carry a program are overwritten
            juce::StringArray currentNames;
            for (const auto& layer : current->layers)
                currentNames.add (index.nameFor (layer.hashHex));
            const auto nowText = currentNames.isEmpty() ? juce::String ("a program")
                                                        : currentNames.joinIntoString (", ");
            text << "bank " << program.bank << " pad " << program.pad << " ('"
                 << kitNameForProgram (analysis, program, targets) << "'): now '"
                 << nowText << "' would be overwritten.\n";
        }
        if (mainView != nullptr)
            mainView->library().setImportConfirmation (text);
    }

    // Phase 2: the commit thread (the ONE importer does every WAV; the
    // scratch index holds the registrations until the message thread merges).
    void startPackCommitPhase (const gc::core::project::PackImporter::Analysis& analysis,
                               const std::vector<int>& targets)
    {
        {
            const std::lock_guard<std::mutex> lock (importFeedMutex_);
            gc::ui::LibraryPane::ImportFeed feed;
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
            feed.busyWhat = "importing samples";
            pendingImportFeed_ = feed;
            importFeedDirty_ = true;
        }
        startImportThread ([this, analysis = analysis, targets = targets]
        {
            packCommitThread (analysis, targets);
        });
    }

    void packCommitThread (const gc::core::project::PackImporter::Analysis& analysis,
                           const std::vector<int>& targets)
    {
        auto threadFs = std::make_unique<gc::shell::windows::PlainFsAdapter>();
        auto threadStoreFs = std::make_unique<gc::shell::windows::PlainFsAdapter>();
        gc::core::project::Importer importer (*threadFs, *threadStoreFs,
                                              gc::core::project::ProjectController::libraryStoreDirectoryFor (services));
        gc::core::project::LibraryIndex scratchIndex;
        gc::core::project::PackImporter pack (*threadFs, importer);

        gc::core::project::PackImporter::Commit commit;
        juce::String reason;
        auto progress = [this] (int done, int total)
        {
            const std::lock_guard<std::mutex> lock (importFeedMutex_);
            pendingImportFeed_.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
            pendingImportFeed_.busyWhat = "importing samples";
            pendingImportFeed_.filesProcessed = done;
            pendingImportFeed_.filesTotal = total;
            importFeedDirty_ = true;
        };
        const bool ok = pack.commit (analysis, targets, scratchIndex, commit, reason, progress).ok;
        // The result lands on the message thread (the doc + the real index
        // are its own); the busy feed is replaced there.
        juce::MessageManager::callAsync ([this, ok, commit = std::move (commit), reason,
                                          scratch = std::move (scratchIndex)] () mutable
        {
            onPackCommitted (ok, std::move (commit), reason, std::move (scratch));
        });
    }

    void onPackCommitted (bool ok, gc::core::project::PackImporter::Commit commit,
                          const juce::String& reason, gc::core::project::LibraryIndex scratch)
    {
        joinImportThread();

        gc::ui::LibraryPane::ImportFeed feed;

        // The merge (BOTH outcomes): the scratch index's entries join the
        // real index (name/meta update, tags preserved); the pack's tags land
        // only on entries NEW to the real index (D7 — the same rule the core
        // commit applies; a re-import preserves the user's tags). A mid-pack
        // abort still keeps the already-imported entries (D6), and index/tag
        // failures are STATED — never swallowed.
        mergeScratchIndex (scratch, feed);

        if (! ok)
        {
            // The mid-pack abort (D6): the command never landed (no partial
            // project state); the error feed names the file and the stage.
            persistIndex();
            pushLibraryFeeds();
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
            feed.refusalLines.add (reason);
            for (const auto& refusal : commit.refusals)
                feed.refusalLines.add (refusal.path + " @ " + refusal.stage + ": " + refusal.reason);
            pushImportFeedToPane (feed);
            endImportFlow();
            return;
        }

        // The ONE composite command (D6): assemble against the doc mirror and
        // apply on the engine thread.
        const bool projectOpen = engine != nullptr && controller != nullptr && controller->isOpen();
        if (projectOpen)
        {
            std::vector<gc::core::undo::ImportPadKitCommand::Slot> slots;
            for (const auto& program : commit.programs)
            {
                gc::core::undo::ImportPadKitCommand::Slot slot;
                slot.bank = program.bank;
                slot.pad = program.pad;
                if (const auto* current = findProgramInMirror (docProgramsForMirrors(), program.bank, program.pad))
                {
                    slot.beforePresent = true;
                    slot.before = *current;
                }
                slot.afterPresent = true;
                slot.after = program;
                slots.push_back (slot);
            }
            std::array<juce::String, gc::core::kPadBanks> namesBefore {};
            namesBefore = controller->doc().bankNames;
            std::array<juce::String, gc::core::kPadBanks> namesAfter = namesBefore;
            for (std::size_t i = 0; i < commit.banksNamed.size() && i < commit.bankNames.size(); ++i)
                namesAfter[(std::size_t) commit.banksNamed[i]] = commit.bankNames[i];

            if (auto status = engine->executeDocCommand (
                    std::make_unique<gc::core::undo::ImportPadKitCommand> (commit.assets, slots, namesBefore, namesAfter));
                ! status.ok)
            {
                persistIndex();
                pushLibraryFeeds();
                feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
                feed.refusalLines.add (status.reason);
                pushImportFeedToPane (feed);
                endImportFlow();
                return;
            }
            // The mirror follows the accepted command (the commitProgram
            // discipline), the bank-name mirror rides the same push.
            for (const auto& slot : slots)
                if (slot.afterPresent)
                    programs[(std::size_t) (slot.bank * gc::core::kPadsPerBank + slot.pad)] = slot.after;
                else
                    programs[(std::size_t) (slot.bank * gc::core::kPadsPerBank + slot.pad)] = {};
            bankNamesMirror = namesAfter;
            pushProgramsToViews();
        }

        persistIndex();
        pushLibraryFeeds();

        if (! projectOpen)
        {
            // The project closed between the confirmation and the commit: the
            // library samples were saved, but the pad banks were never
            // assigned — state that, never a success summary.
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
            feed.refusalLines.add ("the project was closed during the import; the samples were saved to the library, "
                                   "the pad banks were not assigned");
            pushImportFeedToPane (feed);
            endImportFlow();
            return;
        }

        feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::done;
        feed.filesProcessed = commit.wavsImported + commit.wavsReused;
        feed.filesTotal = feed.filesProcessed;
        juce::String summary = juce::String::formatted ("kits->banks: %d kit(s) on %d bank(s); samples: %d imported, %d reused",
                                                       commit.kitsImported, commit.banksTargeted,
                                                       commit.wavsImported, commit.wavsReused);
        if (commit.nameTruncations > 0)
            summary << "; " << commit.nameTruncations << " kit name(s) truncated to "
                    << gc::core::kMaxBankNameChars << " bytes";
        feed.summaryLines.add (summary);
        for (const auto& kind : commit.unsupported)
            feed.summaryLines.add (juce::String (kind.count) + "x " + kind.kind);
        for (const auto& pattern : pendingPackAnalysis_.recognizedPatterns)
            feed.summaryLines.add (pattern + " (recognized, sequence content deferred)");
        if (ignoredLoosePicks_ > 0)
            feed.summaryLines.add (juce::String (ignoredLoosePicks_)
                                   + " file(s) ignored with the pack pick (a pack pick imports the pack only)");
        for (const auto& refusal : commit.refusals)
            feed.summaryLines.add (refusal.path + " @ " + refusal.stage + ": " + refusal.reason);
        pushImportFeedToPane (feed);
        services.log (LogSeverity::info, summary);
        endImportFlow();
    }

    // The scratch-index merge (the success path and the mid-pack abort share
    // it): name/meta update, tags only on entries NEW to the real index (D7);
    // every index/tag failure is STATED in the feed.
    void mergeScratchIndex (const gc::core::project::LibraryIndex& scratch,
                            gc::ui::LibraryPane::ImportFeed& feed)
    {
        for (const auto& entry : scratch.entries())
        {
            const bool isNewOnReal = ! index.lookup (entry.hashHex);
            if (auto status = index.registerImported (entry.hashHex, entry.name, entry.meta); ! status.ok)
                feed.refusalLines.add (entry.hashHex.substring (0, 12) + "... @ index merge: " + status.reason);
            if (isNewOnReal)
            {
                juce::StringArray tags;
                if (packTitle_.isNotEmpty())
                    tags.add (packTitle_);
                const auto cacheTags = sampleTagsFor (entry.name);
                for (const auto& tag : cacheTags)
                    if (! tags.contains (tag, true))
                        tags.add (tag);
                if (! tags.isEmpty())
                    if (auto tagStatus = index.setTags (entry.hashHex, tags); ! tagStatus.ok)
                        feed.refusalLines.add (entry.hashHex.substring (0, 12) + "... @ tag registration: " + tagStatus.reason);
            }
        }
    }

    // The loose-audio import thread (D1): every file through the ONE
    // importer; the real index is merged on the message thread (the scratch
    // carries the results).
    void runLooseImportThread (gc::core::io::IFileAccessPort& threadFs,
                               gc::core::project::Importer& importer,
                               const juce::StringArray& picks)
    {
        juce::ignoreUnused (threadFs);   // the importer carries the source-side adapter
        gc::core::project::LibraryIndex scratch;
        std::vector<std::tuple<juce::String, juce::String, gc::core::project::LibraryIndex::FormatMeta, juce::String, juce::String>> results;

        for (int i = 0; i < picks.size(); ++i)
        {
            {
                const std::lock_guard<std::mutex> lock (importFeedMutex_);
                pendingImportFeed_.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
                pendingImportFeed_.busyWhat = "importing samples";
                pendingImportFeed_.filesProcessed = i;
                pendingImportFeed_.filesTotal = picks.size();
                importFeedDirty_ = true;
            }
            if (importAbort_.load())
                break;
            const auto name = juce::File (picks[i]).getFileNameWithoutExtension();
            gc::core::project::Importer::Result imported;
            const auto status = importer.import (picks[i], name, scratch, imported);
            if (status.ok)
                results.emplace_back (imported.hashHex, name, imported.meta, juce::String(), juce::String());
            else
                results.emplace_back (juce::String(), name, imported.meta, picks[i], status.reason);
        }
        juce::MessageManager::callAsync ([this, results = std::move (results), scratch = std::move (scratch)] () mutable
        {
            onLooseImported (std::move (results), std::move (scratch));
        });
    }

    void onLooseImported (std::vector<std::tuple<juce::String, juce::String, gc::core::project::LibraryIndex::FormatMeta, juce::String, juce::String>> results,
                          gc::core::project::LibraryIndex scratch)
    {
        joinImportThread();
        juce::ignoreUnused (scratch);   // the entries merged through the results (the scratch's tags rule lives in onPackCommitted)
        gc::ui::LibraryPane::ImportFeed feed;
        feed.filesTotal = (int) results.size();
        int refused = 0;
        for (const auto& result : results)
        {
            if (std::get<0> (result).isEmpty())
            {
                ++refused;
                const auto& path = std::get<3> (result);
                const auto& reason = std::get<4> (result);
                feed.refusalLines.add (path + " @ import: " + (reason.isNotEmpty() ? reason : juce::String ("refused")));
                continue;
            }
            const auto& hash = std::get<0> (result);
            const auto& name = std::get<1> (result);
            const auto& meta = std::get<2> (result);
            // The merge: the real index's registerImported (name/meta update,
            // tags preserved); the display name rides the file (the picker's
            // name, D1).
            if (auto status = index.registerImported (hash, name, meta); ! status.ok)
                feed.refusalLines.add (hash.substring (0, 12) + "... @ index merge: " + status.reason);
            ++feed.filesProcessed;
        }
        persistIndex();
        pushLibraryFeeds();
        if (refused > 0)
        {
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
            feed.refusalLines.insert (0, juce::String (refused) + " of " + juce::String ((int) results.size())
                                          + " files were refused");
        }
        else
        {
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::done;
            feed.summaryLines.add (juce::String ((int) results.size())
                                       + " sample(s) imported through the ONE importer");
        }
        pushImportFeedToPane (feed);
        endImportFlow();
    }

    //==========================================================================
    // Story 16a: the import thread's plumbing (the guarded feed, the joins,
    // the pane application).
    //==========================================================================
    void pushImportFeedToPane (const gc::ui::LibraryPane::ImportFeed& feed)
    {
        // A terminal feed (done/error) must not be overwritten by a stale
        // "importing" snapshot the 10 Hz tick may still hold: clear the
        // pending slot in the same step that shows the terminal state.
        {
            const std::lock_guard<std::mutex> lock (importFeedMutex_);
            pendingImportFeed_ = {};
            importFeedDirty_ = false;
        }
        if (mainView != nullptr)
            mainView->library().setImportFeed (feed);
    }

    // The 10 Hz tick's guarded-feed application (the busy state's observable
    // contract — the thread never touches the components).
    void pushPendingImportFeed()
    {
        gc::ui::LibraryPane::ImportFeed feed;
        bool dirty = false;
        {
            const std::lock_guard<std::mutex> lock (importFeedMutex_);
            if (importFeedDirty_)
            {
                feed = pendingImportFeed_;
                pendingImportFeed_ = {};
                importFeedDirty_ = false;
                dirty = true;
            }
        }
        if (dirty && mainView != nullptr)
            mainView->library().setImportFeed (feed);
    }

    void joinImportThread()
    {
        if (importThread_ != nullptr && importThread_->joinable())
            importThread_->join();
        importThread_.reset();
    }

    // Story 16a: the ONE thread start. std::thread's destructor terminates on a
    // joinable thread, so a start must never overwrite one: join the previous
    // thread first (every path that reaches here has already finished it, or
    // is about to).
    template <typename Work>
    void startImportThread (Work&& work)
    {
        joinImportThread();
        importThread_ = std::make_unique<std::thread> (std::forward<Work> (work));
    }

    void endImportFlow()
    {
        pendingPackAnalysis_ = {};
        pendingPackTargets_ = {};
        packTitle_ = juce::String();
        packSampleTags_.clear();
        ignoredLoosePicks_ = 0;
        importThreadAlive_.store (false);
    }

    void endImportThread()
    {
        importAbort_.store (true);
        joinImportThread();
        endImportFlow();
    }

    // The targeting helpers (the overwrite confirmation's naming — D5).
    [[nodiscard]] static const gc::core::project::PadProgram*
    findProgramInMirror (const std::array<gc::core::project::PadProgram, gc::core::kPadCount>& mirror,
                         int bank, int pad)
    {
        const auto& program = mirror[(std::size_t) (bank * gc::core::kPadsPerBank + pad)];
        return (program.layers.empty() && program.zones.empty()) ? nullptr : &program;
    }

    [[nodiscard]] std::array<gc::core::project::PadProgram, gc::core::kPadCount> docProgramsForMirrors() const
    {
        std::array<gc::core::project::PadProgram, gc::core::kPadCount> out {};
        if (controller != nullptr && controller->isOpen())
            for (const auto& program : controller->doc().pads)
                if (program.bank >= 0 && program.bank < gc::core::kPadBanks
                    && program.pad >= 0 && program.pad < gc::core::kPadsPerBank)
                    out[(std::size_t) (program.bank * gc::core::kPadsPerBank + program.pad)] = program;
        return out;
    }

    [[nodiscard]] std::vector<gc::core::project::PadProgram>
    commitProgramsForTargets (const gc::core::project::PackImporter::Analysis& analysisIn,
                              const std::vector<int>& targets) const
    {
        // A preview walk (no index writes): which (bank, pad) slots the commit
        // would assemble — the confirmation's naming.
        std::vector<gc::core::project::PadProgram> out;
        for (std::size_t kitIndex = 0; kitIndex < analysisIn.kits.size() && kitIndex < targets.size(); ++kitIndex)
        {
            const auto& kit = analysisIn.kits[kitIndex];
            for (const auto& pad : kit.pads)
            {
                gc::core::project::PadProgram program;
                program.bank = targets[kitIndex] + pad.bankOffset;
                program.pad = pad.pad;
                program.kind = gc::core::kPadProgramKindDrum;
                for (std::size_t i = 0; i < pad.layers.size() && i < (std::size_t) gc::core::kMaxLayersPerPad; ++i)
                {
                    gc::core::project::PadLayer layer;
                    layer.hashHex = juce::String (pad.layers[i].sampleName);   // the confirmation names the kit side
                    layer.level = pad.layers[i].level;
                    layer.pan = pad.layers[i].pan;
                    layer.tune = pad.layers[i].tune;
                    layer.bandLow = pad.layers[i].bandLow;
                    layer.bandHigh = pad.layers[i].bandHigh;
                    layer.chokeGroup = pad.layers[i].chokeGroup;
                    program.layers.push_back (layer);
                }
                out.push_back (std::move (program));
            }
        }
        return out;
    }

    [[nodiscard]] juce::String kitNameForProgram (const gc::core::project::PackImporter::Analysis& analysisIn,
                                                 const gc::core::project::PadProgram& program,
                                                 const std::vector<int>& targets) const
    {
        // Attribute by the kit's OWN bank mapping (bank = target + bankOffset)
        // as well as the pad — a spill kit's pad on a later bank must not be
        // labeled with an earlier kit that happens to share the pad index.
        for (std::size_t kitIndex = 0; kitIndex < analysisIn.kits.size() && kitIndex < targets.size(); ++kitIndex)
        {
            const auto& kit = analysisIn.kits[kitIndex];
            for (const auto& pad : kit.pads)
                if (pad.pad == program.pad && targets[kitIndex] + pad.bankOffset == program.bank)
                    return kit.programName;
        }
        return juce::String();
    }

    [[nodiscard]] juce::StringArray sampleTagsFor (const juce::String& sampleDisplayName) const
    {
        const auto it = packSampleTags_.find (sampleDisplayName.toUpperCase());
        return it != packSampleTags_.end() ? it->second : juce::StringArray();
    }

    void removeAsset (const juce::String& hashHex)
    {
        if (engine == nullptr)
            return;
        // D9: the existing RemoveAssetCommand — the story-6/15 cascades apply
        // unchanged; the blob stays app-scoped (no blob deletion).
        if (auto status = engine->executeDocCommand (
                std::make_unique<gc::core::undo::RemoveAssetCommand> (gc::core::project::AssetRef { hashHex })); ! status.ok)
        {
            services.log (LogSeverity::error, "the removal was refused: " + status.reason);
            return;
        }
        services.log (LogSeverity::info, "remove asset applied (RemoveAssetCommand; the pads/regions referencing it cleared in one command; undoable)");
        pushLibraryFeeds();
        pushArrangeFeed();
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
        // The index owns the row's storage; entries() returns a COPY, so a
        // pointer into it dangles (ASan: heap-use-after-free, 2026-12-10).
        return index.find (hashHex);
    }

    void persistIndex()
    {
        if (auto status = index.save (fs, gc::core::project::ProjectController::libraryIndexPathFor (services)); ! status.ok)
            services.log (LogSeverity::error, "the library index could not be saved: " + status.reason);
    }

    // Story 18 (AD-12/AD-21): route classification → the engine's playback-only
    // gate. The shell reports; the engine owns the truth (never duplicated
    // here). Identity polls send an identity command (no generation bump).
    void applyOutputRoute (const gc::core::io::OutputRouteChange& change)
    {
        if (! change.changed)
            return;
        if (change.reason.isNotEmpty())
            services.log (LogSeverity::info, change.reason);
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
                services.log (LogSeverity::error, "output mode command refused: " + status.reason);
        }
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

        // Story 15 (D9): the chooser's TRACK targets (the 8 doc tracks).
        if (controller != nullptr && controller->isOpen())
        {
            std::vector<std::int64_t> trackIds;
            juce::StringArray trackNames;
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
            feed.disabledReason = engineFrame.playbackOnly
                                      ? juce::String ("Bluetooth output is active - mic recording disabled (playback only)")
                                      : juce::String ("the mic-capture gate is closed (engine generation ")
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
                    commitMicCapture (engineFrame.playbackOnly
                                          ? juce::String ("Bluetooth output became active - the take was committed truncated")
                                          : juce::String ("the mic-capture gate closed (engine generation ")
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
        tempoMirrorMilli = controller->doc().tempoMilliBpm;
        quantiseStrengthMirror = controller->doc().quantiseStrength;
        // Story 16a (D6): the bank names' doc mirror seeds in the SAME read.
        bankNamesMirror = controller->doc().bankNames;
    }

    // One undoable SetPadProgramCommand from the mirror's before to the
    // candidate after; on success the mirror stores what it commanded.
    // Story 12: a melodic program (zones, no layers) is a PRESENT slot too —
    // the presence test covers both payloads.
    void commitProgram (int padId, const gc::core::project::PadProgram& after)
    {
        if (engine == nullptr)
            return;
        const auto& before = programs[(std::size_t) padId];
        gc::core::undo::SetPadProgramCommand::Slot beforeSlot;
        if (! before.layers.empty() || ! before.zones.empty())
        {
            beforeSlot.present = true;
            beforeSlot.program = before;
        }
        gc::core::undo::SetPadProgramCommand::Slot afterSlot;
        if (! after.layers.empty() || ! after.zones.empty())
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
        mainView->performGrid().setBankNames (bankNamesMirror);   // story 16a: the BankRow's display names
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
                                       step.probability, step.ratchet, step.length, step.note });
        mainView->stepsPane().setPattern (summary);

        // Story 12: the note editor's feeds — the selected row's melodic truth
        // and the instrument's chromatic base (the program mirror's feed).
        const int row = mainView->stepsPane().getSelectedRow();
        const int rowPadId = mainView->stepsPane().getBank() * gc::core::kPadsPerBank + row;
        const auto& rowProgram = programs[(std::size_t) rowPadId];
        const bool rowIsMelodic = rowProgram.kind == gc::core::kPadProgramKindMelodic && ! rowProgram.zones.empty();
        int keyBase = 0;
        if (rowIsMelodic)
        {
            keyBase = gc::core::kMaxNote;
            for (const auto& zone : rowProgram.zones)
                keyBase = juce::jmin (keyBase, zone.keyLow);
        }
        mainView->stepsPane().setNoteEditorFeeds (rowIsMelodic, keyBase);
    }

    [[nodiscard]] std::vector<gc::ui::PadGrid::ProgramInfo> gridProgramVector() const
    {
        std::vector<gc::ui::PadGrid::ProgramInfo> out;
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
        {
            const auto& program = programs[(std::size_t) padId];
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
                // lowest zone's keyLow — the mapping decision).
                info.zoneCount = (int) program.zones.size();
                info.keyBase = program.zones.front().keyLow;
                for (const auto& zone : program.zones)
                    info.keyBase = juce::jmin (info.keyBase, zone.keyLow);
                info.name = index.nameFor (program.zones.front().hashHex);
            }
            else
            {
                info.layerCount = (int) program.layers.size();
                info.name = index.nameFor (program.layers.front().hashHex);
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
        summary.kind = program.kind;   // story 12: the kind drives the card's branch
        // Story 13 (D5): the Out selector's feed — Master plus the doc's
        // tracks (the tracks mirror, doc order).
        for (const auto& track : tracksMirror)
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
        // Story 12: the melodic zones (the zone rows' fields through the
        // shared param-id space).
        for (const auto& zone : program.zones)
        {
            gc::ui::ProgramEditor::LayerSummary zoneSummary;
            zoneSummary.hashHex = zone.hashHex;
            zoneSummary.name = index.nameFor (zone.hashHex);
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

    [[nodiscard]] std::vector<gc::ui::AssignPane::Entry> libraryEntries() const
    {
        std::vector<gc::ui::AssignPane::Entry> out;
        for (const auto& entry : index.entries())
            out.push_back ({ entry.name, entry.hashHex });
        return out;
    }

    //==========================================================================
    // gc::ui::Mixer::Listener — story 13 (AD-10): every gesture is ONE command
    // (the previews travel the engine's non-undoable channels; the commits
    // build the undoable doc commands against the gate-checked doc mirror).
    //==========================================================================
    void mixerLevelPanPreview (std::int64_t trackId, int level, int pan) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->setMixerPreview (trackId, level, pan));
    }

    void mixerLevelPanCommit (std::int64_t trackId, int level, int pan) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->clearMixerPreview (trackId));
        // The unchanged field keeps the doc's value (the sentinels -1/-101).
        int beforeLevel = -1, beforePan = -1;
        if (controller != nullptr && controller->isOpen() && controller->undo().gate().isQuiescent())
            for (const auto& track : controller->doc().tracks)
                if (track.id == trackId)
                {
                    beforeLevel = track.level;
                    beforePan = track.pan;
                    break;
                }
        const int afterLevel = level >= 0 ? level : beforeLevel;
        const int afterPan = pan >= -100 ? pan : beforePan;
        if (engine != nullptr && afterLevel >= 0 && afterPan >= -100
            && ! (afterLevel == beforeLevel && afterPan == beforePan))
            juce::ignoreUnused (engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetTrackMixerCommand> (trackId, beforeLevel, beforePan, afterLevel, afterPan)));
    }

    void mixerSendPreview (std::int64_t trackId, int bus, int amount) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->setSendPreview (trackId, bus, amount));
    }

    void mixerSendCommit (std::int64_t trackId, int bus, int amount) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->clearSendPreview (trackId));
        int before = 0;
        if (controller != nullptr && controller->isOpen() && controller->undo().gate().isQuiescent())
            for (const auto& track : controller->doc().tracks)
                if (track.id == trackId)
                {
                    for (const auto& send : track.sends)
                        if (send.bus == bus)
                            before = send.amount;
                    break;
                }
        if (engine != nullptr && amount != before)
            juce::ignoreUnused (engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetSendCommand> (trackId, bus, before, amount)));
    }

    void mixerInsertTypeCommit (std::int64_t target, int slot, int type) override
    {
        // The typed row: the before slot (the doc's) and the after (the type
        // switch, its DEFAULT parameter row — the D3 surface). The parameters
        // carry the new type's defaults (the ONE validator's table).
        gc::core::project::InsertSlot before, after;
        if (! insertDocRow (target, slot, before))
            return;
        after = before;
        after.type = type;
        if (type != gc::core::kEffectNone)
        {
            const auto& ranges = gc::core::kEffectParamRanges[type - 1];
            for (int p = 0; p < gc::core::kEffectParamCounts[type - 1]; ++p)
                after.params[p] = ranges[p].def;
            for (int p = gc::core::kEffectParamCounts[type - 1]; p < gc::core::kInsertParamCount; ++p)
                after.params[p] = 0;
        }
        else
            for (int p = 0; p < gc::core::kInsertParamCount; ++p)
                after.params[p] = 0;
        if (engine != nullptr && ! (before == after))
            juce::ignoreUnused (engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetInsertCommand> (target, slot, before, after)));
    }

    void mixerInsertParamPreview (std::int64_t target, int slot, int paramId, int value) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->setInsertPreview (target, slot, paramId, value));
    }

    void mixerInsertParamCommit (std::int64_t target, int slot, int paramId, int value) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->clearInsertPreview (target));
        gc::core::project::InsertSlot before;
        if (! insertDocRow (target, slot, before))
            return;
        auto after = before;
        if (paramId >= 0 && paramId < gc::core::kInsertParamCount)
            after.params[paramId] = value;
        if (engine != nullptr && ! (before == after))
            juce::ignoreUnused (engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetInsertCommand> (target, slot, before, after)));
    }

    void mixerMasterLevelPreview (int level) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->setMixerPreview (gc::core::kNoTrackId, level, -101));   // unused: the master previews ride the dedicated channel
    }

    void mixerMasterLevelCommit (int level) override
    {
        int before = gc::core::kDefaultMasterLevel;
        if (controller != nullptr && controller->isOpen() && controller->undo().gate().isQuiescent())
            before = controller->doc().master.level;
        if (engine != nullptr && level != before)
            juce::ignoreUnused (engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetMasterMixerCommand> (before, level)));
    }

    void mixerMuteSet (std::int64_t trackId, bool enable) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->setTrackMute (trackId, enable));   // D4: ENGINE state (never persisted, never undoable)
    }

    void mixerSoloSet (std::int64_t trackId, bool enable) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->setTrackSolo (trackId, enable));
    }

    void mixerRoutingCommit (int bank, int pad, std::int64_t trackId) override
    {
        // D5: the SAME SetPadProgramCommand either surface commits — the
        // program's copy with only the output field moved.
        const int padId = bank * gc::core::kPadsPerBank + pad;
        if (padId < 0 || padId >= gc::core::kPadCount
            || programs[(std::size_t) padId].layers.empty())
            return;   // routing requires the track to exist first AND the pad to be programmed (D1)
        gc::core::undo::SetPadProgramCommand::Slot before, after;
        before.present = true;
        before.program = programs[(std::size_t) padId];
        after.present = true;
        after.program = programs[(std::size_t) padId];
        after.program.outputTrackId = trackId;
        if (engine != nullptr)
            juce::ignoreUnused (engine->executeDocCommand (
                std::make_unique<gc::core::undo::SetPadProgramCommand> (bank, pad, before, after)));
    }

    void mixerAddTrack() override
    {
        // D1/D8: the doc's once-only max-id+1 allocator and the automatic
        // "Track N" name (the lowest free index 1..8) — the shell derives
        // both; no name prompt, no rename anywhere.
        if (controller == nullptr || ! controller->isOpen()
            || ! controller->undo().gate().isQuiescent() || engine == nullptr)
            return;
        const auto& doc = controller->doc();
        if ((int) doc.tracks.size() >= gc::core::kMaxTracks)
        {
            services.log (LogSeverity::warning,
                          juce::String ("add track refused: the doc carries ")
                              + juce::String ((int) doc.tracks.size()) + " tracks, at the "
                              + juce::String (gc::core::kMaxTracks) + "-track budget");
            return;
        }
        std::int64_t maxId = 0;
        bool usedNames[gc::core::kMaxTracks + 1] {};
        for (const auto& track : doc.tracks)
        {
            maxId = std::max (maxId, track.id);
            for (int n = 1; n <= gc::core::kMaxTracks; ++n)
                if (track.name == juce::String ("Track ") + juce::String (n))
                    usedNames[n] = true;
        }
        int freeIndex = 1;
        while (freeIndex <= gc::core::kMaxTracks && usedNames[freeIndex])
            ++freeIndex;
        gc::core::project::Track track;
        track.id = maxId + 1;
        track.name = juce::String ("Track ") + juce::String (freeIndex);
        track.level = gc::core::kDefaultLevel;
        track.pan = gc::core::kDefaultPan;
        juce::ignoreUnused (engine->executeDocCommand (
            std::make_unique<gc::core::undo::AddTrackCommand> (track)));
    }

    void mixerRemoveTrack (std::int64_t trackId) override
    {
        // D7: removal always confirms first, naming every pad routed to the
        // track (or saying none is); cancelling commits nothing.
        juce::StringArray routed;
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
            if (programs[(std::size_t) padId].outputTrackId == trackId
                && ! programs[(std::size_t) padId].layers.empty())
                routed.add (juce::String ("bank ") + juce::String (padId / gc::core::kPadsPerBank)
                                + " pad " + juce::String (padId % gc::core::kPadsPerBank));
        juce::String text = "Remove track " + juce::String ((juce::int64) trackId) + "? ";
        text << (routed.isEmpty() ? juce::String ("No pads are routed to it.")
                                  : juce::String ("Pads routed to it fall back to Master: ")
                                        + routed.joinIntoString (", ") + ".");
        // The async confirmation (D7: cancelled commits nothing; the commit
        // runs in the dialog's callback — the session outlives its windows'
        // teardown timers, and the shell's tick timer is stopped first).
        auto options = juce::MessageBoxOptions()
                           .withIconType (juce::MessageBoxIconType::QuestionIcon)
                           .withTitle ("Remove track")
                           .withMessage (text)
                           .withButton ("Remove", 1)
                           .withButton ("Cancel", 0);
        juce::AlertWindow::showAsync (options, [this, trackId] (int result) {
            if (result != 1 || engine == nullptr)
                return;
            juce::ignoreUnused (engine->executeDocCommand (
                std::make_unique<gc::core::undo::RemoveTrackCommand> (
                    [&] () -> gc::core::project::Track {
                        for (const auto& track : tracksMirror)
                            if (track.id == trackId)
                                return track;
                        return gc::core::project::Track {};
                    } ())));
        });
    }

    //==========================================================================
    // gc::ui::SessionGrid::Listener — the clip gestures (story 14). Every
    // gesture is exactly ONE command or explicit engine target state
    // (AD-10/AD-22); a refusal surfaces with its reason (the hint line rides
    // the panes' feeds).
    //==========================================================================
    void sessionSlotTapped (int trackIndex, int slotIndex) override
    {
        if (engine == nullptr || mainView == nullptr)
            return;
        // The tap derives from the FED state (the commanded overlay, never
        // stale telemetry — AD-24): the shell keeps the last tick's feed.
        const auto& row = lastSessionFeed.tracks[(std::size_t) juce::jlimit (0, gc::core::kMaxTracks - 1, trackIndex)];
        const auto& cell = row.slots[(std::size_t) juce::jlimit (0, gc::core::kMaxClipsPerTrack - 1, slotIndex)];
        if (cell.clipId != 0)
            selectedSessionClipId = cell.clipId;   // the last-touched slot (the Arrange pane's place gesture)
        // The tap → target derivation is the shared helper (AD-1: one home in
        // the shared tree; the shells stay glue).
        const auto target = gc::ui::SessionGrid::tapTargetFor (row, cell);
        if (! target.send)
        {
            // D2's honest no-op: an empty slot tap does nothing (the hint
            // names why).
            sessionHintText = "the slot is empty: hold it to capture a clip";
            services.log (LogSeverity::info, "session: tapped an empty slot (nothing to launch; hold it to capture)");
            return;
        }
        if (auto status = engine->setClipState (row.trackId, target.clipId); ! status.ok)
            sessionHintText = status.reason;
        else
            sessionHintText = "";
    }

    void sessionSlotCaptureRequested (int trackIndex) override
    {
        if (engine == nullptr)
            return;
        // D7's auto-name: "Clip N" — the lowest free index across ALL tracks
        // (1..kMaxClipsTotal), the D8 track-naming precedent — the shared
        // helper's scan (AD-1: one home in the shared tree).
        const int freeIndex = gc::ui::SessionGrid::freeClipNameIndex (lastSessionFeed);
        if (freeIndex > gc::core::kMaxClipsTotal)
        {
            sessionHintText = "all " + juce::String (gc::core::kMaxClipsTotal) + " clip names are taken";
            services.log (LogSeverity::warning, sessionHintText);
            return;
        }
        std::int64_t trackId = 0;
        {
            gc::core::engine::EngineTelemetryFrame frame;
            if (engine->readEngineTelemetry (frame)
                && trackIndex < frame.sessionFeed.trackCount)
                trackId = frame.sessionFeed.tracks[(std::size_t) trackIndex].trackId;
        }
        if (trackId <= 0)
        {
            sessionHintText = "the track is not in the feed yet (the capture waits for the next tick)";
            services.log (LogSeverity::warning, "session: the capture could not resolve the track id: " + sessionHintText);
            return;
        }
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::AddClipCommand> (
                trackId, juce::String ("Clip ") + juce::String (freeIndex))); ! status.ok)
        {
            // A track with no routed pads refuses naming the track (D7).
            sessionHintText = status.reason;
            services.log (LogSeverity::warning, "session: the clip capture was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void sessionCaptureArmSet (bool armed) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setCaptureArm (armed); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::warning, "session: the capture arm was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    [[nodiscard]] const gc::core::project::Clip* findMirroredClip (std::int64_t clipId) const
    {
        for (const auto& clip : clipsMirror)
            if (clip.id == clipId)
                return &clip;
        return nullptr;
    }

    void sessionClipRenameCommit (std::int64_t clipId, const juce::String& name) override
    {
        if (engine == nullptr)
            return;
        const auto* before = findMirroredClip (clipId);
        if (before == nullptr)
        {
            sessionHintText = "the clip is not in the mirror (a busy gate retried next tick)";
            return;
        }
        auto after = *before;
        after.name = name;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetClipCommand> (*before, after)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::warning, "session: the rename was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void sessionClipLengthCommit (std::int64_t clipId, int lengthBars) override
    {
        if (engine == nullptr)
            return;
        const auto* before = findMirroredClip (clipId);
        if (before == nullptr)
        {
            sessionHintText = "the clip is not in the mirror (a busy gate retried next tick)";
            return;
        }
        auto after = *before;
        after.lengthBars = lengthBars;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetClipCommand> (*before, after)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::warning, "session: the length edit was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void sessionClipFollowCommit (std::int64_t clipId, int follow) override
    {
        if (engine == nullptr)
            return;
        const auto* before = findMirroredClip (clipId);
        if (before == nullptr)
        {
            sessionHintText = "the clip is not in the mirror (a busy gate retried next tick)";
            return;
        }
        auto after = *before;
        after.follow = follow;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetClipCommand> (*before, after)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::warning, "session: the follow edit was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void sessionClipLoadToLive (std::int64_t clipId) override
    {
        if (engine == nullptr)
            return;
        const auto* clip = findMirroredClip (clipId);
        if (clip == nullptr)
        {
            sessionHintText = "the clip is not in the mirror (a busy gate retried next tick)";
            return;
        }
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::LoadClipCommand> (*clip)); ! status.ok)
        {
            // An identity load (the clip's rows already match) is refused —
            // unchanged commits nothing (AD-10).
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "session: load-to-live: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void sessionClipRemove (std::int64_t clipId) override
    {
        if (engine == nullptr)
            return;
        const auto* clip = findMirroredClip (clipId);
        if (clip == nullptr)
        {
            sessionHintText = "the clip is not in the mirror (a busy gate retried next tick)";
            return;
        }
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::RemoveClipCommand> (*clip)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::warning, "session: the remove was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    //==========================================================================
    // gc::ui::ArrangeTimeline::Listener — the span gestures (story 14, D6):
    // ONE undoable SetSpanCommand per gesture; the play toggle is an explicit
    // engine target state (D5).
    //==========================================================================
    void arrangeSpanPlace (std::int64_t clipId, int startBar, int endBar) override
    {
        if (engine == nullptr)
            return;
        gc::core::undo::SetSpanCommand::SpanSlot after;
        after.present = true;
        after.span.clipId = clipId;
        after.span.startBar = startBar;
        after.span.endBar = endBar;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (
                gc::core::undo::SetSpanCommand::SpanSlot {}, after)); ! status.ok)
        {
            // Place with no selected clip refuses naming it; bars beyond the
            // timeline refuse with the bounds.
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "arrange: the place was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void arrangeSpanMove (const gc::core::project::ArrangementSpan& before, int startBar, int endBar) override
    {
        if (engine == nullptr)
            return;
        gc::core::undo::SetSpanCommand::SpanSlot beforeSlot, afterSlot;
        beforeSlot.present = true;
        beforeSlot.span = before;
        afterSlot.present = true;
        afterSlot.span = before;
        afterSlot.span.startBar = startBar;
        afterSlot.span.endBar = endBar;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (beforeSlot, afterSlot)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "arrange: the move was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void arrangeSpanResize (const gc::core::project::ArrangementSpan& before, int endBar) override
    {
        if (engine == nullptr)
            return;
        gc::core::undo::SetSpanCommand::SpanSlot beforeSlot, afterSlot;
        beforeSlot.present = true;
        beforeSlot.span = before;
        afterSlot.present = true;
        afterSlot.span = before;
        afterSlot.span.endBar = endBar;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (beforeSlot, afterSlot)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "arrange: the resize was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void arrangeSpanRemove (const gc::core::project::ArrangementSpan& span) override
    {
        if (engine == nullptr)
            return;
        gc::core::undo::SetSpanCommand::SpanSlot beforeSlot;
        beforeSlot.present = true;
        beforeSlot.span = span;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetSpanCommand> (
                beforeSlot, gc::core::undo::SetSpanCommand::SpanSlot {})); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "arrange: the remove was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void arrangePlaySet (bool enabled) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->setArrangementPlay (enabled); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::warning, "arrange: the play toggle was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    // 2026-12-10: a tap on the bar ruler locates the playhead to that bar.
    void arrangeLocateRequested (int bar) override
    {
        mainViewLocateRequested (bar);
    }

    //==========================================================================
    // gc::ui::ArrangeTimeline::Listener — the region gestures (story 15, D7):
    // ONE undoable command per gesture; an unchanged gesture commits nothing
    // (the pane filters the identity).
    //==========================================================================
    void arrangeRegionSelected (std::int64_t regionId) override
    {
        selectedArrangeRegionId = regionId;
        pushArrangeFeed();
    }

    void arrangeRegionMove (const gc::core::project::AudioRegion& before, int newStartBar) override
    {
        if (engine == nullptr || newStartBar == before.startBar)
            return;
        auto after = before;
        after.startBar = newStartBar;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (before, after)); ! status.ok)
        {
            // A move onto another region on the same track refuses naming both
            // (D6); the hint carries the refusal.
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "arrange: the region move was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void arrangeRegionRemove (const gc::core::project::AudioRegion& region) override
    {
        if (engine == nullptr)
            return;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::RemoveRegionCommand> (region)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "arrange: the region remove was refused: " + status.reason);
        }
        else
        {
            selectedArrangeRegionId = 0;
            sessionHintText = "";
        }
    }

    void arrangeRegionEdit (const gc::core::project::AudioRegion& before,
                            const gc::core::project::AudioRegion& after) override
    {
        if (engine == nullptr || before == after)
            return;   // an unchanged gesture commits nothing (the identity filter)
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (before, after)); ! status.ok)
        {
            // A trim past the source or a fade past the cap refuses naming the
            // numbers; the hint carries it.
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "arrange: the region edit was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    //==========================================================================
    // gc::ui::ArrangeTimeline::Listener — the Export card (story 16, CAP-13/
    // AD-16): the shell opens the platform picker (a file for the mix, a
    // folder for stems) and drives the exporter on the message thread in
    // bounded chunks (the story-16a posture — no worker thread, no doc race).
    //==========================================================================
    void arrangeExportRequested (bool stems, int bitDepth, int sampleRateHz) override
    {
        if (engine == nullptr || controller == nullptr || ! controller->isOpen() || exportBusy_)
            return;
        exportStems_ = stems;
        exportBitDepth_ = bitDepth;
        exportRate_ = sampleRateHz;

        const auto initial = juce::File::getSpecialLocation (juce::File::userHomeDirectory)
                                 .getChildFile (stems ? "stems" : "mixdown.wav");
        exportChooser_ = std::make_unique<juce::FileChooser> (stems ? "Choose the stems' folder" : "Export the mix",
                                                             initial, stems ? "" : "*.wav", true);
        const int flags = stems
                              ? (juce::FileBrowserComponent::openMode
                                 | juce::FileBrowserComponent::canSelectDirectories)
                              : (juce::FileBrowserComponent::saveMode
                                 | juce::FileBrowserComponent::canSelectFiles
                                 | juce::FileBrowserComponent::warnAboutOverwriting);
        exportChooser_->launchAsync (flags, [this] (const juce::FileChooser& chooser)
        {
            const auto chosen = chooser.getResult();
            if (chosen == juce::File())
                return;
            if (exportStems_)
                startExport (chosen.getFullPathName(), chosen.getFullPathName());
            else
                startExport (chosen.getFullPathName(), {});
        });
    }

    void arrangeExportCancelled() override
    {
        if (exporter_ != nullptr)
            exporter_->cancel();
        finishExport (/* cancelled */ true);
    }

    // Opens the export's own render engine and the destination writers; on a
    // refusal the pane's card shows the named reason (never a silent no-op).
    void startExport (const juce::String& outputPath, const juce::String& stemDirectory)
    {
        if (exportBusy_ || engine == nullptr || controller == nullptr)
            return;
        exporter_ = std::make_unique<gc::core::mixdown::MixdownExporter> (*controller, fs, services);
        gc::core::mixdown::ExportRequest request;
        request.stems = exportStems_;
        request.bitDepth = exportBitDepth_;
        request.sampleRateHz = exportRate_;
        gc::core::engine::EngineTelemetryFrame frame;
        if (engine->readEngineTelemetry (frame))
            request.trackFlags = frame.trackFlags;   // the live mute/solo state carries over

        const auto status = exporter_->begin (request, outputPath, stemDirectory);
        if (! status.ok)
        {
            exportMessage_ = status.reason;
            exportDone_ = true;
            exportBusy_ = false;
            exporter_.reset();
            pushExportFeed();
            services.log (LogSeverity::warning, "export: " + status.reason);
            return;
        }
        exportBusy_ = true;
        exportDone_ = false;
        exportMessage_ = {};
        exportFramesDone_ = 0;
        exportFramesTotal_ = 0;
        exportFilesWritten_ = 0;
        exportTimer_.startTimerHz (60);
        pushExportFeed();
    }

    // One bounded chunk per timer callback: the message thread stays responsive
    // and no UI command can interleave with the exporter's doc reads.
    void tickExport()
    {
        if (! exportBusy_ || exporter_ == nullptr)
        {
            exportTimer_.stopTimer();
            return;
        }
        gc::core::mixdown::ExportProgress progress;
        const bool finished = exporter_->renderChunk (gc::core::kExportChunkFrames, progress);
        exportFramesDone_ = progress.framesDone;
        exportFramesTotal_ = progress.framesTotal;
        exportFilesWritten_ = progress.filesWritten;
        if (! finished)
        {
            pushExportFeed();
            return;
        }
        const bool ok = exporter_->result().ok;
        exportMessage_ = ok ? "wrote " + juce::String (exportFilesWritten_) + " file(s) | "
                                  + juce::String ((juce::int64) progress.framesTotal) + " frames | "
                                  + juce::String (exportBitDepth_) + "-bit / " + juce::String (exportRate_) + " Hz"
                            : exporter_->result().reason;
        finishExport (/* cancelled */ false);
    }

    void finishExport (bool cancelled)
    {
        juce::ignoreUnused (cancelled);
        exportBusy_ = false;
        exportDone_ = true;
        exporter_.reset();
        exportTimer_.stopTimer();
        pushExportFeed();
    }

    // The Arrange feed is rebuilt every 10 Hz tick; the export state rides it
    // (the card's busy/progress/result line — the shell's one copy).
    void pushExportFeed()
    {
        exportFeedState_.busy = exportBusy_;
        exportFeedState_.done = exportDone_;
        exportFeedState_.framesDone = exportFramesDone_;
        exportFeedState_.framesTotal = exportFramesTotal_;
        exportFeedState_.filesWritten = exportFilesWritten_;
        exportFeedState_.message = exportMessage_;
        pushArrangeFeed();
    }

    //==========================================================================
    // gc::ui::LibraryPane::Listener — the assign-to-track leg (story 15, D9):
    // the cache mints (or is reused) FIRST, then ONE AddRegionCommand — a
    // region at the playhead's bar (0 when stopped and unmoved), lengthBars =
    // the source duration rounded UP to whole bars, whole-source trim, loop
    // off, fades 0.
    //==========================================================================
    void libraryAssignToTrackChosen (const juce::String& hashHex, std::int64_t trackId) override
    {
        if (engine == nullptr || controller == nullptr || ! controller->isOpen())
            return;
        const juce::String canonical = hashHex.toLowerCase();
        // The asset auto-add rides the command; the index must know the entry
        // (it does — the chooser lists index entries).
        std::int64_t storedFrames = 0;
        int storedRate = (int) gc::core::kDefaultSampleRateHz;
        for (const auto& entry : index.entries())
            if (entry.hashHex == canonical)
            {
                storedFrames = entry.meta.lengthSamples;
                storedRate = entry.meta.sampleRate;
                break;
            }
        const auto& doc = controller->doc();
        const int rateHz = doc.sampleRate;
        const std::int64_t projectFrames = gc::core::undo::regionSourceFramesAtProjectRate (storedFrames, storedRate, rateHz);
        if (projectFrames <= 0)
        {
            sessionHintText = "assign refused: the source carries no frames";
            return;
        }
        // The cache mints first (D3/D12 — the assign flow's mint-then-place).
        juce::String cachePath;
        std::int64_t cacheFrames = 0;
        juce::String mintReason;
        if (auto status = captureImporter().mintStreamCache (canonical, rateHz, cachePath, cacheFrames, mintReason); ! status.ok)
        {
            // A failed mint is a NAMED refusal (D12), never a silent gap.
            sessionHintText = "stream cache: " + mintReason;
            services.log (LogSeverity::warning, "library: the stream cache mint failed: " + mintReason);
            return;
        }
        // The playhead's bar: 0 when the transport is stopped and has not
        // moved (D9).
        gc::core::engine::RtTelemetryFrame rt;
        std::int64_t playheadBar = 0;
        if (engine->readRtTelemetry (rt))
            playheadBar = gc::core::engine::Transport::barIndexAtSamples (rt.playheadSamples, rateHz, doc.tempoMilliBpm);
        const int lengthBars = gc::core::undo::regionLengthBarsForSource (projectFrames, rateHz, doc.tempoMilliBpm);
        gc::core::project::AudioRegion region;
        region.trackId = trackId;
        region.name = gc::core::undo::nextRegionAutoName (doc);
        region.hashHex = canonical;
        region.startBar = (int) playheadBar;
        region.lengthBars = lengthBars;
        region.sourceOffsetFrames = 0;
        region.sourceLengthFrames = projectFrames;
        region.fadeInFrames = 0;
        region.fadeOutFrames = 0;
        region.loop = 0;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::AddRegionCommand> (region)); ! status.ok)
        {
            // The budgets/overlaps refuse naming both (D6) or the budget (the
            // I/O matrix's refusal row). 2026-12-10 (hands-check W91): the
            // strip must NAME it — the RT relay only carries "command
            // refused", so the reason rides the amber notice (3 s).
            sessionHintText = status.reason;
            assignNoticeText = juce::String ("refused: ") + status.reason;
            assignNoticeTicks = 30;
            services.log (LogSeverity::info, "library: the assign to track was refused: " + status.reason);
        }
        else
            sessionHintText = "";
        pushArrangeFeed();
    }

    // Story 15 (D12): the prewarm — the shells mint caches for every region
    // asset at project open and on a doc-revision change (visible progress;
    // a failed mint names the asset and the stage). The bounded readPeaks
    // cache rides the same walk (the region lanes' waveforms — no decode on
    // the UI thread).
    void prewarmRegionCaches()
    {
        if (controller == nullptr || ! controller->isOpen())
            return;
        const auto& doc = controller->doc();
        const int rateHz = doc.sampleRate;
        for (const auto& region : doc.regions)
        {
            if (regionCacheReady.find (region.id) != regionCacheReady.end()
                && regionPeaks.find (region.id) != regionPeaks.end())
            {
                // 2026-12-10 (hands-check W90): the memo must never outlive the
                // cache. A cache deleted underneath a running session kept the
                // lane MISS forever, because the prewarm trusted the memo and
                // never re-minted. Verify the file before trusting it.
                gc::core::io::EntryType type = gc::core::io::EntryType::none;
                const juce::String path = gc::core::project::Importer::streamCachePathFor (
                    gc::core::project::ProjectController::libraryStoreDirectoryFor (services),
                    region.hashHex, rateHz);
                const auto exists = fs.entryType (path, type);
                if (exists.ok && type == gc::core::io::EntryType::file)
                    continue;
                regionCacheReady.erase (region.id);
                services.log (LogSeverity::info, "prewarm: the stream cache for '" + region.name
                                                    + "' vanished from disk - re-minting");
            }
            juce::String cachePath;
            std::int64_t cacheFrames = 0;
            juce::String mintReason;
            if (auto status = captureImporter().mintStreamCache (region.hashHex, rateHz, cachePath, cacheFrames, mintReason); ! status.ok)
            {
                // A failed mint is a named refusal naming the asset and the
                // stage; the streamer's missing state carries the track side.
                services.log (LogSeverity::warning,
                              "prewarm: the stream cache for '" + region.name + "' (" + region.hashHex
                                  + ") failed: " + mintReason);
                continue;
            }
            services.log (LogSeverity::info, "prewarm: the stream cache for '" + region.name + "' is ready ("
                                               + juce::String ((juce::int64) cacheFrames) + " frames)");
            // The bounded peak cache (the story-11 readPeaks path, 64 buckets).
            std::vector<gc::core::project::Importer::PeakBucket> buckets;
            if (captureImporter().readPeaks (region.hashHex, 64, buckets).ok && (int) buckets.size() == 64)
            {
                std::array<float, 64> peaks {};
                for (int b = 0; b < 64; ++b)
                    peaks[(std::size_t) b] = juce::jlimit (0.0f, 1.0f,
                                                           std::max (-buckets[(std::size_t) b].minValue,
                                                                     buckets[(std::size_t) b].maxValue));
                regionPeaks[region.id] = peaks;
            }
            regionSourceTotals[region.id] = regionSourceFramesAtProjectRateCached (region.hashHex, rateHz);
            regionCacheReady.insert (region.id);
        }
    }

    // The source's project-rate length cache (the card's trim bound; the
    // library index meta is the ONE source).
    [[nodiscard]] std::int64_t regionSourceFramesAtProjectRateCached (const juce::String& hashHex, int rateHz)
    {
        std::int64_t storedFrames = 0;
        int storedRate = rateHz;
        for (const auto& entry : index.entries())
            if (entry.hashHex == hashHex)
            {
                storedFrames = entry.meta.lengthSamples;
                storedRate = entry.meta.sampleRate;
                break;
            }
        return gc::core::undo::regionSourceFramesAtProjectRate (storedFrames, storedRate, rateHz);
    }

    // Story 15: the Arrange feed's completion — the clips' list, the audio
    // regions (the full records + the shells' peak cache), the stream states
    // (by trackId), the bar scale and the UI-transient selection/hint. The
    // 10 Hz tick composes trackIds/trackNames and calls this.
    void completeArrangeFeed (const gc::core::engine::EngineTelemetryFrame& engineFrame,
                              gc::ui::ArrangeTimeline::Feed& arrangeFeed)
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
                arrangeFeed.clipNames.add (juce::String::fromUTF8 (cell.name));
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
                    ? regionSourceTotals[region.id]
                    : region.sourceOffsetFrames + region.sourceLengthFrames);
        }
        // The stream states (the TrackAudioFeed, keyed by trackId) — per lane
        // AND per region.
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
        arrangeFeed.exportState = exportFeedState_;
    }

    // The region gestures' re-push (a fresh engine frame; the tick covers the
    // steady state).
    void pushArrangeFeed()
    {
        if (mainView == nullptr || engine == nullptr)
            return;
        gc::core::engine::EngineTelemetryFrame engineFrame;
        if (! engine->readEngineTelemetry (engineFrame))
            return;
        gc::ui::ArrangeTimeline::Feed arrangeFeed;
        arrangeFeed.arrange = engineFrame.arrangeFeed;
        for (int t = 0; t < engineFrame.sessionFeed.trackCount; ++t)
        {
            const auto& row = engineFrame.sessionFeed.tracks[(std::size_t) t];
            arrangeFeed.trackIds.push_back (row.trackId);
            arrangeFeed.trackNames.add (juce::String::fromUTF8 (row.name));
        }
        completeArrangeFeed (engineFrame, arrangeFeed);
        mainView->arrangePane().setFeed (arrangeFeed);
    }

    // The gate-checked doc insert row for one target (a track id, or
    // kNoTrackId = master, D6).
    [[nodiscard]] bool insertDocRow (std::int64_t target, int slot, gc::core::project::InsertSlot& out) const
    {
        if (controller == nullptr || ! controller->isOpen()
            || ! controller->undo().gate().isQuiescent())
            return false;
        const auto& doc = controller->doc();
        if (target == gc::core::kNoTrackId)
        {
            if (slot < 0 || slot >= gc::core::kMaxMasterInserts)
                return false;
            out = doc.master.inserts[slot];
            return true;
        }
        for (const auto& track : doc.tracks)
            if (track.id == target)
            {
                if (slot < 0 || slot >= gc::core::kMaxInsertsPerTrack)
                    return false;
                out = track.inserts[(std::size_t) slot];
                return true;
            }
        return false;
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
            auto* view = new gc::ui::MainView (session, session, session, session, session, session, session,
                                               /*compact*/ false);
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
                if (hasEngine)
                    session.mainView->performGrid().setPerformanceDisabled (engineFrame.playbackOnly);   // story 18

                // The selection's one home is the grid; the shell's editor feed
                // mirrors it every tick (an Assign/Mute-mode tap moves the
                // editor's feed exactly when the grid's highlight moves).
                if (session.mainView != nullptr)
                {
                    const int newSelectedPadId = session.mainView->performGrid().getSelectedPadId();
                    if (newSelectedPadId != session.selectedPadId)
                    {
                        session.selectedPadId = newSelectedPadId;
                        // Story-19 hands-check (2026-12-11): the editor feed
                        // must FOLLOW a selection change (the melodic play path
                        // and the Assign/Mute-mode taps move only the grid's
                        // selection; without this push the Program tab showed a
                        // stale card - the Windows twin of the Android fix).
                        session.pushProgramsToViews();
                    }
                }

                // Story-19 hands-check (2026-12-11): the Steps pane's row feed
                // must follow its bank/row selection too - the note editor's
                // melodic truth and key base are resolved by the shell at push
                // time (the Windows twin of the Android fix).
                if (session.mainView != nullptr)
                {
                    const auto& steps = session.mainView->stepsPane();
                    if (steps.getBank() != session.lastStepsBank || steps.getSelectedRow() != session.lastStepsRow)
                    {
                        session.lastStepsBank = steps.getBank();
                        session.lastStepsRow = steps.getSelectedRow();
                        session.pushPatternToViews();
                    }
                }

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
                    session.lastEngineDocRevision = engineFrame.docRevision;
                    state.tempoMilliBpm = engineFrame.tempoMilliBpm;
                    session.serviceTempoMirror (engineFrame.tempoMilliBpm);
                    state.metronome = engineFrame.metronomeEnabled;   // the engine's reflected target state
                    // Story 10 (AD-22/AD-24): the engine's reflected record
                    // arm / note repeat (the taps derive from the shell's
                    // commanded overlays), and the record surfaces' doc
                    // values ride the pattern feed.
                    state.recordArmed = engineFrame.recordArmed;
                    state.noteRepeat = engineFrame.noteRepeatEnabled;
                    state.countInBars = engineFrame.patternFeed.countInBars;
                    state.quantiseStrength = engineFrame.patternFeed.quantiseStrength;
                    state.playbackOnly = engineFrame.playbackOnly;   // story 18: the persistent warning's feed
                }
                if (session.assignNoticeTicks > 0 && --session.assignNoticeTicks == 0)
                    session.assignNoticeText.clear();
                state.noticeText = session.assignNoticeText;
                session.mainView->setTransportState (state);

                // Story 10 (AD-24): the mirror re-sync — on a doc-revision
                // change the shells' pattern/count-in/strength/tier mirrors
                // re-sync from the engine's pattern feed (the undo op moves
                // the doc outside this shell's commands; this is the story-6
                // ledger's prescribed settle path, without a UI-thread doc
                // read).
                // Story 22: a project reset lands the doc revision at 0, which
                // the shells may already have seen - the reset generation is the
                // re-seed trigger (every mirror, plus the panes' feeds).
                if (hasEngine && engineFrame.resetGeneration != session.lastSeenResetGeneration)
                {
                    session.lastSeenResetGeneration = engineFrame.resetGeneration;
                    session.lastSeenDocRevision = engineFrame.docRevision;
                    session.resyncMirrorsFromFeed (engineFrame.patternFeed);
                    session.lastSessionFeed = engineFrame.sessionFeed;
                    session.pushLibraryFeeds();   // the chooser's track list is empty after the reset
                    session.pushArrangeFeed();
                }
                if (hasEngine && engineFrame.docRevision != session.lastSeenDocRevision)
                {
                    session.lastSeenDocRevision = engineFrame.docRevision;
                    session.resyncMirrorsFromFeed (engineFrame.patternFeed);
                    // Story 15 (D12): the prewarm rides the doc-revision change
                    // — a newly assigned region's cache mints (or is reused)
                    // on the next tick, off the gesture path.
                    session.prewarmRegionCaches();
                }

                // 2026-12-10 (hands-check W90): SELF-HEAL. The engine's missing
                // state is the authority on a vanished cache, so a deleted
                // cache recovers while the app just sits there — no doc edit
                // needed. Bounded to once per 50 ticks (5 s) so an asset that
                // genuinely cannot mint cannot spam the log.
                if (hasEngine)
                {
                    if (session.prewarmSelfHealTicks > 0)
                        --session.prewarmSelfHealTicks;
                    else
                    {
                        bool anyMissing = false;
                        for (int t = 0; t < engineFrame.trackAudioFeed.trackCount; ++t)
                            if (engineFrame.trackAudioFeed.tracks[(std::size_t) t].state
                                == gc::core::engine::StreamState::missing)
                            {
                                anyMissing = true;
                                break;
                            }
                        if (anyMissing)
                        {
                            session.prewarmRegionCaches();   // re-mints what is gone (the memo now verifies the file)
                            session.prewarmSelfHealTicks = 50;
                        }
                    }
                }
                if (hasRt)
                    session.lastRefusalStamp = rt.refusal.stamp;
                if (hasEngine)
                    session.servicePresetVerdict (engineFrame.docRevision, rt.refusal);
                if (hasEngine)
                    session.serviceResetVerdict (engineFrame);
                if (session.mainView != nullptr && session.mainView->stepsPane().presetCardOpen())
                    session.pushPresetKitReport();

                // Story 12: the stale program mirrors' reseed retry — a digest
                // change whose gate-checked doc read was skipped (a command
                // mid-application) retries on every tick until it lands.
                session.reseedStaleProgramMirrors();

                // The editor's engine-state feed: the ACTIVITY chips (AD-24).
                if (hasEngine)
                    session.mainView->editor().setMuteGroupActivity (engineFrame.muteGroupMask);

                // Story 13 (AD-24): the Mixer pane's feed — the strips/master
                // values, the mute/solo flags and the pads' routing (the
                // pattern feed's digests), re-seeded from telemetry (the
                // engine feed is the one copy the shells read).
                if (hasEngine)
                {
                    gc::ui::Mixer::Feed mixerFeed;
                    mixerFeed.mixer = engineFrame.mixerFeed;
                    mixerFeed.flags = engineFrame.trackFlags;
                    for (int padId = 0; padId < gc::core::kPadCount; ++padId)
                        mixerFeed.digest[padId] = engineFrame.patternFeed.programDigest[padId];
                    session.mainView->mixerPane().setFeed (mixerFeed);
                }

                // Story 14 (AD-24): the Session/Arrange panes' feeds — the
                // engine's SessionFeed/ArrangeFeed are the one copies the
                // shells read (the clips/spans are doc mirrors; the
                // outlines/capture/arrangement-play flags are engine state).
                // The selection (the last-touched session slot) is
                // UI-transient (AD-24).
                if (hasEngine)
                {
                    gc::ui::SessionGrid::Feed sessionFeed;
                    sessionFeed.session = engineFrame.sessionFeed;
                    sessionFeed.selectedClipId = session.selectedSessionClipId;
                    sessionFeed.hint = session.sessionHintText;
                    session.lastSessionFeed = engineFrame.sessionFeed;   // the taps derive from the fed state (AD-24)
                    session.mainView->sessionPane().setFeed (sessionFeed);

                    gc::ui::ArrangeTimeline::Feed arrangeFeed;
                    arrangeFeed.arrange = engineFrame.arrangeFeed;
                    for (int t = 0; t < engineFrame.sessionFeed.trackCount; ++t)
                    {
                        const auto& row = engineFrame.sessionFeed.tracks[(std::size_t) t];
                        arrangeFeed.trackIds.push_back (row.trackId);
                        arrangeFeed.trackNames.add (juce::String::fromUTF8 (row.name));
                    }
                    session.completeArrangeFeed (engineFrame, arrangeFeed);
                    session.mainView->arrangePane().setFeed (arrangeFeed);
                }

                // Story 12: the source card's peaks feed — the SELECTED ZONE's
                // blob read through the Importer's peaks path (off-RT, the
                // guarded decode), cached by (pad, zone, hash) so the 10 Hz
                // tick re-reads nothing while the selection stands. The domain
                // is the index row's decoded length in the STORED-RATE domain
                // (the loop points' own persisted domain — the handles sit
                // where the doc puts them).
                session.feedSourceCardPeaks();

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
            bool reopenedNow = false;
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
                reopenedNow = poll.reason.contains ("reopened");
            }

            // Story 18 (AD-12/AD-21): the output-route classification — every
            // tenth tick (1 Hz) and immediately after a reopen (the new
            // stream's device). The engine's gate is the truth; this only
            // reports.
            if (session.outputRoute != nullptr && session.engine != nullptr)
            {
                if (reopenedNow || ++routePollCountdown >= 10)
                {
                    routePollCountdown = 0;
                    session.applyOutputRoute (session.outputRoute->pollOutputRoute());
                }
            }

            // Story 11: the capture flow's tick — the drain, the card feed and
            // the finalise paths (the cap, a gate close, an adapter failure)
            // ride the shell's existing 10 Hz tick (no new thread roles, AD-3).
            session.tickCapture();

            // Story 16a: the import thread's guarded feed applies here (the
            // busy state's observable contract).
            session.pushPendingImportFeed();
        }

        UiSession& session;
        juce::String lastPollReason;
        int routePollCountdown = 0;   // story 18: route classification every tenth tick (1 Hz)
    };

    //==========================================================================
    // Story 16 (CAP-13/AD-16): the export chunk driver — one bounded chunk per
    // 60 Hz callback on the MESSAGE thread, so no UI command can interleave
    // with the exporter's doc reads (the story-16a bounded-chunk posture).
    //==========================================================================
    class ExportTimer final : private juce::Timer
    {
    public:
        explicit ExportTimer (UiSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::startTimerHz;
        using juce::Timer::stopTimer;

    private:
        void timerCallback() override { session.tickExport(); }
        UiSession& session;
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

    // Story 12: the NOTE-QUALIFIED lookup/clear (the note editor's and the
    // NOTE-mode takes' record identity — a chord on one pad is several
    // note-keyed records on the same slot).
    static const gc::core::project::PatternStep* findNoteRecord (const gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex, int note)
    {
        for (const auto& step : pattern.steps)
            if (step.bank == bank && step.pad == pad && step.step == stepIndex && step.note == note)
                return &step;
        return nullptr;
    }

    static void eraseNoteRecord (gc::core::project::Pattern& pattern, int bank, int pad, int stepIndex, int note)
    {
        for (auto it = pattern.steps.begin(); it != pattern.steps.end(); ++it)
            if (it->bank == bank && it->pad == pad && it->step == stepIndex && it->note == note)
            {
                pattern.steps.erase (it);
                return;
            }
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

        // Story 13: the TRACKS mirror re-seed (the tracks mirror feeds the
        // Out selector and the mixer commands' doc rows) — a gate-checked
        // read, the same discipline the program mirrors use.
        if (controller != nullptr && controller->isOpen() && controller->undo().gate().isQuiescent())
        {
            tracksMirror = controller->doc().tracks;
            // Story 14: the CLIPS mirror rides the same gate-checked read —
            // the Session pane's edit gestures build their SetClip /
            // LoadClip commands' before/after from it (the doc rows).
            clipsMirror = controller->doc().clips;
            // Story 16a (D6): the BANK-NAME mirror rides the same re-sync —
            // an undone ImportPadKitCommand restores the doc's names, and the
            // BankRow must follow (the doc-revision change surfaces here).
            bankNamesMirror = controller->doc().bankNames;
        }

        // Story 12: the PROGRAM digest re-seed - the story-10 ledger item's
        // settle. A doc revision this shell did not command (an undone
        // SetPadProgramCommand) lands here; a digest change (kind + layer/
        // zone count + the first hash's key, per pad) flags that pad's full
        // mirror copy stale, and the gate-checked re-seed (retried every tick
        // until the gate allows the doc read) replaces the copy - the grid's
        // badges AND the editor's feed follow the undo.
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
        {
            const auto& row = feed.programDigest[padId];
            auto& mirrored = programDigestMirror[(std::size_t) padId];
            if (mirrored.kind == row.kind && mirrored.layerCount == row.layerCount
                && mirrored.zoneCount == row.zoneCount && mirrored.firstHashKey == row.firstHashKey
                && mirrored.programKey == row.programKey)
                continue;
            mirrored = row;
            programMirrorStale[(std::size_t) padId] = true;
        }
        reseedStaleProgramMirrors();
        pushProgramsToViews();
    }

    // The stale program mirrors' re-seed: a GATE-CHECKED doc read (the same
    // quiescence discipline the autosave's save path runs - the ledgered
    // plain-counter race class applies and is accepted there). A busy gate
    // retries on the next tick (commands apply in microseconds on the engine
    // thread; the 10 Hz tick outpaces any real delay).
    void reseedStaleProgramMirrors()
    {
        bool anyStale = false;
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
            if (programMirrorStale[(std::size_t) padId])
            {
                anyStale = true;
                break;
            }
        if (! anyStale || controller == nullptr || ! controller->isOpen())
            return;
        if (! controller->undo().gate().isQuiescent())
            return;   // a command is mid-application: the next tick retries
        const auto& doc = controller->doc();
        bool changed = false;
        for (int padId = 0; padId < gc::core::kPadCount; ++padId)
        {
            if (! programMirrorStale[(std::size_t) padId])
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
            if (! (programs[(std::size_t) padId] == resolved))
            {
                programs[(std::size_t) padId] = resolved;
                changed = true;
            }
            programMirrorStale[(std::size_t) padId] = false;
        }
        if (changed)
            services.log (LogSeverity::info,
                          "program mirrors re-seeded from the doc (the pattern feed's digest flagged the change; "
                          "undone program edits surface here)");
    }

    // Story 12: the source card's peaks feed — the SELECTED ZONE's blob read
    // through the Importer's peaks path (the guarded decode, off-RT), cached
    // by (pad, zone, hash) so the 10 Hz tick re-reads nothing while the
    // selection stands. The domain is the index row's decoded length in the
    // STORED-RATE domain — the loop points' own persisted domain (the
    // handles sit where the doc puts them, exactly the editor-honesty rule).
    void feedSourceCardPeaks()
    {
        if (mainView == nullptr || selectedPadId < 0)
            return;
        auto& editor = mainView->editor();
        if (! editor.isMelodic() || selectedPadId >= (int) programs.size())
            return;
        const int zone = editor.selectedZoneIndex();
        const auto& program = programs[(std::size_t) selectedPadId];
        if (zone < 0 || zone >= (int) program.zones.size())
            return;
        const auto& zoneRecord = program.zones[(std::size_t) zone];
        if (peaksFeedPad == selectedPadId && peaksFeedZone == zone && peaksFeedHash == zoneRecord.hashHex)
            return;   // the cached feed stands (the entry is immutable — AD-6)

        std::vector<gc::core::project::Importer::PeakBucket> buckets;
        std::int64_t domainLength = 0;
        if (const auto* row = findLibraryRow (zoneRecord.hashHex); row != nullptr)
            domainLength = row->meta.lengthSamples;
        if (captureImporter().readPeaks (zoneRecord.hashHex, 256, buckets).ok)
        {
            std::vector<float> peaks;
            peaks.reserve (buckets.size());
            for (const auto& bucket : buckets)
                peaks.push_back (bucket.maxValue);   // the max envelope (the wave's paint reads one line per bucket)
            editor.setSourceWaveform (peaks, domainLength);
        }
        // The failure memoizes too: a failing readPeaks must never re-run the
        // guarded decode at 10 Hz forever — the card stays honestly empty and
        // a later selection change retriggers the read.
        peaksFeedPad = selectedPadId;
        peaksFeedZone = zone;
        peaksFeedHash = zoneRecord.hashHex;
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

    ConsolePlatformServices& services;
    gc::shell::windows::PlainFsAdapter fs;
    gc::core::project::LibraryIndex index;
    std::unique_ptr<gc::core::project::ProjectController> controller;
    std::unique_ptr<gc::core::engine::Engine> engine;
    std::unique_ptr<gc::shell::windows::WasapiAudioPort> audioPort;
    // Story 18: the output-route classifier (shell-owned detection, AD-12);
    // the engine's playback-only gate is the truth (AD-21).
    std::unique_ptr<gc::shell::windows::WasapiOutputRouteSource> outputRoute;
    juce::String projectPath;

    // Story 11 (AD-24): the mic-capture flow's homes — the capture DEVICE is
    // shell-owned (the port below), the recorder (stream, ring, PCM store) is
    // capture-port/recorder state (never persisted, never engine state), the
    // open-refusal/retry flags are UI-transient card state, and the auto-name
    // counter counts this shell's commits.
    gc::shell::windows::WasapiCapturePort capturePort { services };
    gc::core::io::CaptureRecorder recorder;
    std::unique_ptr<gc::core::project::Importer> captureImporter_;
    // Story 16a: the pack flow's homes - the guarded import feed (the
    // background thread's channel, the 10 Hz tick applies it), the phase-1
    // analysis handover (D5's pending confirmation), the chooser and the
    // bank-name mirror (PROJECT state fed by the accepted ImportPadKitCommand).
    std::unique_ptr<juce::FileChooser> packChooser_;
    std::unique_ptr<std::thread> importThread_;
    std::atomic<bool> importThreadAlive_ { false };
    std::atomic<bool> importAbort_ { false };
    mutable std::mutex importFeedMutex_;
    gc::ui::LibraryPane::ImportFeed pendingImportFeed_ {};
    bool importFeedDirty_ = false;
    gc::core::project::PackImporter::Analysis pendingPackAnalysis_;
    std::vector<int> pendingPackTargets_;
    juce::String packTitle_;
    std::map<juce::String, juce::StringArray> packSampleTags_;
    int ignoredLoosePicks_ = 0;   // a mixed pack+loose pick: the loose count (stated in the summary)
    // Story 16 (CAP-13/AD-16): the export driver's homes — the destination
    // chooser, the exporter (message-thread bounded chunks), and the
    // busy/progress/result the Export card reads through the Arrange feed.
    std::unique_ptr<juce::FileChooser> exportChooser_;
    std::unique_ptr<gc::core::mixdown::MixdownExporter> exporter_;
    ExportTimer exportTimer_ { *this };
    gc::ui::ArrangeTimeline::Feed::ExportState exportFeedState_ {};
    bool exportBusy_ = false;
    bool exportDone_ = false;
    bool exportStems_ = false;
    int exportBitDepth_ = gc::core::kExportBitDepth24;
    int exportRate_ = gc::core::kExportRate48000;
    std::int64_t exportFramesDone_ = 0;
    std::int64_t exportFramesTotal_ = 0;
    int exportFilesWritten_ = 0;
    juce::String exportMessage_;
    juce::String captureOpenRefusal_;
    bool captureCommitFailed_ = false;
    int takeCounter_ = 1;

    // The rendered program mirror (story 7): seeded from the doc before the
    // engine starts, then updated from the commands this shell issues. An
    // empty layers list = the pad is unassigned.
    std::array<gc::core::project::PadProgram, gc::core::kPadCount> programs {};
    // Story 16a (D6): the banks' display-name mirror - PROJECT state, seeded
    // before the engine starts and updated only from accepted
    // ImportPadKitCommands (the story-7 mirror pattern).
    std::array<juce::String, gc::core::kPadBanks> bankNamesMirror {};
    // Story 13: the tracks mirror (the Out selector's feed and the mixer
    // commands' doc rows; re-seeded with the pattern feed's revision).
    std::vector<gc::core::project::Track> tracksMirror;
    // Story 14: the clips mirror (the Session pane's edit commands' doc rows;
    // the same gate-checked re-seed).
    std::vector<gc::core::project::Clip> clipsMirror;
    // Story 14: the last-touched session slot's clip (the UI-transient
    // selection the Arrange pane's place gesture reads, AD-24) and the
    // session/arrange panes' refusal/hint line (stale-but-honest, the
    // transport strip's refusal readout rule). The session feed's last copy
    // is what the taps derive from (the commanded overlay, AD-24).
    std::int64_t selectedSessionClipId = 0;
    juce::String sessionHintText;
    gc::core::engine::SessionFeed lastSessionFeed {};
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
    int tempoMirrorMilli = gc::core::kDefaultTempoMilliBpm;   // the tempo drawer's doc mirror
    int tempoCommandsInFlight = 0;      // ticks of optimistic tolerance after an enqueue
    // Story 20 follow-up: a short-lived friendly notice in the transport strip
    // (e.g. "Already assigned to B3-0 (Virus Reese)"). UI-transient, 30 ticks.
    juce::String assignNoticeText;
    int assignNoticeTicks = 0;
    int quantiseStrengthMirror = gc::core::kDefaultQuantiseStrength;
    bool commandedRecordArm = false;    // the record button's commanded overlay (loopback-1)
    bool commandedNoteRepeat = false;   // the note-repeat toggle's commanded overlay (loopback-1)
    std::int64_t lastSeenDocRevision = -1;   // the mirror re-sync's trigger watermark
    std::uint32_t lastSeenResetGeneration = 0;   // story 22: the project-reset re-seed trigger (revision lands at 0)
    int prewarmSelfHealTicks = 0;            // 2026-12-10: the missing-cache re-mint cooldown (50 ticks = 5 s)
    // Story 20: the preset verdict watcher's last-known telemetry watermarks.
    std::int64_t lastEngineDocRevision = -1;
    std::uint64_t lastRefusalStamp = 0;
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
    };
    PresetApplyPending presetPending;
    // Story 22 / epic-1 retro A3 (F2): the reset verdict watcher's state.
    struct ResetVerdictPending
    {
        bool active = false;
        std::uint32_t generation = 0;   // resetGeneration sampled at issue
        std::uint64_t stamp = 0;        // engine refusal stamp sampled at issue
        int ticks = 0;
        bool micTakeCommitted = false;  // an open mic take went into the kept library first
    };
    ResetVerdictPending resetPending;
    int selectedPadId = 0;   // UI-transient: the editor's feed (pad 0 by default)
    int lastStepsBank = -1;  // story 19: the Steps pane's fed bank/row (the tick's change gate)
    int lastStepsRow = -1;

    // Story 12: the program digest mirror + the stale flags — the pattern
    // feed's per-pad digest (kind + layer/zone count + the first hash's key)
    // is compared on every revision change; a flagged pad's full copy
    // re-seeds through the gate-checked doc read (the story-10 ledger item's
    // settle).
    std::array<gc::core::engine::ProgramDigestRow, gc::core::kPadCount> programDigestMirror {};
    std::array<bool, gc::core::kPadCount> programMirrorStale {};

    // Story 12: the source card's peaks-feed cache (the selected zone's
    // identity — the entry is immutable, so the cache is exact).
    int peaksFeedPad = -1;
    int peaksFeedZone = -1;
    juce::String peaksFeedHash;

    // Story 15 (AD-24): the regions' UI-transient caches — the shells'
    // bounded peak cache (the 64-bucket readPeaks output per region asset),
    // the source totals (the card's trim bound, from the index meta) and the
    // prewarm's per-region readiness. The region selection is UI-transient
    // (AD-24).
    std::map<std::int64_t, std::array<float, 64>> regionPeaks;
    std::map<std::int64_t, std::int64_t> regionSourceTotals;
    std::set<std::int64_t> regionCacheReady;
    std::int64_t selectedArrangeRegionId = 0;

    gc::ui::MainView* mainView = nullptr;   // owned by the window's content
    std::unique_ptr<MainWindow> window;
    bool latencyLegEnabled = false;         // --latency-leg (never a launch default)
    TickTimer tickTimer { *this };
    LatencyLegTimer latencyLegTimer { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UiSession)
};
} // namespace

namespace
{
void writeCrashLine (const std::string& line)
{
    char* temp = nullptr;
    size_t tempLen = 0;
    _dupenv_s (&temp, &tempLen, "TEMP");
    const std::string dir = temp != nullptr ? std::string (temp) : std::string (".");
    std::free (temp);
    std::ofstream out (dir + "\\gc-crash.txt", std::ios::app);
    if (out)
    {
        out << line << '\n';
        out.flush();
    }
    std::fprintf (stderr, "%s\n", line.c_str());
    std::fflush (stderr);
}
} // namespace

int main (int argc, char* argv[])
{
    std::set_terminate ([]()
    {
        if (auto e = std::current_exception())
        {
            try { std::rethrow_exception (e); }
            catch (const std::exception& ex) { writeCrashLine (std::string ("TERMINATE std::exception: ") + ex.what()); }
            catch (...) { writeCrashLine ("TERMINATE unknown exception"); }
        }
        else
        {
            writeCrashLine ("TERMINATE (no current exception)");
        }
        std::abort();
    });

    CoInitializeEx (nullptr, COINIT_MULTITHREADED);
    timeBeginPeriod (1); // stabilise the RT pump's wait granularity (winmm)

    int exitCode = 0;
    bool uiMode = false;
    bool latencyLeg = false;
    for (int i = 1; i < argc; ++i)
    {
        const auto arg = juce::String::fromUTF8 (argv[i]);
        if (arg == "--ui")
            uiMode = true;
        else if (arg == "--latency-leg")
            latencyLeg = true;
    }

    if (uiMode)
    {
        // Story 6: --ui is additive. The message loop runs inside a scoped GUI
        // initialiser; the window's close button stops the loop and the
        // session tears down in order (timers → window → stream → engine).
        juce::ScopedJuceInitialiser_GUI guiInitialiser;
        ConsolePlatformServices services;
        services.log (gc::core::io::LogSeverity::info,
                      "grid-controller windows test bed - story 14 (--ui: the seven-tab shell, the Session pane's clip "
                      "launch/capture grid, the Arrange pane's spans/playback, record/Q/undo; no args keeps the console "
                      "smokes and the exit-0 contract)");

        UiSession session (services, latencyLeg);
        if (session.setup())
            session.runMessageLoop();
        else
            exitCode = 1;
        // session's destructor stops the timer/window/stream/engine in order.
    }
    else
    {
        ConsolePlatformServices services;

        // The console smokes own their app-scoped data (see the services'
        // override comment): index + blob store live under a temp directory,
        // deleted at the end, so a plain smoke launch never touches the UI
        // shell's real library index or sample store.
        const auto smokeDataDir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                                      .getChildFile ("GridControllerConsoleSmokeData");
        smokeDataDir.deleteRecursively();
        smokeDataDir.createDirectory();
        services.setAppDataDirectoryOverride (smokeDataDir.getFullPathName());

        services.log (gc::core::io::LogSeverity::info,
                      "grid-controller windows test bed - story 14 (engine core, sequencer, pad ingress, drum programs, "
                      "real-time record and quantise, the clips/arrangement capture; pass --ui for the seven-tab window)");

        // Story 3 substrate smoke first: create -> edit -> undo/redo -> save ->
        // reopen -> autosave restore. Any refusal prints a visible reason and
        // fails the run.
        if (! runProjectSubstrateSmoke (services))
        {
            services.log (gc::core::io::LogSeverity::error, "project substrate smoke failed");
            exitCode = 1;
        }

        // Story 16a pack smoke: the kit-pack ingress end to end (loose + .xpa,
        // the ONE composite command, idempotence, the mid-pack abort, the v11
        // container + v10 migration).
        if (! runPackSmoke (services))
        {
            services.log (gc::core::io::LogSeverity::error, "pack smoke failed");
            exitCode = 1;
        }

        // Story 16 export smoke: the shell's own path (absolute destination,
        // PlainFsAdapter), the header/length, stems, cancel and the refusals.
        if (! runExportSmoke (services))
        {
            services.log (gc::core::io::LogSeverity::error, "export smoke failed");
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

        smokeDataDir.deleteRecursively();
    }

    timeEndPeriod (1);
    CoUninitialize();
    return exitCode;
}

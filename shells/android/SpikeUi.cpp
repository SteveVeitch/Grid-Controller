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
// self-termination is the fail-fast contract). Story 12: the NOTE-mode
// surfaces (the ModeRow's fourth segment, the melodic card, the note lane)
// are live on the Fold7 exactly as on the Windows test bed — the digest
// re-seed's re-seed line ("program mirrors re-seeded from the doc") is the
// observable leg for an undone program command; the melodic smoke's audible
// legs (the chromatic mapping, the zone boundary, the loop, the 33rd note's
// refusal) rehearse through the --ui hands-checks (the Windows test bed's
// melodic smoke leg carries the automated half).
//
// The audio wiring mirrors shells/windows/main.cpp: services -> port -> engine
// open, then the session's timer (telemetry reads, ProjectController::tick() —
// the story-3 ledger settle — and the shell-owned device poll, AD-12). The
// engine and the audio port stay JUCEApplication-owned (AD-2: the engine
// outlives the Activity/Window, so configuration changes re-attach without
// touching the stream).
#include <juce_gui_basics/juce_gui_basics.h>
#include <jni.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>
#include <thread>
#include <utility>
#include <vector>

#include "AcceptanceScenario.h"
#include "AudioPort.h"
#include "AaudioCapturePort.h"
#include "AaudioOutputRouteSource.h"
#include "AppFsAdapter.h"
#include "PlatformServices.h"
#include "SafReadAdapter.h"
#include "SafTreeAdapter.h"
#include "SafWriteAdapter.h"
#include "project/PackImporter.h"

#include "Constants.h"
#include "io/AuditionSource.h"
#include "io/CaptureRecorder.h"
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
#include "export/MixdownExporter.h"
#include "ui/MainView.h"
#include "ui/PadGrid.h"

#include <functional>
#include "ui/ProgramEditor.h"
#include "ui/Sequencer.h"
#include "undo/DocCommands.h"
#include "undo/UndoStack.h"

namespace gc::shell::android
{
using gc::core::io::AudioCaptureConfig;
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
    // The smoke's OWN index path: this smoke runs at every Android launch, and
    // saving its one-entry scratch index to the production
    // libraryIndexPathFor(...) wiped the real library index (names) each time —
    // pack imports then relinked as missing and preset role matching found
    // nothing. A private path keeps the smoke hermetic.
    const juce::String smokeIndexPath = juce::File (appData).getChildFile ("story3-smoke-index.json").getFullPathName();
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
    const juce::StringArray artifacts { projectPath, projectPath + ".lock", autosavePath, autosavePath + ".tmp",
                                        projectPath + ".tmp", smokeIndexPath };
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
        || ! index.save (fs, smokeIndexPath).ok)
    {
        services.log (LogSeverity::error, "story4 smoke: index tag/search/save failed");
        return;
    }
    services.log (LogSeverity::info, juce::String ("story4 smoke: imported '") + imported.hashHex
                     + "' (" + juce::String (imported.meta.format) + ", " + juce::String (imported.meta.sampleRate)
                     + " Hz, " + juce::String (imported.meta.lengthSamples) + " samples); index saved");

    //============================================================================
    // Story 16a consume leg: the kit-pack ingress through the SAF contract — a
    // synthesized two-kit pack (the F9 layout) read through the read-only
    // SafTreeAdapter over AndroidDocument::fromFile, committed as ONE
    // ImportPadKitCommand on a fresh doc (undo restores in one step). The
    // on-device hands-check legs (the SAF picker, the Fold7 tree
    // enumeration) run from the Library pane's IMPORT control.
    //============================================================================
    {
        const auto packDir = juce::File (appData).getChildFile ("story16a-pack");
        packDir.deleteRecursively();
        packDir.createDirectory();
        gc::shell::android::AppFsAdapter packFs;
        const auto packBytes = makeWavBytes (1, (int) gc::core::kDefaultSampleRateHz, 4800);
        const auto snareBytes = makeWavBytes (1, (int) gc::core::kDefaultSampleRateHz, 5400);
        juce::ignoreUnused (gc::core::project::writeAtomically (packFs, packDir.getChildFile ("Expansion.xml").getFullPathName(),
                                             juce::String ("<expansion><identifier>com.story16a</identifier>"
                                                           "<title>Story16a Pack</title></expansion>")));
        juce::ignoreUnused (gc::core::project::writeAtomically (packFs, packDir.getChildFile ("Cache.json").getFullPathName(),
                                             juce::String ("{ \"value0\": { \"programs\": [ \"Kit A.xpm\", \"Kit B.xpm\" ], "
                                                           "\"samples\": [ \"Kick.WAV\", \"Snare.WAV\", \"Tom.WAV\" ] } }")));
        juce::ignoreUnused (gc::core::project::writeAtomically (packFs, packDir.getChildFile ("Kit A.xpm").getFullPathName(),
                                             juce::String ("<MPCVObject><Program type=\"Drum\"><ProgramName>Kit A</ProgramName>"
                                                           "<Instrument number=\"1\"><MuteGroup>0</MuteGroup><Layers>"
                                                           "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                           "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                           "<SampleName>Kick</SampleName></Layer></Layers></Instrument>"
                                                           "<Instrument number=\"2\"><MuteGroup>0</MuteGroup><Layers>"
                                                           "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                           "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                           "<SampleName>Snare</SampleName></Layer></Layers></Instrument>"
                                                           "</Program></MPCVObject>")));
        juce::ignoreUnused (gc::core::project::writeAtomically (packFs, packDir.getChildFile ("Kit B.xpm").getFullPathName(),
                                             juce::String ("<MPCVObject><Program type=\"Drum\">"
                                                           "<ProgramName>Kit B With An Overlong Program Name</ProgramName>"
                                                           "<Instrument number=\"17\"><MuteGroup>0</MuteGroup><Layers>"
                                                           "<Layer number=\"1\"><Active>True</Active><Volume>1</Volume><Pan>0.5</Pan>"
                                                           "<TuneCoarse>0</TuneCoarse><VelStart>0</VelStart><VelEnd>127</VelEnd>"
                                                           "<SampleName>Tom</SampleName></Layer></Layers></Instrument>"
                                                           "</Program></MPCVObject>")));
        juce::ignoreUnused (gc::core::project::writeAtomically (packFs, packDir.getChildFile ("Kick.WAV").getFullPathName(), packBytes.data(), packBytes.size()));
        juce::ignoreUnused (gc::core::project::writeAtomically (packFs, packDir.getChildFile ("Snare.WAV").getFullPathName(), snareBytes.data(), snareBytes.size()));
        juce::ignoreUnused (gc::core::project::writeAtomically (packFs, packDir.getChildFile ("Tom.WAV").getFullPathName(), packBytes.data(), packBytes.size()));

        auto treeDoc = juce::AndroidDocument::fromFile (packDir);
        gc::shell::android::SafTreeAdapter safTree (treeDoc);
        gc::core::project::Importer packImporter (safTree, fs, storeDirectory);
        gc::core::project::PackImporter pack (safTree, packImporter);

        gc::core::project::PackImporter::Analysis analysis;
        juce::String packReason;
        if (! pack.analyze ("/", analysis, packReason).ok)
        {
            services.log (LogSeverity::error, "story16a smoke: the SAF tree analysis was refused: " + packReason);
            return;
        }
        if (analysis.kits.size() != 2 || analysis.wavFiles.size() != 3)
        {
            services.log (LogSeverity::error, "story16a smoke: the SAF tree analysis does not match the pack");
            return;
        }
        services.log (LogSeverity::info, "story16a smoke: the SAF tree analysis matched (2 kits, 3 samples)");

        gc::core::project::ProjectDoc packDoc;
        gc::core::undo::UndoStack packStack (packDoc);
        gc::core::project::LibraryIndex packIndex;
        gc::core::project::PackImporter::Commit packCommit;
        if (! pack.commit (analysis, { 0, 1 }, packIndex, packCommit, packReason).ok
            || packCommit.kitsImported != 2 || packCommit.programs.size() != 3
            || packIndex.size() != 3)
        {
            services.log (LogSeverity::error, "story16a smoke: the SAF pack commit failed: " + packReason);
            return;
        }
        std::vector<gc::core::undo::ImportPadKitCommand::Slot> packSlots;
        for (const auto& program : packCommit.programs)
        {
            gc::core::undo::ImportPadKitCommand::Slot slot;
            slot.bank = program.bank;
            slot.pad = program.pad;
            slot.afterPresent = true;
            slot.after = program;
            packSlots.push_back (slot);
        }
        std::array<juce::String, gc::core::kPadBanks> packNamesBefore {};
        std::array<juce::String, gc::core::kPadBanks> packNamesAfter {};
        for (std::size_t i = 0; i < packCommit.banksNamed.size() && i < packCommit.bankNames.size(); ++i)
            packNamesAfter[(std::size_t) packCommit.banksNamed[i]] = packCommit.bankNames[i];
        const auto packPre = packDoc;
        if (! packStack.push (std::make_unique<gc::core::undo::ImportPadKitCommand> (
                                  packCommit.assets, packSlots, packNamesBefore, packNamesAfter)).ok)
        {
            services.log (LogSeverity::error, "story16a smoke: the composite import command was refused");
            return;
        }
        if ((int) packDoc.pads.size() != 3 || packDoc.bankNames[0] != "Kit A")
        {
            services.log (LogSeverity::error, "story16a smoke: the composite command did not land the pack");
            return;
        }
        if (! packStack.undo().ok || ! (packDoc == packPre))
        {
            services.log (LogSeverity::error, "story16a smoke: the one-step undo did not restore the pre-import state");
            return;
        }
    }

    //============================================================================
    // Story 16 consume leg (CAP-13/AD-16): the export render path on the
    // app-scoped store — a one-bar arrangement exported 16-bit/44.1 kHz through
    // the ONE renderer (the pinned cross-platform golden runs in engine_tests;
    // this leg proves the Android shell's write path and the exact container).
    //============================================================================
    {
        const auto exportProject = juce::File (appData).getChildFile ("story16-export.gcp").getFullPathName();
        juce::ignoreUnused (fs.remove (exportProject));
        juce::ignoreUnused (fs.remove (exportProject + ".lock"));
        juce::ignoreUnused (fs.remove (gc::core::project::ProjectController::autosavePathFor (services, exportProject)));
        gc::core::project::ProjectController controller (fs, services);
        if (! controller.create (exportProject).ok)
        {
            services.log (LogSeverity::error, "story16 smoke: the export project refused to create");
            return;
        }
        gc::core::project::Track kick = makeTrack (1, "Kick");
        gc::core::project::PadProgram program;
        program.bank = 0;
        program.pad = 0;
        program.outputTrackId = 1;
        gc::core::project::PadLayer layer;
        layer.hashHex = imported.hashHex;
        program.layers.push_back (layer);
        gc::core::project::PatternStep step;
        step.bank = 0;
        step.pad = 0;
        step.step = 0;
        step.on = 1;
        step.velocity = 120;
        const auto push = [&] (std::unique_ptr<gc::core::undo::UndoCommand> command) -> bool
        {
            return controller.undo().push (std::move (command)).ok;
        };
        bool ok = push (std::make_unique<gc::core::undo::AddTrackCommand> (kick))
                  && push (std::make_unique<gc::core::undo::AddAssetCommand> (
                         gc::core::project::AssetRef { imported.hashHex }))
                  && push (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                         0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
                         gc::core::undo::SetPadProgramCommand::Slot { true, program }))
                  && push (std::make_unique<gc::core::undo::SetStepCommand> (
                         0, 0, 0, gc::core::undo::SetStepCommand::Slot {},
                         gc::core::undo::SetStepCommand::Slot { true, step }))
                  && push (std::make_unique<gc::core::undo::AddClipCommand> (1, "Clip 1"));
        if (! ok || controller.doc().clips.empty())
        {
            services.log (LogSeverity::error, "story16 smoke: could not build the export arrangement");
            return;
        }
        gc::core::undo::SetSpanCommand::SpanSlot span;
        span.present = true;
        span.span.clipId = controller.doc().clips.back().id;
        span.span.startBar = 0;
        span.span.endBar = 1;
        if (! push (std::make_unique<gc::core::undo::SetSpanCommand> (gc::core::undo::SetSpanCommand::SpanSlot {}, span)))
        {
            services.log (LogSeverity::error, "story16 smoke: the span was refused");
            return;
        }

        const auto outPath = juce::File (appData).getChildFile ("story16-export.wav").getFullPathName();
        juce::ignoreUnused (fs.remove (outPath));
        gc::core::mixdown::ExportRequest request;
        request.bitDepth = gc::core::kExportBitDepth16;
        request.sampleRateHz = gc::core::kExportRate44100;
        gc::core::mixdown::MixdownExporter exporter (controller, fs, services);
        if (auto status = exporter.begin (request, outPath, {}); ! status.ok)
        {
            services.log (LogSeverity::error, "story16 smoke: the export was refused: " + status.reason);
            return;
        }
        gc::core::mixdown::ExportProgress progress;
        for (int guard = 0; guard < 100000; ++guard)
            if (exporter.renderChunk (gc::core::kExportChunkFrames, progress))
                break;
        if (! exporter.result().ok)
        {
            services.log (LogSeverity::error, "story16 smoke: the export failed: " + exporter.result().reason);
            return;
        }
        const auto frames = ((std::int64_t) (1 + gc::core::kExportTailBars)
                             * gc::core::engine::Transport::barLengthSamples ((int) gc::core::kDefaultSampleRateHz, 120000)
                             * (std::int64_t) gc::core::kExportRate44100)
                            / (std::int64_t) gc::core::kDefaultSampleRateHz;
        const auto expectedSize = 44 + frames * 4;
        if ((std::int64_t) juce::File (outPath).getSize() != expectedSize)
        {
            services.log (LogSeverity::error, "story16 smoke: the exported file is "
                                                  + juce::String ((juce::int64) juce::File (outPath).getSize())
                                                  + " bytes, expected " + juce::String ((juce::int64) expectedSize));
            return;
        }
        services.log (LogSeverity::info, "story16 smoke: the 16-bit/44.1 kHz export landed ("
                                             + juce::String ((juce::int64) frames) + " frames)");
    }

    // Create + edit + save via commands, then reopen through a FRESH port
    // instance and compare.
    const gc::core::project::ProjectDoc expectedDoc = [&]    {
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

        // The engine lives on the HEAP: the snapshot's triple buffer carries
        // the sequencer's resolved-event window (story 9), and a stack local of
        // that size does not belong on the launch thread's stack (the Windows
        // smoke and the deterministic scenario made the same change — the
        // render is unchanged).
        auto engine = std::make_unique<gc::core::engine::Engine> (engineController, fs, services);
        if (! engine->start().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the engine thread refused to start");
            return;
        }

        gc::core::project::Track kick = makeTrack (1, "Kick");
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
            || ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
                   gc::core::project::AssetRef { imported.hashHex })).ok)
        {
            services.log (LogSeverity::error, "engine smoke: a doc command was refused");
            engine->stop();
            return;
        }
        // The engine's revision notice builds the strip and pre-hydrates the blob
        // at first use (AD-6).
        gc::shell::android::AaudioAudioPort audioPort (services);
        AudioStreamConfig engineConfig;
        engineConfig.sampleRate = gc::core::kDefaultSampleRateHz;
        engineConfig.requestedBufferFrames = gc::core::kMaxBufferFrames;
        engineConfig.outputChannels = 2;
        const auto opened = audioPort.open (engineConfig, *engine);
        if (! opened.status.ok)
        {
            services.log (LogSeverity::error, "engine smoke: could not open the stream with the engine as client: " + opened.status.reason);
            engine->stop();
            return;
        }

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

        if (! engine->setMetronome (true).ok || ! engine->transportPlay().ok
            || ! engine->triggerSample (imported.hashHex, 1, 90, -1, 0).ok)
        {
            services.log (LogSeverity::error, "engine smoke: a transport/metronome/trigger command was refused");
            audioPort.close();
            engine->stop();
            return;
        }
        juce::Thread::sleep (3000);
        printTelemetry ("playing with metronome + one-shot:");

        // The over-budget row: 64 voices busy, the next hit refused visibly.
        // (-1 / 0: the story-5 hash-level legs carry no pad identity and no
        // measured capture — only the story-6 pad leg measures deltas.)
        for (int i = 0; i < 70; ++i)
        {
            if (! engine->triggerSample (imported.hashHex, 1, 100, -1, 0).ok)
            {
                services.log (LogSeverity::error, "engine smoke: a trigger was refused by the ingress port");
                audioPort.close();
                engine->stop();
                return;
            }
        }
        juce::Thread::sleep (500);
        gc::core::engine::RtTelemetryFrame rt;
        if (engine->readRtTelemetry (rt) && rt.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted)
            services.log (LogSeverity::info, juce::String ("engine smoke: voice budget refusal visible (")
                                                + juce::String (rt.refusal.numberA) + " active voices; the 65th+ hit refused)");
        else
            services.log (LogSeverity::error, "engine smoke: the over-budget trigger was NOT refused visibly");
        juce::Thread::sleep (1500);
        printTelemetry ("under the full 64-voice budget:");

        // Tempo change mid-play through the doc-command channel.
        if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (140000, 96000)).ok)
        {
            services.log (LogSeverity::error, "engine smoke: the mid-play tempo command was refused");
            audioPort.close();
            engine->stop();
            return;
        }
        juce::Thread::sleep (2000);
        printTelemetry ("after the mid-play tempo change (140 -> 96 BPM grid):");

        // Stop preserves position; locate re-anchors; play resumes.
        if (! engine->transportStop().ok)
        {
            services.log (LogSeverity::error, "engine smoke: stop was refused");
            audioPort.close();
            engine->stop();
            return;
        }
        juce::Thread::sleep (300);
        gc::core::engine::RtTelemetryFrame stopped;
        if (! engine->readRtTelemetry (stopped) || stopped.playing)
        {
            services.log (LogSeverity::error, "engine smoke: the transport did not stop");
            audioPort.close();
            engine->stop();
            return;
        }
        services.log (LogSeverity::info, juce::String ("engine smoke: stop preserved position (")
                                            + juce::String ((juce::int64) stopped.playheadSamples) + " samples)");
        if (! engine->transportLocate (48000).ok || ! engine->transportPlay().ok)
        {
            services.log (LogSeverity::error, "engine smoke: locate/play was refused");
            audioPort.close();
            engine->stop();
            return;
        }
        juce::Thread::sleep (1500);
        printTelemetry ("after locate(48000) + play:");
        if (! engine->transportStop().ok)
        {
            services.log (LogSeverity::error, "engine smoke: the final stop was refused");
            audioPort.close();
            engine->stop();
            return;
        }

        //==========================================================================
        // Story 9: the sequencer leg (additive, the Windows leg's twin): a pad
        // program + a step through the doc channel, the transport plays from 0,
        // and the sequenced hit must surface in the RT playing mask — the ONE
        // enforcement point, so a muted pad blocks it exactly like live hits.
        // (Before the final close/stop: the leg needs the running engine and
        // the open stream, exactly the Windows leg's placement.)
        //==========================================================================
        {
            gc::core::project::PatternStep step;
            step.bank = 0;
            step.pad = 1;
            step.step = 0;
            step.on = 1;
            step.velocity = 90;
            if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                    0, 1,
                    gc::core::undo::SetPadProgramCommand::Slot {},
                    gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 1, imported.hashHex) })).ok
                || ! engine->executeDocCommand (std::make_unique<gc::core::undo::SetStepCommand> (
                       0, 1, 0,
                       gc::core::undo::SetStepCommand::Slot {},
                       gc::core::undo::SetStepCommand::Slot { true, step })).ok)
            {
                services.log (LogSeverity::error, "sequencer smoke: the doc commands were refused");
                audioPort.close();
                engine->stop();
                return;
            }
            juce::Thread::sleep (300);
            if (! engine->transportLocate (0).ok || ! engine->transportPlay().ok)
            {
                services.log (LogSeverity::error, "sequencer smoke: the locate/play was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            bool sequencedHit = false;
            gc::core::engine::RtTelemetryFrame legRt;
            for (int i = 0; i < 40 && ! sequencedHit; ++i)
            {
                juce::Thread::sleep (50);
                if (engine->readRtTelemetry (legRt))
                    sequencedHit = legRt.padActiveMask.test (1);
            }
            if (! sequencedHit)
            {
                services.log (LogSeverity::error, "sequencer smoke: the sequenced step never reached a voice (playing mask clear)");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "sequencer smoke: the sequenced step fired through the ONE enforcement point (pad 1 in the RT playing mask)");
            if (! engine->setPadMute (1, true).ok)
            {
                services.log (LogSeverity::error, "sequencer smoke: the pad mute was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            juce::Thread::sleep (3400);   // past the next pass boundary (96 BPM, length 16)
            if (! engine->readRtTelemetry (legRt) || legRt.padActiveMask.test (1))
            {
                services.log (LogSeverity::error, "sequencer smoke: a sequenced hit started a voice on a muted pad");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "sequencer smoke: the muted pad's sequenced hits blocked by design");
            if (! engine->transportStop().ok)
            {
                services.log (LogSeverity::error, "sequencer smoke: the stop was refused");
                audioPort.close();
                engine->stop();
                return;
            }
        }

        //======================================================================
        // Story 10: the record leg (the Windows twin): arm + a count-in take,
        // the transport and capture starting together at the scheduled
        // boundary, two captured hits, the ONE-command commit, quantise, and
        // the exact undo — observed through the telemetry watermarks, with
        // the committed record proven in the pattern feed.
        //======================================================================
        {
            gc::core::engine::EngineTelemetryFrame legEngine;
            if (! engine->readEngineTelemetry (legEngine))
            {
                services.log (LogSeverity::error, "record smoke: no engine telemetry");
                audioPort.close();
                engine->stop();
                return;
            }
            // Bounded poll for the engine-thread's doc-revision watermark (the
            // Windows twin's helper): the engine thread applies and publishes on
            // its own schedule, so a single fixed sleep races it under load.
            auto waitForDocRevision = [&] (std::int64_t expectedRevision)
            {
                for (int attempt = 0; attempt < 100; ++attempt)
                {
                    if (engine->readEngineTelemetry (legEngine) && legEngine.docRevision == expectedRevision)
                        return true;
                    juce::Thread::sleep (50);
                }
                return false;
            };

            // 1. Program bank 0 / pad 2 (locate to 0 comes with the arm/play
            //    burst below). The program command itself bumps the doc
            //    revision, so the baseline settles AFTER it: capture the
            //    pre-program revision, wait for it to move exactly one step,
            //    then take the baseline.
            const std::int64_t revisionBeforeProgram = legEngine.docRevision;
            if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                    0, 2,
                    gc::core::undo::SetPadProgramCommand::Slot {},
                    gc::core::undo::SetPadProgramCommand::Slot { true,
                                                                 gc::core::project::migrateLegacyPadProgram (0, 2, imported.hashHex) })).ok
                || ! waitForDocRevision (revisionBeforeProgram + 1))
            {
                services.log (LogSeverity::error, "record smoke: the pad program command was refused (or never landed)");
                audioPort.close();
                engine->stop();
                return;
            }
            const std::int64_t revisionBeforeTake = legEngine.docRevision;

            // 2. Locate to 0, arm + play (the fresh project's 1-bar count-in
            //    is the default).
            if (! engine->transportLocate (0).ok || ! engine->setRecordArm (true).ok
                || ! engine->transportPlay().ok)
            {
                services.log (LogSeverity::error, "record smoke: the locate/arm/play was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            bool sawCountIn = false;
            bool sawCapture = false;
            for (int i = 0; i < 120 && ! sawCapture; ++i)
            {
                juce::Thread::sleep (50);
                gc::core::engine::RtTelemetryFrame legRt;
                if (! engine->readRtTelemetry (legRt))
                    continue;
                if (legRt.capturePhase == gc::core::engine::CapturePhase::countIn)
                    sawCountIn = true;
                if (legRt.capturePhase == gc::core::engine::CapturePhase::capturing && legRt.playing)
                    sawCapture = true;
            }
            if (! sawCountIn || ! sawCapture)
            {
                services.log (LogSeverity::error, juce::String ("record smoke: the count-in/capture phases never ran (countIn ")
                                                    + (sawCountIn ? "seen" : "MISSING") + ", capturing "
                                                    + (sawCapture ? "seen" : "MISSING") + ")");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "record smoke: count-in phase ran, then the transport and the capture started together at the scheduled boundary");

            // 2. Two hits while capturing (the real capture-stamp model).
            for (int hit = 0; hit < 2; ++hit)
            {
                gc::core::io::InputLatencyAnchor anchor;
                anchor.streamPosition = audioPort.renderedSamplePosition();
                anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
                const auto streamInfo = audioPort.currentInfo();
                const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate
                                                               : (int) gc::core::kDefaultSampleRateHz;
                const auto capture = gc::core::io::captureStreamPosition (anchor, anchor.anchorMs, rateHz);
                if (! engine->triggerSample (imported.hashHex, gc::core::kNoTrackId, 90, 2, capture).ok)
                {
                    services.log (LogSeverity::error, "record smoke: a captured hit was refused by the ingress port");
                    audioPort.close();
                    engine->stop();
                    return;
                }
                juce::Thread::sleep (400);
            }

            // 3. Stop: the take commits as ONE command; the revision moves once.
            if (! engine->transportStop().ok)
            {
                services.log (LogSeverity::error, "record smoke: the stop was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            if (! waitForDocRevision (revisionBeforeTake + 1))
            {
                services.log (LogSeverity::error, "record smoke: the take commit did not move the doc revision exactly once");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "record smoke: the take committed as ONE undoable command (revision watermark moved exactly once)");

            // 4. Quantise-now (strength 100 default), then undo: the revision
            //    moves once and returns exactly.
            if (! engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()).ok)
            {
                services.log (LogSeverity::error, "record smoke: the quantise command was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            if (! waitForDocRevision (revisionBeforeTake + 2))
            {
                services.log (LogSeverity::error, "record smoke: the quantise did not move the doc revision exactly once");
                audioPort.close();
                engine->stop();
                return;
            }
            if (! engine->undoLastDocCommand().ok)
            {
                services.log (LogSeverity::error, "record smoke: the undo op was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            if (! waitForDocRevision (revisionBeforeTake + 1))
            {
                services.log (LogSeverity::error, "record smoke: the undo did not restore the pre-quantise revision");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "record smoke: quantise applied and undo restored the pre-quantise offsets exactly (the mirror re-syncs from the feed)");

            // 5. The committed record is visible in the pattern feed.
            bool pad2Recorded = false;
            for (int i = 0; i < legEngine.patternFeed.stepCount; ++i)
                if (legEngine.patternFeed.steps[i].bank == 0 && legEngine.patternFeed.steps[i].pad == 2)
                    pad2Recorded = true;
            if (! pad2Recorded)
            {
                services.log (LogSeverity::error, "record smoke: the committed take's record is missing from the pattern feed");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "record smoke: the committed take's record visible in the pattern feed (the mirror re-sync source)");
        }

        //======================================================================
        // Story 10: the note-repeat leg (the Windows twin): a held pad with
        // note repeat on while playing fires on the 16th grid through the ONE
        // enforcement point; releasing the pad stops the firings. The pad's
        // authored step fires once per pass beside the repeats, so the leg
        // counts DISTINCT firing observations (~9 per 1.5 s held against ≤ 1
        // per second released).
        //======================================================================
        {
            // 1. Disarm the record leg's arm (its stop left it armed — a play
            //    press while armed schedules a count-in), unmute pad 1, note
            //    repeat on + hold pad 1.
            if (! engine->setRecordArm (false).ok || ! engine->setPadMute (1, false).ok
                || ! engine->setNoteRepeat (true).ok || ! engine->setPadHeld (1, true, 90).ok)
            {
                services.log (LogSeverity::error, "note-repeat smoke: the commands were refused");
                audioPort.close();
                engine->stop();
                return;
            }
            if (! engine->transportLocate (0).ok || ! engine->transportPlay().ok)
            {
                services.log (LogSeverity::error, "note-repeat smoke: the locate/play was refused");
                audioPort.close();
                engine->stop();
                return;
            }

            // 2. While held: the repeats fire on the 16th grid.
            const auto countPad1Firings = [&] (int polls, std::uint32_t& sequenceInOut)
            {
                int distinct = 0;
                for (int i = 0; i < polls; ++i)
                {
                    juce::Thread::sleep (50);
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
                services.log (LogSeverity::error, juce::String ("note-repeat smoke: the held pad's repeats never fired (")
                                                    + juce::String (heldFirings) + " distinct firings observed)");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "note-repeat smoke: the held pad's repeats fire on the 16th grid through the ONE enforcement point");

            // 3. The RELEASE: the repeats stop (the authored step's
            //    once-per-pass hit is the only pad-1 publication left).
            if (! engine->setPadHeld (1, false, 90).ok)
            {
                services.log (LogSeverity::error, "note-repeat smoke: the release was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            juce::Thread::sleep (300);   // the in-flight command lands
            const int releasedFirings = countPad1Firings (20, sequence);   // 1 s released
            if (releasedFirings > 1)
            {
                services.log (LogSeverity::error, juce::String ("note-repeat smoke: the released pad's repeats kept firing (")
                                                    + juce::String (releasedFirings) + " distinct firings observed)");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "note-repeat smoke: the release stopped the repeat firings");

            // 4. Note repeat off + stop (a clean slate for the teardown).
            if (! engine->setNoteRepeat (false).ok || ! engine->transportStop().ok)
            {
                services.log (LogSeverity::error, "note-repeat smoke: the teardown was refused");
                audioPort.close();
                engine->stop();
                return;
            }
        }

        //======================================================================
        // Story 11: the synthetic capture + gate leg (beside the note-repeat
        // leg). No microphone is required: the capture commit, the mints and
        // the gate ride the CORE with synthetic PCM — the exact import path a
        // real take takes (the AD-9 canonical hash, the idempotent re-commit,
        // the AD-19 mints, the AD-21/22 gate, the AD-18 audition stop).
        //======================================================================
        {
            gc::core::project::Importer captureImporter (fs, fs, gc::core::project::ProjectController::libraryStoreDirectoryFor (services));

            // 1. The synthetic take: 240000 frames (5 s) of 48 kHz mono
            //    float — long enough that the audition-stop check below can
            //    only be explained by the cut, never by a natural end.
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
                return;
            }
            services.log (LogSeverity::info, "engine smoke: the synthetic capture committed (hash "
                                                 + captured.hashHex.substring (0, 12) + "..., origin capture)");

            // 2. The idempotent re-commit: byte-identical PCM, the SAME hash,
            //    one entry (the index carries the consume smoke's entries too
            //    — the capture adds exactly ONE more).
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
                return;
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
                return;
            }
            services.log (LogSeverity::info, "engine smoke: the trim minted a new entry (3840 frames sample-exact; the source blob intact)");

            // 4. The normalise mint: the peak at the fixed −1 dBFS target.
            gc::core::project::Importer::Result normalised;
            if (! captureImporter.normaliseMint (trimmed.hashHex, "Take 1 (trimmed) (normalised)", index, normalised).ok)
            {
                services.log (LogSeverity::error, "engine smoke: the normalise mint was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            std::vector<gc::core::project::Importer::PeakBucket> mintedPeaks;
            if (! captureImporter.readPeaks (normalised.hashHex, 1, mintedPeaks).ok || mintedPeaks.empty()
                || std::abs (mintedPeaks[0].maxValue - gc::core::kNormaliseTargetLinear) > 1.0e-4f)
            {
                services.log (LogSeverity::error, "engine smoke: the normalise mint's peak is not at the -1 dBFS target");
                audioPort.close();
                engine->stop();
                return;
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
                return;
            }
            services.log (LogSeverity::info, "engine smoke: the silent take's normalise was refused naming the reason");

            // 6. The gate (AD-21/AD-22): close → the telemetry publishes the
            //    flag + generation; a re-apply of the same target is idempotent;
            //    open → generation 2.
            const auto waitForGate = [&] (bool allowed, std::uint32_t generation,
                                          gc::core::engine::EngineTelemetryFrame& frame)
            {
                for (int attempt = 0; attempt < 100; ++attempt)
                {
                    if (engine->readEngineTelemetry (frame) && frame.micCaptureAllowed == allowed
                        && frame.micCaptureGateGeneration >= generation)
                        return true;
                    juce::Thread::sleep (50);
                }
                return false;
            };
            gc::core::engine::EngineTelemetryFrame gateFrame;
            if (! engine->setMicCaptureAllowed (false).ok || ! waitForGate (false, 1, gateFrame))
            {
                services.log (LogSeverity::error, "engine smoke: the gate close never reached the telemetry");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "engine smoke: the gate closed (flag false, generation "
                                                 + juce::String (gateFrame.micCaptureGateGeneration) + " published)");
            if (! engine->setMicCaptureAllowed (false).ok)
            {
                services.log (LogSeverity::error, "engine smoke: the idempotent gate re-apply was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            juce::Thread::sleep (300);
            if (! engine->readEngineTelemetry (gateFrame) || gateFrame.micCaptureGateGeneration != 1)
            {
                services.log (LogSeverity::error, "engine smoke: the gate re-apply bumped the generation (not idempotent)");
                audioPort.close();
                engine->stop();
                return;
            }
            if (! engine->setMicCaptureAllowed (true).ok || ! waitForGate (true, 2, gateFrame))
            {
                services.log (LogSeverity::error, "engine smoke: the gate open never reached the telemetry");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "engine smoke: the gate reopened (generation "
                                                 + juce::String (gateFrame.micCaptureGateGeneration) + ")");

            // 7. The audition stop (AD-18): the hash-level trigger rings, the
            //    stopHashVoices request cuts it at the next buffer.
            if (! engine->triggerSample (captured.hashHex, gc::core::kNoTrackId, gc::core::kAuditionVelocity, -1, 0).ok)
            {
                services.log (LogSeverity::error, "engine smoke: the audition trigger was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            juce::Thread::sleep (100);
            if (! engine->stopHashVoices (captured.hashHex).ok)
            {
                services.log (LogSeverity::error, "engine smoke: the audition stop was refused");
                audioPort.close();
                engine->stop();
                return;
            }
            juce::Thread::sleep (300);
            gc::core::engine::RtTelemetryFrame auditionRt;
            if (! engine->readRtTelemetry (auditionRt) || auditionRt.activeVoices != 0)
            {
                services.log (LogSeverity::error, "engine smoke: the audition stop never cut the voice");
                audioPort.close();
                engine->stop();
                return;
            }
            services.log (LogSeverity::info, "engine smoke: the audition stop cut the hash's voices at the next buffer (AD-18)");
        }

        //======================================================================
        // Story 14: the clips and arrangement capture leg (CAP-10) — the
        // capture snapshot (the routed pad + its authored step frozen into
        // "Clip 1"), the launch/stop at the bar boundary, the armed capture's
        // ONE-command commit (bar-aligned spans) and the undo's exact
        // restore. Real-time like the Windows smoke's twin leg.
        //======================================================================
        {
            const auto fail14 = [&] (const char* what)
            {
                services.log (LogSeverity::error, juce::String ("engine smoke: ") + what);
                audioPort.close();
                engine->stop();
            };
            const auto waitUntil14 = [&] (auto&& predicate, int timeoutMs = 4500)
            {
                const auto deadline = juce::Time::currentTimeMillis() + (std::int64_t) timeoutMs;
                for (;;)
                {
                    if (predicate())
                        return true;
                    if (juce::Time::currentTimeMillis() > deadline)
                        return false;
                    juce::Thread::sleep (100);
                }
            };

            // Route pad 0/0 to the Kick track and author one step at slot 0.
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

            // The capture: ONE AddClipCommand (the auto-name "Clip 1").
            if (! engine->executeDocCommand (std::make_unique<gc::core::undo::AddClipCommand> ((std::int64_t) 1, juce::String ("Clip 1"))).ok)
                return fail14 ("the story-14 leg's clip capture was refused");
            std::int64_t clipId = 0;
            {
                gc::core::engine::EngineTelemetryFrame frame;
                const bool appeared = engine->readEngineTelemetry (frame) && frame.sessionFeed.trackCount > 0
                                          && frame.sessionFeed.tracks[0].slots[0].clipId != 0
                                          && juce::String::fromUTF8 (frame.sessionFeed.tracks[0].slots[0].name) == "Clip 1";
                if (! appeared)
                    return fail14 ("the story-14 leg's captured clip did not appear in the session feed");
                clipId = frame.sessionFeed.tracks[0].slots[0].clipId;
            }
            services.log (LogSeverity::info, juce::String ("engine smoke: the capture froze 'Clip 1' (id ")
                                                 + juce::String ((juce::int64) clipId) + ")");

            // The launch applies at the bar boundary; the stop reverts to the
            // base rows.
            if (! engine->transportStop().ok || ! engine->transportLocate (0).ok)
                return fail14 ("the story-14 leg's transport reset was refused");
            if (! engine->setClipState (1, clipId).ok)
                return fail14 ("the story-14 leg's launch was refused");
            if (! engine->transportPlay().ok)
                return fail14 ("the story-14 leg's play was refused");
            juce::Thread::sleep (2600);   // 120 BPM: the bar boundary passes
            gc::core::engine::EngineTelemetryFrame frame;
            const auto slotPlaying = [&] (gc::core::engine::EngineTelemetryFrame& f)
            {
                return engine->readEngineTelemetry (f) && f.sessionFeed.trackCount > 0
                           && f.sessionFeed.tracks[0].activeClipId == clipId
                           && f.sessionFeed.tracks[0].slots[0].state == 2;
            };
            if (! waitUntil14 ([&] { return slotPlaying (frame); }))
                return fail14 ("the launch never reached the playing outline at a bar boundary");
            services.log (LogSeverity::info, "engine smoke: the launch applied at the bar boundary");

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
            services.log (LogSeverity::info, "engine smoke: the stop reverted the track to its base rows");

            // The armed capture: arm, launch, stop, disarm — the ONE-command
            // commit with the bar-aligned span, then the undo.
            if (! engine->setCaptureArm (true).ok)
                return fail14 ("the story-14 leg's capture arm was refused");
            if (! engine->setClipState (1, clipId).ok)
                return fail14 ("the story-14 leg's captured launch was refused");
            juce::Thread::sleep (4600);
            if (! engine->setClipState (1, 0).ok)
                return fail14 ("the story-14 leg's captured stop was refused");
            juce::Thread::sleep (2400);
            if (! engine->setCaptureArm (false).ok)
                return fail14 ("the story-14 leg's disarm was refused");
            juce::Thread::sleep (300);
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

        audioPort.close();
        engine->stop();
        services.log (LogSeverity::info, "engine smoke: complete - engine client, ingress trigger, metronome, budget refusal, tempo mid-play, stop/locate/play, pad ingress, the sequenced step, the count-in record/quantise/undo leg, note repeat, the story-11 synthetic capture/mints/gate/audition-stop legs, and the story-14 clips leg (the capture snapshot, launch/stop at the bar boundary, the armed capture's one-command commit, the undo) all exercised");
    }
}

//==============================================================================
// The automated latency leg's opt-in flag (2026-12-05): MainActivity.onCreate
// reads the `latency_leg` intent extra before the session exists and calls
// setLatencyLegEnabled through the JNI bridge; a plain launch is silent. The
// leg measures the buffer-grant decision, so the story-19 acceptance run
// launches with `adb shell am start ... --ez latency_leg true`.
//==============================================================================
std::atomic<bool> latencyLegEnabled_ { false };

void setLatencyLegEnabled (bool enabled) noexcept
{
    latencyLegEnabled_.store (enabled);
}

//==============================================================================
// The startup smokes' opt-in (2026-12-10): the story-4 consume and story-16a
// pack smokes are diagnostic self-tests, not app behaviour. They used to run on
// every launch (and the story-4 one wrote the production index - since fixed),
// so a plain launch now skips both; a diagnostics run passes
// `adb shell am start ... --ez startup_smokes true`.
//==============================================================================
std::atomic<bool> startupSmokesEnabled_ { false };

void setStartupSmokesEnabled (bool enabled) noexcept
{
    startupSmokesEnabled_.store (enabled);
}

//==============================================================================
// The story-19 acceptance leg's opt-in mode (2026-12-12): `run` builds the
// scenario and plays A1-A4; `verify` (a relaunch) checks the saved project
// restores equal to the expected doc (A7). Read from the `acceptance_leg`
// string extra before the session exists; a plain launch is `off`.
//==============================================================================
enum AcceptanceMode { acceptanceOff = 0, acceptanceRun = 1, acceptanceVerify = 2 };
std::atomic<int> acceptanceLegMode_ { acceptanceOff };

void setAcceptanceLegMode (int mode) noexcept
{
    acceptanceLegMode_.store (mode);
}

// The OS's reserved bottom area (2026-12-05): the Activity reports it at
// resume and polls at 2 Hz (the One UI taskbar can show/hide without a config
// change). The values are queued for a session that does not exist yet.
std::atomic<int> pendingSafeAreaBottomPx_ { -1 };
std::atomic<float> pendingSafeAreaDensity_ { 1.0f };

//==============================================================================
// Story 6: the pad grid session. The shared ui/ component tree (AD-1) becomes
// the window content; the engine and the audio port stay JUCEApplication-owned
// (AD-2: the engine outlives the Activity/Window, so configuration changes
// re-attach without touching the stream). The session's timer drives the
// telemetry reads (the flags render from their one homes, AD-24),
// ProjectController::tick() (the story-3 deferred-work ledger settle) and the
// shell-owned device poll (AD-12), and runs the automated latency leg (opt-in).
//==============================================================================
class PadSession final : public gc::ui::PadGrid::Listener
                         , public gc::ui::ProgramEditor::Listener
                         , public gc::ui::Sequencer::Listener
                         , public gc::ui::MainView::Listener
                         , public gc::ui::Mixer::Listener
                         , public gc::ui::SessionGrid::Listener
                         , public gc::ui::ArrangeTimeline::Listener
{
public:
    explicit PadSession (AndroidPlatformServices& servicesIn)
        : services (servicesIn) {}

    ~PadSession() override
    {
        // Teardown order matters: the timers stop first (their callbacks touch
        // everything below), then an open take finalises through the ONE
        // commit (while the views are still alive — never a silent discard),
        // then the window, then the streams, then the engine thread, then the
        // controller.
        tickTimer.stopTimer();
        latencyLegTimer.stopTimer();
        acceptanceLegTimer.stopTimer();
        exportTimer_.stopTimer();   // story 16: the export chunk driver stops first
        exporter_.reset();
        exportFs_.reset();
        // Story 16a: the import thread joins first (its callAsync closures touch everything below).
        importAbort_.store (true);
        joinImportThread();

        if (recorder.state() == gc::core::io::CaptureRecorder::State::capturing)
            commitMicCapture ("the app quit with a capture open");
        mainWindow.reset();
        capturePort.close();   // story 11: the capture stream joins before anything below tears down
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
        if (! juce::File (storeDirectory).createDirectory().wasOk()
            // Story 15: the stream cache directory — the shell owns directory
            // creation (the file port has no mkdir, the blob-store precedent).
            || ! juce::File (storeDirectory).getChildFile (gc::core::project::Importer::kStreamCacheDirName)
                       .createDirectory().wasOk())
        {
            services.log (LogSeverity::error, "pad grid: could not create the library store directories");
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
        // Story-19 hands-check (2026-12-11): a TRUE first run is an empty
        // library + a newly created project. The pad-0 seed below is gated on
        // this: seeding on every launch where pad 0 was empty resurrected a
        // deliberately removed assignment, and with a populated library it put
        // an arbitrary sample on B0-0 of every new project (which then made a
        // kit import skip bank 0).
        const bool indexWasEmpty = index.size() == 0;
        const int acceptanceMode = acceptanceLegMode_.load();
        if (indexWasEmpty && acceptanceMode == acceptanceOff)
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

        projectPath = juce::File (appData)
                          .getChildFile (acceptanceMode != acceptanceOff ? "grid-acceptance.gcp" : "grid-ui.gcp")
                          .getFullPathName();
        if (acceptanceMode == acceptanceRun)
        {
            // A clean build each run: clear the acceptance project and its
            // autosave/scratch through the port (the smoke idiom, visible).
            const auto autosave = gc::core::project::ProjectController::autosavePathFor (services, projectPath);
            for (const auto& artifact : { projectPath, projectPath + ".lock", autosave,
                                          autosave + ".tmp", projectPath + ".tmp" })
                juce::ignoreUnused (fs.remove (artifact));
        }
        bool projectExists = false;
        if (auto s = fs.exists (projectPath, projectExists); ! s.ok)
        {
            services.log (LogSeverity::error, "pad grid: could not check the project path: " + s.reason);
            return false;
        }
        // A lone autosave is a real project state (the normal case after a
        // clean quit that only autosaved): openOrRestore prefers it. Only a
        // first run with NEITHER file creates a new project. (The Windows
        // shell's twin — this check was missing here, so the Android shell
        // created a fresh project on every launch and overwrote the autosave.)
        bool autosaveExists = false;
        if (auto s = fs.exists (gc::core::project::ProjectController::autosavePathFor (services, projectPath),
                                autosaveExists);
            ! s.ok)
        {
            services.log (LogSeverity::error, "pad grid: could not check the autosave path: " + s.reason);
            return false;
        }
        controller = std::make_unique<gc::core::project::ProjectController> (fs, services);
        const bool createdNewProject = ! (projectExists || autosaveExists);
        const auto openedProject = createdNewProject ? controller->create (projectPath)
                                                     : controller->openOrRestore (projectPath);
        if (! openedProject.ok)
        {
            services.log (LogSeverity::error, "pad grid: could not open the project: " + openedProject.reason);
            return false;
        }

        if (acceptanceMode == acceptanceVerify)
            logAcceptanceRestoreVerdict();

        seedAssignmentsFromDoc();
        bool assetInDoc = false;
        if (createdNewProject && indexWasEmpty && acceptanceMode == acceptanceOff)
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
        // default asset and the pad 0 assignment — but ONLY on a true first
        // run (an empty library and a newly created project). A restored or
        // existing project keeps exactly the pads it has (including none), and
        // a new project with a populated library starts EMPTY so a kit import
        // can take bank 0.
        if (createdNewProject && indexWasEmpty && acceptanceMode == acceptanceOff)
        {
            const juce::String firstHash = index.entries().front().hashHex;
            if (! assetInDoc
                && ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
                        gc::core::project::AssetRef { firstHash })).ok)
            {
                services.log (LogSeverity::error, "pad grid: the asset add command was refused");
                return false;
            }
            if (programs[0].layers.empty())
            {
                if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetPadProgramCommand> (
                        0, 0,
                        gc::core::undo::SetPadProgramCommand::Slot {},
                        gc::core::undo::SetPadProgramCommand::Slot { true, gc::core::project::migrateLegacyPadProgram (0, 0, firstHash) })).ok)
                {
                    services.log (LogSeverity::error, "pad grid: the pad 0 program command was refused");
                    return false;
                }
                // The store-back happens ONLY for a command this shell issued — a
                // restored project that already programs pad 0 keeps its own
                // program, or later edits would carry the wrong pre-state and be
                // refused.
                programs[0] = gc::core::project::migrateLegacyPadProgram (0, 0, firstHash);
            }
        }

        // The window hosts the shared MainView shell (AD-1); the session
        // implements every listener.
        auto* view = new gc::ui::MainView (*this, *this, *this, *this, *this, *this, *this, /*compact*/ true);
        mainView = view;
        mainWindow.reset (new MainWindow (view));
        // The OS's reserved bottom area may already be known (the Activity's
        // onCreate/resume run before this session exists): apply it now.
        if (const int pendingBottom = pendingSafeAreaBottomPx_.exchange (-1); pendingBottom >= 0)
            applySafeAreaInsets (pendingBottom, pendingSafeAreaDensity_.load());
        pushProgramsToViews();
        mainView->performGrid().setLibraryEntries (libraryEntries());
        mainView->editor().setLibraryEntries (libraryEntries());

        pushLibraryFeeds();

        // Story 15 (D12): the prewarm at open — the region caches mint with
        // visible progress; a failed mint names the asset and the stage.
        prewarmRegionCaches();

        tickTimer.startTimerHz (10);
        if (acceptanceMode == acceptanceRun)
            acceptanceLegTimer.startTimerHz (20);
        if (latencyLegEnabled_.load())
            latencyLegTimer.start();
        else
            services.log (LogSeverity::info,
                          "latency leg: off (launch with --ez latency_leg true to run the 60 s measurement)");

        // Story 11: the Library pane's feeds, and the take auto-name's seed —
        // a restored index's "Take N" entries continue their numbering.
        for (const auto& entry : index.entries())
            if (entry.name.startsWith ("Take "))
                takeCounter_ = juce::jmax (takeCounter_,
                                           entry.name.fromFirstOccurrenceOf ("Take ", false, false).getIntValue() + 1);
        pushLibraryFeeds();

        services.log (LogSeverity::info, "pad grid: up - tap pads in Perform, pick the capture tier in the strip "
                                          "below the banks (Soft 50 / Medium 90 / Hard 120), edit programs in Program; "
                                          "program the pattern in Steps (tap a cell, drag its lane bar, set swing/length) "
                                          "and play it against the click; the automated latency leg (opt-in: "
                                          "am start --ez latency_leg true) taps 16th notes at 180 BPM for 60 s and "
                                          "logs every measured delta");
        return true;
    }

private:
    //==========================================================================
    // gc::ui::Mixer::Listener — story 13 (AD-10): every gesture is ONE command
    // (the Windows session's twin; the previews travel the engine's
    // non-undoable channels; the commits build the undoable doc commands
    // against the gate-checked doc mirror).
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
            juce::ignoreUnused (engine->setMixerPreview (gc::core::kNoTrackId, level, -101));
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
            juce::ignoreUnused (engine->setTrackMute (trackId, enable));
    }

    void mixerSoloSet (std::int64_t trackId, bool enable) override
    {
        if (engine != nullptr)
            juce::ignoreUnused (engine->setTrackSolo (trackId, enable));
    }

    void mixerRoutingCommit (int bank, int pad, std::int64_t trackId) override
    {
        const int padId = bank * gc::core::kPadsPerBank + pad;
        if (padId < 0 || padId >= gc::core::kPadCount
            || programs[(std::size_t) padId].layers.empty())
            return;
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
        // "Track N" name (the lowest free index 1..8) — the Windows twin.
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
        // D7: removal always confirms first (the Windows twin; on Android the
        // confirmation is the alert dialog — cancelled commits nothing).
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
        // The async confirmation (D7: cancelled commits nothing; the Windows
        // twin's dialog callback).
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
        explicit MainWindow (gc::ui::MainView* view)
            : DocumentWindow (juce::String (JUCE_APPLICATION_NAME_STRING),
                              juce::Desktop::getInstance().getDefaultLookAndFeel()
                                                          .findColour (backgroundColourId),
                              allButtons)
        {
            setUsingNativeTitleBar (false);
            setContentOwned (view, true);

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
    // anchor pair. The UI never synthesises musical time. The shell's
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
        anchor.streamPosition = audioPort.renderedSamplePosition();
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto streamInfo = audioPort.currentInfo();
        const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
        const auto capture = gc::core::io::captureStreamPosition (anchor, touchMs, rateHz);

        // Diagnostic (2026-12-10, Fold7 F35): a capture far from the anchor is a
        // clock/timebase fault, not latency. Name the inputs so the source is
        // identifiable from logcat.
        if (std::llabs ((long long) (capture - anchor.streamPosition)) > (long long) rateHz * 5)
            services.log (LogSeverity::warning, juce::String::formatted (
                              "pad hit stamp out of range: eventWallMs=%lld touchMs=%.1f anchorMs=%.1f "
                              "anchorPos=%lld capture=%lld",
                              (long long) eventWallMs, touchMs, anchor.anchorMs,
                              (long long) anchor.streamPosition, (long long) capture));

        // The live hits carry the doc-mirror capture tier (story 8: the tier
        // is PROJECT state, seeded before the engine started and updated only
        // from accepted SetCaptureTierCommands — AD-24).
        if (auto status = engine->triggerSample (programs[(std::size_t) padId].layers.front().hashHex,
                                                 gc::core::kNoTrackId, captureTier, padId, capture); ! status.ok)
            services.log (LogSeverity::warning, "pad hit refused: " + status.reason);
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
        // The story-6 assign gesture, translated to the program model (see the
        // Windows session's comment): one undoable one-layer program command.
        // migrateLegacyPadProgram builds the one-layer program AT this pad's
        // (bank, pad) — the helper's shape is the command's target, not a
        // mirror of an existing program.
        const int padId = bank * gc::core::kPadsPerBank + pad;
        auto after = gc::core::project::migrateLegacyPadProgram (bank, pad, hashHex);
        // Friendly pre-check (the Windows twin): choosing the sample already on
        // the pad is reported as a notice, not an identity refusal.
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

    // Story 10 (note repeat): the pad's hold state rides the touch pair —
    // the Windows session's twin (the held pad re-fires at its swung 16th
    // line while note repeat is on; the repeats record on-grid when capturing).
    // Story 21: the release's latency-model stamp, computed exactly as the hit
    // paths do (the ONE input-latency model, so a hold measures in the same
    // transport samples its press was stamped in).
    [[nodiscard]] std::int64_t captureStampForEvent (juce::int64 eventWallMs) const
    {
        const double touchMs = gc::core::io::eventMsToMonotonic (eventWallMs);
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort.renderedSamplePosition();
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
    // gc::ui::PadGrid::Listener - story 12's note-qualified paths (the
    // Windows session's twin): the touched pad is the KEY surface, the
    // INSTRUMENT pad owns the voice's mute/mask/recording identity
    // (AD-18/AD-23); the hit enters through the ONE note-qualified ingress
    // with the ONE input-latency model's stamp (AD-4).
    //==========================================================================
    void padGridNoteHit (int instrumentPadId, int note, juce::int64 eventWallMs) override
    {
        if (engine == nullptr)
            return;
        const double touchMs = gc::core::io::eventMsToMonotonic (eventWallMs);
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort.renderedSamplePosition();
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto streamInfo = audioPort.currentInfo();
        const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
        const auto capture = gc::core::io::captureStreamPosition (anchor, touchMs, rateHz);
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
        // The release half is the note-off (the loop's sustain ends; the
        // shared amp envelope releases) - the ONE ingress channel, AD-23.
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
    // preview/commit command path (AD-10).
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
        // rows) route to the melodic commit (the shared param-id space).
        if (paramId >= 14 && paramId <= 27)
        {
            programEditorParamCommitMelodic (layer, paramId, value);
            return;
        }
        if (selectedPadId < 0)
            return;
        const int padId = selectedPadId;
        if (layer >= (int) programs[(std::size_t) padId].layers.size())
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
        // no doc mutation.
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort.renderedSamplePosition();
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto streamInfo = audioPort.currentInfo();
        const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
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
        layer.hashHex = hashHex;   // the documented defaults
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
    // gc::ui::ProgramEditor::Listener - story 12's melodic card (the Windows
    // session's twin): every gesture is ONE SetPadProgramCommand over the
    // whole melodic program (AD-10).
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
            // The shared card (the program level).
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
        zone.hashHex = hashHex;   // the documented defaults (keys 0..127, band 1-127, tune 0, no loop)
        if (! after.zones.empty())
            zone.keyLow = (after.zones.back().keyHigh < gc::core::kMaxNote) ? after.zones.back().keyHigh : gc::core::kMinNote;
        zone.keyHigh = gc::core::kMaxNote;
        after.kind = gc::core::kPadProgramKindMelodic;
        after.zones.push_back (zone);
        // The kind transition clears a drum payload (the loader's exclusivity
        // rule refuses a mixed record; the undo restores the layers exactly).
        after.layers.clear();
        commitProgram (padId, after);
        services.log (LogSeverity::info, "zone added (SetPadProgramCommand on the engine thread; undoable, AD-10)");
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
            after.kind = gc::core::kPadProgramKindDrum;   // the last zone leaves the pad unassigned - the same command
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
        // The audition targets the SELECTED pad (the instrument); the zone's
        // middle key is the pitch (the containment decides on the RT side).
        juce::ignoreUnused (zone);
        if (engine == nullptr || selectedPadId < 0)
            return;
        gc::core::io::InputLatencyAnchor anchor;
        anchor.streamPosition = audioPort.renderedSamplePosition();
        anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
        const auto streamInfo = audioPort.currentInfo();
        const int rateHz = streamInfo.sampleRate > 0.0 ? (int) streamInfo.sampleRate : (int) gc::core::kDefaultSampleRateHz;
        const auto capture = gc::core::io::captureStreamPosition (anchor, anchor.anchorMs, rateHz);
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
        // moves that record through the note-qualified commit; the sentinel
        // moves the slot's drum record.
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
        // SetStepCommand to an ABSENT slot - undo restores every field.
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
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::QuantiseCommand>()); ! status.ok)
            services.log (LogSeverity::error, "quantise command refused: " + status.reason);
        else
            services.log (LogSeverity::info, "quantise applied (QuantiseCommand on the engine thread; undoable, AD-10)");
    }

    //==========================================================================
    // gc::ui::Sequencer::Listener - story 12's note lane (CAP-5; the Windows
    // session's twin): velocity through ONE note-qualified SetStepCommand per
    // gesture; a note MOVE is ONE SetStepNoteCommand (epic-1 retro A1 / F11).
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

    // Story 20 (CAP-16): the preset chooser's ONE apply gesture (the Windows
    // session's twin). Resolve the selected bank's roles from the assigned
    // SAMPLE names, build the concrete steps, and issue ONE
    // ApplyStepPresetCommand (length + swing + tempo + the bank's drum records).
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
        tempoCommandsInFlight = 2;
        pushProgramsToViews();
        services.log (LogSeverity::info, juce::String ("preset applied: ") + preset->label + " on bank "
                                             + juce::String (bank) + " (" + juce::String ((int) after.bankSteps.size())
                                             + " step(s), " + juce::String (preset->nativeMilliBpm / 1000)
                                             + " BPM; ONE undoable command)");
    }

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

    // Story 22 / epic-1 retro A3 (F2): the reset verdict watcher (the Windows
    // session's twin). The enqueue is not the verdict: the engine frame's
    // resetGeneration move is the applied signal; a newer engine-side
    // commandRefused refusal is the refusal; 30 ticks (3 s) is a timeout.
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

    // Story 12: the note-qualified twin (the Windows session's twin) - ONE
    // undoable SetStepCommand over the record identity (bank, pad, step,
    // note); the mirror stores back only on success.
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
    // shape - there is no RemoveStep command; a leaf record is removed by a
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
    // drawer's gestures (story 10; the Windows session's twin).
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

    // 2026-12-10: the rewind gestures (the strip's second Stop and the Arrange
    // bar ruler). Stop preserves the position (AD-4); the bar converts on the
    // engine's own integer grid, never bar * barLength.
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
    // (at a bound the move is inert - the view already refuses to send one).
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
    // editor/audition callbacks (the Windows session's twin; the device is
    // the AAudio input adapter and the interruption finalise also comes from
    // the app's suspended() — AD-25).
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
        // ONE mint (AD-19): a NEW hash/blob/row; the source blob stays intact.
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
        // The padGridAssignChosen template: ONE undoable one-layer program
        // command (the inverse chooser's pad TARGET).
        padGridAssignChosen (bank, pad, hashHex);
    }

    //==========================================================================
    // Story 16a (D1/D5/D7/D8/D9): the import control, the tag editor and the
    // removal gesture — the SAF glue. The picker runs in MainActivity
    // (ACTION_OPEN_DOCUMENT / ACTION_OPEN_DOCUMENT_TREE); the returned
    // documents arrive through the JNI bridge (onSafPicked below) and feed
    // the SAME flow the Windows shell drives through juce::FileChooser: the
    // SAF adapters (the existing SafReadAdapter contract; writes refuse
    // visibly — AD-11 read-only), the pack analysis (analyze → confirm → ONE
    // ImportPadKitCommand on the engine thread → index save), the loose
    // document import, the tag edit (LibraryIndex::setTags) and the removal
    // gesture (RemoveAssetCommand's cascade). The .xpa single-document pick
    // is the D2/D3-complete fallback when the Fold7's tree enumeration is
    // unreliable (stated in the pane).
    //==========================================================================
    void libraryImportRequested() override
    {
        if (importThreadAlive_.load() || engine == nullptr)
            return;
        launchSafPicker (/*tree*/ false);
    }

    void libraryImportConfirmed() override
    {
        if (! importThreadAlive_.load() || pendingPackTargets_.empty())
            return;
        startPackCommitPhase (pendingPackAnalysis_, pendingPackTargets_);
    }

    void libraryImportCancelled() override
    {
        pendingPackAnalysis_ = {};
        pendingPackTargets_.clear();
        packTitle_ = juce::String();
        packSampleTags_.clear();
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
        // confirmation; an unreferenced entry removes directly.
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

    void libraryRemoveCancelled() override {}

    //==========================================================================
    // Story 22 (owner request 2026-12-15): RESET PROJECT - start from scratch.
    // The Android twin of the Windows session's handler: stop the shell-side
    // doc readers (export, pack import, an open mic take lands in the kept
    // library), clear the commanded overlays, issue ONE engine command; the
    // tick re-seeds every mirror from the reset generation.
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

        // Sample the verdict watermarks BEFORE the command is queued (epic-1
        // retro A3).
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

    // Story 22 / retro A3: the reset cards ride the import card's feed path.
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

    // Story 22's result card: the Library pane's done/error card (with its
    // CLOSE cell) - visible on the cover, where the transport notice is not.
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
    // Story 16a: the SAF import flow — the background thread + the guarded
    // feed (the Windows session's twin; the components are only touched on
    // the message thread via the 10 Hz tick and callAsync).
    //==========================================================================
    void launchSafPicker (bool tree)
    {
        // The Activity glue (MainActivity.launchSafPicker): the documents
        // come back through onSafPicked → the pending picks land here.
        launchSafPickerOnActivity (tree);
    }

    // The JNI bridge: MainActivity.launchSafPicker starts the system picker;
    // the Activity's onActivityResult hands the URIs to onSafPicked (the
    // static export at the file's end routes them to the live session).
    void launchSafPickerOnActivity (bool tree)
    {
        JNIEnv* env = juce::getEnv();
        if (env == nullptr)
            return;
        jclass cls = env->FindClass ("uk/steveveitch/gridcontroller/MainActivity");
        if (cls == nullptr)
            return;
        jmethodID mid = env->GetStaticMethodID (cls, "launchSafPicker", "(Z)V");
        if (mid == nullptr)
        {
            env->DeleteLocalRef (cls);
            return;
        }
        env->CallStaticVoidMethod (cls, mid, (jboolean) (tree ? JNI_TRUE : JNI_FALSE));
        env->DeleteLocalRef (cls);
    }

    // Called from the JNI bridge (the Activity's onActivityResult) — PUBLIC:
    // the bridge lives outside the class.
public:
    void onSafPicked (bool tree, const juce::StringArray& uriStrings)
    {
        if (uriStrings.isEmpty())
            return;
        if (tree)
        {
            beginImport ({}, juce::StringArray { uriStrings[0] }, true);
        }
        else
            beginImport (uriStrings, {}, false);
    }

    bool beginImport (const juce::StringArray& documentUris, const juce::StringArray& treeUri,
                      bool fromTree)
    {
        bool expected = false;
        if (! importThreadAlive_.compare_exchange_strong (expected, true))
            return false;
        importAbort_.store (false);
        {
            const std::lock_guard<std::mutex> lock (importFeedMutex_);
            gc::ui::LibraryPane::ImportFeed feed;
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::analyzing;
            feed.busyWhat = fromTree ? "analyzing pack tree" : "analyzing documents";
            pendingImportFeed_ = feed;
            importFeedDirty_ = true;
        }
        startImportThread ([this, uris = juce::StringArray (documentUris),
                            treeUri = juce::StringArray (treeUri), fromTree]
        {
            importThreadRun (uris, treeUri, fromTree);
        });
        return true;
    }

    // Story 17 (D3): the share-sheet receive (ACTION_SEND / SEND_MULTIPLE /
    // VIEW). The URIs flow through the SAME beginImport → SAF read path as the
    // picker (one importer, AD-9); a busy importer refuses visibly instead of
    // silently dropping the share.
    void onSharedReceived (const juce::StringArray& uris, const juce::StringArray& displayNames)
    {
        juce::ignoreUnused (displayNames);
        if (uris.isEmpty())
            return;
        if (! beginImport (uris, {}, false))
        {
            // Visible refusal (not just logcat): the Library pane's import
            // card shows the error line; the running import's next progress
            // tick replaces it, so the busy state is still honest.
            const juce::String reason = "an import is already running - the shared file was not imported";
            services.log (LogSeverity::warning, "share receive: " + reason);
            failImportFeed (reason);
            if (mainView != nullptr)
                mainView->setTab (gc::ui::MainView::Tab::library);
            return;
        }
        services.log (LogSeverity::info, "share receive: importing " + juce::String (uris.size())
                                             + " shared document(s) through the one importer");
        if (mainView != nullptr)
            mainView->setTab (gc::ui::MainView::Tab::library);
    }

    //==========================================================================
    // Story 17 (CAP-14/D1): the fold's display move. MainActivity signals the
    // new display/bounds; signals are coalesced (a fold fires several) and the
    // window re-attaches to the current display. The engine, transport and
    // selection are untouched — the activity is never recreated (AD-2).
    //==========================================================================
    void onDisplayChanged (int displayId, int widthPx, int heightPx, float density)
    {
        if (displayId == lastDisplayId_ && widthPx == lastDisplayWidth_
            && heightPx == lastDisplayHeight_ && density == lastDisplayDensity_)
            return;
        lastDisplayId_ = displayId;
        lastDisplayWidth_ = widthPx;
        lastDisplayHeight_ = heightPx;
        lastDisplayDensity_ = density;
        services.log (LogSeverity::info,
                      "display settle: signal received (display=" + juce::String (displayId)
                          + " " + juce::String (widthPx) + "x" + juce::String (heightPx)
                          + " density=" + juce::String (density, 2) + ")");
        displaySettleTimer.startTimer (150);   // single-shot (the callback stops it)
    }

    // The OS's reserved bottom area (2026-12-05): the One UI navigation bar /
    // unfolded taskbar overlays an edge-to-edge window, so the whole strip
    // layout moves above it (the shared MainView owns the geometry; Windows
    // passes nothing and keeps inset 0).
    void applySafeAreaInsets (int bottomPx, float density)
    {
        const double scale = density > 0.0f ? (double) density : 1.0;
        const int logical = (int) ((double) bottomPx / scale + 0.5);
        if (logical == safeAreaBottomLogical_)
            return;
        safeAreaBottomLogical_ = logical;
        if (mainView != nullptr)
            mainView->setSafeAreaBottom (logical);
        services.log (LogSeverity::info,
                      juce::String ("safe area: bottom ") + juce::String (bottomPx) + "px -> "
                          + juce::String (logical) + "dp (the strip layout moved above the OS overlay)");
    }

    void reattachToCurrentDisplay()
    {
        displaySettleTimer.stopTimer();
        if (mainWindow == nullptr)
            return;
        auto* peer = mainWindow->getPeer();
        if (peer == nullptr)
        {
            services.log (LogSeverity::warning, "display settle: no window peer (nothing to re-attach)");
            return;
        }

        // The diagnostics that settle risk R2 on the device: if the activity
        // itself stayed on the old display, the re-attach cannot fix it.
        if (auto* primary = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
            services.log (LogSeverity::info,
                          "display settle: JUCE display id=" + juce::String (primary->isMain ? "main" : "secondary")
                              + " bounds=" + primary->userBounds.toString()
                              + " scale=" + juce::String (primary->scale, 2));
        const auto before = mainWindow->getBounds();
        const int styleFlags = peer->getStyleFlags();

        // Recreating the heavyweight window makes JUCE resolve the CURRENT
        // activity's WindowManager (the fold's display) — the story-2 finding
        // was that the existing window stayed on the inner display.
        mainWindow->removeFromDesktop();
        mainWindow->addToDesktop (styleFlags);
        mainWindow->setVisible (true);
        // The new peer starts non-fullscreen (JUCE only re-applies the old
        // peer's state when one existed); force it on the peer itself.
        if (auto* newPeer = mainWindow->getPeer())
            newPeer->setFullScreen (true);

        services.log (LogSeverity::info,
                      "display settle: window re-attached (flags=" + juce::String (styleFlags)
                          + " bounds before=" + before.toString()
                          + " after=" + mainWindow->getBounds().toString() + ")");
        if (mainView != nullptr)
            mainView->resized();
    }

    // Story 17 (AD-25): a focus loss pauses playback (position preserved);
    // nothing resumes automatically. This is the same stop path the transport
    // strip's Stop uses, so a take commits rather than being lost.
    void onAudioFocusLost (int kind)
    {
        services.log (LogSeverity::warning,
                      "audio focus loss (" + juce::String (kind)
                          + "): pausing the transport, position preserved (no auto-resume)");
        if (engine == nullptr)
            return;
        if (auto status = engine->transportStop(); ! status.ok)
            services.log (LogSeverity::error, "audio focus loss: the stop was refused: " + status.reason);
    }

    // Story 17 (D2): the foreground service follows the RT transport state
    // (telemetry, never a commanded overlay). The 10 Hz tick calls this; the
    // rising edge starts the service + requests audio focus, the falling edge
    // stops both.
    void updatePlaybackForegroundState (bool playing)
    {
        if (playing == playbackForeground_)
            return;
        playbackForeground_ = playing;
        if (playing)
        {
            services.log (LogSeverity::info,
                          "playback: RT transport playing - starting the foreground service (AD-25)");
            callMainActivityVoid ("startPlaybackService");
            callMainActivityVoid ("requestAudioFocus");
        }
        else
        {
            services.log (LogSeverity::info,
                          "playback: RT transport stopped - stopping the foreground service");
            callMainActivityVoid ("stopPlaybackService");
            callMainActivityVoid ("abandonAudioFocus");
        }
    }

    void importThreadRun (const juce::StringArray& uris, const juce::StringArray& treeUri, bool fromTree)
    {
        // The thread builds its OWN SAF adapters over the picked documents
        // (read-only, AD-11; the store side is the app-scoped AppFsAdapter —
        // it owns writes and refuses nothing here).
        auto appStoreFs = std::make_unique<gc::shell::android::AppFsAdapter>();
        const auto storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);
        gc::core::project::Importer importer (*appStoreFs, *appStoreFs, storeDirectory);

        if (fromTree)
        {
            // The SAF tree pick: the pack folder (the riskiest glue — if the
            // Fold7's child enumeration proves unreliable, the owner's
            // fallback is the .xpa single-document pick, stated in the pane).
            auto treeDoc = juce::AndroidDocument::fromTree (juce::URL (treeUri[0]));
            if (! treeDoc.hasValue())
            {
                failImportFeed ("the SAF tree pick could not be opened (the tree stage)");
                finishImportThread();
                return;
            }
            pendingSourceFs_ = std::make_unique<gc::shell::android::SafTreeAdapter> (treeDoc);
            auto threadFs = std::make_unique<gc::shell::android::SafTreeAdapter> (treeDoc);
            gc::core::project::PackImporter pack (*threadFs, importer);
            gc::core::project::PackImporter::Analysis analysis;
            juce::String reason;
            if (! pack.analyze ("/", analysis, reason).ok)
            {
                failImportFeed (reason);
                finishImportThread();
                return;
            }
            juce::MessageManager::callAsync ([this, analysis = analysis] ()
            {
                onPackAnalyzed (analysis);
            });
            return;
        }

        // The single/multi-document pick: an .xpa drives the pack flow, loose
        // documents import through the ONE importer. The classification reads
        // the URI suffix AND the document's display name — a Downloads-provider
        // id (e.g. `.../document/msf%3A1234`) carries no file name, so the URI
        // alone misreads an .xpa as a loose document (and a zip through the
        // audio importer can stall the thread).
        juce::StringArray looseUris;
        juce::String archiveUri;
        for (const auto& uri : uris)
        {
            bool isArchive = uri.fromLastOccurrenceOf (".", false, true).equalsIgnoreCase ("xpa");
            if (! isArchive)
            {
                auto probe = juce::AndroidDocument::fromDocument (juce::URL (uri));
                if (probe.hasValue() && probe.getInfo().getName().endsWithIgnoreCase (".xpa"))
                    isArchive = true;
            }
            if (isArchive)
                archiveUri = uri;
            else
                looseUris.add (uri);
        }
        services.log (LogSeverity::info,
                      "import pick: " + juce::String (looseUris.size()) + " loose document(s); archive "
                          + (archiveUri.isNotEmpty() ? "present" : "absent"));

        if (archiveUri.isNotEmpty())
        {
            // A mixed .xpa + loose selection: the .xpa pick wins; the loose
            // picks are stated in the summary (never silently dropped).
            ignoredLoosePicks_ = looseUris.size();
            auto archiveDoc = juce::AndroidDocument::fromDocument (juce::URL (archiveUri));
            if (! archiveDoc.hasValue())
            {
                failImportFeed ("the .xpa document could not be opened (the archive stage)");
                finishImportThread();
                return;
            }
            pendingSourceFs_ = std::make_unique<gc::shell::android::SafReadAdapter> (archiveDoc);
            auto threadFs = std::make_unique<gc::shell::android::SafReadAdapter> (archiveDoc);
            gc::core::project::PackImporter pack (*threadFs, importer);
            gc::core::project::PackImporter::Analysis analysis;
            juce::String reason;
            // The archive path's logical name MUST end in ".xpa" (both
            // PackImporter::analyze's dispatch and readArchiveBytes' suffix
            // guard read it). Use the document's real name when it carries the
            // suffix, else a `<saf-pick>.xpa` placeholder — never a
            // non-suffixed "<saf .xpa>", which would refuse as "neither a pack
            // folder nor an .xpa archive".
            const auto archiveName = archiveDoc.getInfo().getName();
            const juce::String archiveLogical = archiveName.endsWithIgnoreCase (".xpa")
                                                    ? archiveName
                                                    : juce::String ("<saf-pick>.xpa");
            if (! pack.analyze (archiveLogical, analysis, reason).ok)
            {
                services.log (LogSeverity::error, "pack analysis refused: " + reason);
                failImportFeed (reason);
                finishImportThread();
                return;
            }
            juce::MessageManager::callAsync ([this, analysis = analysis] ()
            {
                onPackAnalyzed (analysis);
            });
            return;
        }

        // The loose documents: every file through the ONE importer, with the
        // document's own read-only SAF port as the SOURCE (the store stays the
        // app-scoped adapter; the real index merges on the message thread).
        gc::core::project::LibraryIndex scratch;
        std::vector<std::tuple<juce::String, juce::String, gc::core::project::LibraryIndex::FormatMeta, juce::String, juce::String>> results;
        for (int i = 0; i < looseUris.size(); ++i)
        {
            {
                const std::lock_guard<std::mutex> lock (importFeedMutex_);
                pendingImportFeed_.phase = gc::ui::LibraryPane::ImportFeed::Phase::importing;
                pendingImportFeed_.busyWhat = "importing documents";
                pendingImportFeed_.filesProcessed = i;
                pendingImportFeed_.filesTotal = looseUris.size();
                importFeedDirty_ = true;
            }
            if (importAbort_.load())
                break;
            auto doc = juce::AndroidDocument::fromDocument (juce::URL (looseUris[i]));
            if (! doc.hasValue())
            {
                results.emplace_back (juce::String(), "document", gc::core::project::LibraryIndex::FormatMeta {},
                                      looseUris[i], "the SAF document could not be opened");
                continue;
            }
            auto docFs = std::make_unique<gc::shell::android::SafReadAdapter> (doc);
            gc::core::project::Importer docImporter (*docFs, *appStoreFs, storeDirectory);
            const auto name = doc.getInfo().getName().isNotEmpty()
                                  ? doc.getInfo().getName().upToLastOccurrenceOf (".", false, false)
                                  : juce::String ("SAF document ") + juce::String (i + 1);
            gc::core::project::Importer::Result imported;
            const auto status = docImporter.import ("<saf document: " + name + ">", name, scratch, imported);
            if (status.ok)
                results.emplace_back (imported.hashHex, name, imported.meta, juce::String(), juce::String());
            else
                results.emplace_back (juce::String(), name, imported.meta, looseUris[i], status.reason);
        }
        juce::MessageManager::callAsync ([this, results = std::move (results), scratch = std::move (scratch)] () mutable
        {
            onLooseImported (std::move (results), std::move (scratch));
        });
    }

    void onPackAnalyzed (const gc::core::project::PackImporter::Analysis& analysis)
    {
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
        auto appStoreFs = std::make_unique<gc::shell::android::AppFsAdapter>();
        gc::core::project::Importer importer (*appStoreFs, *appStoreFs,
                                              gc::core::project::ProjectController::libraryStoreDirectoryFor (services));
        gc::core::project::LibraryIndex scratchIndex;
        gc::core::project::PackImporter pack (pendingSourceFs(), importer);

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
        juce::MessageManager::callAsync ([this, ok, commit = std::move (commit), reason,
                                          scratch = std::move (scratchIndex)] () mutable
        {
            onPackCommitted (ok, std::move (commit), reason, std::move (scratch));
        });
    }

    [[nodiscard]] gc::core::io::IFileAccessPort& pendingSourceFs() const
    {
        // The pack commit re-reads the picked source (the tree or the .xpa
        // document held by the SAF glue between the phases).
        return *pendingSourceFs_;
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
            std::array<juce::String, gc::core::kPadBanks> namesBefore = controller->doc().bankNames;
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

    void onLooseImported (std::vector<std::tuple<juce::String, juce::String, gc::core::project::LibraryIndex::FormatMeta, juce::String, juce::String>> results,
                          gc::core::project::LibraryIndex scratch)
    {
        joinImportThread();
        juce::ignoreUnused (scratch);   // the entries merged through the results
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
            // tags preserved); the display name rides the file.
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
                                          + " documents were refused");
        }
        else
        {
            feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::done;
            feed.summaryLines.add (juce::String ((int) results.size())
                                       + " document(s) imported through the ONE importer");
        }
        pushImportFeedToPane (feed);
        endImportFlow();
    }

    void failImportFeed (const juce::String& reason)
    {
        gc::ui::LibraryPane::ImportFeed feed;
        feed.phase = gc::ui::LibraryPane::ImportFeed::Phase::error;
        feed.refusalLines.add (reason);
        {
            const std::lock_guard<std::mutex> lock (importFeedMutex_);
            pendingImportFeed_ = feed;
            importFeedDirty_ = true;
        }
    }

    void pushImportFeedToPane (const gc::ui::LibraryPane::ImportFeed& feed)
    {
        // A terminal feed (done/error) must not be overwritten by a stale
        // "importing" snapshot the 10 Hz tick may still hold: clear the pending
        // slot in the same step that shows the terminal state (the Windows
        // twin). Without this the busy card - which has no CLOSE by design -
        // reappears over the summary and cannot be dismissed.
        {
            const std::lock_guard<std::mutex> lock (importFeedMutex_);
            pendingImportFeed_ = {};
            importFeedDirty_ = false;
        }
        if (mainView != nullptr)
            mainView->library().setImportFeed (feed);
    }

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

    void finishImportThread()
    {
        importThreadAlive_.store (false);
    }

    void endImportFlow()
    {
        pendingPackAnalysis_ = {};
        pendingPackTargets_ = {};
        packTitle_ = juce::String();
        packSampleTags_.clear();
        ignoredLoosePicks_ = 0;
        pendingSourceFs_.reset();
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

    void libraryAuditionSet (const juce::String& hashHex, bool play) override
    {
        if (engine == nullptr)
            return;
        if (play)
        {
            // The hash-level ingress (AD-23): the real playback path. The
            // velocity is the pinned audition constant (the capture tier is
            // the performance-hit convention, not an audition gain).
            gc::core::io::InputLatencyAnchor anchor;
            anchor.streamPosition = audioPort.renderedSamplePosition();
            anchor.anchorMs = juce::Time::getMillisecondCounterHiRes();
            const auto streamInfo = audioPort.currentInfo();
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
            // AD-18's sanctioned non-RT termination (the RT cuts at the next
            // buffer); nothing playing is a silent no-op.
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
    // Story 11 (CAP-3): the mic-capture flow — the AAudio input adapter twin
    // of the Windows session's capture legs. The recorder is the ONE
    // accumulator; the commit routes through the ONE importer; every finalise
    // path (user stop, the cap, a gate close, the poll's flagged stream error,
    // the app's suspended()) shares ONE commit, stated with the numbers.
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
    // gate (the shell reports; the engine owns the truth).
    void applyOutputRoute (const gc::core::io::OutputRouteChange& change)
    {
        if (! change.changed)
            return;
        if (change.reason.isNotEmpty())
            services.log (LogSeverity::info, change.reason);
        // Story 18 (AD-21): an UNKNOWN classification never moves the gate —
        // a failed query must not re-enable performance/mic while Bluetooth
        // may still be the output. Only a positive bluetooth/wired result
        // moves it (sticky last-known).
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

        // A failed commit's partial PCM is kept for a retry (the record press
        // retries the commit first).
        if (captureCommitFailed_)
        {
            captureCommitFailed_ = false;
            commitMicCapture ("the commit retry");
            return;
        }

        if (recorder.state() == gc::core::io::CaptureRecorder::State::capturing)
            return;   // already capturing (the pane's overlay guards; defence in depth)

        // The gate refusal (AD-21/AD-22): the ENGINE's flag is the gate truth.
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

        AudioCaptureConfig captureConfig;
        captureConfig.sampleRate = gc::core::kDefaultSampleRateHz;
        captureConfig.requestedBufferFrames = gc::core::kMaxBufferFrames;
        captureConfig.inputChannels = 1;   // the mic convention: mono takes (the grant is reported honestly)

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
            AudioCaptureConfig grantedConfig;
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
    // share it) — the Windows session's twin.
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
    // tick — no new thread roles, AD-3), plus the finalise paths.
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
                // (stop + commit truncated, stated — AD-21).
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
                    // Shell-owned input-route/stream-error detection (AD-12):
                    // a flagged poll finalises with the reason — no half-open
                    // capture stream survives (AD-25's posture). A
                    // poll-reported REOPEN finalises too, before the reopened
                    // stream's frames can meaningfully join the store (the
                    // commit's close-first discipline bounds the splice window
                    // to frames already in the ring at close time — at most
                    // one pump window).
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

    // AD-25: the app's backgrounding finalises an open take visibly (keep +
    // commit truncated); the full interruption machinery is story 17's. The
    // SpikeApplication's suspended() calls this (the app object is the caller).
public:
    void interruptCaptureForBackgrounding()
    {
        if (recorder.state() == gc::core::io::CaptureRecorder::State::capturing)
            commitMicCapture ("the app was backgrounded (mic capture never assumed to survive backgrounding, AD-25)");
    }

private:
    //==========================================================================
    // The rendered program mirror (story 7): rebuilt from the doc (before the
    // engine starts) and from the commands the shell itself issues afterwards.
    //==========================================================================
    void seedAssignmentsFromDoc()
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
    void commitProgram (int padId, const gc::core::project::PadProgram& after)
    {
        if (engine == nullptr)
            return;
        const auto& before = programs[(std::size_t) padId];
        gc::core::undo::SetPadProgramCommand::Slot beforeSlot;
        if (! before.layers.empty() || ! before.zones.empty())   // story 12: a melodic slot is present too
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

        // Story 12: the note editor's feeds - the selected row's melodic truth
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

    // Story 12: the NOTE-QUALIFIED lookup/clear (the record identity's
    // fourth field - a chord on one pad is several note-keyed records).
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
                // lowest zone's keyLow - the mapping decision).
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

    [[nodiscard]] gc::ui::ProgramEditor::PadSummary editorSummary() const
    {
        gc::ui::ProgramEditor::PadSummary summary;
        if (selectedPadId < 0)
            return summary;
        const auto& program = programs[(std::size_t) selectedPadId];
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

    // Story 17: one coalesced display settle (a fold fires several signals).
    class DisplaySettleTimer final : private juce::Timer
    {
    public:
        explicit DisplaySettleTimer (PadSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::startTimer;
        using juce::Timer::stopTimer;

    private:
        void timerCallback() override
        {
            session.reattachToCurrentDisplay();
        }
        PadSession& session;
    };

    class TickTimer final : private juce::Timer
    {
    public:
        explicit TickTimer (PadSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::startTimerHz;
        using juce::Timer::stopTimer;

    private:
        void timerCallback() override
        {
            // The flags render from their one homes (AD-24), and the transport
            // strip + the editor's ACTIVITY chips read their feeds from
            // telemetry only (AD-4).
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
                        // must FOLLOW a selection change. The drum play path
                        // pushed at the tap, but the melodic path
                        // (padGridNoteHit) and the Assign/Mute-mode taps only
                        // moved the grid's selection - the Program tab then
                        // showed a stale card (the owner's empty "Out: Master"
                        // view over an assigned melodic pad).
                        session.pushProgramsToViews();
                    }
                }

                // Story-19 hands-check (2026-12-11): the Steps pane's row feed
                // must follow its bank/row selection too - the note editor's
                // melodic truth and key base are resolved by the shell at push
                // time, so a tapped melodic row otherwise kept the previous
                // row's note lane.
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
                    state.metronome = engineFrame.metronomeEnabled;
                    // Story 10 (AD-22/AD-24): the engine's reflected record
                    // arm / note repeat, and the record surfaces' doc values
                    // ride the pattern feed.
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

                // Story 17 (D2/AD-25): the foreground service + audio focus
                // follow the RT transport state (telemetry, not a commanded
                // overlay).
                session.updatePlaybackForegroundState (hasRt && rt.playing);

                // Story 10 (AD-24): the mirror re-sync — on a doc-revision
                // change the shells' pattern/count-in/strength/tier mirrors
                // re-sync from the engine's pattern feed (the undo op moves
                // the doc outside this shell's commands; the story-6 ledger's
                // prescribed settle path, without a UI-thread doc read).
                // Story 22: a project reset lands the doc revision at 0, which
                // the shell may already have seen - the reset generation is the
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
                    // Story 15 (D12): the prewarm rides the doc-revision change —
                    // a newly assigned region's cache mints on the next tick.
                    session.prewarmRegionCaches();
                }

                // 2026-12-10 (hands-check W90): SELF-HEAL. The engine's missing
                // state is the authority on a vanished cache, so a deleted cache
                // recovers while the app sits there — no doc edit needed.
                // Bounded to once per 50 ticks (5 s) so an asset that genuinely
                // cannot mint cannot spam the log.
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
                            session.prewarmRegionCaches();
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

                // Story 12: the stale program mirrors' reseed retry (the
                // Windows session's twin) - a digest change whose gate-checked
                // doc read was skipped retries on every tick.
                session.reseedStaleProgramMirrors();

                if (hasEngine)
                    session.mainView->editor().setMuteGroupActivity (engineFrame.muteGroupMask);

                // Story 13 (AD-24): the Mixer pane's feed (the Windows
                // session's twin) — the strips/master values, the mute/solo
                // flags and the pads' routing (the pattern feed's digests).
                if (hasEngine)
                {
                    gc::ui::Mixer::Feed mixerFeed;
                    mixerFeed.mixer = engineFrame.mixerFeed;
                    mixerFeed.flags = engineFrame.trackFlags;
                    for (int padId = 0; padId < gc::core::kPadCount; ++padId)
                        mixerFeed.digest[padId] = engineFrame.patternFeed.programDigest[padId];
                    session.mainView->mixerPane().setFeed (mixerFeed);
                }

                // Story 14 (AD-24): the Session/Arrange panes' feeds (the
                // Windows session's twin) — the engine's SessionFeed/
                // ArrangeFeed are the one copies the shells read; the
                // selection (the last-touched session slot) is UI-transient.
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

                // Story 12: the source card's peaks feed (the Windows
                // session's twin) - the selected zone's blob read through
                // the Importer's peaks path, cached by (pad, zone, hash).
                session.feedSourceCardPeaks();

                // Story 9 (AD-4): the Steps pane's playhead column tracks
                // telemetry only — the shell materialises the core's own grid
                // mapping inputs from the frames.
                if (hasRt && hasEngine)
                    session.mainView->stepsPane().setPlayhead (rt.playheadSamples, session.currentRateHz(),
                                                               engineFrame.tempoMilliBpm, rt.playing);
            }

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

            // Story 18 (AD-12/AD-21): the output-route classification — every
            // tenth tick (1 Hz) and immediately after a reopen (the new
            // stream's device).
            if (poll.reason.contains ("reopened") || ++routePollCountdown >= 10)
            {
                routePollCountdown = 0;
                session.applyOutputRoute (session.outputRoute.pollOutputRoute());
            }

            // Story 11: the capture flow's tick — the drain, the card feed and
            // the finalise paths ride the shell's existing 10 Hz tick (no new
            // thread roles, AD-3).
            session.tickCapture();

            // Story 16a: the import thread's guarded feed applies here (the busy state's observable contract).
            session.pushPendingImportFeed();
        }

        PadSession& session;
        juce::String lastPollReason;
        int routePollCountdown = 0;   // story 18: route classification every tenth tick (1 Hz)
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
    //==========================================================================
    // Story 16 (CAP-13/AD-16): the export chunk driver — one bounded chunk per
    // 60 Hz callback on the MESSAGE thread (the Windows shell's twin).
    //==========================================================================
    class ExportTimer final : private juce::Timer
    {
    public:
        explicit ExportTimer (PadSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::startTimerHz;
        using juce::Timer::stopTimer;

    private:
        void timerCallback() override { session.tickExport(); }
        PadSession& session;
    };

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

    //==========================================================================
    // Story 19 (A1-A7): the acceptance leg. `run` builds the deterministic
    // scenario, plays it 120 s and evaluates A1-A4 from the live engine + AAudio
    // telemetry; `verify` (a relaunch) checks the saved project restores equal
    // to the expected doc (A7). A5/A6 are driven by the adb script around this
    // leg. Opt-in: `am start ... --es acceptance_leg run|verify`.
    //==========================================================================
    void logAcceptanceRestoreVerdict()
    {
        using namespace gc::acceptance;
        Hashes hashes;
        for (int i = 0; i < kFixtureCount; ++i)
        {
            const juce::String wanted = juce::String ("ACC ") + kFixtures[(std::size_t) i].name;
            for (const auto& entry : index.entries())
                if (entry.name == wanted)
                {
                    hashes[kFixtures[(std::size_t) i].name] = entry.hashHex;
                    break;
                }
        }
        if ((int) hashes.size() != kFixtureCount)
        {
            services.log (LogSeverity::error, "acceptance: restore FAIL: the fixture assets are missing from the library index");
            restoreVerdictLogged_ = true;
            return;
        }
        gc::core::project::ProjectDoc expected;
        juce::String reason;
        if (! buildExpectedDoc (hashes, expected, reason))
        {
            services.log (LogSeverity::error, "acceptance: restore FAIL: could not rebuild the expected doc: " + reason);
            restoreVerdictLogged_ = true;
            return;
        }
        if (controller != nullptr && controller->doc() == expected)
            services.log (LogSeverity::info, "acceptance: restore PASS: the reopened doc equals the saved scenario");
        else
            services.log (LogSeverity::error, "acceptance: restore FAIL: the reopened doc differs from the saved scenario");
        restoreVerdictLogged_ = true;
    }

    // Re-imports the acceptance fixtures under their stable display names. The
    // fixture BYTES change when the generator is retuned (softened attack, raised
    // fundamentals), and an import registers by HASH, which leaves the previous
    // revision's entry sitting beside the new one under the same display name.
    // Both the build and the A7 verify path resolve a fixture by NAME, so a stale
    // duplicate (entries are iterated in hash order, not age) made the verify pick
    // an older revision's hash and report "the reopened doc differs" - the false
    // A7 FAIL of 2026-12-12. Purging the ACC entries first leaves exactly one
    // entry per fixture name; the blobs stay (orphans only, never served).
    void pruneAcceptanceFixtureEntries()
    {
        gc::core::project::LibraryIndex fresh;
        bool pruned = false;
        for (const auto& entry : index.entries())
        {
            if (entry.name.startsWith ("ACC "))
            {
                pruned = true;
                continue;
            }
            const auto registered = fresh.registerImported (entry.hashHex, entry.name, entry.meta, entry.origin);
            if (! registered.ok)
                services.log (LogSeverity::warning, "acceptance: could not carry the index entry '" + entry.name
                                                        + "' past the fixture prune: " + registered.reason);
            if (! entry.tags.isEmpty())
                (void) fresh.setTags (entry.hashHex, entry.tags);
        }
        if (pruned)
            index = std::move (fresh);
    }

    void acceptanceImportFixtures()
    {
        using namespace gc::acceptance;
        pruneAcceptanceFixtureEntries();
        const auto storeDirectory = gc::core::project::ProjectController::libraryStoreDirectoryFor (services);
        const auto appData = services.appDataDirectory();
        const auto indexPath = gc::core::project::ProjectController::libraryIndexPathFor (services);
        for (int i = 0; i < kFixtureCount; ++i)
        {
            const auto& fixture = kFixtures[(std::size_t) i];
            const auto wav = makeFixtureWavBytes (fixture);
            const auto file = juce::File (appData).getChildFile (juce::String ("acc-") + fixture.name + ".wav");
            if (! gc::core::project::writeAtomically (fs, file.getFullPathName(), wav.data(), wav.size()).ok)
            {
                acceptanceBuildFailed_ = true;
                services.log (LogSeverity::error, juce::String ("acceptance: build FAIL: could not write fixture ") + fixture.name);
                return;
            }
            gc::shell::android::SafReadAdapter saf (juce::AndroidDocument::fromFile (file));
            gc::core::project::Importer importer (saf, fs, storeDirectory);
            gc::core::project::Importer::Result imported;
            if (! importer.import (file.getFullPathName(), juce::String ("ACC ") + fixture.name, index, imported).ok)
            {
                acceptanceBuildFailed_ = true;
                services.log (LogSeverity::error, juce::String ("acceptance: build FAIL: the import of ") + fixture.name + " was refused");
                return;
            }
            acceptanceHashes_[fixture.name] = imported.hashHex;
        }
        juce::ignoreUnused (index.save (fs, indexPath));
        for (const char* name : { "chord", "bass", "tone" })
        {
            juce::String path, reason;
            std::int64_t frames = 0;
            if (! captureImporter().mintStreamCache (acceptanceHashes_[juce::String (name)],
                                                     (int) gc::core::kDefaultSampleRateHz, path, frames, reason).ok)
                services.log (LogSeverity::warning, juce::String ("acceptance: cache mint failed for ")
                                                        + name + ": " + reason);
        }
    }

    void acceptanceTick()
    {
        using namespace gc::acceptance;
        const juce::int64 now = juce::Time::currentTimeMillis();

        if (acceptancePhase_ == 0)
        {
            acceptancePhase_ = 1;
            acceptancePhaseStartMs_ = now;
            return;
        }

        if (acceptancePhase_ == 1)   // settle
        {
            if (now - acceptancePhaseStartMs_ >= 3000)
            {
                acceptanceImportFixtures();
                acceptancePhase_ = acceptanceBuildFailed_ ? 9 : 2;
                acceptancePhaseStartMs_ = now;
            }
            return;
        }

        if (acceptancePhase_ == 2)   // enqueue the whole build once
        {
            auto commands = makeSetupCommands (acceptanceHashes_);
            acceptanceSetupCount_ = (int) commands.size();
            for (auto& command : commands)
                if (! engine->executeDocCommand (std::move (command)).ok)
                {
                    acceptanceBuildFailed_ = true;
                    services.log (LogSeverity::error, "acceptance: build FAIL: a setup command was refused");
                    acceptancePhase_ = 9;
                    return;
                }
            services.log (LogSeverity::info,
                          "acceptance: build - 8 tracks, 5 pad programs, 88 step records, 2 clips, 5 regions");
            acceptancePhase_ = 3;
            acceptancePhaseStartMs_ = now;
            return;
        }

        if (acceptancePhase_ == 3)   // wait for the engine to apply the build
        {
            gc::core::engine::EngineTelemetryFrame frame;
            if (engine->readEngineTelemetry (frame) && frame.docRevision >= acceptanceSetupCount_)
            {
                services.log (LogSeverity::info, "acceptance: A1 playing from bar 0 (120 s run started)");
                acceptancePhase_ = 4;
                acceptancePhaseStartMs_ = now;
            }
            else if (now - acceptancePhaseStartMs_ > 15000)
            {
                acceptanceBuildFailed_ = true;
                services.log (LogSeverity::error, "acceptance: build FAIL: the engine did not apply the build in 15 s");
                acceptancePhase_ = 9;
            }
            return;
        }

        if (acceptancePhase_ == 4)   // hydrate + start
        {
            gc::core::engine::EngineTelemetryFrame frame;
            juce::ignoreUnused (engine->readEngineTelemetry (frame));
            // Settle ~2 s after the build applied (pool hydrated): let the engine
            // finish the post-build strip/program/region rebuild and snapshot
            // publish while the transport is still STOPPED (the RT playhead does
            // not advance, so the streamer cannot be outrun). Starting playback
            // immediately raced that rebuild and produced startup underruns
            // (~1-1.6 s) - a harness artifact, not real use.
            const bool hydrated = frame.poolEntriesHydrated >= 5;
            const bool settled = now - acceptancePhaseStartMs_ >= 2000;
            if ((hydrated && settled) || now - acceptancePhaseStartMs_ > 10000)
            {
                juce::ignoreUnused (engine->setArrangementPlay (true));
                juce::ignoreUnused (engine->transportLocate (0));
                juce::ignoreUnused (engine->transportPlay());
                acceptanceRunStartMs_ = now;
                acceptancePhase_ = 5;
            }
            return;
        }

        if (acceptancePhase_ == 5)
        {
            acceptanceRunTick (now);
            return;
        }

        if (acceptancePhase_ == 6)   // finish: stop, save, verdicts
        {
            if (acceptanceSaveMillis_ == 0)
            {
                juce::ignoreUnused (engine->transportStop());
                acceptanceSaveMillis_ = now;
            }
            if (! acceptanceSaveOk_ && now - acceptanceSaveMillis_ < 3000)
                acceptanceSaveOk_ = controller != nullptr && controller->save().ok;
            if (acceptanceSaveOk_ || now - acceptanceSaveMillis_ >= 3000)
            {
                logAcceptanceVerdicts();
                acceptancePhase_ = 7;
                acceptanceLegTimer.stopTimer();
            }
            return;
        }

        if (acceptancePhase_ == 9)   // build failed: log the FAIL verdicts once
        {
            logAcceptanceVerdicts();
            acceptancePhase_ = 7;
            acceptanceLegTimer.stopTimer();
        }
    }

    void acceptanceRunTick (juce::int64 now)
    {
        using namespace gc::acceptance;
        gc::core::engine::RtTelemetryFrame rt;
        gc::core::engine::EngineTelemetryFrame frame;
        const bool hasRt = engine->readRtTelemetry (rt);
        const bool hasFrame = engine->readEngineTelemetry (frame);
        if (! hasRt || ! hasFrame)
            return;

        const auto info = audioPort.currentInfo();
        const int rate = info.sampleRate > 0.0 ? (int) info.sampleRate : (int) gc::core::kDefaultSampleRateHz;
        acceptanceRate_ = rate;
        acceptanceTempo_ = frame.tempoMilliBpm;
        acceptanceClock_.observe (now, rt.playheadSamples, rt.playing, rate);

        if (now - acceptanceLastHeartbeatMs_ >= 2000)
        {
            acceptanceLastHeartbeatMs_ = now;
            services.log (LogSeverity::info, "acceptance: heartbeat playhead=" + juce::String ((juce::int64) rt.playheadSamples)
                                                 + " playing=" + juce::String (rt.playing ? 1 : 0)
                                                 + " voices=" + juce::String ((int) rt.activeVoices));
        }

        // Story-19 diagnostic: every 4 s dump the RT playhead + the per-track
        // stream state so a "later regions idle" run can be localised to a
        // collapsed stripCount, a stuck playhead, or streamers that stopped
        // advancing - without guessing.
        if (now - acceptanceLastDiagMs_ >= 4000)
        {
            acceptanceLastDiagMs_ = now;
            juce::String states;
            for (int t = 0; t < frame.trackAudioFeed.trackCount; ++t)
            {
                const auto& row = frame.trackAudioFeed.tracks[(std::size_t) t];
                states += juce::String ((int) row.trackId) + ":s" + juce::String ((int) row.state)
                          + "/r" + juce::String ((juce::int64) row.activeRegionId)
                          + "/u" + juce::String ((int) row.underruns) + " ";
            }
            services.log (LogSeverity::info, "acceptance: diag playhead=" + juce::String ((juce::int64) rt.playheadSamples)
                                                 + " playing=" + juce::String (rt.playing ? 1 : 0)
                                                 + " trackCount=" + juce::String (frame.trackAudioFeed.trackCount)
                                                 + " tempo=" + juce::String (frame.tempoMilliBpm)
                                                 + " [" + states + "]");
        }

        if (rt.activeVoices > acceptanceVoicesPeak_)
            acceptanceVoicesPeak_ = rt.activeVoices;

        for (int t = 0; t < frame.trackAudioFeed.trackCount; ++t)
        {
            const auto& row = frame.trackAudioFeed.tracks[(std::size_t) t];
            if (row.underruns > acceptanceUnderrunsPeak_[(std::size_t) t])
            {
                if (acceptanceUnderrunsPeak_[(std::size_t) t] == 0)
                    acceptanceUnderrunFirstPlayhead_[(std::size_t) t] = rt.playheadSamples;
                acceptanceUnderrunsPeak_[(std::size_t) t] = row.underruns;
            }
            // A region track "sounded" if any region was ever active on it (the
            // state can read preparing at a 20 Hz sample; activeRegionId is the
            // robust "this lane is carrying a region" signal).
            if (row.trackId >= 4 && row.trackId <= 8 && row.activeRegionId != 0)
                acceptanceSounded_[(std::size_t) (row.trackId - 1)] = true;
            if (row.trackId >= 1 && row.trackId <= gc::core::kMaxTracks)
            {
                acceptanceLastState_[(std::size_t) (row.trackId - 1)] = (std::int8_t) row.state;
                acceptanceLastActiveRegion_[(std::size_t) (row.trackId - 1)] = row.activeRegionId;
                if (row.state == gc::core::engine::StreamState::ready)
                    acceptanceSawReady_[(std::size_t) (row.trackId - 1)] = true;
            }
        }
        for (int pad : { 0, 1, 2 })
            if (rt.padActiveMask.test (pad))
                acceptanceSounded_[0] = true;
        if (rt.padActiveMask.test (3)) acceptanceSounded_[1] = true;
        if (rt.padActiveMask.test (4)) acceptanceSounded_[2] = true;

        const double elapsed = (double) (now - acceptanceRunStartMs_) / 1000.0;

        if (! acceptanceGesturesDone_)
        {
            if (elapsed >= 4.0)
                acceptancePumpGesture (frame);
        }
        else if (! acceptanceUndoDone_)
        {
            if (elapsed >= 40.0)
                acceptancePumpUndo (frame);
        }
        else if (! acceptanceRedoDone_)
        {
            if (elapsed >= 60.0)
                acceptancePumpRedo (frame);
        }

        if (elapsed >= 120.0)
        {
            juce::ignoreUnused (engine->transportStop());
            acceptancePhase_ = 6;
            acceptanceSaveMillis_ = 0;
        }
    }

    void acceptancePumpGesture (const gc::core::engine::EngineTelemetryFrame& frame)
    {
        using namespace gc::acceptance;
        if (acceptancePending_ == 1)
        {
            if (frame.docRevision >= acceptanceAwaitRevision_)
            {
                juce::String reason;
                if (feedMatchesGesture (frame.mixerFeed, mixGestures()[(std::size_t) acceptanceGestureIndex_], true, reason))
                    acceptanceGestureOk_[(std::size_t) acceptanceGestureIndex_] = true;
                else
                    services.log (LogSeverity::error, juce::String ("acceptance: A3 gesture FAIL '")
                                                            + mixGestures()[(std::size_t) acceptanceGestureIndex_].label
                                                            + "': " + reason);
                ++acceptanceGestureIndex_;
                acceptancePending_ = 0;
            }
            return;
        }
        if (acceptanceGestureIndex_ >= kGestureCount)
        {
            acceptanceGesturesDone_ = true;
            acceptanceMixerAfterGestures_ = frame.mixerFeed;
            return;
        }
        if (acceptanceGestureIndex_ == 0)
            acceptanceMixerBefore_ = frame.mixerFeed;
        auto command = makeGestureCommand (mixGestures()[(std::size_t) acceptanceGestureIndex_]);
        if (command == nullptr || ! engine->executeDocCommand (std::move (command)).ok)
        {
            services.log (LogSeverity::error, juce::String ("acceptance: A3 gesture FAIL '")
                                                    + mixGestures()[(std::size_t) acceptanceGestureIndex_].label
                                                    + "': command refused");
            ++acceptanceGestureIndex_;
            return;
        }
        acceptanceAwaitRevision_ = frame.docRevision + 1;
        acceptancePending_ = 1;
    }

    void acceptancePumpUndo (const gc::core::engine::EngineTelemetryFrame& frame)
    {
        using namespace gc::acceptance;
        if (! acceptanceUndoStarted_)
        {
            acceptanceUndoStarted_ = true;
            acceptanceFrameBeforeUndo_ = frame;
            acceptanceUndoRemaining_ = kGestureCount;
            acceptanceUndoOk_ = true;
        }
        if (acceptancePending_ == 2)
        {
            if (frame.docRevision <= acceptanceAwaitRevision_)
                acceptancePending_ = 0;
            return;
        }
        if (acceptanceUndoRemaining_ == 0)
        {
            juce::String reason;
            acceptanceUndoOk_ = sameMixerState (frame.mixerFeed, acceptanceMixerBefore_, reason);
            if (! acceptanceUndoOk_)
                services.log (LogSeverity::error, "acceptance: A4 undo FAIL: " + reason);
            acceptanceUndoDone_ = true;
            return;
        }
        if (! engine->undoLastDocCommand().ok)
        {
            acceptanceUndoOk_ = false;
            acceptanceUndoRemaining_ = 0;
            return;
        }
        acceptanceAwaitRevision_ = frame.docRevision - 1;
        acceptancePending_ = 2;
        --acceptanceUndoRemaining_;
    }

    void acceptancePumpRedo (const gc::core::engine::EngineTelemetryFrame& frame)
    {
        using namespace gc::acceptance;
        if (! acceptanceRedoStarted_)
        {
            acceptanceRedoStarted_ = true;
            acceptanceRedoRemaining_ = kGestureCount;
            acceptanceRedoOk_ = true;
        }
        if (acceptancePending_ == 3)
        {
            if (frame.docRevision >= acceptanceAwaitRevision_)
                acceptancePending_ = 0;
            return;
        }
        if (acceptanceRedoRemaining_ == 0)
        {
            juce::String reason;
            acceptanceRedoOk_ = sameMixerState (frame.mixerFeed, acceptanceMixerAfterGestures_, reason)
                                && sameArrangement (acceptanceFrameBeforeUndo_, frame, reason);
            if (! acceptanceRedoOk_)
                services.log (LogSeverity::error, "acceptance: A4 redo FAIL: " + reason);
            acceptanceRedoDone_ = true;
            return;
        }
        if (! engine->redoLastDocCommand().ok)
        {
            acceptanceRedoOk_ = false;
            acceptanceRedoRemaining_ = 0;
            return;
        }
        acceptanceAwaitRevision_ = frame.docRevision + 1;
        acceptancePending_ = 3;
        --acceptanceRedoRemaining_;
    }

    void logAcceptanceVerdicts()
    {
        using namespace gc::acceptance;
        const int rate = acceptanceRate_ > 0 ? acceptanceRate_ : (int) gc::core::kDefaultSampleRateHz;

        bool underrunsZero = true;
        int sounded = 0;
        for (int t = 0; t < gc::core::kMaxTracks; ++t)
        {
            if (acceptanceUnderrunsPeak_[(std::size_t) t] != 0)
            {
                underrunsZero = false;
                services.log (LogSeverity::warning,
                              "acceptance: underruns track " + juce::String (t + 1) + " peak="
                                  + juce::String ((int) acceptanceUnderrunsPeak_[(std::size_t) t])
                                  + " firstAtPlayhead=" + juce::String ((juce::int64) acceptanceUnderrunFirstPlayhead_[(std::size_t) t]));
            }
            if (acceptanceSounded_[(std::size_t) t])
                ++sounded;
        }

        juce::String soundedList;
        for (int t = 0; t < gc::core::kMaxTracks; ++t)
            if (acceptanceSounded_[(std::size_t) t])
                soundedList += juce::String (t + 1) + " ";
        services.log (LogSeverity::info, "acceptance: sounded tracks (1-based): " + (soundedList.isEmpty() ? juce::String ("none") : soundedList));
        for (int t = 0; t < gc::core::kMaxTracks; ++t)
            services.log (LogSeverity::info, "acceptance: track " + juce::String (t + 1)
                                                 + " sounded=" + juce::String (acceptanceSounded_[(std::size_t) t] ? 1 : 0)
                                                 + " sawReady=" + juce::String (acceptanceSawReady_[(std::size_t) t] ? 1 : 0)
                                                 + " underruns=" + juce::String ((int) acceptanceUnderrunsPeak_[(std::size_t) t])
                                                 + " lastState=" + juce::String ((int) acceptanceLastState_[(std::size_t) t])
                                                 + " lastActiveRegion=" + juce::String ((juce::int64) acceptanceLastActiveRegion_[(std::size_t) t]));

        const bool a1 = ! acceptanceBuildFailed_ && ! acceptanceClock_.failed() && underrunsZero && sounded == 8;
        const bool a2 = ! acceptanceBuildFailed_ && acceptanceVoicesPeak_ <= gc::core::kMaxVoices && underrunsZero
                        && acceptanceTempo_ == 100000 && rate == 48000;
        bool a3 = ! acceptanceBuildFailed_;
        for (int i = 0; i < kGestureCount; ++i)
            if (! acceptanceGestureOk_[(std::size_t) i])
                a3 = false;
        const bool a4 = ! acceptanceBuildFailed_ && acceptanceUndoOk_ && acceptanceRedoOk_;

        if (acceptanceBuildFailed_)
            services.log (LogSeverity::error, "acceptance: complete - A1 FAIL, A2 FAIL, A3 FAIL, A4 FAIL (not built)");
        else
        {
            services.log (a1 ? LogSeverity::info : LogSeverity::error,
                          juce::String ("acceptance: A1 ") + (a1 ? "PASS" : "FAIL")
                              + ": continuous from bar 0 (playhead " + juce::String ((juce::int64) 0) + " -> 120 s), "
                              + (underrunsZero ? "0" : ">0") + " underruns, "
                              + juce::String (sounded) + "/8 strips sounded");
            services.log (a2 ? LogSeverity::info : LogSeverity::error,
                          juce::String ("acceptance: A2 ") + (a2 ? "PASS" : "FAIL")
                              + ": voices peaked at " + juce::String (acceptanceVoicesPeak_) + "/"
                              + juce::String ((int) gc::core::kMaxVoices) + ", "
                              + (underrunsZero ? "0" : ">0") + " underruns, tempo "
                              + juce::String (acceptanceTempo_ / 1000.0, 3) + " BPM, rate "
                              + juce::String (rate) + " Hz");
            services.log (a3 ? LogSeverity::info : LogSeverity::error,
                          juce::String ("acceptance: A3 ") + (a3 ? "PASS" : "FAIL")
                              + ": 8/8 mix gestures applied mid-run");
            services.log (a4 ? LogSeverity::info : LogSeverity::error,
                          juce::String ("acceptance: A4 ") + (a4 ? "PASS" : "FAIL")
                              + ": one command per gesture; undos restored the pre-gesture mixer; redos restored it; arrangement untouched");
            services.log (LogSeverity::info, juce::String ("acceptance: complete - A1 ")
                                                 + (a1 ? "PASS" : "FAIL") + ", A2 " + (a2 ? "PASS" : "FAIL")
                                                 + ", A3 " + (a3 ? "PASS" : "FAIL") + ", A4 " + (a4 ? "PASS" : "FAIL"));
        }
        if (! acceptanceSaveOk_)
            services.log (LogSeverity::warning, "acceptance: the explicit save did not complete before the verdict");
        juce::ignoreUnused (acceptanceA1_, acceptanceA2_, acceptanceA3_, acceptanceA4_);
    }

    class AcceptanceLegTimer final : private juce::Timer
    {
    public:
        explicit AcceptanceLegTimer (PadSession& sessionIn) : session (sessionIn) {}
        using juce::Timer::startTimerHz;
        using juce::Timer::stopTimer;

    private:
        void timerCallback() override { session.acceptanceTick(); }
        PadSession& session;
    };

    // Acceptance leg state (story 19).
    int acceptancePhase_ = 0;
    juce::int64 acceptancePhaseStartMs_ = 0;
    juce::int64 acceptanceRunStartMs_ = 0;
    juce::int64 acceptanceSaveMillis_ = 0;
    bool acceptanceBuildFailed_ = false;
    bool acceptanceSaveOk_ = false;
    bool restoreVerdictLogged_ = false;
    gc::acceptance::Hashes acceptanceHashes_;
    int acceptanceSetupCount_ = 0;
    gc::acceptance::ClockMonitor acceptanceClock_;
    int acceptancePending_ = 0;   // 0 none, 1 gesture, 2 undo, 3 redo
    std::int64_t acceptanceAwaitRevision_ = 0;
    int acceptanceGestureIndex_ = 0;
    bool acceptanceGestureOk_[gc::acceptance::kGestureCount] {};
    bool acceptanceGesturesDone_ = false;
    bool acceptanceUndoStarted_ = false;
    bool acceptanceUndoDone_ = false;
    bool acceptanceRedoStarted_ = false;
    bool acceptanceRedoDone_ = false;
    int acceptanceUndoRemaining_ = 0;
    int acceptanceRedoRemaining_ = 0;
    bool acceptanceUndoOk_ = false;
    bool acceptanceRedoOk_ = false;
    gc::core::engine::MixerFeed acceptanceMixerBefore_ {};
    gc::core::engine::MixerFeed acceptanceMixerAfterGestures_ {};
    gc::core::engine::EngineTelemetryFrame acceptanceFrameBeforeUndo_ {};
    int acceptanceVoicesPeak_ = 0;
    std::int32_t acceptanceUnderrunsPeak_[gc::core::kMaxTracks] {};
    std::int64_t acceptanceUnderrunFirstPlayhead_[gc::core::kMaxTracks] {};
    std::int8_t acceptanceLastState_[gc::core::kMaxTracks] {};
    std::int64_t acceptanceLastActiveRegion_[gc::core::kMaxTracks] {};
    bool acceptanceSawReady_[gc::core::kMaxTracks] {};
    bool acceptanceSounded_[gc::core::kMaxTracks] {};
    juce::int64 acceptanceLastHeartbeatMs_ = 0;
    juce::int64 acceptanceLastDiagMs_ = 0;
    int acceptanceTempo_ = 0;
    int acceptanceRate_ = 0;
    bool acceptanceA1_ = false, acceptanceA2_ = false, acceptanceA3_ = false, acceptanceA4_ = false;

    AndroidPlatformServices& services;
    gc::shell::android::AppFsAdapter fs;
    gc::core::project::LibraryIndex index;
    std::unique_ptr<gc::core::project::ProjectController> controller;
    std::unique_ptr<gc::core::engine::Engine> engine;
    AaudioAudioPort audioPort { services };
    // Story 18 (AD-12/AD-21): the output-route classifier (the live stream's
    // device id through the Java AudioManager glue; the engine's gate is the
    // truth).
    AaudioOutputRouteSource outputRoute { audioPort };
    juce::String projectPath;

    // Story 11 (AD-24): the mic-capture flow's homes — the capture DEVICE is
    // shell-owned (the AAudio input adapter), the recorder (stream, ring, PCM
    // store) is capture-port/recorder state (never persisted, never engine
    // state), the open-refusal/retry flags are UI-transient card state, and
    // the auto-name counter counts this shell's commits.
    AaudioCapturePort capturePort { services };
    gc::core::io::CaptureRecorder recorder;
    std::unique_ptr<gc::core::project::Importer> captureImporter_;
    juce::String captureOpenRefusal_;
    bool captureCommitFailed_ = false;
    int takeCounter_ = 1;

    // The rendered program mirror (story 7): seeded from the doc before the
    // engine starts, then updated from the commands this shell issues. An
    // empty layers list = the pad is unassigned.
    std::array<gc::core::project::PadProgram, gc::core::kPadCount> programs {};
    // Story 13: the tracks mirror (the Out selector's feed and the mixer
    // commands' doc rows; re-seeded with the pattern feed's revision).
    std::vector<gc::core::project::Track> tracksMirror;
    // Story 14: the clips mirror (the Session pane's edit commands' doc rows;
    // the same gate-checked re-seed) and the session/arrange panes' shared
    // state: the last-touched slot's clip (the UI-transient selection, AD-24),
    // the refusal/hint line and the feed copy the taps derive from.
    std::vector<gc::core::project::Clip> clipsMirror;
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
    // Story 20 follow-up: a short-lived friendly transport notice.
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

    gc::ui::MainView* mainView = nullptr;   // owned by the window's content
    std::unique_ptr<MainWindow> mainWindow;
    TickTimer tickTimer { *this };
    LatencyLegTimer latencyLegTimer { *this };
    AcceptanceLegTimer acceptanceLegTimer { *this };
    // Story 17: the display-settle coalescer and the foreground/focus latch.
    DisplaySettleTimer displaySettleTimer { *this };
    int lastDisplayId_ = -1;
    int lastDisplayWidth_ = 0;
    int lastDisplayHeight_ = 0;
    int safeAreaBottomLogical_ = 0;   // the OS's reserved bottom area (logical px)
    float lastDisplayDensity_ = 0.0f;
    bool playbackForeground_ = false;

    // Story 12: the program digest mirror + the stale flags (the Windows
    // session's twin) - the pattern feed's per-pad digest compared on every
    // revision change; a flagged pad's full copy re-seeds through the
    // gate-checked doc read.
    std::array<gc::core::engine::ProgramDigestRow, gc::core::kPadCount> programDigestMirror {};
    std::array<bool, gc::core::kPadCount> programMirrorStale {};

    // Story 12: the source card's peaks-feed cache (the selected zone's
    // identity - the entry is immutable, so the cache is exact).
    int peaksFeedPad = -1;
    int peaksFeedZone = -1;
    juce::String peaksFeedHash;

    //==========================================================================
    // Helpers the timers and listeners share.
    //==========================================================================
    [[nodiscard]] int currentRateHz() const
    {
        const auto info = audioPort.currentInfo();
        return info.sampleRate > 0.0 ? (int) info.sampleRate : (int) gc::core::kDefaultSampleRateHz;
    }

    // Story 10 (AD-24): the mirror re-sync — the Windows session's twin.
    // Story 12: the PROGRAM digest re-seed (the story-10 ledger item's
    // settle): a digest change flags the pad's full mirror copy stale, and
    // the gate-checked re-seed (retried every tick until the gate allows the
    // doc read) replaces it — the grid's badges AND the editor's feed follow
    // the undo.
    //==========================================================================
    // gc::ui::SessionGrid::Listener — the clip gestures (story 14; the Windows
    // session's twin). Every gesture is exactly ONE command or explicit
    // engine target state (AD-10/AD-22); a refusal surfaces with its reason
    // (the hint line rides the panes' feeds).
    //==========================================================================
    void sessionSlotTapped (int trackIndex, int slotIndex) override
    {
        if (engine == nullptr)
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
            if (engine->readEngineTelemetry (frame) && trackIndex < frame.sessionFeed.trackCount)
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

    void sessionClipEditCommit (std::int64_t clipId, const std::function<void (gc::core::project::Clip&)>& edit,
                                const char* what)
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
        edit (after);
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetClipCommand> (*before, after)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::warning, juce::String ("session: the ") + what + " was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    void sessionClipRenameCommit (std::int64_t clipId, const juce::String& name) override
    {
        sessionClipEditCommit (clipId, [name] (gc::core::project::Clip& clip) { clip.name = name; }, "rename");
    }

    void sessionClipLengthCommit (std::int64_t clipId, int lengthBars) override
    {
        sessionClipEditCommit (clipId, [lengthBars] (gc::core::project::Clip& clip) { clip.lengthBars = lengthBars; }, "length edit");
    }

    void sessionClipFollowCommit (std::int64_t clipId, int follow) override
    {
        sessionClipEditCommit (clipId, [follow] (gc::core::project::Clip& clip) { clip.follow = follow; }, "follow edit");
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
    // gc::ui::ArrangeTimeline::Listener — the span gestures (story 14, D6;
    // the Windows session's twin): ONE undoable SetSpanCommand per gesture;
    // the play toggle is an explicit engine target state (D5).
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

    // Story 15 (AD-24): the regions' UI-transient caches — the shells'
    // bounded peak cache, the source totals and the prewarm readiness. The
    // region selection is UI-transient.
    std::map<std::int64_t, std::array<float, 64>> regionPeaks;
    std::map<std::int64_t, std::int64_t> regionSourceTotals;
    std::set<std::int64_t> regionCacheReady;
    std::int64_t selectedArrangeRegionId = 0;

    // Story 15 (D12): the prewarm — the caches mint for every region asset at
    // project open and on a doc-revision change (a failed mint names the
    // asset and the stage); the bounded peak cache seeds beside it.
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
                services.log (LogSeverity::warning,
                              "prewarm: the stream cache for '" + region.name + "' (" + region.hashHex
                                  + ") failed: " + mintReason);
                continue;
            }
            services.log (LogSeverity::info, "prewarm: the stream cache for '" + region.name + "' is ready ("
                                               + juce::String ((juce::int64) cacheFrames) + " frames)");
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
    // (by trackId), the bar scale and the UI-transient selection/hint.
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

    void arrangeRegionMove (const gc::core::project::AudioRegion& before, int newStartBar) override
    {
        if (engine == nullptr || newStartBar == before.startBar)
            return;
        auto after = before;
        after.startBar = newStartBar;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (before, after)); ! status.ok)
        {
            // A move onto another region on the same track refuses naming both (D6).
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
        pushArrangeFeed();
    }

    void arrangeRegionEdit (const gc::core::project::AudioRegion& before,
                            const gc::core::project::AudioRegion& after) override
    {
        if (engine == nullptr || before == after)
            return;   // an unchanged gesture commits nothing (the identity filter)
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::SetRegionCommand> (before, after)); ! status.ok)
        {
            sessionHintText = status.reason;
            services.log (LogSeverity::info, "arrange: the region edit was refused: " + status.reason);
        }
        else
            sessionHintText = "";
    }

    //==========================================================================
    // gc::ui::ArrangeTimeline::Listener — the Export card (story 16, CAP-13/
    // AD-16). The mix goes to ACTION_CREATE_DOCUMENT; stems to a picked tree
    // (one child document per track, created up front through
    // DocumentsContract). The SafWriteAdapter binds each LOGICAL output path to
    // its document, so the exporter writes through the port exactly as on
    // Windows (AD-11). The render is chunked on the message thread.
    //==========================================================================
    void arrangeExportRequested (bool stems, int bitDepth, int sampleRateHz) override
    {
        if (engine == nullptr || controller == nullptr || ! controller->isOpen() || exportBusy_)
            return;
        exportStems_ = stems;
        exportBitDepth_ = bitDepth;
        exportRate_ = sampleRateHz;
        if (stems)
            launchSafExportTreeOnActivity();
        else
            launchSafCreateDocumentOnActivity ("mixdown.wav");
    }

    void arrangeExportCancelled() override
    {
        if (exporter_ != nullptr)
            exporter_->cancel();
        finishExport();
    }

    // Called from the JNI bridge (the Activity's onActivityResult).
public:
    void onSafExportPicked (bool tree, const juce::String& uri)
    {
        if (uri.isEmpty() || exportBusy_)
            return;
        if (tree)
            startStemExport (uri);
        else
            startMixExport (uri);
    }

private:
    void startMixExport (const juce::String& uri)
    {
        auto adapter = std::make_unique<gc::shell::android::SafWriteAdapter>();
        if (auto status = adapter->bind ("export/mix.wav", juce::URL (uri)); ! status.ok)
        {
            exportMessage_ = status.reason;
            exportDone_ = true;
            pushExportFeed();
            services.log (LogSeverity::warning, "export: " + status.reason);
            return;
        }
        exportFs_ = std::move (adapter);
        startExportTo ("export/mix.wav", {});
    }

    void startStemExport (const juce::String& treeUri)
    {
        if (controller == nullptr)
            return;
        auto adapter = std::make_unique<gc::shell::android::SafWriteAdapter>();
        const auto& doc = controller->doc();
        const int trackCount = std::min ((int) doc.tracks.size(), (int) gc::core::kMaxTracks);
        for (int i = 0; i < trackCount; ++i)
        {
            const auto name = gc::core::mixdown::MixdownExporter::stemFileNameFor (
                i, doc.tracks[(std::size_t) i].name);
            const auto childUri = createDocumentInTreeOnActivity (treeUri, name);
            if (childUri.isEmpty())
            {
                exportMessage_ = "export refused: the stem '" + name
                                 + "' could not be created in the chosen folder";
                exportDone_ = true;
                pushExportFeed();
                services.log (LogSeverity::warning, exportMessage_);
                return;
            }
            const auto logical = juce::File ("export/stems").getChildFile (name).getFullPathName();
            if (auto status = adapter->bind (logical, juce::URL (childUri)); ! status.ok)
            {
                exportMessage_ = status.reason;
                exportDone_ = true;
                pushExportFeed();
                services.log (LogSeverity::warning, "export: " + status.reason);
                return;
            }
        }
        exportFs_ = std::move (adapter);
        startExportTo ({}, "export/stems");
    }

    void startExportTo (const juce::String& outputPath, const juce::String& stemDirectory)
    {
        if (exportFs_ == nullptr || engine == nullptr || controller == nullptr)
            return;
        exporter_ = std::make_unique<gc::core::mixdown::MixdownExporter> (*controller, fs, services, exportFs_.get());
        gc::core::mixdown::ExportRequest request;
        request.stems = exportStems_;
        request.bitDepth = exportBitDepth_;
        request.sampleRateHz = exportRate_;
        gc::core::engine::EngineTelemetryFrame frame;
        if (engine->readEngineTelemetry (frame))
            request.trackFlags = frame.trackFlags;
        if (auto status = exporter_->begin (request, outputPath, stemDirectory); ! status.ok)
        {
            exportMessage_ = status.reason;
            exportDone_ = true;
            exportBusy_ = false;
            exporter_.reset();
            exportFs_.reset();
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
        finishExport();
    }

    void finishExport()
    {
        exportBusy_ = false;
        exportDone_ = true;
        exporter_.reset();
        exportFs_.reset();
        exportTimer_.stopTimer();
        pushExportFeed();
    }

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

    // The JNI bridges (MainActivity's static methods).
    static void launchSafCreateDocumentOnActivity (const juce::String& suggestedName)
    {
        JNIEnv* env = juce::getEnv();
        if (env == nullptr)
            return;
        jclass cls = env->FindClass ("uk/steveveitch/gridcontroller/MainActivity");
        if (cls == nullptr)
            return;
        jmethodID mid = env->GetStaticMethodID (cls, "launchSafCreateDocument", "(Ljava/lang/String;)V");
        if (mid != nullptr)
        {
            jstring name = env->NewStringUTF (suggestedName.toRawUTF8());
            env->CallStaticVoidMethod (cls, mid, name);
            if (name != nullptr)
                env->DeleteLocalRef (name);
        }
        env->DeleteLocalRef (cls);
    }

    static void launchSafExportTreeOnActivity()
    {
        JNIEnv* env = juce::getEnv();
        if (env == nullptr)
            return;
        jclass cls = env->FindClass ("uk/steveveitch/gridcontroller/MainActivity");
        if (cls == nullptr)
            return;
        jmethodID mid = env->GetStaticMethodID (cls, "launchSafExportTree", "()V");
        if (mid != nullptr)
            env->CallStaticVoidMethod (cls, mid);
        env->DeleteLocalRef (cls);
    }

    // Story 17: the no-argument MainActivity static calls (the playback
    // service + audio focus; every bridge resolves its method id each time —
    // the story-2 pattern, and a missing id is logged once at setup).
    static void callMainActivityVoid (const char* methodName)
    {
        JNIEnv* env = juce::getEnv();
        if (env == nullptr)
            return;
        jclass cls = env->FindClass ("uk/steveveitch/gridcontroller/MainActivity");
        if (cls == nullptr)
            return;
        jmethodID mid = env->GetStaticMethodID (cls, methodName, "()V");
        if (mid != nullptr)
            env->CallStaticVoidMethod (cls, mid);
        env->DeleteLocalRef (cls);
    }

    static juce::String createDocumentInTreeOnActivity (const juce::String& treeUri, const juce::String& displayName)
    {
        JNIEnv* env = juce::getEnv();
        if (env == nullptr)
            return {};
        jclass cls = env->FindClass ("uk/steveveitch/gridcontroller/MainActivity");
        if (cls == nullptr)
            return {};
        jmethodID mid = env->GetStaticMethodID (cls, "createDocumentInTree",
                                                "(Ljava/lang/String;Ljava/lang/String;)Ljava/lang/String;");
        juce::String result;
        if (mid != nullptr)
        {
            jstring tree = env->NewStringUTF (treeUri.toRawUTF8());
            jstring name = env->NewStringUTF (displayName.toRawUTF8());
            auto* returned = (jstring) env->CallStaticObjectMethod (cls, mid, tree, name);
            if (returned != nullptr)
            {
                const char* chars = env->GetStringUTFChars (returned, nullptr);
                result = juce::String (chars);
                env->ReleaseStringUTFChars (returned, chars);
                env->DeleteLocalRef (returned);
            }
            if (tree != nullptr)
                env->DeleteLocalRef (tree);
            if (name != nullptr)
                env->DeleteLocalRef (name);
        }
        env->DeleteLocalRef (cls);
        return result;
    }

    // Story 15 (D9): the assign-to-track leg — the cache mints first, then
    // ONE AddRegionCommand at the playhead's bar (the Windows shell's shape).
    void libraryAssignToTrackChosen (const juce::String& hashHex, std::int64_t trackId) override
    {
        if (engine == nullptr || controller == nullptr || ! controller->isOpen())
            return;
        const juce::String canonical = hashHex.toLowerCase();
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
        region.sourceLengthFrames = projectFrames;
        if (auto status = engine->executeDocCommand (std::make_unique<gc::core::undo::AddRegionCommand> (region)); ! status.ok)
        {
            sessionHintText = status.reason;
            // 2026-12-10 (hands-check W91): name the reason on the strip - the
            // RT relay only carries "command refused".
            assignNoticeText = juce::String ("refused: ") + status.reason;
            assignNoticeTicks = 30;
            services.log (LogSeverity::info, "library: the assign to track was refused: " + status.reason);
        }
        else
            sessionHintText = "";
        pushArrangeFeed();
    }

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
            // Story 16a (D6) / epic-1 retro A4 (F9): the BANK-NAME mirror rides
            // the same re-sync - an undone ImportPadKitCommand (or a project
            // reset) restores the doc's names, and the BankRow must follow.
            bankNamesMirror = controller->doc().bankNames;
        }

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

    // The stale program mirrors' re-seed (the Windows session's twin): a
    // GATE-CHECKED doc read (the autosave save path's quiescence discipline —
    // the ledgered plain-counter race class applies and is accepted there). A
    // busy gate retries on the next tick.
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
            // mirror when the doc's program ACTUALLY differs (epic-1 retro A4:
            // the Windows twin's write/log-only-on-change rule).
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

    // Story 12: the source card's peaks feed (the Windows session's twin) -
    // the SELECTED ZONE's blob read through the Importer's peaks path (the
    // guarded decode, off-RT), cached by (pad, zone, hash) so the 10 Hz tick
    // re-reads nothing while the selection stands. The domain is the index
    // row's decoded length in the STORED-RATE domain - the loop points' own
    // persisted domain.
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
            return;   // the cached feed stands (the entry is immutable - AD-6)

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
    // string from telemetry — never on RT).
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

    // Story 16a: the SAF import flow's homes (the Windows session's twin).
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
    std::unique_ptr<gc::core::io::IFileAccessPort> pendingSourceFs_;
    // Story 16a (D6): the banks' display-name mirror (fed by the accepted
    // ImportPadKitCommand).
    std::array<juce::String, gc::core::kPadBanks> bankNamesMirror {};
    // Story 16 (CAP-13/AD-16): the export driver's homes — the write-side
    // adapter (the SAF documents the user chose), the exporter (message-thread
    // chunks), and the busy/progress/result the Export card reads.
    std::unique_ptr<gc::core::io::IFileAccessPort> exportFs_;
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
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PadSession)
};
} // namespace

//==============================================================================
// The JNI bridge's live-session handle (set at application initialise; the
// bridge routes the SAF picker's documents into the session's import flow).
PadSession* livePadSession_ = nullptr;

// The automated latency leg's opt-in flag and setter live beside the session
// (above, inside this namespace's unnamed block): MainActivity.onCreate sets it
// through the JNI bridge below before the session exists.

// Story 17 (D3): a share-sheet launch can arrive before JUCE's session exists
// (the Activity's onCreate runs before the application's initialise). The
// bridge queues the URIs on the message thread and initialise() delivers them;
// message-thread only, so no lock is needed.
juce::StringArray pendingSharedUris_;
juce::StringArray pendingSharedNames_;

static void deliverPendingShared (PadSession& session)
{
    if (pendingSharedUris_.isEmpty())
        return;
    auto uris = pendingSharedUris_;
    auto names = pendingSharedNames_;
    pendingSharedUris_.clear();
    pendingSharedNames_.clear();
    session.onSharedReceived (uris, names);
}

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
                      "grid-controller android shell - story 10 (pad grid, sequencer Steps pane, performance ingress, record/Q/undo)");
        services.log (LogSeverity::info,
                      juce::String ("app data directory: ") + services.appDataDirectory());

        // The story-4 consume / story-16a pack smokes are DIAGNOSTIC (opt-in):
        // a plain launch skips them; `--ez startup_smokes true` runs them with
        // their original logcat contract.
        if (startupSmokesEnabled_.load())
            runProjectConsumeSmoke (services);
        else
            services.log (LogSeverity::info,
                          "startup smokes: off (opt-in: --ez startup_smokes true)");

        // The pad grid session: the engine outlives the UI (AD-2) — owned here,
        // not by the Activity/Window, so configuration changes re-attach
        // without touching the stream. A setup failure is visible in logcat.
        padSession = std::make_unique<PadSession> (services);
        livePadSession_ = padSession.get();
        if (! padSession->setup())
        {
            services.log (LogSeverity::error, "pad grid setup failed - see the reasons above");
            livePadSession_ = nullptr;
            padSession.reset();
            quit();
        }
        else
        {
            // Story 17 (D3): a cold share-sheet launch queued its URIs.
            deliverPendingShared (*padSession);
        }
    }

    void shutdown() override
    {
        livePadSession_ = nullptr;
        padSession.reset();   // timers → window → streams → engine thread → controller
        services.log (LogSeverity::info, "pad grid session shut down");
    }

    // AD-25: backgrounding finalises an open mic take visibly (keep + commit
    // truncated) — mic capture is never assumed to survive backgrounding. The
    // full interruption machinery (focus-loss pause semantics, foreground
    // service) is story 17's and is not forked here.
    void suspended() override
    {
        services.log (LogSeverity::info, "app suspended - finalising an open mic take (AD-25)");
        if (padSession != nullptr)
            padSession->interruptCaptureForBackgrounding();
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

// The latency leg's opt-in (2026-12-05): MainActivity reads `latency_leg` from
// the launch intent before the session exists and sets the flag here.
extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_setLatencyLegEnabled (JNIEnv* /*env*/, jclass /*clazz*/,
                                                                      jboolean enabled)
{
    gc::shell::android::setLatencyLegEnabled (enabled == JNI_TRUE);
}

// The startup smokes' opt-in (2026-12-10): read from the launch intent before
// the session exists; a plain launch skips the diagnostic self-tests.
extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_setStartupSmokesEnabled (JNIEnv* /*env*/, jclass /*clazz*/,
                                                                         jboolean enabled)
{
    gc::shell::android::setStartupSmokesEnabled (enabled == JNI_TRUE);
}

// The story-19 acceptance leg's mode (2026-12-12): "run" / "verify" / anything
// else maps to off/run/verify/off. Read before the session exists.
extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_setAcceptanceLegMode (JNIEnv* env, jclass /*clazz*/,
                                                                      jstring mode)
{
    juce::String value;
    if (env != nullptr && mode != nullptr)
    {
        const char* utf = env->GetStringUTFChars (mode, nullptr);
        if (utf != nullptr)
        {
            value = juce::String::fromUTF8 (utf);
            env->ReleaseStringUTFChars (mode, utf);
        }
    }
    const int mapped = value == "run" ? gc::shell::android::acceptanceRun
                     : value == "verify" ? gc::shell::android::acceptanceVerify
                                         : gc::shell::android::acceptanceOff;
    gc::shell::android::setAcceptanceLegMode (mapped);
}

// The OS's reserved bottom area (2026-12-05): queued for the session if it
// does not exist yet, applied on the message thread otherwise.
extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_onSafeAreaInsetsChanged (JNIEnv* /*env*/, jclass /*clazz*/,
                                                                        jint bottomPx, jfloat density)
{
    gc::shell::android::pendingSafeAreaBottomPx_.store (bottomPx);
    gc::shell::android::pendingSafeAreaDensity_.store (density);
    const int bottom = bottomPx;
    const float scale = density;
    juce::MessageManager::callAsync ([bottom, scale]
    {
        if (gc::shell::android::livePadSession_ != nullptr)
            gc::shell::android::livePadSession_->applySafeAreaInsets (bottom, scale);
    });
}

extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_onSafPicked (JNIEnv* env, jclass /*clazz*/,
                                                             jboolean tree, jobjectArray uriArray)
{
    if (uriArray == nullptr)
        return;
    const jsize count = env->GetArrayLength (uriArray);
    juce::StringArray uris;
    for (jsize i = 0; i < count; ++i)
    {
        auto* js = (jstring) env->GetObjectArrayElement (uriArray, (jsize) i);
        if (js == nullptr)
            continue;
        const char* chars = env->GetStringUTFChars (js, nullptr);
        uris.add (juce::String (chars));
        env->ReleaseStringUTFChars (js, chars);
        env->DeleteLocalRef (js);
    }
    juce::MessageManager::callAsync ([tree, uris]
    {
        if (gc::shell::android::livePadSession_ != nullptr)
            gc::shell::android::livePadSession_->onSafPicked (tree == JNI_TRUE, uris);
    });
}

//==============================================================================
// Story 16 (CAP-13/AD-16): the export destination bridge — the Activity's
// onActivityResult for ACTION_CREATE_DOCUMENT (the mix) and
// ACTION_OPEN_DOCUMENT_TREE (the stems' folder) lands here and routes to the
// live session's export flow (the SafWriteAdapter's documents).
//==============================================================================
extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_onSafExportPicked (JNIEnv* env, jclass /*clazz*/,
                                                                   jboolean tree, jstring uri)
{
    juce::String target;
    if (uri != nullptr)
    {
        const char* chars = env->GetStringUTFChars (uri, nullptr);
        target = juce::String (chars);
        env->ReleaseStringUTFChars (uri, chars);
    }
    juce::MessageManager::callAsync ([tree, target]
    {
        if (gc::shell::android::livePadSession_ != nullptr)
            gc::shell::android::livePadSession_->onSafExportPicked (tree == JNI_TRUE, target);
    });
}

//==============================================================================
// Story 17 (CAP-14/D1): the fold's display-change bridge. The Activity's
// DisplayManager listener and onConfigurationChanged both report the new
// display/bounds; the session coalesces them and re-attaches the window.
//==============================================================================
extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_onDisplayChanged (JNIEnv* /*env*/, jclass /*clazz*/,
                                                                  jint displayId, jint widthPx,
                                                                  jint heightPx, jfloat density)
{
    juce::MessageManager::callAsync ([displayId, widthPx, heightPx, density]
    {
        if (gc::shell::android::livePadSession_ != nullptr)
            gc::shell::android::livePadSession_->onDisplayChanged ((int) displayId, (int) widthPx,
                                                                   (int) heightPx, (float) density);
    });
}

//==============================================================================
// Story 17 (AD-25): the audio-focus loss bridge (permanent = 1, transient = 2).
// The session pauses the transport; nothing resumes automatically.
//==============================================================================
extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_onAudioFocusLost (JNIEnv* /*env*/, jclass /*clazz*/,
                                                                  jint kind)
{
    juce::MessageManager::callAsync ([kind]
    {
        if (gc::shell::android::livePadSession_ != nullptr)
            gc::shell::android::livePadSession_->onAudioFocusLost ((int) kind);
    });
}

//==============================================================================
// Story 17 (D3): the share-sheet bridge. Queued when the session does not
// exist yet; otherwise delivered through the one import path.
//==============================================================================
static juce::StringArray readStringArray (JNIEnv* env, jobjectArray array)
{
    juce::StringArray result;
    if (array == nullptr)
        return result;
    const jsize count = env->GetArrayLength (array);
    for (jsize i = 0; i < count; ++i)
    {
        auto* js = (jstring) env->GetObjectArrayElement (array, i);
        if (js == nullptr)
        {
            result.add ({});
            continue;
        }
        const char* chars = env->GetStringUTFChars (js, nullptr);
        result.add (juce::String (chars));
        env->ReleaseStringUTFChars (js, chars);
        env->DeleteLocalRef (js);
    }
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_uk_steveveitch_gridcontroller_MainActivity_onSharedReceived (JNIEnv* env, jclass /*clazz*/,
                                                                  jobjectArray uriArray,
                                                                  jobjectArray nameArray)
{
    const auto uris = readStringArray (env, uriArray);
    const auto names = readStringArray (env, nameArray);
    if (uris.isEmpty())
        return;
    juce::MessageManager::callAsync ([uris, names]
    {
        if (gc::shell::android::livePadSession_ != nullptr)
            gc::shell::android::livePadSession_->onSharedReceived (uris, names);
        else
        {
            // Cold share: the Activity's onCreate ran before the session.
            gc::shell::android::pendingSharedUris_.addArray (uris);
            gc::shell::android::pendingSharedNames_.addArray (names);
        }
    });
}

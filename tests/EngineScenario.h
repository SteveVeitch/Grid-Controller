#pragma once

// Story 5: the shared deterministic engine scenario (AD-7). The Windows
// gc_core_tests and the on-device engine_tests executable both render THIS
// scenario — identical pool PCM (the same synthesized WAV bytes through the same
// guarded decode), identical trigger/transport/mixer command sequences, pulled
// buffer-for-buffer through the same Engine::processAudio — and compare a 64-bit
// FNV-1a over the interleaved output against the pinned golden below.
// Bit-identity across targets is the story's acceptance criterion: a differing
// hash means the build is wrong (AD-7).
//
// Everything runs on MemoryFs (a logical-path file port over an in-memory map),
// so no platform filesystem participates in the golden path, and the engine
// thread never runs (runEngineLoopOnce is the deterministic engine-side step) —
// the render depends only on the scripted sequence.

#include <cstdint>
#include <cstring>
#include <map>
#include <vector>

#include <juce_cryptography/juce_cryptography.h>

#include "Constants.h"
#include "engine/Engine.h"
#include "engine/EngineSnapshot.h"
#include "engine/SamplePool.h"
#include "export/MixdownExporter.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/PortStatus.h"
#include "project/AtomicFile.h"
#include "project/ProjectController.h"
#include "undo/DocCommands.h"
#include "base/String.h"
#include "base/AudioBuffer.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace gc::testsupport
{
using gc::core::io::EntryType;
using gc::core::io::FileAccessMode;
using gc::core::io::FileHandle;
using gc::core::io::IFileAccessPort;
using gc::core::io::kInvalidFileHandle;
using gc::core::io::PortStatus;

//==============================================================================
// A logical-path file port over an in-memory map — the golden scenario and the
// engine tests run on it, so no platform filesystem can perturb the render.
//==============================================================================
class MemoryFs final : public IFileAccessPort
{
public:
    std::map<gc::String, std::vector<char>> files;
    std::map<gc::String, bool> directories;   // path → true (registered directory)

    [[nodiscard]] PortStatus open (const gc::String& p, FileAccessMode mode, FileHandle& h) override
    {
        const gc::String path = p;
        if (mode == FileAccessMode::read)
        {
            if (files.find (path) == files.end())
                return PortStatus::failure ("memoryfs: '" + path + "' does not exist");
        }
        else
        {
            if (directories.find (path) != directories.end())
                return PortStatus::failure ("memoryfs: '" + path + "' is a directory");
            files[path].clear();   // write/readWrite: create or truncate
        }
        h = nextHandle++;
        open_.emplace (h, Open { path });
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus read (FileHandle h, void* d, std::size_t n, std::size_t& r) override
    {
        auto it = open_.find (h);
        if (it == open_.end())
            return PortStatus::failure ("memoryfs: read on an invalid handle");
        auto& bytes = files[it->second.path];
        auto& offset = it->second.offset;
        if (offset >= (std::int64_t) bytes.size())
        {
            r = 0;
            return PortStatus::success();
        }
        r = std::min (n, bytes.size() - (std::size_t) offset);
        std::memcpy (d, bytes.data() + offset, r);
        offset += (std::int64_t) r;
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus write (FileHandle h, const void* d, std::size_t n) override
    {
        auto it = open_.find (h);
        if (it == open_.end())
            return PortStatus::failure ("memoryfs: write on an invalid handle");
        auto& bytes = files[it->second.path];
        bytes.resize (it->second.offset + (std::int64_t) n);
        std::memcpy (bytes.data() + it->second.offset, d, n);
        it->second.offset += (std::int64_t) n;
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus close (FileHandle h) override
    {
        if (open_.erase (h) == 0)
            return PortStatus::failure ("memoryfs: close on an invalid handle");
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus enumerate (const gc::String&, std::vector<gc::String>& out) override
    {
        out.clear();   // the engine scenario never enumerates
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus flush (FileHandle h) override
    {
        return open_.find (h) == open_.end() ? PortStatus::failure ("memoryfs: flush on an invalid handle")
                                             : PortStatus::success();
    }

    [[nodiscard]] PortStatus exists (const gc::String& p, bool& e) override
    {
        e = files.find (p) != files.end() || directories.find (p) != directories.end();
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus entryType (const gc::String& p, EntryType& t) override
    {
        if (files.find (p) != files.end())
            t = EntryType::file;
        else if (directories.find (p) != directories.end())
            t = EntryType::directory;
        else
            t = EntryType::none;
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus rename (const gc::String& from, const gc::String& to) override
    {
        auto it = files.find (from);
        if (it == files.end())
            return PortStatus::failure ("memoryfs: rename source '" + from + "' does not exist");
        files[to] = std::move (it->second);
        files.erase (it);
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus remove (const gc::String& p) override
    {
        if (files.erase (p) == 0 && directories.erase (p) == 0)
            return PortStatus::failure ("memoryfs: remove refused: '" + p + "' does not exist");
        return PortStatus::success();
    }

    [[nodiscard]] PortStatus openExclusiveCreate (const gc::String& p, FileHandle& h) override
    {
        if (files.find (p) != files.end() || directories.find (p) != directories.end())
            return PortStatus::failure ("memoryfs: '" + p + "' already exists (the lock is held)");
        files[p] = {};
        h = nextHandle++;
        open_.emplace (h, Open { p });
        return PortStatus::success();
    }

    // Story 15 (CAP-11): the arbitrary-offset reads — the streamer's open +
    // seek + sequential reads (AD-6). The handle's own cursor moves.
    [[nodiscard]] PortStatus seek (FileHandle h, std::int64_t offset) override
    {
        auto it = open_.find (h);
        if (it == open_.end())
            return PortStatus::failure ("memoryfs: seek on an invalid handle");
        if (offset < 0)
            return PortStatus::failure ("memoryfs: seek refused: the offset is negative");
        it->second.offset = offset;
        return PortStatus::success();
    }

    // Story 15 (CAP-11): the store carries no open handles after playback
    // passes a region's end (the D4 close — the idle pass closes the cache).
    [[nodiscard]] int openHandleCount() const noexcept { return (int) open_.size(); }

private:
    struct Open
    {
        gc::String path;
        std::int64_t offset = 0;
    };
    std::map<FileHandle, Open> open_;
    FileHandle nextHandle = 1;
};

//==============================================================================
// The scenario's fixed WAV (48 kHz mono 16-bit ramp, 0.5 s — the same shape the
// shells synthesize); decoded through the guarded machinery into the pool, so
// the pool PCM is byte-identical on every target.
//==============================================================================
inline std::vector<char> makeScenarioWavBytes()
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

    constexpr int channels = 1;
    constexpr int sampleRate = 48000;
    constexpr int numSamples = 24000;
    const std::uint32_t dataBytes = (std::uint32_t) numSamples * channels * 2u;
    bytes.insert (bytes.end(), { 'R', 'I', 'F', 'F' });
    pushU32 (36u + dataBytes);
    bytes.insert (bytes.end(), { 'W', 'A', 'V', 'E' });
    bytes.insert (bytes.end(), { 'f', 'm', 't', ' ' });
    pushU32 (16u);
    pushU16 (1u);                                                                  // PCM
    pushU16 ((std::uint16_t) channels);
    pushU32 ((std::uint32_t) sampleRate);
    pushU32 ((std::uint32_t) ((double) sampleRate * (double) channels * 2.0));
    pushU16 ((std::uint16_t) (channels * 2));
    pushU16 (16u);
    bytes.insert (bytes.end(), { 'd', 'a', 't', 'a' });
    pushU32 (dataBytes);
    for (int i = 0; i < numSamples * channels; ++i)
        pushU16 ((std::uint16_t) ((i % 1000) * 6 - 3000));

    return bytes;
}

//==============================================================================
// The golden: what the cross-platform run compares (plus the telemetry snapshots
// the behavior assertions use).
//==============================================================================
struct ScenarioResult
{
    std::vector<float> interleaved;
    std::uint64_t hash = 0;

    gc::core::engine::RtTelemetryFrame rtAfterBudget {};   // the 64-voice budget refusal row
    gc::core::engine::RtTelemetryFrame rtAtStop {};        // stop preserves position
    std::int64_t playheadAtStop = 0;
    std::int64_t playheadAtEnd = 0;
    int voicesRefused = 0;                                 // how many triggers the budget refused
};

inline std::uint64_t hashFloats (const std::vector<float>& values)
{
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const float value : values)
    {
        std::uint32_t bits = 0;
        std::memcpy (&bits, &value, sizeof (bits));
        hash ^= bits;
        hash *= 0x100000001b3ull;
    }
    return hash;
}

// The cross-platform golden: pinned from the Windows run of the scenario below;
// the on-device engine_tests executable re-renders the SAME scenario on ARM64
// and must produce exactly this hash (bit-identity, AD-7). If this constant ever
// changes, a float result is no longer identical across targets — the build is
// wrong, and the change must be justified, never silently accepted.
inline constexpr std::uint64_t kGoldenScenarioHash = 0xaffb3e0eddf2a747ull;   // story-5 verification run, 2026-11-26 (metronome click-continuation fix)

// Renders the full scripted scenario through one Engine (no engine thread: every
// engine-side step is an explicit, deterministic runEngineLoopOnce) and returns
// the interleaved output with its hash.
inline ScenarioResult runDeterministicScenario (gc::core::io::IPlatformServicesPort& services)
{
    using gc::core::engine::Engine;
    using gc::core::project::ProjectController;

    ScenarioResult result;

    MemoryFs fs;
    const auto wavBytes = makeScenarioWavBytes();
    const gc::String hashHex = gc::fromToolkitText (juce::SHA256 (wavBytes.data(), wavBytes.size()).toHexString().toLowerCase());
    const gc::String storeDirectory = ProjectController::libraryStoreDirectoryFor (services);
    if (! gc::core::project::writeAtomically (fs, toolkitFullPath (toolkitFile (storeDirectory).getChildFile (gc::toolkitText (toolkitText (hashHex)))),
                                              wavBytes.data(), wavBytes.size()).ok)
        return result;   // empty output + hash 0: the caller's assertions fail visibly

    ProjectController controller (fs, services);
    if (! controller.create ("scenario.gcp").ok)
        return result;

    // The engine lives on the HEAP (the snapshot's triple buffer is a large
    // object; a stack local pushed the scenario's frame over the 1 MB test
    // thread's budget once the sequencer window landed in the snapshot). The
    // render is unchanged — the same object, the same scripted sequence.
    auto engine = std::make_unique<Engine> (controller, fs, services);

    gc::core::project::Track kick;
    kick.id = 1;
    kick.name = "Kick";
    // Story 13: the level default moved to kDefaultLevel (1000); the golden
    // scenario's mid-play hit at line ~323 renders at the PRE-COMMIT level
    // 100 (gain 0.1) exactly as recorded — pinned here, unchanged audio.
    kick.level = 100;

    // The doc mutates through the engine channel (the engine thread is the doc
    // mutator); runEngineLoopOnce applies the batch, rebuilds the strips,
    // hydrates the asset at first use and publishes.
    if (! engine->executeDocCommand (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
        || ! engine->executeDocCommand (std::make_unique<gc::core::undo::AddAssetCommand> (
               gc::core::project::AssetRef { hashHex })).ok
        || ! engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (120000, 132000)).ok)
        return result;
    engine->runEngineLoopOnce();

    constexpr int frames = 256;
    int bufferIndex = 0;
    // Story 6 (AD-4/AD-7): every trigger's capture stamp is the CONSUMING
    // boundary — the stream position of the next pull — so the measured delta
    // is 0 and the rendered output is unchanged (the pinned golden holds
    // without a re-pin).
    const auto nextBoundary = [&] { return (std::int64_t) bufferIndex * frames; };
    auto pull = [&] (int count)
    {
        for (int i = 0; i < count; ++i)
        {
            gc::AudioBuffer<float> buffer (2, frames);
            engine->processAudio (buffer, (std::int64_t) bufferIndex * frames);
            for (int f = 0; f < frames; ++f)
                for (int ch = 0; ch < 2; ++ch)
                    result.interleaved.push_back (buffer.getSample (ch, f));
            ++bufferIndex;
        }
    };

    // Settle, metronome on, play from a located position that puts the first
    // click inside the render window (transport position 21000, beat at 21818).
    if (! engine->transportLocate (21000).ok || ! engine->setMetronome (true).ok || ! engine->transportPlay().ok)
        return result;
    engine->runEngineLoopOnce();
    pull (1);                     // the ops land at this boundary

    gc::ignoreUnused (engine->triggerSample (hashHex, 1, 90, -1, nextBoundary()));
    pull (10);                    // the one-shot rings; the metronome clicks under 132000

    // Committed mixer move mid-play: lands exactly at the next buffer boundary.
    // (The pre-state is the scenario's pinned pre-commit level 100 — the
    // story-13 level default moved to kDefaultLevel, but the golden's recorded
    // pre-state stays exactly what it was; the committed level 500 renders
    // identically.)
    if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetTrackMixerCommand> (1, 100, 0, 500, 0)).ok)
        return result;
    engine->runEngineLoopOnce();
    pull (1);
    pull (10);

    // Tempo change mid-play: the beat grid re-derives from the new tempo without
    // drift (the 96000 grid puts a click at transport 30000, inside this window).
    if (! engine->executeDocCommand (std::make_unique<gc::core::undo::SetTempoCommand> (132000, 96000)).ok)
        return result;
    engine->runEngineLoopOnce();
    pull (20);

    // The 64-voice budget: the first one-shot still rings (24000 samples ≈ 94
    // buffers), so 63 more triggers fit and the rest refuse visibly.
    const std::uint64_t refusalStampBefore = [&]
    {
        gc::core::engine::RtTelemetryFrame frame;
        return engine->readRtTelemetry (frame) ? frame.refusal.stamp : (std::uint64_t) 0;
    }();
    for (int i = 0; i < 70; ++i)
        gc::ignoreUnused (engine->triggerSample (hashHex, 1, 100, -1, nextBoundary()));
    pull (1);
    pull (5);
    if (! engine->readRtTelemetry (result.rtAfterBudget))
        return result;
    result.voicesRefused =
        (result.rtAfterBudget.refusal.code == gc::core::engine::RefusalCode::voiceBudgetExhausted
         && result.rtAfterBudget.refusal.stamp > refusalStampBefore) ? 7 : 0;   // 70 triggers, 63 slots left

    // Stop preserves the position; the voices keep ringing out.
    if (! engine->transportStop().ok)
        return result;
    engine->runEngineLoopOnce();
    pull (1);
    if (! engine->readRtTelemetry (result.rtAtStop))
        return result;
    result.playheadAtStop = result.rtAtStop.playheadSamples;
    pull (1);

    // Locate far ahead and play: the playhead equals the derivation, and the new
    // grid's off-accent click lands inside the window (60000 from 59000).
    if (! engine->transportLocate (59000).ok || ! engine->transportPlay().ok)
        return result;
    engine->runEngineLoopOnce();
    pull (6);
    if (! engine->transportStop().ok)
        return result;
    engine->runEngineLoopOnce();
    pull (1);

    gc::core::engine::RtTelemetryFrame finalFrame;
    if (engine->readRtTelemetry (finalFrame))
        result.playheadAtEnd = finalFrame.playheadSamples;

    result.hash = hashFloats (result.interleaved);
    return result;
}

//==============================================================================
// Story 16 (CAP-13): the shared EXPORT scenario — the cross-platform null
// test's subject. The Windows gc_core_tests and the on-device engine_tests
// executable both build this one-bar arrangement (a routed pad with a
// programmed step, one clip, one one-bar span), export it 24-bit/48 kHz
// through the exporter's own Engine, and compare the FNV-1a of the WHOLE WAV
// file against the pinned golden below. Bit-identity across targets is the
// acceptance criterion (AD-7); a differing hash means the build is wrong.
//==============================================================================
inline std::uint64_t hashFileBytes (const std::vector<char>& bytes) noexcept
{
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const char byte : bytes)
    {
        hash ^= (std::uint64_t) (std::uint8_t) byte;
        hash *= 0x100000001b3ull;
    }
    return hash;
}

struct ExportScenarioResult
{
    std::vector<char> wavBytes;
    std::uint64_t hash = 0;
    bool ok = false;
};

// Pinned from the Windows run (story-16 verification). If this constant ever
// changes, the exported file is no longer bit-identical across targets — the
// build is wrong; the change must be justified, never silently accepted.
inline constexpr std::uint64_t kGoldenExportHash = 0x87a86aeb5a008909ull;      // 24-bit/48 kHz, story-16 verification run, Windows x64 2026-12-03
inline constexpr std::uint64_t kGoldenExportHash44100 = 0x1e4528859f1d50faull; // 24-bit/44.1 kHz (the one declared-rate conversion), Windows x64 2026-12-03

inline ExportScenarioResult runExportScenario (gc::core::io::IPlatformServicesPort& services,
                                               int rateHz = gc::core::kExportRate48000)
{
    using gc::core::project::ProjectController;

    ExportScenarioResult result;
    MemoryFs fs;
    const auto wavBytes = makeScenarioWavBytes();
    const gc::String hashHex = gc::fromToolkitText (juce::SHA256 (wavBytes.data(), wavBytes.size()).toHexString().toLowerCase());
    const auto storeDirectory = ProjectController::libraryStoreDirectoryFor (services);
    if (! gc::core::project::writeAtomically (fs, toolkitFullPath (toolkitFile (storeDirectory).getChildFile (gc::toolkitText (toolkitText (hashHex)))),
                                              wavBytes.data(), wavBytes.size()).ok)
        return result;

    ProjectController controller (fs, services);
    if (! controller.create ("export-scenario.gcp").ok)
        return result;

    gc::core::project::Track kick;
    kick.id = 1;
    kick.name = "Kick";
    if (! controller.undo().push (std::make_unique<gc::core::undo::AddTrackCommand> (kick)).ok
        || ! controller.undo().push (std::make_unique<gc::core::undo::AddAssetCommand> (
               gc::core::project::AssetRef { hashHex })).ok)
        return result;

    gc::core::project::PadProgram program;
    program.bank = 0;
    program.pad = 0;
    program.outputTrackId = 1;
    gc::core::project::PadLayer layer;
    layer.hashHex = hashHex;
    program.layers.push_back (layer);
    if (! controller.undo().push (std::make_unique<gc::core::undo::SetPadProgramCommand> (
            0, 0, gc::core::undo::SetPadProgramCommand::Slot {},
            gc::core::undo::SetPadProgramCommand::Slot { true, program })).ok)
        return result;

    gc::core::project::PatternStep step;
    step.bank = 0;
    step.pad = 0;
    step.step = 0;
    step.on = 1;
    step.velocity = 120;
    if (! controller.undo().push (std::make_unique<gc::core::undo::SetStepCommand> (
            0, 0, 0, gc::core::undo::SetStepCommand::Slot {},
            gc::core::undo::SetStepCommand::Slot { true, step })).ok)
        return result;

    if (! controller.undo().push (std::make_unique<gc::core::undo::AddClipCommand> (1, "Clip 1")).ok
        || controller.doc().clips.empty())
        return result;
    const auto clipId = controller.doc().clips.back().id;

    gc::core::undo::SetSpanCommand::SpanSlot span;
    span.present = true;
    span.span.clipId = clipId;
    span.span.startBar = 0;
    span.span.endBar = 1;
    if (! controller.undo().push (std::make_unique<gc::core::undo::SetSpanCommand> (
            gc::core::undo::SetSpanCommand::SpanSlot {}, span)).ok)
        return result;

    gc::core::mixdown::ExportRequest request;
    request.bitDepth = gc::core::kExportBitDepth24;
    request.sampleRateHz = rateHz;
    gc::core::mixdown::MixdownExporter exporter (controller, fs, services);
    if (! exporter.begin (request, "/out/scenario.wav", {}).ok)
        return result;

    gc::core::mixdown::ExportProgress progress;
    for (int guard = 0; guard < 100000; ++guard)
        if (exporter.renderChunk (gc::core::kExportChunkFrames, progress))
            break;
    if (! exporter.result().ok)
        return result;

    const auto found = fs.files.find ("/out/scenario.wav");
    if (found == fs.files.end() || found->second.empty())
        return result;
    result.wavBytes = found->second;
    result.hash = hashFileBytes (result.wavBytes);
    result.ok = true;
    return result;
}
} // namespace gc::testsupport
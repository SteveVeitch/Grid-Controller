// Story 16 (CAP-13): the export render path and the null-test harness.
//
// AD-16: export renders through the core engine — same scheduler, voice, mixer
// and effect code paths, same block-boundary discipline — with only the sink
// differing, so a live pull render and the exported file are the same audio
// (the export adds only the integer quantization; the export-vs-live null test
// here asserts EXACT sample identity, stronger than the ±1 LSB criterion).
//
// The tests drive the real PlainFs-side contract through MemoryFs (the same
// logical-port harness the golden scenario uses), so no platform filesystem
// participates in the bit-identity path.

#include <doctest/doctest.h>

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "Constants.h"
#include "EngineScenario.h"
#include "TestSupport.h"
#include "engine/Engine.h"
#include "engine/Transport.h"
#include "export/MixdownExporter.h"
#include "project/ProjectController.h"
#include "undo/DocCommands.h"
#include "base/String.h"
#include "base/AudioBuffer.h"
#include "base/Math.h"
#include "ToolkitTextBridge.h"

namespace
{
using gc::core::engine::Engine;
using gc::core::engine::Transport;
using gc::core::mixdown::ExportProgress;
using gc::core::mixdown::ExportRequest;
using gc::core::mixdown::MixdownExporter;
using gc::core::project::AssetRef;
using gc::core::project::PadLayer;
using gc::core::project::PadProgram;
using gc::core::project::PatternStep;
using gc::core::project::ProjectController;
using gc::core::project::ProjectDoc;
using gc::core::project::Track;
using gc::core::undo::AddAssetCommand;
using gc::core::undo::AddClipCommand;
using gc::core::undo::AddRegionCommand;
using gc::core::undo::AddTrackCommand;
using gc::core::undo::SetMasterMixerCommand;
using gc::core::undo::SetPadProgramCommand;
using gc::core::undo::SetSpanCommand;
using gc::core::undo::SetStepCommand;

constexpr int kRate = 48000;
constexpr int kTempo = 120000;                 // 120 BPM
constexpr std::int64_t kBarFrames = 96000;     // 4 beats × 0.5 s
constexpr int kArrangedBars = 1;               // the fixture's one-bar span

//==============================================================================
// The export fixture: one routed pad with one programmed step, one clip, one
// one-bar span — the arrangement the exporter renders.
//==============================================================================
struct ExportFixture
{
    gc::testsupport::MemoryFs fs;
    gc::testsupport::LogRecorder services;
    ProjectController controller { fs, services };
    gc::String hashHex;

    bool build (int trackCount = 1, int stepLength = gc::core::kStepLengthNatural)
    {
        services.appData = "/appdata";
        const auto wavBytes = gc::testsupport::makeScenarioWavBytes();
        hashHex = gc::fromToolkitText (juce::SHA256 (wavBytes.data(), wavBytes.size()).toHexString()).toLowerCase();
        const auto storeDirectory = ProjectController::libraryStoreDirectoryFor (services);
        if (! gc::core::project::writeAtomically (fs, gc::toolkitFullPath (gc::toolkitFile (storeDirectory).getChildFile (gc::toolkitText (hashHex))),
                                                  wavBytes.data(), wavBytes.size()).ok)
            return false;
        if (! controller.create ("export-test.gcp").ok)
            return false;

        for (int t = 0; t < trackCount; ++t)
        {
            Track track;
            track.id = t + 1;
            track.name = t == 0 ? "Kick" : "Snare";
            if (! controller.undo().push (std::make_unique<AddTrackCommand> (track)).ok)
                return false;
        }
        if (! controller.undo().push (std::make_unique<AddAssetCommand> (AssetRef { hashHex })).ok)
            return false;

        PadProgram program;
        program.bank = 0;
        program.pad = 0;
        program.outputTrackId = 1;   // routed to the first track (story 13)
        PadLayer layer;
        layer.hashHex = hashHex;
        program.layers.push_back (layer);
        if (! controller.undo().push (std::make_unique<SetPadProgramCommand> (
                0, 0, SetPadProgramCommand::Slot {},
                SetPadProgramCommand::Slot { true, program })).ok)
            return false;

        PatternStep step;
        step.bank = 0;
        step.pad = 0;
        step.step = 0;
        step.on = 1;
        step.velocity = 120;
        step.length = stepLength;
        if (! controller.undo().push (std::make_unique<SetStepCommand> (
                0, 0, 0, SetStepCommand::Slot {}, SetStepCommand::Slot { true, step })).ok)
            return false;

        if (! controller.undo().push (std::make_unique<AddClipCommand> (1, "Clip 1")).ok)
            return false;
        if (controller.doc().clips.empty())
            return false;
        const auto clipId = controller.doc().clips.back().id;

        SetSpanCommand::SpanSlot span;
        span.present = true;
        span.span.clipId = clipId;
        span.span.startBar = 0;
        span.span.endBar = kArrangedBars;
        return controller.undo().push (std::make_unique<SetSpanCommand> (SetSpanCommand::SpanSlot {}, span)).ok;
    }

    [[nodiscard]] int totalBars() const noexcept
    {
        return std::min ((int) gc::core::kMaxArrangementBars,
                         MixdownExporter::exportEndBar (controller.doc()) + (int) gc::core::kExportTailBars);
    }
};

//==============================================================================
// The live reference render: the SAME discipline the exporter drives (loop,
// then one 256-frame pull) with the SAME transport seeding. AD-16's
// export-vs-live pair is this vector against the exported file's PCM.
//==============================================================================
std::vector<float> renderLive (ExportFixture& fixture, int totalBars)
{
    // The Engine lives on the heap: the snapshot's triple buffer is a large
    // object and does not belong on the test thread's stack (the scenario's
    // own note).
    auto engine = std::make_unique<Engine> (fixture.controller, fixture.fs, fixture.services);
    engine->runEngineLoopOnce();
    gc::ignoreUnused (engine->transportStop());
    gc::ignoreUnused (engine->transportLocate (0));
    gc::ignoreUnused (engine->setMetronome (false));
    gc::ignoreUnused (engine->setArrangementPlay (true));
    gc::ignoreUnused (engine->transportPlay());
    engine->runEngineLoopOnce();

    const std::int64_t framesTotal = (std::int64_t) totalBars * Transport::barLengthSamples (kRate, kTempo);
    std::vector<float> out;
    out.reserve ((std::size_t) framesTotal * 2);
    gc::AudioBuffer<float> block (2, (int) gc::core::kEngineSubBlockFrames);
    for (std::int64_t position = 0; position < framesTotal; position += gc::core::kEngineSubBlockFrames)
    {
        engine->runEngineLoopOnce();
        engine->processAudio (block, position);
        for (int f = 0; f < block.getNumSamples(); ++f)
        {
            out.push_back (block.getSample (0, f));
            out.push_back (block.getSample (1, f));
        }
    }
    return out;
}

//==============================================================================
// A minimal RIFF/WAVE reader for the deliverable's header assertions.
//==============================================================================
struct WavInfo
{
    bool ok = false;
    int rate = 0;
    int channels = 0;
    int bits = 0;
    std::size_t dataOffset = 0;
    std::int64_t frames = 0;
};

std::uint32_t readU32 (const std::vector<char>& bytes, std::size_t offset)
{
    return (std::uint32_t) ((std::uint8_t) bytes[offset])
           | ((std::uint32_t) ((std::uint8_t) bytes[offset + 1]) << 8)
           | ((std::uint32_t) ((std::uint8_t) bytes[offset + 2]) << 16)
           | ((std::uint32_t) ((std::uint8_t) bytes[offset + 3]) << 24);
}

std::uint16_t readU16 (const std::vector<char>& bytes, std::size_t offset)
{
    return (std::uint16_t) ((std::uint8_t) bytes[offset])
           | (std::uint16_t) (((std::uint8_t) bytes[offset + 1]) << 8);
}

WavInfo parseWav (const std::vector<char>& bytes)
{
    WavInfo info;
    if (bytes.size() < 44)
        return info;
    if (! (bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == 'F')
        || ! (bytes[8] == 'W' && bytes[9] == 'A' && bytes[10] == 'V' && bytes[11] == 'E')
        || ! (bytes[12] == 'f' && bytes[13] == 'm' && bytes[14] == 't' && bytes[15] == ' '))
        return info;
    info.channels = (int) readU16 (bytes, 22);
    info.rate = (int) readU32 (bytes, 24);
    info.bits = (int) readU16 (bytes, 34);
    if (! (bytes[36] == 'd' && bytes[37] == 'a' && bytes[38] == 't' && bytes[39] == 'a'))
        return info;
    info.dataOffset = 44;
    const auto dataBytes = (std::int64_t) readU32 (bytes, 40);
    const int bytesPerSample = info.bits / 8;
    if (info.channels <= 0 || bytesPerSample <= 0)
        return info;
    info.frames = dataBytes / ((std::int64_t) info.channels * bytesPerSample);
    info.ok = bytes.size() >= info.dataOffset + (std::size_t) dataBytes;
    return info;
}

std::int32_t readPcm24 (const std::vector<char>& bytes, std::size_t offset)
{
    std::int32_t value = (std::int32_t) ((std::uint8_t) bytes[offset])
                         | ((std::int32_t) ((std::uint8_t) bytes[offset + 1]) << 8)
                         | ((std::int32_t) ((std::uint8_t) bytes[offset + 2]) << 16);
    if ((value & 0x00800000) != 0)
        value |= (std::int32_t) 0xFF000000;
    return value;
}

// The exporter's own rounding, replicated for the exact-identity assertion.
std::int32_t quantize24 (float value)
{
    if (! std::isfinite (value))
        value = 0.0f;
    const float clamped = gc::clamp (-1.0f, 1.0f, value);
    const double scaled = (double) clamped * 8388607.0;
    return scaled >= 0.0 ? (std::int32_t) std::floor (scaled + 0.5)
                         : (std::int32_t) (-std::floor (-scaled + 0.5));
}

// The 16-bit twin: the same symmetric half-away-from-zero rule at 32767.
std::int32_t quantize16 (float value)
{
    if (! std::isfinite (value))
        value = 0.0f;
    const float clamped = gc::clamp (-1.0f, 1.0f, value);
    const double scaled = (double) clamped * 32767.0;
    return scaled >= 0.0 ? (std::int32_t) std::floor (scaled + 0.5)
                         : (std::int32_t) (-std::floor (-scaled + 0.5));
}

std::int16_t readPcm16 (const std::vector<char>& bytes, std::size_t offset)
{
    return (std::int16_t) readU16 (bytes, offset);
}

// Renders to completion with an explicit per-chunk budget (the chunk-boundary
// independence case). Returns false if the guard runs out.
bool renderToEndWithChunk (MixdownExporter& exporter, std::int64_t chunkFrames)
{
    ExportProgress progress;
    for (int guard = 0; guard < 100000; ++guard)
        if (exporter.renderChunk (chunkFrames, progress))
            return true;
    return false;
}

// Runs the exporter to completion, chunked exactly as the shell drives it.
bool renderToEnd (MixdownExporter& exporter)
{
    ExportProgress progress;
    for (int guard = 0; guard < 100000; ++guard)
        if (exporter.renderChunk (gc::core::kExportChunkFrames, progress))
            return true;
    return false;
}

std::vector<gc::String> stemPaths (const gc::testsupport::MemoryFs& fs)
{
    std::vector<gc::String> paths;
    for (const auto& entry : fs.files)
        if (entry.first.contains ("Stem "))
            paths.push_back (entry.first);
    return paths;
}
} // namespace

//==============================================================================
TEST_CASE ("story 16: the mix export renders the live path bit-exactly (24-bit, 48 kHz)")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());

    ExportRequest request;
    request.bitDepth = gc::core::kExportBitDepth24;
    request.sampleRateHz = gc::core::kExportRate48000;
    MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (exporter.begin (request, "/out/mix.wav", {}).ok);
    REQUIRE (renderToEnd (exporter));
    REQUIRE (exporter.result().ok);
    CHECK_FALSE (exporter.running());
    CHECK (exporter.filesWritten() == 1);

    const auto bytes = gc::testsupport::readFileBytes (fixture.fs, "/out/mix.wav");
    REQUIRE (bytes.size() > 44);
    const auto info = parseWav (bytes);
    REQUIRE (info.ok);
    CHECK (info.bits == 24);
    CHECK (info.rate == 48000);
    CHECK (info.channels == 2);

    const int totalBars = fixture.totalBars();
    const std::int64_t expectedFrames = (std::int64_t) totalBars * kBarFrames;
    CHECK (info.frames == expectedFrames);
    // D3: bar 0 to the arrangement's end plus the tail.
    CHECK (totalBars == kArrangedBars + (int) gc::core::kExportTailBars);

    // AD-16's export-vs-live null test: the file IS the live pull render, so
    // every sample is exactly the quantized live float (<= 0.5 LSB by
    // construction — inside the criterion's ±1 LSB).
    const auto live = renderLive (fixture, totalBars);
    REQUIRE (live.size() == (std::size_t) expectedFrames * 2);
    bool exact = true;
    std::int64_t maxDiff = 0;
    bool anySignal = false;
    for (std::size_t i = 0; i < live.size(); ++i)
    {
        const auto expected = quantize24 (live[i]);
        const auto actual = readPcm24 (bytes, info.dataOffset + i * 3);
        if (expected != actual)
            exact = false;
        maxDiff = std::max (maxDiff, (std::int64_t) std::abs ((int) expected - (int) actual));
        if (actual != 0)
            anySignal = true;
    }
    CHECK (anySignal);   // the programmed step sounds
    CHECK (exact);
    CHECK (maxDiff == 0);   // 0 LSB — stronger than the ±1 LSB criterion
}

TEST_CASE ("story 21 QA gap: an export with an active step length is bit-exact against the live render and the length is audible in the file")
{
    ExportFixture naturalFixture;
    REQUIRE (naturalFixture.build (1, gc::core::kStepLengthNatural));
    constexpr int kLengthPercent = 200;
    ExportFixture lengthFixture;
    REQUIRE (lengthFixture.build (1, kLengthPercent));

    ExportRequest request;
    request.bitDepth = gc::core::kExportBitDepth24;
    request.sampleRateHz = gc::core::kExportRate48000;

    MixdownExporter naturalExporter (naturalFixture.controller, naturalFixture.fs, naturalFixture.services);
    REQUIRE (naturalExporter.begin (request, "/out/natural.wav", {}).ok);
    REQUIRE (renderToEnd (naturalExporter));
    REQUIRE (naturalExporter.result().ok);

    MixdownExporter lengthExporter (lengthFixture.controller, lengthFixture.fs, lengthFixture.services);
    REQUIRE (lengthExporter.begin (request, "/out/length.wav", {}).ok);
    REQUIRE (renderToEnd (lengthExporter));
    REQUIRE (lengthExporter.result().ok);

    const auto naturalBytes = gc::testsupport::readFileBytes (naturalFixture.fs, "/out/natural.wav");
    const auto lengthBytes = gc::testsupport::readFileBytes (lengthFixture.fs, "/out/length.wav");
    const auto naturalInfo = parseWav (naturalBytes);
    const auto lengthInfo = parseWav (lengthBytes);
    REQUIRE (naturalInfo.ok);
    REQUIRE (lengthInfo.ok);
    REQUIRE (naturalInfo.frames == lengthInfo.frames);

    const int naturalBars = naturalFixture.totalBars();
    const int lengthBars = lengthFixture.totalBars();
    REQUIRE (naturalBars == lengthBars);
    const std::int64_t expectedFrames = (std::int64_t) naturalBars * kBarFrames;
    REQUIRE (naturalInfo.frames == expectedFrames);

    const auto checkExactAgainstLive = [&] (ExportFixture& fixture, const std::vector<char>& bytes, const WavInfo& info)
    {
        const auto live = renderLive (fixture, naturalBars);
        REQUIRE (live.size() == (std::size_t) expectedFrames * 2);
        std::int64_t maxDiff = 0;
        for (std::size_t i = 0; i < live.size(); ++i)
        {
            const auto expected = quantize24 (live[i]);
            const auto actual = readPcm24 (bytes, info.dataOffset + i * 3);
            maxDiff = std::max (maxDiff, (std::int64_t) std::abs ((int) expected - (int) actual));
        }
        CHECK (maxDiff == 0);
    };
    checkExactAgainstLive (naturalFixture, naturalBytes, naturalInfo);
    checkExactAgainstLive (lengthFixture, lengthBytes, lengthInfo);

    // The source is 24,000 frames; a 200 % length cuts the step after two
    // sixteenths (12,000 frames at 120 BPM), past one 16th and inside the source.
    const int sixteenthFrames = (int) (kBarFrames / 16);
    const std::int64_t cutFrame = (std::int64_t) sixteenthFrames * kLengthPercent / 100;
    REQUIRE (cutFrame > sixteenthFrames);
    REQUIRE (cutFrame < 24000);
    bool identicalBeforeCut = true;
    for (std::int64_t f = 0; f < cutFrame; ++f)
        if (readPcm24 (naturalBytes, naturalInfo.dataOffset + (std::size_t) f * 6)
            != readPcm24 (lengthBytes, lengthInfo.dataOffset + (std::size_t) f * 6))
        {
            identicalBeforeCut = false;
            break;
        }
    CHECK (identicalBeforeCut);
    bool differsAfterCut = false;
    for (std::int64_t f = cutFrame; f < naturalInfo.frames && ! differsAfterCut; ++f)
        differsAfterCut = readPcm24 (naturalBytes, naturalInfo.dataOffset + (std::size_t) f * 6)
                          != readPcm24 (lengthBytes, lengthInfo.dataOffset + (std::size_t) f * 6);
    CHECK (differsAfterCut);
}

TEST_CASE ("story 16: the cross-platform export golden is pinned (AD-7)")
{
    // The exact scenario the on-device engine_tests re-renders on ARM64 — at
    // the project rate AND through the one declared-rate conversion.
    gc::testsupport::LogRecorder services;
    services.appData = "/appdata";
    const auto result = gc::testsupport::runExportScenario (services);
    REQUIRE (result.ok);
    REQUIRE (! result.wavBytes.empty());
    CHECK (result.hash == gc::testsupport::kGoldenExportHash);

    const auto result441 = gc::testsupport::runExportScenario (services, gc::core::kExportRate44100);
    REQUIRE (result441.ok);
    REQUIRE (! result441.wavBytes.empty());
    CHECK (result441.hash == gc::testsupport::kGoldenExportHash44100);
}

TEST_CASE ("story 16: the 16-bit and 44.1 kHz deliverables declare their formats exactly")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());
    const int totalBars = fixture.totalBars();
    const std::int64_t frames48 = (std::int64_t) totalBars * kBarFrames;

    SUBCASE ("16-bit at 48 kHz")
    {
        ExportRequest request;
        request.bitDepth = gc::core::kExportBitDepth16;
        request.sampleRateHz = gc::core::kExportRate48000;
        MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
        REQUIRE (exporter.begin (request, "/out/mix16.wav", {}).ok);
        REQUIRE (renderToEnd (exporter));
        const auto bytes = gc::testsupport::readFileBytes (fixture.fs, "/out/mix16.wav");
        const auto info = parseWav (bytes);
        REQUIRE (info.ok);
        CHECK (info.bits == 16);
        CHECK (info.rate == 48000);
        CHECK (info.frames == frames48);
        CHECK (bytes.size() == info.dataOffset + (std::size_t) frames48 * 4);
    }

    SUBCASE ("24-bit at 44.1 kHz (the one declared-rate conversion)")
    {
        ExportRequest request;
        request.bitDepth = gc::core::kExportBitDepth24;
        request.sampleRateHz = gc::core::kExportRate44100;
        MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
        REQUIRE (exporter.begin (request, "/out/mix441.wav", {}).ok);
        REQUIRE (renderToEnd (exporter));
        const auto bytes = gc::testsupport::readFileBytes (fixture.fs, "/out/mix441.wav");
        const auto info = parseWav (bytes);
        REQUIRE (info.ok);
        CHECK (info.bits == 24);
        CHECK (info.rate == 44100);
        const std::int64_t expected = (frames48 * 44100) / 48000;
        CHECK (info.frames == expected);
        CHECK (bytes.size() == info.dataOffset + (std::size_t) expected * 6);
        // The conversion produces signal (the programmed hit survives).
        bool anySignal = false;
        for (std::int64_t f = 0; f < info.frames && ! anySignal; ++f)
            anySignal = readPcm24 (bytes, info.dataOffset + (std::size_t) f * 6) != 0;
        CHECK (anySignal);
    }
}

TEST_CASE ("story 16: stems tap each strip post-fader, before the master (one file per track)")
{
    ExportFixture fixture;
    REQUIRE (fixture.build (2));
    // A master level of 500 scales only the MIX, never the stems (the tap).
    REQUIRE (fixture.controller.undo().push (std::make_unique<SetMasterMixerCommand> (1000, 500)).ok);

    ExportRequest mixRequest;
    ExportRequest stemRequest;
    stemRequest.stems = true;

    MixdownExporter mix (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (mix.begin (mixRequest, "/out/mix.wav", {}).ok);
    REQUIRE (renderToEnd (mix));

    MixdownExporter stems (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (stems.begin (stemRequest, {}, "/out/stems").ok);
    REQUIRE (renderToEnd (stems));
    CHECK (stems.filesWritten() == 2);

    const auto paths = stemPaths (fixture.fs);
    REQUIRE (paths.size() == 2);    bool namedKick = false;
    bool namedSnare = false;
    for (const auto& path : paths)
    {
        namedKick = namedKick || path.contains ("Kick");
        namedSnare = namedSnare || path.contains ("Snare");
    }
    CHECK (namedKick);
    CHECK (namedSnare);

    const auto mixBytes = gc::testsupport::readFileBytes (fixture.fs, "/out/mix.wav");
    const auto mixInfo = parseWav (mixBytes);
    REQUIRE (mixInfo.ok);

    // The Kick stem carries the routed pad's hit; the master level halves the
    // mix only — 2 × the mix's PCM tracks the stem's (± the two quantizations).
    gc::String kickPath;
    for (const auto& path : paths)
        if (path.contains ("Kick"))
            kickPath = path;
    REQUIRE (kickPath.isNotEmpty());
    const auto stemBytes = gc::testsupport::readFileBytes (fixture.fs, kickPath);
    const auto stemInfo = parseWav (stemBytes);
    REQUIRE (stemInfo.ok);
    CHECK (stemInfo.frames == mixInfo.frames);

    std::int64_t worst = 0;
    bool stemSignal = false;
    for (std::int64_t f = 0; f < stemInfo.frames; ++f)
    {
        const auto s = readPcm24 (stemBytes, stemInfo.dataOffset + (std::size_t) f * 6);
        const auto m = readPcm24 (mixBytes, mixInfo.dataOffset + (std::size_t) f * 6);
        if (s != 0)
            stemSignal = true;
        worst = std::max (worst, std::abs ((std::int64_t) s - (std::int64_t) m * 2));
    }
    CHECK (stemSignal);
    CHECK (worst <= 4);   // 2 LSB per side (two quantizations) plus margin
}

TEST_CASE ("story 16: refusals name their reason; cancel removes the partial output")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());

    SUBCASE ("nothing arranged")
    {
        // A fresh project with a track but no spans/regions.
        gc::testsupport::MemoryFs fs;
        gc::testsupport::LogRecorder services;
        services.appData = "/appdata2";
        ProjectController empty (fs, services);
        REQUIRE (empty.create ("empty.gcp").ok);
        Track track;
        track.id = 1;
        track.name = "Kick";
        REQUIRE (empty.undo().push (std::make_unique<AddTrackCommand> (track)).ok);
        ExportRequest request;
        MixdownExporter exporter (empty, fs, services);
        const auto status = exporter.begin (request, "/out/none.wav", {});
        CHECK_FALSE (status.ok);
        CHECK (status.reason.contains ("nothing arranged"));
        CHECK_FALSE (gc::testsupport::fileExists (fs, "/out/none.wav"));
    }

    SUBCASE ("the declared format set")
    {
        ExportRequest request;
        request.bitDepth = 32;
        MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
        const auto status = exporter.begin (request, "/out/mix.wav", {});
        CHECK_FALSE (status.ok);
        CHECK (status.reason.contains ("16 or 24"));
    }

    SUBCASE ("AD-17: a capture session pending commit")
    {
        auto& gate = fixture.controller.undo().gate();
        gate.beginHold (gc::core::undo::QuiescenceGate::HoldReason::capturePending);
        ExportRequest request;
        MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
        const auto status = exporter.begin (request, "/out/mix.wav", {});
        gate.endHold();
        CHECK_FALSE (status.ok);
        CHECK (status.reason.contains ("capture session is pending"));
    }

    SUBCASE ("an I/O failure refuses naming the destination")
    {
        gc::testsupport::InjectingFs failing (fixture.fs);
        failing.failWrite = true;
        ExportRequest request;
        MixdownExporter exporter (fixture.controller, failing, fixture.services);
        const auto status = exporter.begin (request, "/out/fail.wav", {});
        CHECK_FALSE (status.ok);
        CHECK (status.reason.contains ("/out/fail.wav"));
    }

    SUBCASE ("cancel removes the partial file")
    {
        ExportRequest request;
        MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
        REQUIRE (exporter.begin (request, "/out/cancel.wav", {}).ok);
        ExportProgress progress;
        REQUIRE_FALSE (exporter.renderChunk (gc::core::kExportChunkFrames, progress));
        REQUIRE (gc::testsupport::fileExists (fixture.fs, "/out/cancel.wav"));
        exporter.cancel();
        CHECK_FALSE (exporter.running());
        CHECK_FALSE (exporter.result().ok);
        CHECK (exporter.result().reason.contains ("cancelled"));
        CHECK_FALSE (gc::testsupport::fileExists (fixture.fs, "/out/cancel.wav"));
    }
}

TEST_CASE ("story 16: export is derived output — no doc mutation, no undo entry")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());
    const ProjectDoc docBefore = fixture.controller.doc();
    const int depthBefore = fixture.controller.undo().depth();
    const auto revisionBefore = fixture.controller.undo().revision();

    ExportRequest request;
    request.bitDepth = gc::core::kExportBitDepth16;
    MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (exporter.begin (request, "/out/mix.wav", {}).ok);
    REQUIRE (renderToEnd (exporter));

    CHECK (fixture.controller.doc() == docBefore);
    CHECK (fixture.controller.undo().depth() == depthBefore);
    CHECK (fixture.controller.undo().revision() == revisionBefore);
}

//==============================================================================
// Story 16 review-round coverage: the length rule's region leg, the pure
// helpers, the 16-bit null-test twin, chunk independence, determinism, the
// remaining named refusals, and the finish-stage I/O failures.
//==============================================================================
TEST_CASE ("story 16: exportEndBar spans and regions - region-only, max, and the tail clamp")
{
    SUBCASE ("a region alone supplies the end bar (startBar + lengthBars)")
    {
        ProjectDoc doc;
        gc::core::project::AudioRegion region;
        region.id = 1;
        region.trackId = 1;
        region.hashHex = gc::String::repeatedString ("a", 64);
        region.startBar = 3;
        region.lengthBars = 5;
        doc.regions.push_back (region);
        CHECK (MixdownExporter::exportEndBar (doc) == 8);
    }

    SUBCASE ("a spans+regions mix takes the max of both")
    {
        ProjectDoc doc;
        gc::core::project::ArrangementSpan span;
        span.clipId = 7;
        span.startBar = 2;
        span.endBar = 11;
        doc.arrangement.push_back (span);
        gc::core::project::AudioRegion region;
        region.id = 1;
        region.trackId = 1;
        region.hashHex = gc::String::repeatedString ("a", 64);
        region.startBar = 4;
        region.lengthBars = 3;   // ends at 7 — the span's 11 wins
        doc.regions.push_back (region);
        CHECK (MixdownExporter::exportEndBar (doc) == 11);
        region.startBar = 9;
        region.lengthBars = 8;   // ends at 17 — the region wins
        doc.regions[0] = region;
        CHECK (MixdownExporter::exportEndBar (doc) == 17);
    }

    SUBCASE ("an empty doc is nothing arranged")
    {
        ProjectDoc doc;
        CHECK (MixdownExporter::exportEndBar (doc) == 0);
    }

    SUBCASE ("a region-only project exports to its end + the tail through the real writer")
    {
        ExportFixture fixture;
        // Reuse the fixture's store/asset/pad/step, but remove the clip span
        // through the ONE command surface and add a region at bars 2..6
        // (bars 2 + 4 = end bar 6).
        REQUIRE (fixture.build());
        {
            SetSpanCommand::SpanSlot before;
            before.present = true;
            before.span = fixture.controller.doc().arrangement[0];
            REQUIRE (fixture.controller.undo().push (std::make_unique<SetSpanCommand> (before, SetSpanCommand::SpanSlot {})).ok);
            REQUIRE (fixture.controller.doc().arrangement.empty());
        }
        gc::core::project::AudioRegion region;
        region.id = 0;
        region.trackId = 1;
        region.name = "Region 1";
        region.hashHex = fixture.hashHex;
        region.startBar = 2;
        region.lengthBars = 4;
        region.sourceOffsetFrames = 0;
        region.sourceLengthFrames = 48000;
        REQUIRE (fixture.controller.undo().push (std::make_unique<AddRegionCommand> (region)).ok);
        REQUIRE (MixdownExporter::exportEndBar (fixture.controller.doc()) == 6);

        ExportRequest request;
        MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
        REQUIRE (exporter.begin (request, "/out/region.wav", {}).ok);
        REQUIRE (renderToEnd (exporter));
        REQUIRE (exporter.result().ok);
        const auto bytes = gc::testsupport::readFileBytes (fixture.fs, "/out/region.wav");
        const auto info = parseWav (bytes);
        REQUIRE (info.ok);
        CHECK (info.frames == (std::int64_t) (6 + (int) gc::core::kExportTailBars) * kBarFrames);
    }
}

TEST_CASE ("story 16: the export length clamps its tail at the timeline end")
{
    // D3: endBar + kExportTailBars is clamped to kMaxArrangementBars — a span
    // ending on the last bar must not spill past the timeline.
    SUBCASE ("the pure length rule floors a rate conversion")
    {
        CHECK (MixdownExporter::exportFrames (2, gc::core::kExportRate44100, 120000, 48000)
               == (std::int64_t) 2 * kBarFrames * 44100 / 48000);
        CHECK (MixdownExporter::exportFrames (0, 48000, 120000, 48000) == 0);
        CHECK (MixdownExporter::exportFrames (-1, 48000, 120000, 48000) == 0);
    }

    SUBCASE ("a span ending on the last bar writes exactly kMaxArrangementBars")
    {
        ExportFixture fixture;
        REQUIRE (fixture.build());
        {
            SetSpanCommand::SpanSlot before;
            before.present = true;
            before.span = fixture.controller.doc().arrangement[0];
            SetSpanCommand::SpanSlot after;
            after.present = true;
            after.span = before.span;
            after.span.endBar = (int) gc::core::kMaxArrangementBars;
            REQUIRE (fixture.controller.undo().push (std::make_unique<SetSpanCommand> (before, after)).ok);
        }
        REQUIRE (MixdownExporter::exportEndBar (fixture.controller.doc()) == (int) gc::core::kMaxArrangementBars);

        ExportRequest request;
        MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
        REQUIRE (exporter.begin (request, "/out/clamped.wav", {}).ok);
        // The length is computed at begin(), before any sample is rendered:
        // the 2-bar tail shrank to zero at the timeline's last bar.
        CHECK (exporter.progress().framesTotal == (std::int64_t) gc::core::kMaxArrangementBars * kBarFrames);
        CHECK (exporter.progress().framesTotal == MixdownExporter::exportFrames (
                   (int) gc::core::kMaxArrangementBars, request.sampleRateHz, fixture.controller.doc().tempoMilliBpm,
                   fixture.controller.doc().sampleRate));
        exporter.cancel();
        CHECK_FALSE (gc::testsupport::fileExists (fixture.fs, "/out/clamped.wav"));
    }
}

TEST_CASE ("story 16: stemFileNameFor sanitises once (the ONE naming home)")
{
    CHECK (MixdownExporter::stemFileNameFor (0, "My Kick") == "Stem 1 - My Kick.wav");
    CHECK (MixdownExporter::stemFileNameFor (2, "bad/name:*?\"<>|") == "Stem 3 - bad_name_______.wav");
    CHECK (MixdownExporter::stemFileNameFor (0, "   ") == "Stem 1 - Track.wav");
    CHECK (MixdownExporter::stemFileNameFor (4, "") == "Stem 5 - Track.wav");
    CHECK (MixdownExporter::stemFileNameFor (0, "Kick") != MixdownExporter::stemFileNameFor (1, "Kick"));
    // The bound: never longer than the fixed name budget's chars + the suffix.
    const auto longName = MixdownExporter::stemFileNameFor (0, gc::String::repeatedString ("x", 200));
    CHECK (longName.length() <= (std::size_t) gc::core::kExportStemNameChars + 13);
}

TEST_CASE ("story 16: the 16-bit deliverable is the live render quantized to 16-bit (null test)")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());
    const int totalBars = fixture.totalBars();
    const std::int64_t expectedFrames = (std::int64_t) totalBars * kBarFrames;

    ExportRequest request;
    request.bitDepth = gc::core::kExportBitDepth16;
    MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (exporter.begin (request, "/out/mix16null.wav", {}).ok);
    REQUIRE (renderToEnd (exporter));
    REQUIRE (exporter.result().ok);

    const auto bytes = gc::testsupport::readFileBytes (fixture.fs, "/out/mix16null.wav");
    const auto info = parseWav (bytes);
    REQUIRE (info.ok);
    CHECK (info.bits == 16);
    CHECK (info.frames == expectedFrames);

    const auto live = renderLive (fixture, totalBars);
    REQUIRE (live.size() == (std::size_t) expectedFrames * 2);
    bool exact = true;
    bool anySignal = false;
    double worstLsb = 0.0;
    for (std::size_t i = 0; i < live.size(); ++i)
    {
        const auto expected = quantize16 (live[i]);
        const auto actual = (std::int32_t) readPcm16 (bytes, info.dataOffset + i * 2);
        exact = exact && expected == actual;
        // The bound: the integer is within 0.5 LSB of the clipped live float.
        const double lsb = std::abs ((double) actual / 32767.0
                                     - (double) gc::clamp (-1.0f, 1.0f, live[i]));
        worstLsb = std::max (worstLsb, lsb * 32767.0);
        anySignal = anySignal || actual != 0;
    }
    CHECK (anySignal);
    CHECK (exact);   // stronger than the within-1-LSB acceptance criterion
    CHECK (worstLsb <= 0.5);
}

TEST_CASE ("story 16: tiny render chunks produce byte-identical output")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());

    ExportRequest request;
    MixdownExporter base (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (base.begin (request, "/out/chunk-base.wav", {}).ok);
    REQUIRE (renderToEnd (base));
    const auto expected = gc::testsupport::readFileBytes (fixture.fs, "/out/chunk-base.wav");
    REQUIRE (! expected.empty());

    for (const std::int64_t chunk : { 256, 512 })
    {
        MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
        const auto path = gc::String ("/out/chunk-") + gc::String ((int) chunk) + ".wav";
        REQUIRE (exporter.begin (request, path, {}).ok);
        REQUIRE (renderToEndWithChunk (exporter, chunk));
        REQUIRE (exporter.result().ok);
        CHECK (gc::testsupport::readFileBytes (fixture.fs, path) == expected);
    }
}

TEST_CASE ("story 16: two exports of the same project to the same path are byte-identical")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());
    ExportRequest request;
    request.bitDepth = gc::core::kExportBitDepth16;
    request.sampleRateHz = gc::core::kExportRate44100;

    MixdownExporter first (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (first.begin (request, "/out/same.wav", {}).ok);
    REQUIRE (renderToEnd (first));
    const auto firstBytes = gc::testsupport::readFileBytes (fixture.fs, "/out/same.wav");
    REQUIRE (! firstBytes.empty());

    MixdownExporter second (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (second.begin (request, "/out/same.wav", {}).ok);
    REQUIRE (renderToEnd (second));
    CHECK (second.result().ok);
    CHECK (gc::testsupport::readFileBytes (fixture.fs, "/out/same.wav") == firstBytes);
}

TEST_CASE ("story 16: an undeclared sample rate is refused naming the declared set")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());
    ExportRequest request;
    request.sampleRateHz = 96000;
    MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
    const auto status = exporter.begin (request, "/out/badrate.wav", {});
    CHECK_FALSE (status.ok);
    CHECK (status.reason.contains ("44100 or 48000"));
    CHECK_FALSE (gc::testsupport::fileExists (fixture.fs, "/out/badrate.wav"));
}

TEST_CASE ("story 16: cancel before the first chunk removes the partial and names cancellation")
{
    ExportFixture fixture;
    REQUIRE (fixture.build());
    ExportRequest request;
    MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (exporter.begin (request, "/out/immediate.wav", {}).ok);
    REQUIRE (gc::testsupport::fileExists (fixture.fs, "/out/immediate.wav"));
    exporter.cancel();
    CHECK_FALSE (exporter.running());
    CHECK_FALSE (exporter.result().ok);
    CHECK (exporter.result().reason.contains ("cancelled"));
    CHECK_FALSE (gc::testsupport::fileExists (fixture.fs, "/out/immediate.wav"));
}

TEST_CASE ("story 16: a finish-stage flush failure refuses naming the destination and removes partials")
{
    ExportFixture fixture;
    REQUIRE (fixture.build (2));   // two tracks: the mix leg works too; the stems leg needs both

    SUBCASE ("the mix")
    {
        gc::testsupport::InjectingFs failing (fixture.fs);
        MixdownExporter exporter (fixture.controller, failing, fixture.services, &failing);
        ExportRequest request;
        REQUIRE (exporter.begin (request, "/out/flushfail.wav", {}).ok);
        failing.failFlush = true;
        REQUIRE (renderToEnd (exporter));
        CHECK_FALSE (exporter.result().ok);
        CHECK (exporter.result().reason.contains ("/out/flushfail.wav"));
        CHECK_FALSE (gc::testsupport::fileExists (fixture.fs, "/out/flushfail.wav"));
    }

    SUBCASE ("stems remove every partial")
    {
        gc::testsupport::InjectingFs failing (fixture.fs);
        MixdownExporter exporter (fixture.controller, failing, fixture.services, &failing);
        ExportRequest request;
        request.stems = true;
        REQUIRE (exporter.begin (request, {}, "/out/stemflush").ok);
        failing.failFlush = true;
        REQUIRE (renderToEnd (exporter));
        CHECK_FALSE (exporter.result().ok);
        CHECK (stemPaths (fixture.fs).empty());
    }
}

TEST_CASE ("story 16: a stem per track exists even when one track has no routed pads")
{
    ExportFixture fixture;
    REQUIRE (fixture.build (2));   // track 2 has no routed program
    ExportRequest request;
    request.stems = true;
    request.bitDepth = gc::core::kExportBitDepth16;
    request.sampleRateHz = gc::core::kExportRate48000;
    MixdownExporter exporter (fixture.controller, fixture.fs, fixture.services);
    REQUIRE (exporter.begin (request, {}, "/out/quietstems").ok);
    REQUIRE (renderToEnd (exporter));
    REQUIRE (exporter.result().ok);
    CHECK (exporter.filesWritten() == 2);

    const auto paths = stemPaths (fixture.fs);
    REQUIRE (paths.size() == 2);
    gc::String quietPath;
    for (const auto& path : paths)
        if (path.contains ("Snare"))
            quietPath = path;
    REQUIRE (quietPath.isNotEmpty());
    const auto bytes = gc::testsupport::readFileBytes (fixture.fs, quietPath);
    const auto info = parseWav (bytes);
    REQUIRE (info.ok);
    CHECK (info.bits == 16);
    CHECK (info.rate == 48000);
    CHECK (info.frames == (std::int64_t) fixture.totalBars() * kBarFrames);
    bool silent = true;
    for (std::int64_t f = 0; f < info.frames && silent; ++f)
        silent = readPcm16 (bytes, info.dataOffset + (std::size_t) f * 4) == 0
                 && readPcm16 (bytes, info.dataOffset + (std::size_t) f * 4 + 2) == 0;
    CHECK (silent);
}

#include "export/MixdownExporter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "engine/Transport.h"
#include "base/String.h"
#include "base/Path.h"
#include "base/Math.h"

namespace gc::core::mixdown
{
namespace
{
// The export's render block: the engine's own sub-block, pulled exactly the way
// the deterministic golden scenario pulls (runEngineLoopOnce → processAudio).
constexpr int kRenderBlockFrames = (int) gc::core::kEngineSubBlockFrames;

inline std::int32_t quantizeSample (float value, std::int32_t fullScale) noexcept
{
    if (! std::isfinite (value))
        value = 0.0f;
    const float clamped = gc::clamp (-1.0f, 1.0f, value);
    // The explicit symmetric rounding (never the platform's lrint mode): a
    // half away from zero in double arithmetic — deterministic on every target
    // (AD-7). The error is <= 0.5 LSB of the declared depth.
    const double scaled = (double) clamped * (double) fullScale;
    return scaled >= 0.0 ? (std::int32_t) std::floor (scaled + 0.5)
                         : (std::int32_t) (-std::floor (-scaled + 0.5));
}

inline void packSample (std::vector<char>& bytes, std::int32_t value, int bytesPerSample)
{
    bytes.push_back ((char) (value & 0xFF));
    bytes.push_back ((char) ((value >> 8) & 0xFF));
    if (bytesPerSample >= 3)
        bytes.push_back ((char) ((value >> 16) & 0xFF));
    if (bytesPerSample >= 4)
        bytes.push_back ((char) ((value >> 24) & 0xFF));
}

// The Importer's documented rate rule (THE one home): a Catmull-Rom read of
// the source at the fractional output position — pure arithmetic, no lookup
// tables (AD-7). SamplePool::hydrate and the stream cache share the rule.
inline float catmullRom (float p0, float p1, float p2, float p3, float t) noexcept
{
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2
                   + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
}

void appendU16 (std::vector<char>& out, std::uint16_t v)
{
    out.push_back ((char) (v & 0xFF));
    out.push_back ((char) ((v >> 8) & 0xFF));
}

void appendU32 (std::vector<char>& out, std::uint32_t v)
{
    for (int shift : { 0, 8, 16, 24 })
        out.push_back ((char) ((v >> shift) & 0xFFu));
}

// The deliverable container: 44-byte canonical PCM RIFF/WAVE (integer PCM,
// format 1), stereo, no metadata chunks. The sizes are exact because the
// export's length is known before the first sample (D3).
std::vector<char> makeWavHeader (int bitDepth, int rateHz, std::int64_t frames, int channels)
{
    const int bytesPerSample = bitDepth / 8;
    const auto dataBytes = (std::uint32_t) (frames * (std::int64_t) channels * (std::int64_t) bytesPerSample);
    const auto blockAlign = (std::uint16_t) (channels * bytesPerSample);
    const auto byteRate = (std::uint32_t) ((std::int64_t) rateHz * (std::int64_t) blockAlign);

    std::vector<char> header;
    header.reserve (44);
    header.insert (header.end(), { 'R', 'I', 'F', 'F' });
    appendU32 (header, 36u + dataBytes);
    header.insert (header.end(), { 'W', 'A', 'V', 'E' });
    header.insert (header.end(), { 'f', 'm', 't', ' ' });
    appendU32 (header, 16u);
    appendU16 (header, 1u);   // PCM
    appendU16 (header, (std::uint16_t) channels);
    appendU32 (header, (std::uint32_t) rateHz);
    appendU32 (header, byteRate);
    appendU16 (header, blockAlign);
    appendU16 (header, (std::uint16_t) bitDepth);
    header.insert (header.end(), { 'd', 'a', 't', 'a' });
    appendU32 (header, dataBytes);
    return header;
}

inline io::PortStatus writeAll (io::IFileAccessPort& fs, io::FileHandle handle, const std::vector<char>& bytes)
{
    if (bytes.empty())
        return io::PortStatus::success();
    return fs.write (handle, bytes.data(), bytes.size());
}
} // namespace

//==============================================================================
gc::String MixdownExporter::stemFileNameFor (int index, const gc::String& trackName)
{
    gc::String safe;
    for (const auto character : trackName)
    {
        const auto code = static_cast<std::uint32_t> (character);
        const bool letterOrDigit = (code >= static_cast<std::uint32_t> ('A') && code <= static_cast<std::uint32_t> ('Z'))
                                || (code >= static_cast<std::uint32_t> ('a') && code <= static_cast<std::uint32_t> ('z'))
                                || (code >= static_cast<std::uint32_t> ('0') && code <= static_cast<std::uint32_t> ('9'));
        if (letterOrDigit || character == ' ' || character == '-'
            || character == '_')
            safe += gc::String::charToString (character);
        else
            safe += "_";
        if (safe.length() >= gc::core::kExportStemNameChars)
            break;
    }
    safe = safe.trim();
    if (safe.isEmpty())
        safe = "Track";
    return "Stem " + gc::String (index + 1) + " - " + safe + ".wav";
}

MixdownExporter::MixdownExporter (project::ProjectController& controller, io::IFileAccessPort& storeFs,
                                  io::IPlatformServicesPort& services, io::IFileAccessPort* outputFs)
    : controller_ (controller)
    , storeFs_ (storeFs)
    , outputFs_ (outputFs != nullptr ? *outputFs : storeFs)
    , services_ (services)
{
}

MixdownExporter::~MixdownExporter()
{
    if (running_)
        closeAndRemoveAll();
    writers_.clear();
    engine_.reset();
}

int MixdownExporter::exportEndBar (const project::ProjectDoc& doc) noexcept
{
    int endBar = 0;
    for (const auto& span : doc.arrangement)
        endBar = std::max (endBar, span.endBar);
    for (const auto& region : doc.regions)
        endBar = std::max (endBar, region.startBar + region.lengthBars);
    return endBar;
}

std::int64_t MixdownExporter::exportFrames (int bars, int rateHz, int tempoMilliBpm,
                                            int sourceRateHz) noexcept
{
    if (bars <= 0 || rateHz <= 0 || sourceRateHz <= 0)
        return 0;
    const auto sourceFrames = (std::int64_t) bars * engine::Transport::barLengthSamples (sourceRateHz, tempoMilliBpm);
    return (sourceFrames * (std::int64_t) rateHz) / (std::int64_t) sourceRateHz;
}

//==============================================================================
io::PortStatus MixdownExporter::failResult (const gc::String& reason)
{
    running_ = false;
    result_ = io::PortStatus::failure (reason);
    services_.log (io::LogSeverity::warning, reason);
    return result_;
}

io::PortStatus MixdownExporter::begin (const ExportRequest& request, const gc::String& outputPath,
                                       const gc::String& stemDirectory)
{
    result_ = io::PortStatus::success();
    running_ = false;
    writers_.clear();
    stemBuffers_.clear();
    engine_.reset();
    progress_ = {};
    framesIn_ = 0;
    framesInTotal_ = 0;
    request_ = request;

    if (! controller_.isOpen())
        return failResult ("export refused: no project is open");
    if (request.bitDepth != kExportBitDepth16 && request.bitDepth != kExportBitDepth24)
        return failResult ("export refused: the bit depth " + gc::String (request.bitDepth)
                           + " is not in the declared set (16 or 24)");
    if (request.sampleRateHz != kExportRate44100 && request.sampleRateHz != kExportRate48000)
        return failResult ("export refused: the sample rate " + gc::String (request.sampleRateHz)
                           + " is not in the declared set (44100 or 48000)");
    // AD-17: serialization and export begin only at command-quiescent points.
    auto& gate = controller_.undo().gate();
    if (! gate.isQuiescent())
        return failResult (gate.holdReason() == undo::QuiescenceGate::HoldReason::capturePending
                               ? "export refused: a capture session is pending commit (finish or cancel it first, AD-17)"
                               : "export refused: a command is mid-application (retry at the next quiescent point, AD-17)");
    if (request.stems)
    {
        if (stemDirectory.isEmpty())
            return failResult ("export refused: stems need a destination directory");
    }
    else if (outputPath.isEmpty())
        return failResult ("export refused: no destination file was chosen");

    const auto& doc = controller_.doc();
    const int endBar = exportEndBar (doc);
    if (endBar <= 0)
        return failResult ("export refused: nothing arranged — place a clip span or an audio region first");
    const int totalBars = std::min ((int) kMaxArrangementBars, endBar + (int) kExportTailBars);
    framesInTotal_ = (std::int64_t) totalBars * engine::Transport::barLengthSamples (doc.sampleRate, doc.tempoMilliBpm);
    progress_.framesTotal = (framesInTotal_ * request.sampleRateHz) / doc.sampleRate;

    // The dedicated render engine: never started as a thread. The first loop
    // iteration notices the doc revision — strips, programs and the off-RT
    // hydration walk (AD-6) — so the first hit plays without a pend.
    engine_ = std::make_unique<engine::Engine> (controller_, storeFs_, services_);
    engine_->runEngineLoopOnce();
    if (! engine_->transportStop().ok || ! engine_->transportLocate (0).ok
        || ! engine_->setMetronome (false).ok || ! engine_->setArrangementPlay (true).ok
        || ! engine_->transportPlay().ok)
        return failResult ("export refused: the render engine refused its transport seeding");

    // The live mix state that carries over: track mute/solo (keyed by track id;
    // unknown ids are skipped). Pad mutes and mute groups are performance
    // gestures and are not reproduced.
    for (int i = 0; i < request.trackFlags.count; ++i)
    {
        const auto id = request.trackFlags.ids[i];
        bool known = false;
        for (const auto& track : doc.tracks)
            if (track.id == id)
            {
                known = true;
                break;
            }
        if (! known)
            continue;
        if (request.trackFlags.muted[i])
            gc::ignoreUnused (engine_->setTrackMute (id, true));
        if (request.trackFlags.soloed[i])
            gc::ignoreUnused (engine_->setTrackSolo (id, true));
    }
    engine_->runEngineLoopOnce();   // drain the seeding batch; publish

    const int writerCount = request.stems
                                ? std::min ((int) doc.tracks.size(), (int) kMaxTracks)
                                : 1;
    if (request.stems && writerCount == 0)
        return failResult ("export refused: stems need at least one track");

    writers_.resize ((std::size_t) writerCount);
    if (request.stems)
    {
        for (int i = 0; i < writerCount; ++i)
        {
            const auto& track = doc.tracks[(std::size_t) i];
            const auto path = gc::Path (stemDirectory)
                                  .getChildFile (stemFileNameFor (i, track.name))
                                  .getFullPathName();
            if (auto status = openWriter (writers_[(std::size_t) i], path); ! status.ok)
            {
                closeAndRemoveAll();
                return failResult (status.reason);
            }
        }
    }
    else if (auto status = openWriter (writers_[0], outputPath); ! status.ok)
    {
        closeAndRemoveAll();
        return failResult (status.reason);
    }

    // The render scratch — allocated once, never per chunk (the bounded-chunk
    // posture; the message thread is not RT but allocation churn is pointless).
    blockBuffer_.clear();
    if (request.stems)
    {
        stemBuffers_.reserve ((std::size_t) writerCount);
        for (int i = 0; i < writerCount; ++i)
        {
            stemBuffers_.emplace_back (2, kRenderBlockFrames);
            stemBuffers_.back().clear();
        }
    }

    progress_.framesDone = 0;
    progress_.filesWritten = 0;
    framesIn_ = 0;
    running_ = true;
    return io::PortStatus::success();
}

io::PortStatus MixdownExporter::openWriter (Writer& writer, const gc::String& path)
{
    const auto& doc = controller_.doc();
    writer = Writer {};
    writer.path = path;
    writer.inRate = doc.sampleRate;
    writer.outRate = request_.sampleRateHz;
    writer.bytesPerSample = request_.bitDepth / 8;
    writer.outExpected = (framesInTotal_ * (std::int64_t) writer.outRate) / (std::int64_t) writer.inRate;

    const std::int64_t dataBytes = writer.outExpected * 2 * (std::int64_t) writer.bytesPerSample;
    if (dataBytes + 36 > (std::int64_t) 0xFFFFFFFFll)
        return io::PortStatus::failure ("export refused: '" + path + "' would hold "
                                        + gc::String ((std::int64_t) writer.outExpected)
                                        + " frames, past the WAV container's 32-bit RIFF reach");

    if (auto status = outputFs_.open (path, io::FileAccessMode::write, writer.handle); ! status.ok)
        return io::PortStatus::failure ("export refused: could not create '" + path + "': " + status.reason);

    const auto header = makeWavHeader (request_.bitDepth, writer.outRate, writer.outExpected, 2);
    if (auto status = outputFs_.write (writer.handle, header.data(), header.size()); ! status.ok)
    {
        closeWriter (writer);
        return io::PortStatus::failure ("export refused: could not write the header of '" + path + "': "
                                        + status.reason);
    }
    return io::PortStatus::success();
}

io::PortStatus MixdownExporter::appendWriterBlock (Writer& writer, const float* left, const float* right,
                                                   int frames)
{
    if (! writer.isOpen())
        return io::PortStatus::failure ("export: the writer for '" + writer.path + "' is not open");

    writer.bytes.clear();
    const std::int32_t fullScale = writer.bytesPerSample == 2 ? 32767 : 8388607;

    if (writer.inRate == writer.outRate)
    {
        for (int f = 0; f < frames; ++f)
        {
            packSample (writer.bytes, quantizeSample (left[f], fullScale), writer.bytesPerSample);
            packSample (writer.bytes, quantizeSample (right[f], fullScale), writer.bytesPerSample);
        }
        writer.inTotal += frames;
        writer.outTotal += frames;
    }
    else
    {
        // The sink-side conversion (the ONE declared-rate translation): output
        // frame k reads source position k * inRate / outRate, exactly.
        const std::int64_t blockStart = writer.inTotal;
        const std::int64_t lastIdx = blockStart + frames - 1;
        const std::int64_t inRate = writer.inRate;
        const std::int64_t outRate = writer.outRate;

        const auto fetch = [&] (int channel, std::int64_t index) -> float
        {
            if (index < 0)
                index = 0;
            if (index > lastIdx)
                index = lastIdx;
            if (index < blockStart)
                return writer.prev[channel][4 - (int) (blockStart - index)];
            const auto local = (std::size_t) (index - blockStart);
            return channel == 0 ? left[local] : right[local];
        };

        for (;;)
        {
            const std::int64_t q = (writer.outTotal * inRate) / outRate;
            if (q + 2 > lastIdx)
                break;
            const std::int64_t remainder = (writer.outTotal * inRate) % outRate;
            const float t = (float) ((double) remainder / (double) outRate);
            const float l = catmullRom (fetch (0, q - 1), fetch (0, q), fetch (0, q + 1), fetch (0, q + 2), t);
            const float r = catmullRom (fetch (1, q - 1), fetch (1, q), fetch (1, q + 1), fetch (1, q + 2), t);
            packSample (writer.bytes, quantizeSample (l, fullScale), writer.bytesPerSample);
            packSample (writer.bytes, quantizeSample (r, fullScale), writer.bytesPerSample);
            ++writer.outTotal;
        }

        // The next block's first output may read this block's tail: keep the
        // last 4 input frames as the CR window's history.
        for (int channel = 0; channel < 2; ++channel)
        {
            const float* source = channel == 0 ? left : right;
            if (frames >= 4)
            {
                for (int i = 0; i < 4; ++i)
                    writer.prev[channel][i] = source[frames - 4 + i];
            }
            else
            {
                const int keep = 4 - frames;
                for (int i = 0; i < keep; ++i)
                    writer.prev[channel][i] = writer.prev[channel][i + frames];
                for (int i = 0; i < frames; ++i)
                    writer.prev[channel][keep + i] = source[i];
            }
        }
        writer.inTotal = lastIdx + 1;
    }

    return writeAll (outputFs_, writer.handle, writer.bytes);
}

io::PortStatus MixdownExporter::finishWriter (Writer& writer)
{
    if (! writer.isOpen())
        return io::PortStatus::success();

    if (writer.inRate != writer.outRate)
    {
        // Drain the conversion's tail: every remaining output frame reads at
        // (or past) the stream's end, clamped to the last input frame.
        const std::int64_t lastIdx = writer.inTotal - 1;
        const std::int32_t fullScale = writer.bytesPerSample == 2 ? 32767 : 8388607;
        writer.bytes.clear();

        const auto fetch = [&] (int channel, std::int64_t index) -> float
        {
            if (index < 0)
                index = 0;
            if (index > lastIdx)
                index = lastIdx;
            const std::int64_t back = lastIdx - index;
            if (back > 3)
                return 0.0f;
            return writer.prev[channel][3 - (int) back];
        };

        while (writer.outTotal < writer.outExpected)
        {
            const std::int64_t q = (writer.outTotal * writer.inRate) / writer.outRate;
            const std::int64_t remainder = (writer.outTotal * writer.inRate) % writer.outRate;
            const float t = (float) ((double) remainder / (double) writer.outRate);
            const float l = catmullRom (fetch (0, q - 1), fetch (0, q), fetch (0, q + 1), fetch (0, q + 2), t);
            const float r = catmullRom (fetch (1, q - 1), fetch (1, q), fetch (1, q + 1), fetch (1, q + 2), t);
            packSample (writer.bytes, quantizeSample (l, fullScale), writer.bytesPerSample);
            packSample (writer.bytes, quantizeSample (r, fullScale), writer.bytesPerSample);
            ++writer.outTotal;
        }
        if (auto status = writeAll (outputFs_, writer.handle, writer.bytes); ! status.ok)
        {
            closeWriter (writer);
            return io::PortStatus::failure ("export: writing '" + writer.path + "' failed: " + status.reason);
        }
    }

    if (auto status = outputFs_.flush (writer.handle); ! status.ok)
    {
        closeWriter (writer);
        return io::PortStatus::failure ("export: flushing '" + writer.path + "' failed: " + status.reason);
    }
    if (auto status = outputFs_.close (writer.handle); ! status.ok)
    {
        writer.handle = io::kInvalidFileHandle;
        return io::PortStatus::failure ("export: closing '" + writer.path + "' failed: " + status.reason);
    }
    writer.handle = io::kInvalidFileHandle;
    return io::PortStatus::success();
}

void MixdownExporter::closeWriter (Writer& writer)
{
    if (writer.isOpen())
    {
        gc::ignoreUnused (outputFs_.close (writer.handle));
        writer.handle = io::kInvalidFileHandle;
    }
}

void MixdownExporter::closeAndRemoveAll()
{
    for (auto& writer : writers_)
    {
        const gc::String path = writer.path;
        closeWriter (writer);
        if (path.isNotEmpty())
            gc::ignoreUnused (outputFs_.remove (path));
    }
}

//==============================================================================
bool MixdownExporter::renderChunk (std::int64_t maxFrames, ExportProgress& outProgress)
{
    outProgress = progress_;
    if (! running_)
        return true;

    std::int64_t budget = std::min (maxFrames, (std::int64_t) kExportChunkFrames);
    budget = (budget / kRenderBlockFrames) * kRenderBlockFrames;
    if (budget <= 0)
        budget = kRenderBlockFrames;

    std::int64_t remaining = framesInTotal_ - framesIn_;
    std::int64_t toRender = std::min (budget, remaining);
    const bool tapStems = request_.stems && ! stemBuffers_.empty();

    while (toRender > 0)
    {
        // The block's consumed frame count; the engine renders its full
        // sub-block (the last block may over-render past the export's end —
        // nothing consumes those frames).
        const int consume = (int) std::min ((std::int64_t) kRenderBlockFrames, toRender);

        // The live engine's own discipline: the engine-side step, then the
        // render block (AD-16's same block-boundary discipline).
        engine_->runEngineLoopOnce();
        engine_->processAudioForExport (blockBuffer_, framesIn_, tapStems ? stemBuffers_.data() : nullptr,
                                        tapStems ? (int) stemBuffers_.size() : 0);

        for (std::size_t i = 0; i < writers_.size(); ++i)
        {
            const float* left = tapStems ? stemBuffers_[i].getReadPointer (0) : blockBuffer_.getReadPointer (0);
            const float* right = tapStems ? stemBuffers_[i].getReadPointer (1) : blockBuffer_.getReadPointer (1);
            if (auto status = appendWriterBlock (writers_[i], left, right, consume); ! status.ok)
            {
                closeAndRemoveAll();
                running_ = false;
                result_ = io::PortStatus::failure (status.reason);
                services_.log (io::LogSeverity::error, status.reason);
                outProgress = progress_;
                return true;
            }
        }

        framesIn_ += consume;
        toRender -= consume;
    }

    progress_.framesDone = (framesIn_ * request_.sampleRateHz) / controller_.doc().sampleRate;
    progress_.filesWritten = (int) writers_.size();
    outProgress = progress_;

    if (framesIn_ >= framesInTotal_)
    {
        for (auto& writer : writers_)
            if (auto status = finishWriter (writer); ! status.ok)
            {
                closeAndRemoveAll();
                running_ = false;
                result_ = io::PortStatus::failure (status.reason);
                services_.log (io::LogSeverity::error, status.reason);
                return true;
            }
        running_ = false;
        progress_.framesDone = progress_.framesTotal;
        progress_.filesWritten = (int) writers_.size();
        result_ = io::PortStatus::success();
        services_.log (io::LogSeverity::info,
                       "export: wrote " + gc::String (progress_.filesWritten) + " file(s), "
                           + gc::String ((std::int64_t) progress_.framesTotal) + " frames at "
                           + gc::String (request_.sampleRateHz) + " Hz/"
                           + gc::String (request_.bitDepth) + "-bit");
        outProgress = progress_;
        return true;
    }
    return false;
}

void MixdownExporter::cancel()
{
    if (! running_)
        return;
    closeAndRemoveAll();
    running_ = false;
    result_ = io::PortStatus::failure ("export cancelled — the partial output was removed");
    services_.log (io::LogSeverity::warning, result_.reason);
}
} // namespace gc::core::mixdown

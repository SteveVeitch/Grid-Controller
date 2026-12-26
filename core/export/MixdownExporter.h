#pragma once

#include <cstdint>
#include <memory>
#include <vector>


#include "Constants.h"
#include "engine/Engine.h"
#include "engine/Telemetry.h"
#include "io/IFileAccessPort.h"
#include "io/IPlatformServicesPort.h"
#include "io/PortStatus.h"
#include "project/ProjectController.h"
#include "project/ProjectDoc.h"
#include "base/String.h"
#include "base/AudioBuffer.h"

namespace gc::core::mixdown
{
//==============================================================================
// Story 16 (CAP-13/AD-16): the ONE export renderer — the live engine render
// path minus the sink. It owns a dedicated Engine instance that is NEVER
// started as a thread (the live engine and the device stream are untouched):
// the exporter drives the exact pull discipline the deterministic golden
// scenario uses — runEngineLoopOnce() then processAudio() per 256-frame block,
// the engine's own sub-block — so the export is bit-identical across platforms
// (AD-7) and identical to a live pull render of the same project at the same
// block discipline (AD-16's export-vs-live null test).
//
// The render is chunked for the message thread (the story-16a bounded-chunk
// posture): begin() then renderChunk() from the shell's timer, so the busy feed
// paints and no UI command can interleave with the doc reads. The exporter's
// engine seeds itself from the doc only: arrangement playback ON from bar 0,
// metronome OFF, and the caller-supplied track mute/solo flags (the mix state
// the user heard; pad mutes and mute groups are performance gestures and are
// not reproduced — the card states it).
//
// Formats (D3): 16/24-bit integer PCM WAV at 44.1 or 48 kHz. The project rate
// is 48 kHz; 44.1 kHz is ONE sink-side conversion on the finished stream,
// reusing the Importer's documented Catmull-Rom rate rule (pure arithmetic —
// the same rule SamplePool::hydrate and the stream cache share, AD-7).
//
// Length (D3): bar 0 to the last arranged bar (a clip span's end or a region's
// end) plus kExportTailBars, clamped to the timeline. No clips and no regions
// refuses naming it ("nothing arranged").
//
// Stems (D4): one file per doc track — the strip's post-fader/post-insert
// contribution, exactly what it hands the master bus (no send returns, no
// master inserts; a Master-routed pad sounds in the mix and in no stem).
//
// Export is derived output: no project mutation, no undo entry, no container
// change (D5). Nothing exported is hashed or registered in the library.
//==============================================================================

struct ExportRequest
{
    bool stems = false;                     // false = the mix, true = one file per track
    int bitDepth = kExportBitDepth24;       // 16 or 24
    int sampleRateHz = kExportRate48000;    // 44100 or 48000
    // The live engine's track mute/solo flags at export time (the shell copies
    // EngineTelemetryFrame::trackFlags) — the export renders the mix as heard.
    engine::TrackEngineFlags trackFlags {};
};

struct ExportProgress
{
    std::int64_t framesDone = 0;    // in the DELIVERABLE rate's frames
    std::int64_t framesTotal = 0;   // in the DELIVERABLE rate's frames
    int filesWritten = 0;
};

class MixdownExporter
{
public:
    // `outputFs` is the port the DELIVERABLE is written through (the SAF
    // adapter on Android when the destination is a content URI); it defaults
    // to the store port, the app-scoped filesystems both shells also use.
    MixdownExporter (project::ProjectController& controller, io::IFileAccessPort& storeFs,
                     io::IPlatformServicesPort& services, io::IFileAccessPort* outputFs = nullptr);
    ~MixdownExporter();

    MixdownExporter (const MixdownExporter&) = delete;
    MixdownExporter& operator= (const MixdownExporter&) = delete;

    // Validates the request + AD-17 (the controller's quiescence gate: never
    // mid-command, never with a capture pending), computes the length, creates
    // the export Engine, seeds the transport, and opens every destination
    // through the file port (the header is written with the exact sizes). A
    // refusal here creates/removes nothing beyond what it reports.
    [[nodiscard]] io::PortStatus begin (const ExportRequest& request, const gc::String& outputPath,
                                        const gc::String& stemDirectory);

    // Renders at most `maxFrames` (in the project rate, rounded down to whole
    // 256-frame blocks, capped at kExportChunkFrames). Returns true once the
    // render is finished (then result() carries success or the refusal).
    [[nodiscard]] bool renderChunk (std::int64_t maxFrames, ExportProgress& outProgress);

    // Abandons the render: closes and removes every partial file (no partial
    // deliverable is ever left behind), result() names the cancellation.
    void cancel();

    [[nodiscard]] bool running() const noexcept { return running_; }
    [[nodiscard]] const io::PortStatus& result() const noexcept { return result_; }
    [[nodiscard]] const ExportProgress& progress() const noexcept { return progress_; }
    [[nodiscard]] int filesWritten() const noexcept { return progress_.filesWritten; }

    // The ONE length rule (layer 1): the last arranged bar — a clip span's
    // endBar, or a region's startBar + lengthBars — 0 when nothing is arranged.
    [[nodiscard]] static int exportEndBar (const project::ProjectDoc& doc) noexcept;

    // The ONE length rule (layer 2): whole bars at the project's tempo/rate,
    // then the rate conversion's floor — the exported frame count.
    [[nodiscard]] static std::int64_t exportFrames (int bars, int rateHz, int tempoMilliBpm,
                                                    int sourceRateHz) noexcept;

    // The stems' file names (the ONE home the shells bind their platform
    // documents to — the exporter writes these exact logical child names).
    [[nodiscard]] static gc::String stemFileNameFor (int index, const gc::String& trackName);

private:
    struct Writer
    {
        gc::String path;
        io::FileHandle handle = io::kInvalidFileHandle;
        int inRate = 0;                 // the engine's render rate (the doc's)
        int outRate = 0;                // the deliverable rate
        int bytesPerSample = 0;         // 2 or 3
        std::int64_t inTotal = 0;       // frames pushed so far
        std::int64_t outTotal = 0;      // frames emitted so far
        std::int64_t outExpected = 0;   // the header's exact data-frame count
        float prev[2][4] {};            // the last 4 input frames (the CR window's history)
        std::vector<char> bytes;        // the per-block byte scratch

        [[nodiscard]] bool isOpen() const noexcept { return handle != io::kInvalidFileHandle; }
    };

    [[nodiscard]] io::PortStatus openWriter (Writer& writer, const gc::String& path);
    [[nodiscard]] io::PortStatus appendWriterBlock (Writer& writer, const float* left, const float* right,
                                                    int frames);
    [[nodiscard]] io::PortStatus finishWriter (Writer& writer);
    void closeWriter (Writer& writer);
    void closeAndRemoveAll();
    [[nodiscard]] io::PortStatus failResult (const gc::String& reason);

    project::ProjectController& controller_;
    io::IFileAccessPort& storeFs_;
    io::IFileAccessPort& outputFs_;
    io::IPlatformServicesPort& services_;

    ExportRequest request_ {};
    std::unique_ptr<engine::Engine> engine_;

    std::vector<Writer> writers_;

    // The render scratch (allocated once at begin — no allocation per chunk).
    gc::AudioBuffer<float> blockBuffer_ { 2, (int) gc::core::kEngineSubBlockFrames };
    std::vector<gc::AudioBuffer<float>> stemBuffers_;      // one per strip (contiguous — the engine's array view)

    std::int64_t framesIn_ = 0;          // rendered, in the project rate
    std::int64_t framesInTotal_ = 0;     // the export's length, in the project rate
    ExportProgress progress_ {};
    io::PortStatus result_;
    bool running_ = false;
};
} // namespace gc::core::mixdown
